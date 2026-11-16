#include "Fixture.h"
using namespace nvld::cache;
void run(const char *path) {
  auto fixture = cacheFixture(path);
  auto environment = cacheEnvironment(fixture);
  CertificateRecorder recorder(fixture.store, fixture.graph, environment, "test-build");
  auto resolved = resolveInputs(fixture.store, fixture.graph, {}, &recorder);
  CHECK(resolved);
  auto certificate = recorder.finish(resolved.value());
  CHECK(certificate);
  auto bytes = encodeCertificate(certificate.value());
  CHECK(bytes);
  auto decoded = decodeCertificate(Bytes(bytes.value()));
  CHECK(decoded);
  CHECK(decoded.value().payload.get("admitted-order")->array().size() == 2);
  bool negative = false, positive = false;
  for (const auto &read : decoded.value().payload.get("reads")->array()) {
    if (read.get("read-kind")->string() != "archive-candidates")
      continue;
    if (read.get("observed")->array().empty())
      negative = true;
    else
      positive = true;
  }
  CHECK(negative && positive);
  bytes.value().back() ^= 1;
  CHECK(!decodeCertificate(Bytes(bytes.value())));
  auto bad = certificate.value().payload.object();
  bad.emplace_back("unknown", Json(true));
  bytes = encodeFrame("NVRCERT1", Json(std::move(bad)));
  CHECK(bytes && !decodeCertificate(Bytes(bytes.value())));
  fixture.graph.nodes[1].group = true;
  CertificateRecorder uncovered(fixture.store, fixture.graph, cacheEnvironment(fixture),
                                "test-build");
  resolved = resolveInputs(fixture.store, fixture.graph, {}, &uncovered);
  CHECK(resolved);
  CHECK(!uncovered.applicable() && !uncovered.finish(resolved.value()));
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
