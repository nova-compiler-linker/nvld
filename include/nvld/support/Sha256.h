#pragma once
#include "nvld/support/Bytes.h"
#include <array>
namespace nvld {
using Digest = std::array<uint8_t, 32>;
class Sha256 {
  std::array<uint32_t, 8> state_;
  std::array<uint8_t, 64> block_{};
  uint64_t length_ = 0;
  size_t used_ = 0;
  void compress(const uint8_t *data);

public:
  Sha256();
  void update(Bytes bytes);
  Digest finish() const;
};
Digest sha256(Bytes bytes);
std::string hexDigest(const Digest &digest);
std::string digestString(const Digest &digest);
Result<Digest> parseDigest(std::string_view text);
} // namespace nvld
