#include "nvld/cache/Store.h"
namespace nvld::cache {
namespace {
Diagnostic warning(const std::string &message) {
  Diagnostic d;
  d.code = "NOVA-L-CACHE-IO";
  d.message = message;
  d.phase = Phase::Resolve;
  d.severity = Severity::Warning;
  return d;
}
Failure bad(const std::string &message) {
  return fail("NOVA-L-CACHE-PATH", message, FailureClass::Request, Phase::Request);
}
} // namespace
Result<std::filesystem::path> certificatePath(const std::filesystem::path &directory,
                                              const Json &environment) {
  if (!directory.is_absolute())
    return bad("cache directory must be absolute");
  auto digest = jsonDigest(environment);
  if (!digest)
    return digest.error();
  auto key = digestString(digest.value()).substr(7);
  return directory / key / "current.cert";
}
Result<void> protectCachePath(const std::filesystem::path &path,
                              const std::filesystem::path &primary, const InputStore &inputs) {
  auto safe = inputs.protectOutput(path);
  if (!safe)
    return bad("cache file aliases an input: " + path.string());
  if (path.lexically_normal() == primary.lexically_normal())
    return bad("cache file aliases primary output");
  auto cacheIdentity = fileIdentity(path), primaryIdentity = fileIdentity(primary);
  if (!cacheIdentity)
    return cacheIdentity.error();
  if (!primaryIdentity)
    return primaryIdentity.error();
  if (cacheIdentity.value() && primaryIdentity.value() &&
      *cacheIdentity.value() == *primaryIdentity.value())
    return bad("cache file and primary output are hard-link aliases");
  return {};
}
CacheSnapshot loadCertificate(const std::filesystem::path &path) {
  CacheSnapshot snapshot;
  snapshot.path = path;
  auto identity = fileIdentity(path);
  if (!identity) {
    snapshot.status = "io-error";
    snapshot.detail = identity.error().diagnostics[0].message;
    snapshot.warnings.push_back(warning(snapshot.detail));
    return snapshot;
  }
  if (!identity.value()) {
    snapshot.status = "absent";
    return snapshot;
  }
  auto file = readFile(path, uint64_t{64} * 1024 * 1024 + 48);
  if (!file) {
    snapshot.status = "io-error";
    snapshot.detail = file.error().diagnostics[0].message;
    snapshot.warnings.push_back(warning(snapshot.detail));
    return snapshot;
  }
  snapshot.bytes = file.value().bytes.size();
  auto certificate = decodeCertificate(Bytes(file.value().bytes));
  if (!certificate) {
    snapshot.status = "corrupt";
    snapshot.detail = certificate.error().diagnostics[0].message;
    return snapshot;
  }
  snapshot.status = "loaded";
  snapshot.certificate = std::move(certificate.value());
  return snapshot;
}
Result<PublishOutcome> saveCertificate(const std::filesystem::path &path,
                                       const Certificate &certificate, const InputStore &inputs,
                                       const std::filesystem::path &primary,
                                       uint64_t *writtenBytes) {
  auto safe = protectCachePath(path, primary, inputs);
  if (!safe)
    return safe.error();
  auto bytes = encodeCertificate(certificate);
  if (!bytes)
    return bytes.error();
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error)
    return fail("NOVA-L-CACHE-IO", "cannot create cache directory: " + error.message(),
                FailureClass::Output, Phase::Publish);
  auto file = AtomicFile::create(path);
  if (!file)
    return file.error();
  auto done = file.value().resize(bytes.value().size());
  if (!done)
    return done.error();
  done = file.value().write(0, Bytes(bytes.value()));
  if (!done)
    return done.error();
  auto published = file.value().publish(0644);
  if (!published)
    return published.error();
  if (writtenBytes)
    *writtenBytes = bytes.value().size();
  return published;
}
} // namespace nvld::cache
