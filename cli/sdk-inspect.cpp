#include "nvld/driver/SdkInspect.h"
#include <iostream>
using namespace nvld;
int main(int argc, char **argv) {
  try {
    auto run = [&]() -> Result<Json> {
      if (argc != 2 && argc != 3)
        return fail("NOVA-L-COMMAND-LINE", "usage: nvld-sdk-inspect SDK.json [LINK-MAP.json]",
                    FailureClass::Request);
      auto cwd = std::filesystem::current_path();
      auto path = absolutePath(cwd, argv[1]);
      if (!path)
        return path.error();
      auto file = readFile(path.value(), uint64_t{64} << 20);
      if (!file)
        return file.error();
      auto json = parseJson(Bytes(file.value().bytes).text());
      if (!json)
        return json.error();
      auto sdk = parseSdk(json.value(), path.value().parent_path());
      if (!sdk)
        return sdk.error();
      std::optional<Json> map;
      if (argc == 3) {
        auto mapFile = readFile(argv[2], uint64_t{64} << 20);
        if (!mapFile)
          return mapFile.error();
        auto decoded = parseJson(Bytes(mapFile.value().bytes).text());
        if (!decoded)
          return decoded.error();
        map = std::move(decoded.value());
      }
      auto inventory = inspectSdk(sdk.value(), map);
      if (!inventory)
        return inventory.error();
      return std::move(inventory.value().report);
    };
    auto result = run();
    auto response = result ? std::move(result.value()) : failureResponse(result.error(), {});
    auto text = canonicalJson(response);
    if (!text)
      return 6;
    std::cout << text.value() << '\n';
    return result ? 0 : static_cast<int>(result.error().category);
  } catch (const std::bad_alloc &) {
    std::cerr << "SDK inventory exhausted memory\n";
    return 7;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 6;
  }
}
