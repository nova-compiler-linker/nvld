#include "Fixture.h"
#include "nvld/cache/Replay.h"
#include "nvld/image/Writer.h"
#include <fstream>
using namespace nvld::cache;
std::vector<uint8_t> imageOf(ResolvedLink link) {
  auto validated = nova::validateRawElfForTesting(std::move(link));
  CHECK(validated);
  TargetDescriptor target;
  target.minimumOs = parseSemVer("5.0.0").value();
  auto resources = planResources(std::move(validated.value()), target);
  CHECK(resources);
  auto layout = layoutImage(resources.value(), {}, TaskExecutor(2));
  CHECK(layout);
  auto artifact = buildImage(resources.value(), layout.value());
  CHECK(artifact);
  return std::move(artifact.value().bytes);
}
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
  auto attempt = validateAndReplay(decoded.value(), fixture.store, fixture.graph, {}, environment,
                                   "test-build");
  if (!attempt.link)
    throw std::runtime_error(attempt.reason);
  CHECK(attempt.skippedSelections == 1 && attempt.checkedReads > 0);
  CHECK(canonicalJson(finalBindings(*attempt.link->data)).value() ==
        canonicalJson(finalBindings(*resolved.value().data)).value());

  auto root = std::filesystem::path(path);
  auto replace = [&](const char *source, const char *destination) {
    std::filesystem::copy_file(root / source, root / destination,
                               std::filesystem::copy_options::overwrite_existing);
  };
  replace("app-edited.o", "app.o");
  auto edited = cacheFixture(root);
  auto editedEnvironment = cacheEnvironment(edited);
  auto hit = validateAndReplay(decoded.value(), edited.store, edited.graph, {}, editedEnvironment,
                               "test-build");
  if (!hit.link)
    throw std::runtime_error(hit.reason);
  auto full = resolveInputs(edited.store, edited.graph);
  CHECK(full);
  CHECK(imageOf(std::move(*hit.link)) == imageOf(std::move(full.value())));
  replace("B-edited.a", "B.a");
  auto providerEdit = cacheFixture(root);
  hit = validateAndReplay(decoded.value(), providerEdit.store, providerEdit.graph, {},
                          cacheEnvironment(providerEdit), "test-build");
  if (!hit.link)
    throw std::runtime_error(hit.reason);
  full = resolveInputs(providerEdit.store, providerEdit.graph);
  CHECK(full);
  CHECK(imageOf(std::move(*hit.link)) == imageOf(std::move(full.value())));
  replace("B-original.a", "B.a");
  replace("A-new.a", "A.a");
  auto earlier = cacheFixture(root);
  auto miss = validateAndReplay(decoded.value(), earlier.store, earlier.graph, {},
                                cacheEnvironment(earlier), "test-build");
  CHECK(!miss.link && miss.reason.find("archive-candidates-changed") != std::string::npos);
  full = resolveInputs(earlier.store, earlier.graph);
  CHECK(full);
  CHECK(full.value().data->objects.size() == 2 &&
        full.value().data->objects[1].key.memberName == "replacement.o");
  CHECK(earlier.store.get({2}).contents.digest == fixture.store.get({2}).contents.digest);
  replace("A-lying.a", "A.a");
  auto declined = cacheFixture(root);
  auto declinedEnvironment = cacheEnvironment(declined);
  CertificateRecorder declinedRecorder(declined.store, declined.graph, declinedEnvironment,
                                       "test-build");
  full = resolveInputs(declined.store, declined.graph, {}, &declinedRecorder);
  CHECK(full);
  auto declinedCert = declinedRecorder.finish(full.value());
  CHECK(declinedCert);
  replace("A-promoted.a", "A.a");
  auto promoted = cacheFixture(root);
  miss = validateAndReplay(declinedCert.value(), promoted.store, promoted.graph, {},
                           cacheEnvironment(promoted), "test-build");
  CHECK(!miss.link && miss.reason.find("object-shape-changed") != std::string::npos);
  CHECK(!validateAndReplay(decoded.value(), fixture.store, fixture.graph, {}, environment,
                           "another-build")
             .link);
  bytes.value().back() ^= 1;
  CHECK(!decodeCertificate(Bytes(bytes.value())));
  auto bad = certificate.value().payload.object();
  bad.emplace_back("unknown", Json(true));
  bytes = encodeFrame("NVRCERT1", Json(std::move(bad)));
  CHECK(bytes && !decodeCertificate(Bytes(bytes.value())));

  auto duplicateFields = certificate.value().payload.object();
  duplicateFields.push_back(duplicateFields[0]);
  CHECK(!validateAndReplay(Certificate{Json(std::move(duplicateFields))}, fixture.store,
                           fixture.graph, {}, environment, "test-build")
             .link);

  auto weakFixture = cacheFixture(root, "app-weak.o");
  auto weakEnvironment = cacheEnvironment(weakFixture);
  CertificateRecorder weakRecorder(weakFixture.store, weakFixture.graph, weakEnvironment,
                                   "test-build");
  auto weakLink = resolveInputs(weakFixture.store, weakFixture.graph, {}, &weakRecorder);
  CHECK(weakLink);
  auto weakCert = weakRecorder.finish(weakLink.value());
  CHECK(weakCert);
  auto weakHit = validateAndReplay(weakCert.value(), weakFixture.store, weakFixture.graph, {},
                                   weakEnvironment, "test-build");
  if (!weakHit.link)
    throw std::runtime_error(weakHit.reason);
  CHECK(weakHit.skippedSelections == 0 && weakHit.link->data->objects.size() == 1);

  {
    std::ofstream invalid(root / "A.a", std::ios::binary | std::ios::trunc);
    invalid << "malformed archive";
  }
  auto malformed = cacheFixture(root, "app-weak.o");
  auto invalidHit = validateAndReplay(weakCert.value(), malformed.store, malformed.graph, {},
                                      cacheEnvironment(malformed), "test-build");
  CHECK(!invalidHit.link);
  CHECK(!resolveInputs(malformed.store, malformed.graph));
  fixture.graph.nodes[1].group = true;
  CertificateRecorder uncovered(fixture.store, fixture.graph, cacheEnvironment(fixture),
                                "test-build");
  resolved = resolveInputs(fixture.store, fixture.graph, {}, &uncovered);
  CHECK(resolved);
  CHECK(uncovered.applicable());
  auto grouped = uncovered.finish(resolved.value());
  CHECK(grouped);
  auto groupedHit = validateAndReplay(grouped.value(), fixture.store, fixture.graph, {},
                                      cacheEnvironment(fixture), "test-build");
  if (!groupedHit.link)
    throw std::runtime_error(groupedHit.reason);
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
