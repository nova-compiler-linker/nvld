#pragma once
#include "nvld/image/Layout.h"
namespace nvld {
enum class AddressUse { Canonical, Resolver };
struct SymbolValue {
  uint64_t value = 0, size = 0;
  int64_t tpOffset = 0;
  uint32_t section = elf::shnUndef;
  uint8_t type = elf::noType, binding = elf::local, visibility = 0;
  bool undefined = false, absolute = false, tls = false;
};
class SymbolValues {
  const ResourcePlan &resources_;
  const ImageLayout &image_;
  Result<SymbolValue> synthetic(SymbolId id) const;

public:
  SymbolValues(const ResourcePlan &resources, const ImageLayout &image)
      : resources_(resources), image_(image) {}
  Result<SymbolValue> get(SymbolKey key, AddressUse use = AddressUse::Canonical) const;
  Result<SymbolValue> get(DefinitionRef reference, AddressUse use = AddressUse::Canonical) const;
  Result<uint64_t> relocationAddress(DefinitionRef reference, int64_t &addend,
                                     AddressUse use = AddressUse::Canonical) const;
  Result<VirtualAddress> entry() const;
};
struct OutputSymbol {
  std::string name;
  SymbolValue value;
};
struct StaticSymbols {
  std::vector<OutputSymbol> symbols;
  std::vector<uint8_t> entries, strings, extendedIndices;
  uint32_t firstGlobal = 0;
};
Result<StaticSymbols> buildStaticSymbols(const ResourcePlan &resources, const ImageLayout &image);
} // namespace nvld
