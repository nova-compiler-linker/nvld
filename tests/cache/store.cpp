#include "nvld/cache/Store.h"
#include "Fixture.h"
#include <fstream>
using namespace nvld::cache;
void run(const char *path) {
  auto fixture = cacheFixture(path);
  auto environment = cacheEnvironment(fixture);
  CertificateRecorder recorder(fixture.store, fixture.graph, environment, "test-build");
  auto link = resolveInputs(fixture.store, fixture.graph, {}, &recorder);
  CHECK(link);
  auto cert = recorder.finish(link.value());
  CHECK(cert);
  auto root = std::filesystem::path(path);
  auto current = certificatePath(root / "cache", environment);
  CHECK(current);
  CHECK(loadCertificate(current.value()).status == "absent");
  uint64_t written = 0;
  auto saved =
      saveCertificate(current.value(), cert.value(), fixture.store, root / "program", &written);
  if (!saved)
    throw std::runtime_error(saved.error().diagnostics[0].message);
  auto snapshot = loadCertificate(current.value());
  CHECK(snapshot.status == "loaded" && snapshot.certificate);
  auto first = readFile(current.value());
  CHECK(first);
  auto oldBytes = first.value().bytes;
  CHECK(written == oldBytes.size() && written > 48);
  CHECK(saveCertificate(current.value(), cert.value(), fixture.store, root / "program"));
  CHECK(readFile(current.value()).value().bytes == oldBytes);
  auto alias = root / "alias";
  std::filesystem::create_hard_link(current.value(), alias);
  CHECK(!protectCachePath(current.value(), alias, fixture.store));
  CHECK(!saveCertificate(root / "app.o", cert.value(), fixture.store, root / "program"));
  CHECK(!protectCachePath(current.value(), current.value(), fixture.store));
  {
    std::ofstream output(current.value(), std::ios::binary | std::ios::trunc);
    output << "broken";
  }
  snapshot = loadCertificate(current.value());
  CHECK(snapshot.status == "corrupt" && !snapshot.certificate);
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
