#include "nvld/support/Bytes.h"
namespace nvld {
Result<Bytes> Bytes::slice(uint64_t offset, uint64_t length) const {
  if (!containsRange(size_, offset, length))
    return fail("NOVA-L-RANGE", "byte range is outside input");
  return Bytes(offset ? data_ + offset : data_, static_cast<size_t>(length));
}
Result<uint64_t> Bytes::integer(uint64_t offset, unsigned width, bool little) const {
  if (width == 0 || width > 8)
    return fail("NOVA-L-INTERNAL", "invalid integer width", FailureClass::Internal);
  auto view = slice(offset, width);
  if (!view)
    return view.error();
  uint64_t value = 0;
  for (unsigned i = 0; i < width; ++i) {
    unsigned shift = (little ? i : width - i - 1) * 8;
    value |= uint64_t(view.value()[i]) << shift;
  }
  return value;
}
Result<std::string_view> Bytes::cString(uint64_t offset) const {
  if (offset >= size_)
    return fail("NOVA-L-STRING", "string offset outside table");
  const auto *start = data_ + offset;
  const void *end = std::memchr(start, 0, size_ - static_cast<size_t>(offset));
  if (!end)
    return fail("NOVA-L-STRING", "unterminated string table entry");
  return std::string_view(reinterpret_cast<const char *>(start),
                          static_cast<size_t>(static_cast<const uint8_t *>(end) - start));
}
Result<void> ByteReader::seek(uint64_t offset) {
  if (offset > bytes_.size())
    return fail("NOVA-L-RANGE", "cursor outside input");
  cursor_ = offset;
  return {};
}
Result<Bytes> ByteReader::take(uint64_t count) {
  auto r = bytes_.slice(cursor_, count);
  if (!r)
    return r.error();
  cursor_ += count;
  return r.value();
}
Result<uint64_t> ByteReader::integer(unsigned width, bool little) {
  auto r = bytes_.integer(cursor_, width, little);
  if (!r)
    return r.error();
  cursor_ += width;
  return r.value();
}
Result<uint64_t> ByteReader::uleb() {
  uint64_t value = 0;
  for (unsigned n = 0; n < 10; ++n) {
    auto r = integer(1);
    if (!r)
      return r.error();
    uint8_t b = static_cast<uint8_t>(r.value());
    if (n == 9 && (b & 0xfe))
      return fail("NOVA-L-LEB", "ULEB128 overflow");
    value |= uint64_t(b & 0x7f) << (7 * n);
    if (!(b & 0x80))
      return value;
  }
  return fail("NOVA-L-LEB", "unterminated ULEB128");
}
Result<int64_t> ByteReader::sleb() {
  uint64_t bits = 0;
  for (unsigned n = 0; n < 10; ++n) {
    auto r = integer(1);
    if (!r)
      return r.error();
    uint8_t b = static_cast<uint8_t>(r.value());
    if (n == 9 && b != 0 && b != 0x7f)
      return fail("NOVA-L-LEB", "SLEB128 overflow");
    bits |= uint64_t(b & 0x7f) << (7 * n);
    if (!(b & 0x80)) {
      unsigned used = 7 * (n + 1);
      if (used < 64 && (b & 0x40))
        bits |= (~uint64_t(0)) << used;
      int64_t value;
      std::memcpy(&value, &bits, sizeof(value));
      return value;
    }
  }
  return fail("NOVA-L-LEB", "unterminated SLEB128");
}
Result<void> putInteger(std::vector<uint8_t> &out, uint64_t offset, uint64_t value,
                        unsigned width) {
  if (width == 0 || width > 8 || !containsRange(out.size(), offset, width))
    return fail("NOVA-L-RANGE", "output field outside buffer");
  for (unsigned i = 0; i < width; ++i)
    out[static_cast<size_t>(offset) + i] = static_cast<uint8_t>(value >> (8 * i));
  return {};
}
Result<void> appendInteger(std::vector<uint8_t> &out, uint64_t value, unsigned width) {
  if (width == 0 || width > 8)
    return fail("NOVA-L-RANGE", "invalid append field width");
  for (unsigned i = 0; i < width; ++i)
    out.push_back(static_cast<uint8_t>(value >> (8 * i)));
  return {};
}
} // namespace nvld
