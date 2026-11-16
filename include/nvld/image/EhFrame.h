#pragma once
#include "nvld/input/Elf.h"
namespace nvld {
struct EhPointer {
  uint64_t offset = 0;
  uint8_t encoding = 0, width = 0;
};
struct EhRecord {
  uint64_t offset = 0, size = 0, idOffset = 0;
  uint8_t lengthWidth = 4, idWidth = 4;
  bool cie = false;
  std::optional<uint32_t> cieIndex;
  uint8_t version = 0, addressSize = 8, fdeEncoding = 0, lsdaEncoding = 0xff;
  bool augmented = false;
  std::optional<EhPointer> personality, initialLocation, addressRange, lsda;
  std::optional<uint32_t> codeSection;
};
struct EhFrame {
  uint32_t section = 0;
  std::vector<EhRecord> records;
  std::vector<std::optional<uint32_t>> relocationRecord;
};
Result<EhFrame> decodeEhFrame(const elf::ObjectFile &object, uint32_t sectionIndex);
Result<std::vector<bool>> liveEhRecords(const EhFrame &frame,
                                        const std::vector<bool> &keptSections);
} // namespace nvld
