#include "nvld/resolve/Resolution.h"
#include "../Test.h"
using namespace nvld;
struct Fixture {
  std::filesystem::path root;
  InputStore store;
  InputGraph graph;
  explicit Fixture(std::filesystem::path path) : root(std::move(path)) {}
  InputOccurrenceId add(const std::string &name, bool node = true) {
    auto bytes = readFile(root / name);
    CHECK(bytes);
    FileSpec spec{root / name, bytes.value().digest,
                  name.size() > 2 && name.substr(name.size() - 2) == ".a" ? InputKind::Archive
                                                                          : InputKind::Object,
                  InputRole::Native};
    auto id = store.load(spec);
    CHECK(id);
    InputOccurrenceId occurrence{static_cast<uint32_t>(graph.occurrences.size())};
    graph.occurrences.push_back({occurrence, id.value(), spec.kind, spec.role});
    if (node)
      graph.nodes.push_back({false, {occurrence}});
    return occurrence;
  }
};
struct Observer : ResolutionObserver {
  size_t queries = 0, empty = 0, admissions = 0;
  void archiveQuery(InputOccurrenceId, std::string_view, const std::vector<uint32_t> &v) override {
    ++queries;
    if (v.empty())
      ++empty;
  }
  void admitted(const ResolvedObject &) override { ++admissions; }
};
void run(const std::filesystem::path &root) {
  {
    Fixture f(root);
    f.add("app.o");
    f.add("A.a");
    f.add("B.a");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(!r && r.error().diagnostics[0].origin.symbol == "a");
  }
  {
    Fixture f(root);
    f.add("app.o");
    auto a = f.add("A.a", false), b = f.add("B.a", false);
    f.graph.nodes.push_back({true, {a, b}});
    Observer observer;
    auto r = resolveInputs(f.store, f.graph, {}, &observer);
    CHECK(r);
    CHECK(r.value().data->objects.size() == 3);
    CHECK(r.value().data->objects[1].key.memberName == "b.o");
    CHECK(r.value().data->objects[2].key.memberName == "a.o");
    CHECK(observer.empty > 0 && observer.admissions == 3);
    auto symbol = r.value().data->symbols.find("a");
    CHECK(symbol);
    CHECK(r.value().data->symbols.get(*symbol).definition.source.object.index == 2);
  }
  {
    Fixture f(root);
    f.add("weak-app.o");
    f.add("optional.a");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(r && r.value().data->objects.size() == 1);
  }
  {
    Fixture f(root);
    f.add("comdat-app.o");
    f.add("comdat-a.o");
    f.add("comdat-b.o");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(r);
    CHECK(r.value().data->groups.size() == 1);
    auto foo = r.value().data->symbols.find("foo");
    CHECK(foo);
    CHECK(r.value().data->symbols.get(*foo).definition.source.object.index == 1);
    CHECK(!r.value().data->symbols.find("missing") ||
          !r.value().data->symbols.get(*r.value().data->symbols.find("missing")).strongReference);
  }
  {
    Fixture f(root);
    f.add("comdat-app.o");
    f.add("duplicate.o");
    f.add("duplicate.o");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(!r);
  }
  {
    Fixture f(root);
    f.add("common-app.o");
    f.add("common.a");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(r && r.value().data->objects.size() == 2);
    auto id = r.value().data->symbols.find("shared");
    CHECK(id);
    CHECK(r.value().data->symbols.get(*id).definition.kind == DefinitionKind::Strong);
  }
  {
    Fixture f(root);
    f.add("stale-app.o");
    f.add("stale.a");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(r && r.value().data->objects.size() == 2);
    CHECK(r.value().data->objects[1].key.memberName == "both.o");
  }
  {
    Fixture f(root);
    f.add("tls-app.o");
    auto r = resolveInputs(f.store, f.graph);
    CHECK(r);
    CHECK(r.value().data->objects[0].tls.transforms.size() == 1);
    auto helper = r.value().data->symbols.find("__tls_get_addr");
    CHECK(!helper || !r.value().data->symbols.get(*helper).strongReference);
  }
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 2);
    run(argv[1]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
