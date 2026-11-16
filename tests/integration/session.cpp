#include "../Test.h"
#include "../nova/Fixture.h"
#include "nvld/Linker.h"
#include "nvld/driver/SdkInspect.h"
#include <fstream>
using namespace nvld;
void record(const std::filesystem::path &path, const Json &json) {
  auto bytes = encodeFrame("NOVAABI1", json);
  CHECK(bytes);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.value().data()),
            static_cast<std::streamsize>(bytes.value().size()));
  CHECK(out.good());
}
void emit(const std::filesystem::path &root) {
  auto helper = fixture::function("_NV4demo3lib4help_vE", "demo", "lib", "help");
  record(root / "app.abi",
         fixture::record({fixture::function()}, {helper, fixture::layout()}, true));
  record(root / "lib.abi", fixture::record({helper, fixture::layout()}, {}, false, "lib"));
  record(root / "lib-bad.abi", fixture::record({helper, fixture::layout(8)}, {}, false, "lib"));
}
void run(const std::filesystem::path &root) {
  LinkOptions options;
  options.mapPath = root / "map.json";
  options.tracePath = root / "trace.json";
  options.explain = {"native_host"};
  options.threads = 4;
  auto first = link(root / "request.json", options);
  if (!first.ok())
    throw std::runtime_error(first.diagnostics[0].message);
  CHECK(first.requestId == "session" && first.statistics.cacheStatus == "miss");
  CHECK(first.statistics.scan.scanned > 0 && first.statistics.patches > 0);
  CHECK(first.trace.get("statistics") && canonicalJson(first.response()));
  auto loaded = loadRequest(root / "request.json");
  CHECK(loaded);
  auto mapFile = readFile(root / "map.json");
  CHECK(mapFile);
  auto map = parseJson(Bytes(mapFile.value().bytes).text());
  CHECK(map);
  auto inventory = inspectSdk(loaded.value().sdk, map.value(), {2});
  CHECK(inventory);
  CHECK(inventory.value().files == 2 && inventory.value().objects == 2 &&
        inventory.value().unsupported == 0);
  CHECK(inventory.value().report.get("scope")->string() == "all-sdk-members");
  auto old = readFile(root / "program");
  CHECK(old);
  auto second = link(root / "request.json", options);
  CHECK(second.ok() && second.statistics.cacheStatus == "hit");
  CHECK(second.statistics.cacheSkipped == 1 &&
        readFile(root / "program").value().digest == old.value().digest);
  auto off = link(root / "request-off.json");
  CHECK(off.ok() && off.statistics.cacheStatus == "off");
  CHECK(readFile(root / "program-off").value().bytes == old.value().bytes);
  auto joint = link(root / "request-joint.json");
  if (!joint.ok())
    throw std::runtime_error(joint.diagnostics[0].message);
  CHECK(joint.statistics.startup && joint.statistics.startup->evaluated >= 1);
  auto alias = link(root / "request-alias.json");
  CHECK(!alias.ok() && alias.exitCode() == 2);
  CHECK(readFile(root / "program").value().bytes == old.value().bytes);
  CancellationToken cancelled;
  cancelled.cancel();
  options.cancellation = &cancelled;
  auto stopped = link(root / "request.json", options);
  CHECK(!stopped.ok() && stopped.exitCode() == 7);
  options.cancellation = nullptr;
  options.outputBudget = 64;
  auto limited = link(root / "request.json", options);
  CHECK(!limited.ok() && limited.exitCode() == 7);
  CHECK(readFile(root / "program").value().bytes == old.value().bytes);
  options.outputBudget = uint64_t{8} << 30;
  options.tracePath = root / "missing" / "trace.json";
  auto auxiliary = link(root / "request.json", options);
  CHECK(auxiliary.ok() && !auxiliary.diagnostics.empty());
  options.tracePath = root / "program";
  auto collision = link(root / "request.json", options);
  CHECK(!collision.ok() && collision.exitCode() == 2);
  options.tracePath = root / "trace.json";
  std::filesystem::copy_file(root / "lib-bad.o", root / "lib.o",
                             std::filesystem::copy_options::overwrite_existing);
  auto bad = link(root / "request-badabi.json", options);
  CHECK(!bad.ok() && bad.exitCode() == 4 && bad.statistics.cacheStatus == "hit");
  CHECK(readFile(root / "program").value().bytes == old.value().bytes);
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 3);
    if (std::string(argv[1]) == "emit")
      emit(argv[2]);
    else
      run(argv[2]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
