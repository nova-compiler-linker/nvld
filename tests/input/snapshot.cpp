#include "nvld/input/Snapshot.h"
#include "../Test.h"
#include <fstream>
#include <unistd.h>
using namespace nvld;
void run() {
  char name[] = "/tmp/nvld-snapshot-XXXXXX";
  char *temp = ::mkdtemp(name);
  CHECK(temp);
  std::filesystem::path root(temp);
  auto path = root / "input";
  {
    std::ofstream out(path);
    out << "object";
  }
  auto contents = readFile(path);
  CHECK(contents);
  FileSpec spec{path, contents.value().digest, InputKind::Object, InputRole::Application};
  InputStore store(100);
  auto id = store.load(spec);
  CHECK(id && store.size() == 1);
  auto again = store.load(spec);
  CHECK(again && again.value() == id.value());
  auto alias = root / "alias";
  std::filesystem::create_hard_link(path, alias);
  auto aliasSpec = spec;
  aliasSpec.path = alias;
  CHECK(store.load(aliasSpec).value() == id.value());
  CHECK(!store.protectOutput(alias));
  CHECK(store.protectOutput(root / "output"));
  auto bad = spec;
  bad.digest[0] ^= 1;
  CHECK(!store.load(bad));
  InputStore tiny(1);
  CHECK(!tiny.load(spec));
  {
    std::ofstream out(path);
    out << "new bytes";
  }
  CHECK(Bytes(store.get(id.value()).contents.bytes).text() == "object");
  auto changed = readFile(path);
  CHECK(changed);
  CHECK(!store.adopt(std::move(changed.value())));
  {
    std::ofstream out(path);
    out << "object";
  }
  LoadedRequest request;
  request.request.inputs = {spec};
  request.request.output = root / "output";
  request.sdkSnapshot = readFile(path).value();
  request.request.sdk.digest = request.sdkSnapshot.digest;
  auto graph = snapshotInputs(request);
  CHECK(graph && graph.value().graph.occurrences.size() == 1);
  request.sdk.before = {spec};
  CHECK(!snapshotInputs(request));
  request.sdk.before.clear();
  request.sdk.libraries = {
      ArchiveGroupSpec{true,
                       {FileSpec{path, spec.digest, InputKind::Archive, InputRole::Native},
                        FileSpec{path, spec.digest, InputKind::Archive, InputRole::Native}}}};
  auto repeated = snapshotInputs(request);
  CHECK(repeated && repeated.value().graph.nodes.back().group &&
        repeated.value().graph.occurrences.size() == 3);
  std::filesystem::remove_all(root);
}
TEST_MAIN(run())
