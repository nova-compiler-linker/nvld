#include "nvld/Linker.h"
#include "nvld/driver/CompilerLink.h"
#include "nvld/input/Snapshot.h"
#include <charconv>
#include <iostream>
#include <set>
using namespace nvld;
int main(int argc, char **argv) {
  try {
    auto run = [&]() -> Result<Json> {
      CompilerLink request;
      LinkOptions options;
      std::set<std::string> seen;
      std::optional<std::string> cache, scan;
      bool print = false;
      std::vector<std::filesystem::path> checkOutputs;
      auto bad = [](std::string message) {
        return fail("NOVA-L-COMMAND-LINE", std::move(message), FailureClass::Request);
      };
      for (int i = 1; i < argc; ++i) {
        std::string option = argv[i];
        if (option == "--help") {
          return Json(Json::Object{
              {"usage",
               "nvld-compiler-link --sdk FILE --root-package NAME "
               "--output FILE --application FILE [--application FILE|--package FILE|--native FILE] "
               "[--cache-directory DIR] [--alignment-scan off|on|auto] [--threads N] "
               "[--map FILE] [--trace FILE] [--print-request|--check-output FILE...]"}});
        }
        if (option == "--print-request") {
          if (!seen.insert(option).second)
            return bad("repeated option: " + option);
          print = true;
          continue;
        }
        if (i + 1 == argc)
          return bad("missing value for " + option);
        std::string value = argv[++i];
        if (option == "--application" || option == "--package" || option == "--native") {
          request.inputs.push_back({value, option == "--application" ? InputRole::Application
                                           : option == "--package"   ? InputRole::Package
                                                                     : InputRole::Native});
          continue;
        }
        if (option == "--check-output") {
          auto path = absolutePath(std::filesystem::current_path(), value);
          if (!path)
            return path.error();
          checkOutputs.push_back(std::move(path.value()));
          continue;
        }
        if (!seen.insert(option).second)
          return bad("repeated option: " + option);
        if (option == "--sdk")
          request.sdk = value;
        else if (option == "--root-package")
          request.rootPackage = value;
        else if (option == "--output")
          request.output = value;
        else if (option == "--cache-directory")
          cache = value;
        else if (option == "--alignment-scan")
          scan = value;
        else if (option == "--threads") {
          auto parsed = std::from_chars(value.data(), value.data() + value.size(), options.threads);
          if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
              !options.threads)
            return bad("invalid thread count");
        } else if (option == "--map" || option == "--trace") {
          auto path = absolutePath(std::filesystem::current_path(), value);
          if (!path)
            return path.error();
          if (option == "--map")
            options.mapPath = path.value();
          else
            options.tracePath = path.value();
        } else
          return bad("unknown option: " + option);
      }
      if (request.sdk.empty() || request.output.empty() || request.rootPackage.empty() ||
          request.inputs.empty())
        return bad("explicit SDK, root package, output and input objects are required; see --help");
      Json::Object optimizations;
      if (cache)
        optimizations.emplace_back("resolution-cache",
                                   Json::Object{{"mode", "read-write"}, {"directory", *cache}});
      if (scan)
        optimizations.emplace_back("alignment-scan", Json::Object{{"mode", *scan}});
      request.optimizations = Json(std::move(optimizations));
      auto document = compilerLinkRequest(request);
      if (!document)
        return document.error();
      if (print) {
        if (!checkOutputs.empty())
          return bad("print-request and check-output are mutually exclusive");
        return document.value();
      }
      auto loaded = loadRequestJson(document.value());
      if (!loaded)
        return loaded.error();
      if (!checkOutputs.empty()) {
        auto inputs = snapshotInputs(loaded.value());
        if (!inputs)
          return inputs.error();
        for (const auto &path : checkOutputs) {
          auto safe = inputs.value().store.protectOutput(path);
          if (!safe)
            return safe.error();
        }
        return Json(Json::Object{{"schema", int64_t{1}},
                                 {"status", "ok"},
                                 {"checked-outputs", int64_t(checkOutputs.size())}});
      }
      auto result = linkLoaded(std::move(loaded.value()), options);
      if (result.failure)
        return *result.failure;
      return result.response();
    };
    auto result = run();
    auto encoded = canonicalJson(result ? result.value() : failureResponse(result.error(), {}));
    if (!encoded)
      return 6;
    std::cout << encoded.value() << '\n';
    return result ? 0 : static_cast<int>(result.error().category);
  } catch (const std::bad_alloc &) {
    std::cerr << "compiler link exhausted memory\n";
    return 7;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 6;
  }
}
