#pragma once
#include "nvld/support/Result.h"
#include <limits>
namespace nvld {
inline bool isPowerOfTwo(uint64_t value) { return value && !(value & (value - 1)); }
inline Result<uint64_t> checkedAdd(uint64_t a, uint64_t b) {
  if (b > std::numeric_limits<uint64_t>::max() - a)
    return fail("NOVA-L-RANGE", "unsigned addition overflow");
  return a + b;
}
inline Result<uint64_t> checkedMultiply(uint64_t a, uint64_t b) {
  if (a && b > std::numeric_limits<uint64_t>::max() / a)
    return fail("NOVA-L-RANGE", "unsigned multiplication overflow");
  return a * b;
}
inline Result<uint64_t> alignUp(uint64_t value, uint64_t alignment) {
  if (!isPowerOfTwo(alignment))
    return fail("NOVA-L-ALIGNMENT", "alignment must be a nonzero power of two");
  uint64_t padding = (-value) & (alignment - 1);
  return checkedAdd(value, padding);
}
inline bool containsRange(uint64_t total, uint64_t offset, uint64_t size) {
  return offset <= total && size <= total - offset;
}
inline Result<uint32_t> checkedIndex(uint64_t index) {
  if (index >= std::numeric_limits<uint32_t>::max())
    return fail("NOVA-L-RESOURCE", "index exceeds representable domain", FailureClass::Resource);
  return static_cast<uint32_t>(index);
}
} // namespace nvld
