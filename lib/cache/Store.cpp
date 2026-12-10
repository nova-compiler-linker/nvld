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
std::optional<Json> loadFastCertificate(const std::filesystem::path &path) {
  auto file = readFile(path.parent_path() / "current.fast", uint64_t{8} << 20);
  if (!file)
    return std::nullopt;
  auto parsed = parseJson(Bytes(file.value().bytes).text(),
                          JsonLimits{uint64_t{8} << 20, 1000000, uint64_t{4} << 20, 64});
  if (!parsed || !parsed.value().isObject())
    return std::nullopt;
  return std::move(parsed.value());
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

  // A small admission summary makes warm hits cheap without parsing the full
  // event certificate.  It is only a cache accelerator: the normal certificate
  // remains the audit trail and the fallback when the summary is absent/corrupt.
  const auto &payload = certificate.payload;
  auto admitted = payload.get("admitted-order");
  auto final = payload.get("final-bindings");
  auto groups = payload.get("group-owners");
  auto build = payload.get("producer-build");
  auto policy = payload.get("policy-version");
  auto target = payload.get("target-key");
  auto environment = payload.get("environment-key");
  auto occurrences = payload.get("input-occurrences");
  auto finalDigest = final ? jsonDigest(*final) : Result<Digest>(fail(
      "NOVA-L-CACHE-SUMMARY", "missing final bindings", FailureClass::Internal));
  auto groupDigest = groups ? jsonDigest(*groups) : Result<Digest>(fail(
      "NOVA-L-CACHE-SUMMARY", "missing group owners", FailureClass::Internal));
  if (admitted && build && policy && target && environment && occurrences && finalDigest &&
      groupDigest) {
    auto summary = Json(Json::Object{
        {"schema", Json(int64_t{1})},
        {"producer-build", *build},
        {"policy-version", *policy},
        {"target-key", *target},
        {"environment-key", *environment},
        {"input-occurrences", *occurrences},
        {"admitted-order", *admitted},
        {"final-digest", Json(digestString(finalDigest.value()))},
        {"group-digest", Json(digestString(groupDigest.value()))}});
    auto text = canonicalJson(summary);
    if (text) {
      text.value().push_back('\n');
      auto fast = AtomicFile::create(path.parent_path() / "current.fast");
      if (fast) {
        auto sized = fast.value().resize(text.value().size());
        if (sized)
          sized = fast.value().write(0, Bytes(text.value()));
        if (sized)
          (void)fast.value().publish(0644);
      }
    }
  }
  return published;
}
} // namespace nvld::cache
