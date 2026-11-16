#pragma once
#include "nvld/support/Bytes.h"
#include <map>
namespace nvld {
struct ArchiveMember {
  std::string name;
  uint32_t ordinal = 0;
  uint64_t headerOffset = 0, contentOffset = 0, size = 0;
};
struct ArchiveIndex {
  Bytes bytes;
  std::vector<ArchiveMember> members;
  std::map<std::string, std::vector<uint32_t>> symbols;
  const std::vector<uint32_t> &candidates(std::string_view name) const;
  Result<Bytes> memberData(uint32_t ordinal) const;
};
Result<ArchiveIndex> readArchive(Bytes bytes);
} // namespace nvld
