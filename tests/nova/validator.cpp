#include "nvld/nova/Validator.h"
#include "../Test.h"
#include "Fixture.h"
#include <fstream>
using namespace nvld;
Json with(const Json &object, const std::string &key, Json value) {
  auto fields = object.object();
  for (auto &field : fields)
    if (field.first == key) {
      field.second = std::move(value);
      return Json(std::move(fields));
    }
  fields.emplace_back(key, std::move(value));
  return Json(std::move(fields));
}
void writeRecord(const std::filesystem::path &path, const Json &value) {
  auto bytes = encodeFrame("NOVAABI1", value);
  CHECK(bytes);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.value().data()),
            static_cast<std::streamsize>(bytes.value().size()));
  CHECK(out.good());
}
void emit(const std::filesystem::path &root) {
  auto help = fixture::function("_NV4demo3lib4help_vE", "demo", "lib", "help");
  auto main = fixture::function();
  writeRecord(root / "app.abi", fixture::record({main}, {help, fixture::layout()}, true));
  writeRecord(root / "lib-a.abi", fixture::record({help, fixture::layout()}, {}, false, "lib"));
  writeRecord(root / "lib-b.abi", fixture::record({help, fixture::layout(8)}, {}, false, "lib"));
  auto extra = fixture::function("_NV4demo3lib6unused_vE", "demo", "lib", "unused");
  writeRecord(root / "lib-c.abi",
              fixture::record({help, fixture::layout(), extra}, {}, false, "lib"));
  auto missing = fixture::function("_NVmissing", "demo", "lib", "missing");
  writeRecord(root / "lib-missing.abi",
              fixture::record({help, fixture::layout(), missing}, {}, false, "lib"));
  auto wrong =
      fixture::entity(*help.get("identity"), with(*help.get("contract"), "cc", Json("different")));
  writeRecord(root / "lib-wrong.abi",
              fixture::record({wrong, fixture::layout()}, {}, false, "lib"));
}
Result<void> check(const std::filesystem::path &root, const std::string &variant) {
  InputStore store;
  InputGraph graph;
  for (auto item : {std::pair<std::string, InputRole>{"crt.o", InputRole::Crt},
                    {"app.o", InputRole::Application},
                    {"lib-" + variant + ".o", InputRole::Package}}) {
    auto bytes = readFile(root / item.first);
    CHECK(bytes);
    FileSpec file{root / item.first, bytes.value().digest, InputKind::Object, item.second};
    auto id = store.load(file);
    CHECK(id);
    InputOccurrenceId occurrence{static_cast<uint32_t>(graph.occurrences.size())};
    graph.occurrences.push_back({occurrence, id.value(), file.kind, file.role});
    graph.nodes.push_back({false, {occurrence}});
  }
  auto resolved = resolveInputs(store, graph);
  CHECK(resolved);
  NormalizedRequest request;
  request.rootPackage = "demo";
  request.abi = novaAbi;
  request.target = parseTarget(fixture::target()).value();
  request.runtime = request.target.runtime;
  request.sdk.path = root / "sdk.json";
  SdkRecipe sdk;
  sdk.target = request.target;
  sdk.runtimeVersion = parseSemVer("1.0.0").value();
  sdk.provides = Json(Json::Array{});
  auto result = nova::validateNova(std::move(resolved.value()), store, request, sdk);
  if (result)
    CHECK(result.value().bindings().size() == 2);
  if (!result)
    return result.error();
  return {};
}
void run(const std::filesystem::path &root) {
  CHECK(check(root, "a"));
  auto changed = check(root, "b");
  CHECK(!changed &&
        changed.error().diagnostics[0].message.find("/fields/0/offset") != std::string::npos);
  CHECK(check(root, "c"));
  CHECK(!check(root, "missing"));
  auto wrong = check(root, "wrong");
  CHECK(!wrong && wrong.error().diagnostics[0].message.find("/cc") != std::string::npos);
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
