#pragma once
#include "nvld/support/Ids.h"
#include "nvld/support/Result.h"
#include <map>
#include <optional>
namespace nvld {
struct InputOffset {
  uint64_t value = 0;
};
struct OutputOffset {
  uint64_t value = 0;
};
struct FileOffset {
  uint64_t value = 0;
};
struct VirtualAddress {
  uint64_t value = 0;
};
struct TlsOffset {
  uint64_t value = 0;
};
struct SectionRef {
  ObjectId object;
  uint32_t section = 0;
  friend bool operator<(SectionRef a, SectionRef b) {
    return a.object == b.object ? a.section < b.section : a.object < b.object;
  }
  friend bool operator==(SectionRef a, SectionRef b) {
    return a.object == b.object && a.section == b.section;
  }
};
struct MappedLocation {
  OutputSectionId output;
  OutputOffset offset;
  VirtualAddress address;
  std::optional<FileOffset> file;
  std::optional<TlsOffset> tls;
};
struct MappingRange {
  uint64_t input = 0, size = 0;
  MappedLocation destination;
};
class AddressMap {
  struct Entry {
    uint64_t inputSize = 0;
    bool affine = false;
    std::vector<MappingRange> ranges;
  };
  std::map<SectionRef, Entry> entries_;
  bool frozen_ = false;

public:
  Result<void> addAffine(SectionRef section, uint64_t inputSize, MappedLocation destination);
  Result<void> addRewritten(SectionRef section, uint64_t inputSize,
                            std::vector<MappingRange> ranges);
  Result<void> freeze();
  bool frozen() const { return frozen_; }
  bool contains(SectionRef section) const { return entries_.count(section) != 0; }
  Result<MappedLocation> mapInput(SectionRef section, InputOffset offset) const;
  // Affine addends may address before the symbol, including conventional PC biases.
  // Rewritten sections must map the original symbol+addend into a retained interval.
  Result<VirtualAddress> address(SectionRef section, InputOffset symbol, int64_t addend) const;
  Result<FileOffset> patchSite(SectionRef section, InputOffset offset, uint32_t width) const;
};
} // namespace nvld
