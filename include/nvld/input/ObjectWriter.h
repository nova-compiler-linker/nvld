#pragma once
#include "nvld/input/Elf.h"
namespace nvld::elf {
// Metadata attachment preserves original indices, bytes, symbol values and relocations.
// Only new non-allocated PROGBITS sections may be added; no target code is rewritten.
struct MetadataSection {
  std::string name;
  uint64_t alignment = 1;
  std::vector<uint8_t> bytes;
};
struct ObjectRewrite {
  std::vector<uint8_t> bytes;
  std::vector<uint32_t> addedSections;
};
Result<ObjectRewrite> appendMetadata(Bytes original, const std::vector<MetadataSection> &sections,
                                     uint64_t maxBytes = uint64_t{1} << 32);
} // namespace nvld::elf
