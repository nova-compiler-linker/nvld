#include "nvld/support/File.h"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace nvld {
namespace {
struct Descriptor {
  int fd;
  ~Descriptor() {
    if (fd >= 0)
      ::close(fd);
  }
};
Failure ioError(std::string action, const std::filesystem::path &path,
                FailureClass category = FailureClass::Input) {
  int error = errno;
  return fail("NOVA-L-IO", action + ": " + path.string() + ": " + std::strerror(error), category,
              category == FailureClass::Input ? Phase::Snapshot : Phase::Write);
}
bool fitsOffset(uint64_t value) {
  return value <= static_cast<uint64_t>(std::numeric_limits<off_t>::max());
}
} // namespace
Result<FileContents> readFile(const std::filesystem::path &path, uint64_t maxBytes) {
  Descriptor handle{::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};
  if (handle.fd < 0)
    return ioError("open", path);
  struct stat info{};
  if (::fstat(handle.fd, &info) < 0)
    return ioError("stat", path);
  if (!S_ISREG(info.st_mode))
    return fail("NOVA-L-INPUT", "input must be a regular file: " + path.string());
  if (info.st_size < 0 || static_cast<uint64_t>(info.st_size) > maxBytes)
    return fail("NOVA-L-RESOURCE", "input exceeds byte limit", FailureClass::Resource,
                Phase::Snapshot);
  FileContents result;
  result.path = path;
  result.identity = {static_cast<uint64_t>(info.st_dev), static_cast<uint64_t>(info.st_ino)};
  result.bytes.reserve(static_cast<size_t>(info.st_size));
  Sha256 hash;
  uint8_t block[65536];
  for (;;) {
    ssize_t count = ::read(handle.fd, block, sizeof(block));
    if (count < 0) {
      if (errno == EINTR)
        continue;
      return ioError("read", path);
    }
    if (count == 0)
      break;
    auto n = static_cast<size_t>(count);
    if (result.bytes.size() > maxBytes || n > maxBytes - result.bytes.size())
      return fail("NOVA-L-RESOURCE", "input grew beyond byte limit", FailureClass::Resource,
                  Phase::Snapshot);
    result.bytes.insert(result.bytes.end(), block, block + n);
    hash.update(Bytes(block, n));
  }
  result.digest = hash.finish();
  return result;
}
Result<std::optional<FileIdentity>> fileIdentity(const std::filesystem::path &path) {
  struct stat info{};
  if (::stat(path.c_str(), &info) < 0) {
    if (errno == ENOENT)
      return std::optional<FileIdentity>{};
    return ioError("stat", path);
  }
  return std::optional<FileIdentity>{
      {static_cast<uint64_t>(info.st_dev), static_cast<uint64_t>(info.st_ino)}};
}
Result<std::filesystem::path> absolutePath(const std::filesystem::path &base,
                                           std::string_view path) {
  if (!base.is_absolute() || path.empty() || path.find('\0') != std::string_view::npos)
    return fail("NOVA-L-PATH", "expected absolute base and nonempty NUL-free path",
                FailureClass::Request, Phase::Request);
  std::filesystem::path p{std::string(path)};
  return (p.is_absolute() ? p : base / p).lexically_normal();
}
AtomicFile::AtomicFile(int fd, std::filesystem::path target, std::filesystem::path temporary)
    : fd_(fd), target_(std::move(target)), temporary_(std::move(temporary)) {}
