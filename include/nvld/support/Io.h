#pragma once
#include "nvld/support/File.h"
#include <map>
#include <memory>
#include <mutex>
namespace nvld {
class InputProvider {
public:
  virtual ~InputProvider() = default;
  virtual Result<FileContents> read(const std::filesystem::path &path, uint64_t limit) = 0;
  virtual Result<std::optional<FileIdentity>> identity(const std::filesystem::path &path) = 0;
};
class OutputTransaction {
public:
  virtual ~OutputTransaction() = default;
  virtual Result<void> resize(uint64_t size) = 0;
  virtual Result<void> write(uint64_t offset, Bytes bytes) = 0;
  virtual Result<std::vector<uint8_t>> read(uint64_t limit) const = 0;
  // A returned failure precedes publication; committed outcomes use PublishOutcome.
  virtual Result<PublishOutcome> publish(unsigned mode) = 0;
  virtual bool published() const noexcept = 0;
};
class OutputProvider {
public:
  virtual ~OutputProvider() = default;
  virtual Result<std::unique_ptr<OutputTransaction>> create(const std::filesystem::path &path) = 0;
};
Result<FileContents> readInput(InputProvider *provider, const std::filesystem::path &path,
                               uint64_t limit);
Result<std::optional<FileIdentity>> inputIdentity(InputProvider *provider,
                                                  const std::filesystem::path &path);
Result<std::unique_ptr<OutputTransaction>> createOutput(OutputProvider *provider,
                                                        const std::filesystem::path &path);
// An in-memory provider has the same immutable snapshots, aliases and atomic
// replacement contract as filesystem I/O. It never writes to the host filesystem.
class MemoryFileSystem : public InputProvider, public OutputProvider {
  struct Node {
    std::vector<uint8_t> bytes;
    uint64_t inode = 0;
    unsigned mode = 0644;
  };
  mutable std::mutex mutex_;
  std::map<std::filesystem::path, std::shared_ptr<const Node>> files_;
  uint64_t nextInode_ = 1;
  class Transaction;
  friend class Transaction;
  Result<PublishOutcome> commit(const std::filesystem::path &path, std::vector<uint8_t> bytes,
                                unsigned mode);

public:
  Result<void> put(const std::filesystem::path &path, std::vector<uint8_t> bytes,
                   unsigned mode = 0644);
  Result<void> alias(const std::filesystem::path &path, const std::filesystem::path &existing);
  Result<unsigned> mode(const std::filesystem::path &path) const;
  Result<FileContents> read(const std::filesystem::path &path, uint64_t limit) override;
  Result<std::optional<FileIdentity>> identity(const std::filesystem::path &path) override;
  Result<std::unique_ptr<OutputTransaction>> create(const std::filesystem::path &path) override;
};
} // namespace nvld
