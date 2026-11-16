#pragma once
#include "nvld/support/Checked.h"
#include <cstring>
#include <string_view>
#include <vector>
namespace nvld {
class Bytes {
  const uint8_t *data_ = nullptr;
  size_t size_ = 0;

public:
  Bytes() = default;
  Bytes(const uint8_t *data, size_t size) : data_(data), size_(size) {}
  explicit Bytes(const std::vector<uint8_t> &v) : data_(v.data()), size_(v.size()) {}
  explicit Bytes(std::string_view s)
      : data_(reinterpret_cast<const uint8_t *>(s.data())), size_(s.size()) {}
  const uint8_t *data() const { return data_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  const uint8_t *begin() const { return data_; }
  const uint8_t *end() const { return size_ ? data_ + size_ : data_; }
  uint8_t operator[](size_t i) const { return data_[i]; }
  Result<Bytes> slice(uint64_t offset, uint64_t length) const;
  Result<uint64_t> integer(uint64_t offset, unsigned width, bool little = true) const;
  Result<std::string_view> cString(uint64_t offset) const;
  std::string_view text() const {
    return {data_ ? reinterpret_cast<const char *>(data_) : "", size_};
  }
};
class ByteReader {
  Bytes bytes_;
  uint64_t cursor_ = 0;

public:
  explicit ByteReader(Bytes bytes) : bytes_(bytes) {}
  uint64_t position() const { return cursor_; }
  uint64_t remaining() const { return bytes_.size() - cursor_; }
  Result<void> seek(uint64_t offset);
  Result<Bytes> take(uint64_t count);
  Result<uint64_t> integer(unsigned width, bool little = true);
  Result<uint64_t> uleb();
  Result<int64_t> sleb();
};
Result<void> putInteger(std::vector<uint8_t> &out, uint64_t offset, uint64_t value, unsigned width);
Result<void> appendInteger(std::vector<uint8_t> &out, uint64_t value, unsigned width);
} // namespace nvld
