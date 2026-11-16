#include "nvld/support/Sha256.h"
#include <algorithm>
namespace nvld {
namespace {
constexpr uint32_t constants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
uint32_t rotate(uint32_t x, unsigned bits) { return (x >> bits) | (x << (32 - bits)); }
} // namespace
Sha256::Sha256()
    : state_{{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab,
              0x5be0cd19}} {}
void Sha256::compress(const uint8_t *data) {
  uint32_t w[64];
  for (unsigned i = 0; i < 16; ++i)
    w[i] = (uint32_t(data[4 * i]) << 24) | (uint32_t(data[4 * i + 1]) << 16) |
           (uint32_t(data[4 * i + 2]) << 8) | data[4 * i + 3];
  for (unsigned i = 16; i < 64; ++i) {
    auto x = w[i - 15], y = w[i - 2];
    w[i] = w[i - 16] + (rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3)) + w[i - 7] +
           (rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10));
  }
  auto a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4], f = state_[5],
       g = state_[6], h = state_[7];
  for (unsigned i = 0; i < 64; ++i) {
    uint32_t t1 = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) + ((e & f) ^ (~e & g)) +
                  constants[i] + w[i];
    uint32_t t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}
void Sha256::update(Bytes bytes) {
  length_ += bytes.size();
  size_t offset = 0;
  while (offset < bytes.size()) {
    size_t count = std::min(block_.size() - used_, bytes.size() - offset);
    std::copy_n(bytes.data() + offset, count, block_.data() + used_);
    used_ += count;
    offset += count;
    if (used_ == 64) {
      compress(block_.data());
      used_ = 0;
    }
  }
}
Digest Sha256::finish() const {
  Sha256 copy = *this;
  copy.block_[copy.used_++] = 0x80;
  if (copy.used_ > 56) {
    std::fill(copy.block_.begin() + static_cast<ptrdiff_t>(copy.used_), copy.block_.end(), 0);
    copy.compress(copy.block_.data());
    copy.used_ = 0;
  }
  std::fill(copy.block_.begin() + static_cast<ptrdiff_t>(copy.used_), copy.block_.begin() + 56, 0);
  uint64_t bits = length_ * 8;
  for (unsigned i = 0; i < 8; ++i)
    copy.block_[63 - i] = static_cast<uint8_t>(bits >> (8 * i));
  copy.compress(copy.block_.data());
  Digest result{};
  for (unsigned i = 0; i < 8; ++i)
    for (unsigned j = 0; j < 4; ++j)
      result[4 * i + j] = static_cast<uint8_t>(copy.state_[i] >> (24 - 8 * j));
  return result;
}
Digest sha256(Bytes bytes) {
  Sha256 h;
  h.update(bytes);
  return h.finish();
}
std::string hexDigest(const Digest &digest) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(64);
  for (auto b : digest) {
    result.push_back(digits[b >> 4]);
    result.push_back(digits[b & 15]);
  }
  return result;
}
std::string digestString(const Digest &digest) { return "sha256:" + hexDigest(digest); }
Result<Digest> parseDigest(std::string_view text) {
  if (text.size() != 71 || text.substr(0, 7) != "sha256:")
    return fail("NOVA-L-DIGEST", "expected sha256: followed by 64 lowercase hex digits");
  Digest result{};
  for (size_t i = 0; i < 64; ++i) {
    char c = text[i + 7];
    unsigned n;
    if (c >= '0' && c <= '9')
      n = static_cast<unsigned>(c - '0');
    else if (c >= 'a' && c <= 'f')
      n = static_cast<unsigned>(c - 'a' + 10);
    else
      return fail("NOVA-L-DIGEST", "invalid digest digit");
    result[i / 2] = static_cast<uint8_t>((static_cast<unsigned>(result[i / 2]) << 4) | n);
  }
  return result;
}
} // namespace nvld
