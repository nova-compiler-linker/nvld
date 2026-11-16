#include "nvld/driver/ObjectBind.h"
#include "nvld/driver/Request.h"
#include <iostream>
using namespace nvld;
int main(int argc, char **argv) {
  try {
    auto run = [&]() -> Result<Json> {
      bool declarations = false;
      int base = 1;
      auto cwd = std::filesystem::current_path();
      std::optional<std::filesystem::path> runtimeInterface;
      while (base < argc && std::string(argv[base]).substr(0, 2) == "--") {
        std::string option = argv[base++];
        if (option == "--declarations" && !declarations)
          declarations = true;
        else if (option == "--runtime-interface" && !runtimeInterface && base < argc) {
          auto path = absolutePath(cwd, argv[base++]);
          if (!path)
            return path.error();
          runtimeInterface = std::move(path.value());
        } else
          return fail("NOVA-L-COMMAND-LINE", "unknown or repeated object binding option: " + option,
                      FailureClass::Request);
      }
      if (argc != base + 3)
        return fail("NOVA-L-COMMAND-LINE",
                    "usage: nvld-object-bind [--declarations] [--runtime-interface FILE] INPUT.o "
                    "RECORD.json OUTPUT.o",
                    FailureClass::Request);
      auto input = absolutePath(cwd, argv[base]), record = absolutePath(cwd, argv[base + 1]),
           output = absolutePath(cwd, argv[base + 2]);
      if (!input)
        return input.error();
      if (!record)
        return record.error();
      if (!output)
        return output.error();
      auto result = writeBoundObject(input.value(), record.value(), output.value(),
                                     uint64_t{1} << 32, declarations, runtimeInterface);
      if (!result)
        return result.error();
      return Json(Json::Object{{"schema", int64_t{1}},
                               {"status", "ok"},
                               {"path", result.value().path.string()},
                               {"digest", digestString(result.value().digest)},
                               {"size", int64_t(result.value().size)},
                               {"already-bound", result.value().alreadyBound},
                               {"warning", result.value().outcome.warning}});
    };
    auto result = run();
    auto text = canonicalJson(result ? result.value() : failureResponse(result.error(), {}));
    if (!text)
      return 6;
    std::cout << text.value() << '\n';
    return result ? 0 : static_cast<int>(result.error().category);
  } catch (const std::bad_alloc &) {
    std::cerr << "object binding exhausted memory\n";
    return 7;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 6;
  }
}
