#include "../Test.h"
#include "nvld/cache/Replay.h"
#include "nvld/input/Preparation.h"
using namespace nvld;
void run(const std::filesystem::path &root) {
  InputStore store;
  InputGraph graph;
  for (const auto &name : {"app.o", "chain.a"}) {
    auto bytes = readFile(root / name);
    CHECK(bytes);
    auto snapshot = store.adopt(std::move(bytes.value()));
    CHECK(snapshot);
    InputOccurrenceId occurrence{static_cast<uint32_t>(graph.occurrences.size())};
    graph.occurrences.push_back({occurrence, snapshot.value(),
                                 occurrence.index ? InputKind::Archive : InputKind::Object,
                                 InputRole::Native});
    graph.nodes.push_back({false, {occurrence}});
  }
  auto prepared = prepareInputs(store, graph, TaskExecutor(4));
  CHECK(prepared);
  auto environment = cache::resolutionEnvironment(store, graph, {}, Json("worklist"), "build");
  CHECK(environment);
  cache::CertificateRecorder recorder(store, graph, environment.value(), "build");
  auto resolved = resolveInputs(store, graph, {}, &recorder, prepared.value().get());
  CHECK(resolved);
  CHECK(resolved.value().data->objects.size() == 73);
  const auto &stats = resolved.value().data->statistics;
  CHECK(stats.archiveQueries == 72 && stats.candidateProbes == 72);
  CHECK(stats.archiveStateChecks < 1000);
  auto certificate = recorder.finish(resolved.value());
  CHECK(certificate);
  auto replay = cache::validateAndReplay(certificate.value(), store, graph, {}, environment.value(),
                                         "build", prepared.value().get());
  if (!replay.link)
    throw std::runtime_error(replay.reason);
  CHECK(replay.skippedSelections == 72);
  CancellationToken cancellation;
  class Stop : public ResolutionObserver {
    CancellationToken &token_;
    unsigned reads_ = 0;

  public:
    explicit Stop(CancellationToken &token) : token_(token) {}
    void readSymbol(std::string_view, const SymbolState &) override {
      if (++reads_ == 8)
        token_.cancel();
    }
  } stop(cancellation);
  ResolutionOptions cancelOptions;
  cancelOptions.cancellation = &cancellation;
  auto stopped = resolveInputs(store, graph, cancelOptions, &stop, prepared.value().get());
  CHECK(!stopped && stopped.error().category == FailureClass::Resource);
  CHECK(canonicalJson(cache::finalBindings(*resolved.value().data)).value() ==
        canonicalJson(cache::finalBindings(*replay.link->data)).value());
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
