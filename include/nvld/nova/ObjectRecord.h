#pragma once
#include "nvld/input/ObjectWriter.h"
#include "nvld/nova/Record.h"
namespace nvld::nova {
// These checks inspect the current ELF declarations; machine-code calling conventions
// and semantic uses must still be supplied truthfully by the compiler.
Result<void> validateProvidedEntity(const elf::ObjectFile &object, const Entity &entity,
                                    const std::vector<bool> *keptSections = nullptr);
Result<void> validateObjectRecord(const elf::ObjectFile &object, const Record &record);
struct BoundObject {
  std::vector<uint8_t> bytes;
  Digest digest{};
  bool alreadyBound = false;
};
Result<BoundObject> bindObjectRecord(Bytes object, const Json &record,
                                     uint64_t maxBytes = uint64_t{1} << 32);
} // namespace nvld::nova
