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
Json replaced(const Json &json, const std::string &key, Json value) {
  auto fields = json.object();
  for (auto &field : fields)
    if (field.first == key) {
      field.second = std::move(value);
      return Json(std::move(fields));
    }
  fields.emplace_back(key, std::move(value));
  return Json(std::move(fields));
}
class PublicationFault : public OutputProvider {
  MemoryFileSystem &files_;
  CancellationToken &token_;
  bool cancel_;
  class Transaction : public OutputTransaction {
    std::unique_ptr<OutputTransaction> inner_;
    CancellationToken &token_;
    bool cancel_;

  public:
    Transaction(std::unique_ptr<OutputTransaction> inner, CancellationToken &token, bool cancel)
        : inner_(std::move(inner)), token_(token), cancel_(cancel) {}
    Result<void> resize(uint64_t size) override { return inner_->resize(size); }
    Result<void> write(uint64_t offset, Bytes bytes) override {
      return inner_->write(offset, bytes);
    }
    Result<std::vector<uint8_t>> read(uint64_t limit) const override {
      auto bytes = inner_->read(limit);
      if (cancel_)
        token_.cancel();
      return bytes;
    }
    Result<PublishOutcome> publish(unsigned mode) override {
      auto result = inner_->publish(mode);
      if (result && !cancel_)
        throw std::runtime_error("injected exception after commit");
      return result;
    }
    bool published() const noexcept override { return inner_->published(); }
  };

public:
  PublicationFault(MemoryFileSystem &files, CancellationToken &token, bool cancel)
      : files_(files), token_(token), cancel_(cancel) {}
  Result<std::unique_ptr<OutputTransaction>> create(const std::filesystem::path &path) override {
    auto inner = files_.create(path);
    if (!inner)
      return inner.error();
    return std::unique_ptr<OutputTransaction>(
        new Transaction(std::move(inner.value()), token_, cancel_));
  }
};
void memoryLink(const std::filesystem::path &root) {
  MemoryFileSystem files;
  for (const auto &name : {"sdk.json", "crt.o", "app.o", "lib.o", "native.a"}) {
    auto file = readFile(root / name);
    CHECK(file);
    CHECK(files.put(std::filesystem::path("/virtual") / name, std::move(file.value().bytes)));
  }
  auto source = readFile(root / "request.json");
  CHECK(source);
  auto json = parseJson(Bytes(source.value().bytes).text());
  CHECK(json);
  auto request = replaced(json.value(), "base-dir", Json("/virtual"));
  auto extension = *request.get("extensions");
  auto local = *extension.get("nvc-2.0-static-link");
  local = replaced(
      local, "optimizations",
      Json(Json::Object{{"alignment-scan", Json(Json::Object{{"mode", Json("on")},
                                                             {"block-size", Json(int64_t{1})}})}}));
  request = replaced(request, "extensions", replaced(extension, "nvc-2.0-static-link", local));
  auto text = canonicalJson(request);
  CHECK(text);
  std::vector<uint8_t> bytes(text.value().begin(), text.value().end());
  CHECK(files.put("/virtual/request.json", std::move(bytes)));
  LinkOptions options;
  options.inputs = &files;
  options.outputs = &files;
  options.threads = 2;
  auto result = link("/virtual/request.json", options);
  if (!result.ok())
    throw std::runtime_error(result.diagnostics[0].message);
  auto executable = files.read("/virtual/program", 1 << 20);
  CHECK(executable && inspectImage(Bytes(executable.value().bytes)));
  CHECK(files.mode("/virtual/program").value() == 0755);
  CHECK(result.primary->digest == executable.value().digest &&
        result.statistics.cacheStatus == "off");
  CHECK(files.alias("/virtual/alias-of-app", "/virtual/app.o"));
  auto aliased =
      replaced(request, "outputs", Json(Json::Object{{"primary", Json("alias-of-app")}}));
  auto encoded = canonicalJson(aliased);
  CHECK(encoded);
  CHECK(files.put("/virtual/alias-request.json",
                  std::vector<uint8_t>(encoded.value().begin(), encoded.value().end())));
  auto rejected = link("/virtual/alias-request.json", options);
  CHECK(!rejected.ok() && rejected.exitCode() == 2);
  CHECK(files.read("/virtual/program", 1 << 20).value().digest == result.primary->digest);
  CancellationToken token;
  PublicationFault cancelBeforeCommit(files, token, true);
  options.outputs = &cancelBeforeCommit;
  options.cancellation = &token;
  auto stopped = link("/virtual/request.json", options);
  CHECK(!stopped.ok() && stopped.exitCode() == 7);
  CHECK(files.read("/virtual/program", 1 << 20).value().digest == result.primary->digest);
  CancellationToken lateToken;
  PublicationFault throwAfterCommit(files, lateToken, false);
  options.outputs = &throwAfterCommit;
  options.cancellation = &lateToken;
  auto committed = link("/virtual/request.json", options);
  CHECK(committed.ok() && !committed.diagnostics.empty());
  CHECK(files.read("/virtual/program", 1 << 20).value().digest == committed.primary->digest);
  CHECK(files.put("/virtual/oversized-request.json", std::vector<uint8_t>(17 << 20, ' ')));
  options.cancellation = nullptr;
  auto oversized = link("/virtual/oversized-request.json", options);
  CHECK(!oversized.ok() && oversized.exitCode() == 7);
  auto baseline = readFile(root / "program");
  CHECK(baseline && baseline.value().bytes == executable.value().bytes);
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
  memoryLink(root);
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
  CHECK(readFile(root / "program").value().bytes == old.value().bytes);
  options.tracePath = root / "trace.json";
  std::filesystem::copy_file(root / "lib-bad.o", root / "lib.o",
                             std::filesystem::copy_options::overwrite_existing);
  auto bad = link(root / "request-badabi.json", options);
  CHECK(!bad.ok() && bad.exitCode() == 4 && bad.statistics.cacheStatus == "hit");
  CHECK(bad.trace.get("status")->string() == "error");
  CHECK(bad.trace.get("failed-phase")->string() == "abi");
  CHECK(!bad.trace.get("published")->boolean());
  auto failedTraceBytes = readFile(root / "trace.json");
  CHECK(failedTraceBytes);
  auto failedTrace = parseJson(Bytes(failedTraceBytes.value().bytes).text());
  CHECK(failedTrace &&
        failedTrace.value().get("statistics")->get("n2")->get("status")->string() == "hit");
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
