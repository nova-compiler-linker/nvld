#include "nvld/input/Preparation.h"
#include "../cache/Fixture.h"
using namespace nvld;
void run(const std::filesystem::path &root) {
  auto fixture = cacheFixture(root);
  fixture.graph.occurrences.push_back(
      {{3}, fixture.graph.occurrences[1].snapshot, InputKind::Archive, InputRole::Native});
  fixture.graph.nodes.push_back({false, {{3}}});
  auto prepared = prepareInputs(fixture.store, fixture.graph, TaskExecutor(4));
  CHECK(prepared);
  auto stats = prepared.value()->statistics();
  CHECK(stats.explicitObjects == 1 && stats.archiveIndexes == 2 && stats.memberDecodes == 0);
  auto first = prepared.value()->object({0}), second = prepared.value()->object({0});
  CHECK(first && second && first.value() == second.value());
  CHECK(prepared.value()->archive({1}).value() == prepared.value()->archive({3}).value());
  auto member = prepared.value()->object({2}, 0);
  CHECK(member);
  CHECK(prepared.value()->object({2}, 0).value() == member.value());
  CHECK(prepared.value()->statistics().memberDecodes == 1 &&
        prepared.value()->statistics().memberHits >= 1);
  auto link = resolveInputs(fixture.store, fixture.graph, {}, nullptr, prepared.value().get());
  CHECK(link);
  CHECK(link.value().data->objects.size() == 2);
  CHECK(!prepared.value()->object({1}));
  CHECK(!prepared.value()->archive({0}));
  CHECK(!prepared.value()->object({2}, 900));
  CancellationToken cancel;
  cancel.cancel();
  CHECK(!prepareInputs(fixture.store, fixture.graph, TaskExecutor(2), &cancel));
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
