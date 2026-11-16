#pragma once
#include "nvld/support/Sha256.h"
#include <filesystem>
namespace nvld {
struct FileIdentity {
  uint64_t device = 0, inode = 0;
  friend bool operator==(FileIdentity a, FileIdentity b) {
    return a.device == b.device && a.inode == b.inode;
  }
};
struct FileContents {
  std::filesystem::path path;
  FileIdentity identity;
  std::vector<uint8_t> bytes;
  Digest digest;
};
Result<FileContents> readFile(const std::filesystem::path &path, uint64_t maxBytes = uint64_t(1)
                                                                                     << 32);
Result<std::optional<FileIdentity>> fileIdentity(const std::filesystem::path &path);
Result<std::filesystem::path> absolutePath(const std::filesystem::path &base,
                                           std::string_view path);
struct PublishOutcome {
  bool directorySynced = true;
  std::string warning;
};
class AtomicFile {
  int fd_ = -1;
  std::filesystem::path target_, temporary_;
  bool published_ = false;
  void reset() noexcept;
  AtomicFile(int fd, std::filesystem::path target, std::filesystem::path temporary);

public:
  AtomicFile(const AtomicFile &) = delete;
  AtomicFile &operator=(const AtomicFile &) = delete;
  AtomicFile(AtomicFile &&other) noexcept;
  AtomicFile &operator=(AtomicFile &&other) noexcept;
  ~AtomicFile();
  static Result<AtomicFile> create(const std::filesystem::path &target);
  bool published() const { return published_; }
  const std::filesystem::path &temporaryPath() const { return temporary_; }
  Result<void> resize(uint64_t size);
  Result<void> write(uint64_t offset, Bytes bytes);
  Result<std::vector<uint8_t>> read(uint64_t maxBytes) const;
  Result<PublishOutcome> publish(unsigned mode = 0644);
};
} // namespace nvld
