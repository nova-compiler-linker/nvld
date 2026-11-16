#include "nvld/image/Resources.h"
#include "../Test.h"
using namespace nvld;
void run(const char *path) {
  InputStore store;
  InputGraph graph;
  auto file = readFile(path);
  CHECK(file);
  auto snapshot = store.adopt(std::move(file.value()));
  CHECK(snapshot);
  graph.occurrences.push_back({{0}, snapshot.value(), InputKind::Object, InputRole::Native});
  graph.nodes.push_back({false, {{0}}});
  auto resolved = resolveInputs(store, graph);
  CHECK(resolved);
  auto checked = nova::validateRawElfForTesting(std::move(resolved.value()));
  CHECK(checked);
  TargetDescriptor target;
  target.minimumOs = parseSemVer("5.0.0").value();
  auto plan = planResources(std::move(checked.value()), target);
  if (!plan)
    throw std::runtime_error(plan.error().diagnostics[0].message);
  CHECK(plan.value().got && plan.value().iplt && plan.value().ehFrame && plan.value().ehHeader);
  CHECK(plan.value().ifuncs.size() == 1);
  CHECK(plan.value().slots.size() == 2);
  CHECK(plan.value().common.size() == 1);
  CHECK(plan.value().eh.size() == 2);
  bool tls = false, arrays = false;
  for (const auto &section : plan.value().sections) {
    if (section.name == ".tbss")
      tls = true;
    if (section.name == ".init_array") {
      arrays = true;
      CHECK(section.chunks.size() == 2);
      CHECK(plan.value().chunk(section.chunks[0]).priority == 100);
      CHECK(plan.value().chunk(section.chunks[1]).priority == 200);
    }
    for (auto id : section.chunks) {
      auto bytes = chunkBytes(plan.value(), plan.value().chunk(id));
      CHECK(bytes);
      CHECK(bytes.value().size() ==
            (section.type == elf::nobits ? 0 : plan.value().chunk(id).size));
    }
  }
  CHECK(tls && arrays);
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
