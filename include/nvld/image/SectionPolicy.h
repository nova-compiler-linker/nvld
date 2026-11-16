#pragma once
#include "nvld/input/Elf.h"
#include "nvld/support/SemVer.h"
namespace nvld {
enum class SegmentClass { ReadOnly, Executable, Relro, Writable, TlsData, TlsBss, Bss };
enum class SectionAction { Copy, Discard, EhFrame, Notes, Properties, Warning };
struct SectionPolicy {
  SectionAction action = SectionAction::Copy;
  std::string name;
  uint32_t type = elf::progbits;
  uint64_t flags = 0, entrySize = 0;
  SegmentClass segment = SegmentClass::ReadOnly;
  uint32_t rank = 0, priority = 65535;
  bool orderable = false;
};
Result<SectionPolicy> classifySection(const elf::Section &section);
struct NoteRecord {
  std::string owner;
  uint32_t type = 0;
  std::vector<uint8_t> description;
};
Result<std::vector<NoteRecord>> decodeNotes(Bytes bytes, uint64_t alignment = 4);
Result<std::vector<uint8_t>> encodeNotes(const std::vector<NoteRecord> &notes,
                                         uint64_t alignment = 4);
class NoteMerger {
  std::vector<NoteRecord> ordinary_;
  std::optional<SemVer> abiMinimum_;
  uint64_t stackSize_ = 0;
  uint32_t isaNeeded_ = 0;

public:
  Result<void> add(Bytes bytes, bool properties);
  Result<std::vector<uint8_t>> ordinary(const SemVer &minimumKernel) const;
  Result<std::vector<uint8_t>> properties() const;
};
} // namespace nvld