AtomicFile::AtomicFile(AtomicFile &&other) noexcept
    : fd_(other.fd_), target_(std::move(other.target_)), temporary_(std::move(other.temporary_)),
      published_(other.published_) {
  other.fd_ = -1;
  other.temporary_.clear();
}
AtomicFile &AtomicFile::operator=(AtomicFile &&other) noexcept {
  if (this != &other) {
    reset();
    fd_ = other.fd_;
    target_ = std::move(other.target_);
    temporary_ = std::move(other.temporary_);
    published_ = other.published_;
    other.fd_ = -1;
    other.temporary_.clear();
  }
  return *this;
}
void AtomicFile::reset() noexcept {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  if (!published_ && !temporary_.empty())
    ::unlink(temporary_.c_str());
  temporary_.clear();
}
AtomicFile::~AtomicFile() { reset(); }
Result<AtomicFile> AtomicFile::create(const std::filesystem::path &target) {
  if (!target.is_absolute() || target.filename().empty())
    return fail("NOVA-L-OUTPUT", "output requires an absolute file path", FailureClass::Output,
                Phase::Write);
  std::string pattern =
      (target.parent_path() / ("." + target.filename().string() + ".nvld-XXXXXX")).string();
  std::vector<char> name(pattern.begin(), pattern.end());
  name.push_back(0);
  int fd = ::mkstemp(name.data());
  if (fd < 0)
    return ioError("create temporary", target, FailureClass::Output);
  AtomicFile result(fd, target, std::filesystem::path(name.data()));
  if (::fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
    return ioError("set close-on-exec", target, FailureClass::Output);
  return result;
}
Result<void> AtomicFile::resize(uint64_t size) {
  if (fd_ < 0 || published_)
    return fail("NOVA-L-OUTPUT", "output transaction is not writable", FailureClass::Output,
                Phase::Write);
  if (!fitsOffset(size))
    return fail("NOVA-L-RESOURCE", "output exceeds host file range", FailureClass::Resource,
                Phase::Write);
  if (::ftruncate(fd_, static_cast<off_t>(size)) < 0)
    return ioError("resize", temporary_, FailureClass::Output);
  return {};
}
Result<void> AtomicFile::write(uint64_t offset, Bytes bytes) {
  if (fd_ < 0 || published_)
    return fail("NOVA-L-OUTPUT", "output transaction is not writable", FailureClass::Output,
                Phase::Write);
  auto end = checkedAdd(offset, bytes.size());
  if (!end || !fitsOffset(end.value()))
    return fail("NOVA-L-OUTPUT", "write offset overflow", FailureClass::Output, Phase::Write);
  struct stat info{};
  if (::fstat(fd_, &info) < 0)
    return ioError("stat output", temporary_, FailureClass::Output);
  if (info.st_size < 0 || !containsRange(static_cast<uint64_t>(info.st_size), offset, bytes.size()))
    return fail("NOVA-L-OUTPUT", "write outside reserved output", FailureClass::Output,
                Phase::Write);
  size_t done = 0;
  while (done < bytes.size()) {
    size_t batch = std::min(bytes.size() - done, static_cast<size_t>(SSIZE_MAX));
    ssize_t count = ::pwrite(fd_, bytes.data() + done, batch, static_cast<off_t>(offset + done));
    if (count < 0) {
      if (errno == EINTR)
        continue;
      return ioError("write", temporary_, FailureClass::Output);
    }
    if (count == 0)
      return fail("NOVA-L-OUTPUT", "zero-length output write", FailureClass::Output, Phase::Write);
    done += static_cast<size_t>(count);
  }
  return {};
}
Result<std::vector<uint8_t>> AtomicFile::read(uint64_t maxBytes) const {
  if (fd_ < 0 || published_)
    return fail("NOVA-L-OUTPUT", "closed or published output transaction", FailureClass::Output,
                Phase::Write);
  struct stat info{};
  if (::fstat(fd_, &info) < 0)
    return ioError("stat output", temporary_, FailureClass::Output);
  if (info.st_size < 0 || static_cast<uint64_t>(info.st_size) > maxBytes)
    return fail("NOVA-L-RESOURCE", "output inspection exceeds limit", FailureClass::Resource,
                Phase::Write);
  std::vector<uint8_t> result(static_cast<size_t>(info.st_size));
  size_t done = 0;
  while (done < result.size()) {
    ssize_t count = ::pread(fd_, result.data() + done,
                            std::min(result.size() - done, static_cast<size_t>(SSIZE_MAX)),
                            static_cast<off_t>(done));
    if (count < 0) {
      if (errno == EINTR)
        continue;
      return ioError("inspect output", temporary_, FailureClass::Output);
    }
    if (count == 0)
      return fail("NOVA-L-OUTPUT", "truncated temporary output", FailureClass::Output,
                  Phase::Write);
    done += static_cast<size_t>(count);
  }
  return result;
}
Result<PublishOutcome> AtomicFile::publish(unsigned mode) {
  if (fd_ < 0 || published_)
    return fail("NOVA-L-OUTPUT", "transaction already closed or published", FailureClass::Output,
                Phase::Publish);
  if ((mode & ~0777u) != 0)
    return fail("NOVA-L-OUTPUT", "unsupported output permission bits", FailureClass::Output,
                Phase::Publish);
  if (::fchmod(fd_, static_cast<mode_t>(mode)) < 0)
    return ioError("chmod output", temporary_, FailureClass::Output);
  if (::fsync(fd_) < 0)
    return ioError("sync output", temporary_, FailureClass::Output);
  if (::rename(temporary_.c_str(), target_.c_str()) < 0)
    return ioError("publish output", target_, FailureClass::Output);
  published_ = true;
  PublishOutcome result;
  Descriptor directory{::open(target_.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
  if (directory.fd < 0 || ::fsync(directory.fd) < 0) {
    result.directorySynced = false;
    result.warning =
        "output published; directory sync failed: " + std::string(std::strerror(errno));
  }
  return result;
}
} // namespace nvld
