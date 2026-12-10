#include "nvld/driver/ProfileImport.h"
#include <iostream>
using namespace nvld;
int main(int argc, char **argv) {
  try {
    auto run = [&]() -> Result<Json> {
      if (argc != 4)
        return fail("NOVA-L-COMMAND-LINE",
                    "usage: nvld-profile-import MAP.json SAMPLES.json OUTPUT.json",
                    FailureClass::Request);
      auto cwd = std::filesystem::current_path();
      auto mapPath = absolutePath(cwd, argv[1]), samplePath = absolutePath(cwd, argv[2]),
           outputPath = absolutePath(cwd, argv[3]);
      if (!mapPath)
        return mapPath.error();
      if (!samplePath)
        return samplePath.error();
      if (!outputPath)
        return outputPath.error();
      InputStore inputs(uint64_t{256} << 20);
      auto mapFile = readFile(mapPath.value(), uint64_t{256} << 20),
           sampleFile = readFile(samplePath.value(), uint64_t{64} << 20);
      if (!mapFile)
        return mapFile.error();
      if (!sampleFile)
        return sampleFile.error();
      JsonLimits mapLimits{uint64_t{256} << 20, 8000000, uint64_t{16} << 20, 128};
      auto map = parseJson(Bytes(mapFile.value().bytes).text(), mapLimits),
           samples = parseJson(Bytes(sampleFile.value().bytes).text());
      if (!map)
        return map.error();
      if (!samples)
        return samples.error();
      auto adopted = inputs.adopt(std::move(mapFile.value()));
      if (!adopted)
        return adopted.error();
      adopted = inputs.adopt(std::move(sampleFile.value()));
      if (!adopted)
        return adopted.error();
      auto safe = inputs.protectOutput(outputPath.value());
      if (!safe)
        return safe.error();
      auto imported = importStartupSamples(map.value(), samples.value());
      if (!imported)
        return imported.error();
      auto text = canonicalJson(imported.value().profile);
      if (!text)
        return text.error();
      text.value().push_back('\n');
      auto output = AtomicFile::create(outputPath.value());
      if (!output)
        return output.error();
      auto written = output.value().resize(text.value().size());
      if (!written)
        return written.error();
      written = output.value().write(0, Bytes(text.value()));
      if (!written)
        return written.error();
      auto published = output.value().publish(0644);
      if (!published)
        return published.error();
      return Json(Json::Object{{"schema", Json(int64_t{1})},
                               {"status", Json("ok")},
                               {"path", Json(outputPath.value().string())},
                               {"digest", Json(digestString(sha256(Bytes(text.value()))))},
                               {"statistics", imported.value().statistics.json()}});
    };
    auto result = run();
    auto response = result ? result.value() : failureResponse(result.error(), {});
    auto text = canonicalJson(response);
    if (!text)
      return 6;
    std::cout << text.value() << '\n';
    return result ? 0 : static_cast<int>(result.error().category);
  } catch (const std::bad_alloc &) {
    std::cerr << "profile import exhausted memory\n";
    return 7;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 6;
  }
}
