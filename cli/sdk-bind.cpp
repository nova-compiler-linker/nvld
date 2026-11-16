#include "nvld/driver/GnuSdk.h"
#include <iostream>
using namespace nvld;
int main(int argc, char **argv) {
  try {
    auto run = [&]() -> Result<Json> {
      if (argc != 3 && argc != 4)
        return fail("NOVA-L-COMMAND-LINE", "usage: nvld-sdk-bind TEMPLATE.json SDK.json [SYSROOT]",
                    FailureClass::Request);
      auto cwd = std::filesystem::current_path();
      auto source = absolutePath(cwd, argv[1]), output = absolutePath(cwd, argv[2]);
      if (!source)
        return source.error();
      if (!output)
        return output.error();
      std::optional<std::filesystem::path> sysroot;
      if (argc == 4) {
        auto path = absolutePath(cwd, argv[3]);
        if (!path)
          return path.error();
        sysroot = path.value();
      }
      auto bound = sysroot ? writeImportedGnuSdk(source.value(), *sysroot, output.value())
                           : writeBoundSdk(source.value(), output.value());
      if (!bound)
        return bound.error();
      return Json(Json::Object{{"schema", Json(int64_t{1})},
                               {"status", Json("ok")},
                               {"path", Json(output.value().string())},
                               {"digest", Json(digestString(bound.value().digest))},
                               {"size", Json(static_cast<int64_t>(bound.value().size))}});
    };
    auto result = run();
    auto text = canonicalJson(result ? result.value() : failureResponse(result.error(), {}));
    if (!text)
      return 6;
    std::cout << text.value() << '\n';
    return result ? 0 : static_cast<int>(result.error().category);
  } catch (const std::bad_alloc &) {
    std::cerr << "SDK binding exhausted memory\n";
    return 7;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 6;
  }
}
