#pragma once
#include <cstdint>
#include <limits>
namespace nvld {
template <class Tag> struct Id {
  uint32_t index = std::numeric_limits<uint32_t>::max();
  bool valid() const { return index != std::numeric_limits<uint32_t>::max(); }
  friend bool operator==(Id a, Id b) { return a.index == b.index; }
  friend bool operator!=(Id a, Id b) { return !(a == b); }
  friend bool operator<(Id a, Id b) { return a.index < b.index; }
};
struct SnapshotTag;
using SnapshotId = Id<SnapshotTag>;
struct OccurrenceTag;
using InputOccurrenceId = Id<OccurrenceTag>;
struct ObjectTag;
using ObjectId = Id<ObjectTag>;
struct SectionTag;
using InputSectionId = Id<SectionTag>;
struct SymbolTag;
using SymbolId = Id<SymbolTag>;
struct OutputSectionTag;
using OutputSectionId = Id<OutputSectionTag>;
struct ReasonTag;
using ReasonId = Id<ReasonTag>;
struct NameTag;
using NameId = Id<NameTag>;
struct ByteRange {
  SnapshotId snapshot;
  uint64_t offset = 0, size = 0;
};
} // namespace nvld
