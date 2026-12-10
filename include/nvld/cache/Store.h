#pragma once
#include "nvld/cache/Replay.h"
namespace nvld::cache {
struct CacheSnapshot {
  std::filesystem::path path;
  std::optional<Certificate> certificate;
  uint64_t bytes = 0;
  std::string status, detail;
  std::vector<Diagnostic> warnings;
};
Result<std::filesystem::path> certificatePath(const std::filesystem::path &directory,
                                              const Json &environment);
Result<void> protectCachePath(const std::filesystem::path &path,
                              const std::filesystem::path &primary, const InputStore &inputs);
CacheSnapshot loadCertificate(const std::filesystem::path &path);
std::optional<Json> loadFastCertificate(const std::filesystem::path &path);
Result<PublishOutcome> saveCertificate(const std::filesystem::path &path,
                                       const Certificate &certificate, const InputStore &inputs,
                                       const std::filesystem::path &primary,
                                       uint64_t *writtenBytes = nullptr);
} // namespace nvld::cache
