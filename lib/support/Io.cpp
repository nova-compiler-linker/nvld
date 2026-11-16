#include "nvld/support/Io.h"
#include <algorithm>
namespace nvld {
namespace {
Failure state(const std::string &message) {
  return fail("NOVA-L-OUTPUT", message, FailureClass::Output, Phase::Write);
}
Result<void> path(const std::filesystem::path &name) {
  auto text = name.string();
  if (!name.is_absolute() || text.find('\0') != std::string::npos)
    return fail("NOVA-L-PATH", "provider path must be absolute and NUL-free", FailureClass::Request,
                Phase::Request);
  return {};
}
class DiskTransaction : public OutputTransaction {
  AtomicFile file_;

public:
  explicit DiskTransaction(AtomicFile file) : file_(std::move(file)) {}
  Result<void> resize(uint64_t size) override { return file_.resize(size); }
  Result<void> write(uint64_t offset, Bytes bytes) override { return file_.write(offset, bytes); }
  Result<std::vector<uint8_t>> read(uint64_t limit) const override { return file_.read(limit); }
  Result<PublishOutcome> publish(unsigned mode) override { return file_.publish(mode); }
  bool published() const noexcept override { return file_.published(); }
};
} // namespace
Result<FileContents> readInput(InputProvider *provider, const std::filesystem::path &name,
                               uint64_t limit) {
  if (!provider)
    return readFile(name, limit);
  auto result = provider->read(name, limit);
  if (!result)
    return result.error();
  if (result.value().bytes.size() > limit)
    return fail("NOVA-L-RESOURCE", "input provider exceeded byte budget", FailureClass::Resource,
                Phase::Snapshot);
  if (result.value().path.lexically_normal() != name.lexically_normal())
    return fail("NOVA-L-PROVIDER", "input provider returned another path", FailureClass::Input,
                Phase::Snapshot);
  if (sha256(Bytes(result.value().bytes)) != result.value().digest)
    return fail("NOVA-L-DIGEST", "provider digest does not match supplied bytes",
                FailureClass::Input, Phase::Snapshot);
  return result;
}
Result<std::optional<FileIdentity>> inputIdentity(InputProvider *provider,
                                                  const std::filesystem::path &name) {
  return provider ? provider->identity(name) : fileIdentity(name);
}
Result<std::unique_ptr<OutputTransaction>> createOutput(OutputProvider *provider,
                                                        const std::filesystem::path &name) {
  if (provider) {
    auto transaction = provider->create(name);
    if (transaction && !transaction.value())
      return fail("NOVA-L-PROVIDER", "output provider returned a null transaction",
                  FailureClass::Internal, Phase::Write);
    return transaction;
  }
  auto file = AtomicFile::create(name);
  if (!file)
    return file.error();
  return std::unique_ptr<OutputTransaction>(new DiskTransaction(std::move(file.value())));
}
class MemoryFileSystem::Transaction : public OutputTransaction {
  MemoryFileSystem &owner_;
  std::filesystem::path path_;
  std::vector<uint8_t> bytes_;
  bool published_ = false;

public:
  Transaction(MemoryFileSystem &owner, std::filesystem::path name)
      : owner_(owner), path_(std::move(name)) {}
  Result<void> resize(uint64_t size) override {
    if (published_)
      return state("transaction is already published");
    if (size > SIZE_MAX || size > PTRDIFF_MAX)
      return fail("NOVA-L-RESOURCE", "memory output exceeds addressable size",
                  FailureClass::Resource, Phase::Write);
    bytes_.resize(static_cast<size_t>(size));
    return {};
  }
  Result<void> write(uint64_t offset, Bytes bytes) override {
    if (published_)
      return state("transaction is already published");
    if (!containsRange(bytes_.size(), offset, bytes.size()))
      return state("write outside reserved memory output");
    if (!bytes.empty())
      std::copy(bytes.begin(), bytes.end(), bytes_.begin() + static_cast<ptrdiff_t>(offset));
    return {};
  }
  Result<std::vector<uint8_t>> read(uint64_t limit) const override {
    if (published_)
      return state("transaction is already published");
    if (bytes_.size() > limit)
      return fail("NOVA-L-RESOURCE", "memory inspection exceeds byte budget",
                  FailureClass::Resource, Phase::Write);
    return bytes_;
  }
  Result<PublishOutcome> publish(unsigned mode) override {
    if (published_)
      return state("transaction is already published");
    if (mode & ~0777u)
      return state("unsupported output mode");
    auto result = owner_.commit(path_, std::move(bytes_), mode);
    if (!result)
      return result.error();
    published_ = true;
    return result;
  }
  bool published() const noexcept override { return published_; }
};
Result<PublishOutcome> MemoryFileSystem::commit(const std::filesystem::path &name,
                                                std::vector<uint8_t> bytes, unsigned mode) {
  auto valid = path(name);
  if (!valid)
    return valid.error();
  if (mode & ~0777u)
    return state("unsupported output mode");
  auto node = std::make_shared<Node>();
  node->bytes = std::move(bytes);
  node->mode = mode;
  std::lock_guard<std::mutex> lock(mutex_);
  if (nextInode_ == UINT64_MAX)
    return fail("NOVA-L-RESOURCE", "memory inode domain exhausted", FailureClass::Resource,
                Phase::Write);
  node->inode = nextInode_;
  auto existing = files_.find(name.lexically_normal());
  if (existing == files_.end())
    files_.emplace(name.lexically_normal(), std::move(node));
  else
    existing->second = std::move(node);
  ++nextInode_;
  return PublishOutcome{};
}
Result<void> MemoryFileSystem::put(const std::filesystem::path &name, std::vector<uint8_t> bytes,
                                   unsigned mode) {
  auto committed = commit(name, std::move(bytes), mode);
  if (!committed)
    return committed.error();
  return {};
}
Result<void> MemoryFileSystem::alias(const std::filesystem::path &name,
                                     const std::filesystem::path &existing) {
  auto valid = path(name);
  if (!valid)
    return valid;
  valid = path(existing);
  if (!valid)
    return valid;
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = files_.find(existing.lexically_normal());
  if (found == files_.end())
    return fail("NOVA-L-IO", "missing memory alias source", FailureClass::Input, Phase::Snapshot);
  if (files_.count(name.lexically_normal()))
    return fail("NOVA-L-IO", "memory alias destination exists", FailureClass::Input,
                Phase::Snapshot);
  files_.emplace(name.lexically_normal(), found->second);
  return {};
}
Result<unsigned> MemoryFileSystem::mode(const std::filesystem::path &name) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = files_.find(name.lexically_normal());
  if (found == files_.end())
    return fail("NOVA-L-IO", "missing memory file");
  return found->second->mode;
}
Result<FileContents> MemoryFileSystem::read(const std::filesystem::path &name, uint64_t limit) {
  auto valid = path(name);
  if (!valid)
    return valid.error();
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = files_.find(name.lexically_normal());
  if (found == files_.end())
    return fail("NOVA-L-IO", "missing memory input: " + name.string(), FailureClass::Input,
                Phase::Snapshot);
  if (found->second->bytes.size() > limit)
    return fail("NOVA-L-RESOURCE", "memory input exceeds byte budget", FailureClass::Resource,
                Phase::Snapshot);
  return FileContents{name.lexically_normal(),
                      {0x4e564c44, found->second->inode},
                      found->second->bytes,
                      sha256(Bytes(found->second->bytes))};
}
Result<std::optional<FileIdentity>> MemoryFileSystem::identity(const std::filesystem::path &name) {
  auto valid = path(name);
  if (!valid)
    return valid.error();
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = files_.find(name.lexically_normal());
  if (found == files_.end())
    return std::optional<FileIdentity>{};
  return std::optional<FileIdentity>{{0x4e564c44, found->second->inode}};
}
Result<std::unique_ptr<OutputTransaction>>
MemoryFileSystem::create(const std::filesystem::path &name) {
  auto valid = path(name);
  if (!valid)
    return valid.error();
  return std::unique_ptr<OutputTransaction>(new Transaction(*this, name.lexically_normal()));
}
} // namespace nvld
