#include "../Test.h"
#include "nvld/cache/Replay.h"
#include "nvld/image/Writer.h"
using namespace nvld;
std::vector<uint8_t> image(ResolvedLink link) {
  auto checked = nova::validateRawElfForTesting(std::move(link));
  CHECK(checked);
  TargetDescriptor target;
  target.minimumOs = parseSemVer("5.0.0").value();
  auto resources = planResources(std::move(checked.value()), target);
  CHECK(resources);
  auto layout = layoutImage(resources.value(), {}, TaskExecutor(2));
  CHECK(layout);
  auto artifact = buildImage(resources.value(), layout.value());
  if (!artifact)
    throw std::runtime_error(artifact.error().diagnostics[0].message);
  return std::move(artifact.value().bytes);
}
void scenario(const std::filesystem::path &root, const std::vector<std::string> &names,
              bool grouped = false) {
  InputStore store;
  InputGraph graph;
  for (const auto &name : names) {
    auto bytes = readFile(root / name);
    CHECK(bytes);
    auto id = store.adopt(std::move(bytes.value()));
    CHECK(id);
    InputOccurrenceId occurrence{static_cast<uint32_t>(graph.occurrences.size())};
    graph.occurrences.push_back({occurrence, id.value(),
                                 name.back() == 'a' ? InputKind::Archive : InputKind::Object,
                                 InputRole::Native});
    if (!grouped || occurrence.index == 0)
      graph.nodes.push_back({false, {occurrence}});
    else {
      if (occurrence.index == 1)
        graph.nodes.push_back({true, {}});
      graph.nodes.back().occurrences.push_back(occurrence);
    }
  }
  auto environment = cache::resolutionEnvironment(store, graph, {}, Json("semantics"), "build");
  CHECK(environment);
  cache::CertificateRecorder recorder(store, graph, environment.value(), "build");
  auto full = resolveInputs(store, graph, {}, &recorder);
  CHECK(full);
  auto certificate = recorder.finish(full.value());
  if (!certificate)
    throw std::runtime_error(certificate.error().diagnostics[0].message);
  auto encoded = cache::encodeCertificate(certificate.value());
  CHECK(encoded);
  auto decoded = cache::decodeCertificate(Bytes(encoded.value()));
  CHECK(decoded);
  auto hit =
      cache::validateAndReplay(decoded.value(), store, graph, {}, environment.value(), "build");
  if (!hit.link)
    throw std::runtime_error(names[0] + ": " + hit.reason);
  CHECK(image(std::move(full.value())) == image(std::move(*hit.link)));
}
void run(const std::filesystem::path &root) {
  scenario(root, {"common.o", "common-more.o"});
  scenario(root, {"common.o", "common-more.o", "common.a"});
  scenario(root, {"comdat-app.o", "group-a.o", "group-b.o"});
  scenario(root, {"cycle-app.o", "G1.a", "G2.a"}, true);
  scenario(root, {"tls-gd.o"});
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
