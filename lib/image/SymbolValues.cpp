#include "nvld/image/SymbolValues.h"
#include <algorithm>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-SYMBOL-ADDRESS", message, FailureClass::Input, Phase::Fixup);
}
SymbolBinding globalBinding(const ResolutionData &data, SymbolId id) {
  const auto &state = data.symbols.get(id);
  const auto &def = state.definition;
  SymbolBinding b;
  b.key = {true, 0, id.index};
  b.kind = def.kind;
  b.type = def.type;
  b.binding = def.binding;
  b.visibility = state.visibility;
  if (def.kind == DefinitionKind::None) {
    b.type = state.referenceType;
    b.binding = state.strongReference ? elf::global : elf::weak;
  }
  b.name = std::string(data.symbols.name(id));
  b.synthetic = def.synthetic;
  if (def.kind == DefinitionKind::Common) {
    b.size = def.commonSize;
    b.alignment = def.commonAlignment;
    b.source = def.source;
  } else if (def.kind == DefinitionKind::Strong || def.kind == DefinitionKind::Weak) {
    b.source = def.source;
    b.size = data.objects[def.source.object.index].object->symbols[def.source.symbol].size;
  }
  return b;
}
} // namespace
Result<SymbolValue> SymbolValues::synthetic(SymbolId id) const {
  const auto &state = resources_.resolution().symbols.get(id);
  auto recipe = state.definition.synthetic;
  auto colon = recipe.rfind(':');
  if (colon == std::string::npos)
    return bad("invalid synthetic boundary recipe");
  auto selector = recipe.substr(0, colon);
  bool end = recipe.substr(colon + 1) == "end";
  SymbolValue value;
  value.binding = elf::global;
  value.visibility = 2;
  value.absolute = true;
  value.section = elf::shnAbs;
  auto sectionValue = [&](OutputSectionId section) -> SymbolValue {
    const auto &s = image_.section(section);
    auto result = value;
    result.value = s.address.value + (end ? s.size : 0);
    result.section = s.elfIndex;
    result.absolute = false;
    return result;
  };
  if (selector == "@elf-header") {
    value.value = imageBase + (end ? image_.headerSize : 0);
    return value;
  }
  if (selector == "@image") {
    value.value = end ? image_.memoryEnd : imageBase;
    return value;
  }
  if (selector == "@got") {
    if (!resources_.got)
      return bad("GOT boundary lacks frozen anchor");
    return sectionValue(*resources_.got);
  }
  if (selector == "@tls") {
    value.type = elf::tlsType;
    value.tls = true;
    value.value = end && image_.tls ? image_.tls->memorySize : 0;
    if (image_.tls)
      value.tpOffset =
          static_cast<int64_t>(value.value) - static_cast<int64_t>(image_.tls->blockSize);
    return value;
  }
  if (selector == "@iplt-relocs") {
    if (resources_.relaIplt)
      return sectionValue(*resources_.relaIplt);
    value.value = imageBase + image_.headerSize;
    return value;
  }
  if (selector == "@bss") {
    for (auto section : image_.order)
      if (resources_.section(section).segment == SegmentClass::Bss)
        return sectionValue(section);
    value.value = image_.memoryEnd;
    return value;
  }
  if (selector == "@last-readonly" || selector == "@initialized-data") {
    uint64_t first = UINT64_MAX, last = 0;
    for (const auto &segment : image_.segments)
      if (segment.type == ph::load && (selector == "@initialized-data" || !(segment.flags & 2))) {
        first = std::min(first, segment.address);
        last = std::max(last, segment.address + segment.fileSize);
      }
    value.value = end ? last : first;
    return value;
  }
  for (auto section : image_.order)
    if (resources_.section(section).name == selector)
      return sectionValue(section);
  if (selector == ".preinit_array" || selector == ".init_array" || selector == ".fini_array") {
    value.value = image_.memoryEnd;
    for (const auto &segment : image_.segments)
      if (segment.type == ph::gnuRelro) {
        value.value = segment.address;
        break;
      }
    return value;
  }
  if (state.strongReference)
    return bad("required named output section is absent: " + selector);
  value.value = 0;
  return value;
}
Result<SymbolValue> SymbolValues::get(DefinitionRef reference, AddressUse use) const {
  auto binding = bindSymbol(resources_.resolution(), reference);
  if (!binding)
    return binding.error();
  return get(binding.value().key, use);
}
Result<SymbolValue> SymbolValues::get(SymbolKey key, AddressUse use) const {
  const auto &data = resources_.resolution();
  SymbolBinding binding;
  if (key.global) {
    if (key.symbol >= data.symbols.all().size())
      return bad("global symbol ID out of range");
    binding = globalBinding(data, {key.symbol});
  } else {
    auto bound = bindSymbol(data, {{key.object}, key.symbol});
    if (!bound)
      return bound.error();
    binding = bound.value();
  }
  if (binding.kind == DefinitionKind::Synthetic)
    return synthetic({key.symbol});
  SymbolValue value;
  value.size = binding.size;
  value.type = binding.type;
  value.binding = binding.binding;
  value.visibility = binding.visibility;
  if (binding.kind == DefinitionKind::None) {
    value.undefined = true;
    return value;
  }
  if (use == AddressUse::Canonical && binding.type == elf::ifunc) {
    for (const auto &ifunc : resources_.ifuncs)
      if (ifunc.symbol == key) {
        const auto &s = image_.section(*resources_.iplt);
        value.value = s.address.value + ifunc.stubOffset;
        value.section = s.elfIndex;
        return value;
      }
    // An unreferenced IFUNC has no stub; symbol-table queries use Resolver.
    return bad("IFUNC canonical address was not frozen during resource planning");
  }
  std::optional<ChunkPlacement> common;
  if (binding.kind == DefinitionKind::Common) {
    auto found = resources_.common.find(key);
    if (found == resources_.common.end())
      return bad("COMMON allocation missing");
    common = image_.chunk(found->second);
  }
  if (!binding.source)
    return bad("defined symbol has no source");
  const auto &object = *data.objects[binding.source->object.index].object;
  const auto &symbol = object.symbols[binding.source->symbol];
  if (symbol.kind == elf::SymbolSection::Absolute) {
    value.value = symbol.value;
    value.absolute = true;
    value.section = elf::shnAbs;
    return value;
  }
  MappedLocation location;
  if (common) {
    const auto &c = *common;
    location = {c.output, c.offset, c.address, c.file, c.tls};
  } else {
    auto mapped =
        image_.addresses.mapInput({binding.source->object, symbol.sectionIndex}, {symbol.value});
    if (!mapped)
      return mapped.error();
    location = mapped.value();
  }
  value.section = image_.section(location.output).elfIndex;
  value.tls = value.type == elf::tlsType;
  if (value.tls) {
    if (!location.tls || !image_.tls)
      return bad("TLS symbol does not lie in the TLS template");
    value.value = location.tls->value;
    if (value.value > image_.tls->memorySize)
      return bad("TLS symbol exceeds template");
    value.tpOffset =
        static_cast<int64_t>(value.value) - static_cast<int64_t>(image_.tls->blockSize);
  } else
    value.value = location.address.value;
  return value;
}
Result<uint64_t> SymbolValues::relocationAddress(DefinitionRef reference, int64_t &addend,
                                                 AddressUse use) const {
  auto binding = bindSymbol(resources_.resolution(), reference);
  if (!binding)
    return binding.error();
  const auto &b = binding.value();
  if (b.source && b.kind != DefinitionKind::Common && b.type != elf::ifunc) {
    const auto &object = *resources_.resolution().objects[b.source->object.index].object;
    const auto &symbol = object.symbols[b.source->symbol];
    if (symbol.kind == elf::SymbolSection::Regular &&
        object.sections[symbol.sectionIndex].name == ".eh_frame") {
      auto address =
          image_.addresses.address({b.source->object, symbol.sectionIndex}, {symbol.value}, addend);
      if (!address)
        return address.error();
      addend = 0;
      return address.value().value;
    }
  }
  auto value = get(b.key, use);
  if (!value)
    return value.error();
  return value.value().value;
}
Result<VirtualAddress> SymbolValues::entry() const {
  auto start = resources_.resolution().symbols.find("_start");
  if (!start)
    return bad("missing _start entry");
  auto entry = get(SymbolKey{true, 0, start->index});
  if (!entry)
    return entry.error();
  if (entry.value().undefined || entry.value().tls)
    return bad("entry does not have an executable address");
  for (const auto &segment : image_.segments)
    if (segment.type == ph::load && (segment.flags & 1) && entry.value().value >= segment.address &&
        entry.value().value - segment.address < segment.memorySize)
      return VirtualAddress{entry.value().value};
  return bad("entry lies outside executable LOAD");
}
Result<StaticSymbols> buildStaticSymbols(const ResourcePlan &resources, const ImageLayout &image) {
  StaticSymbols table;
  table.symbols.push_back({"", {}});
  SymbolValues values(resources, image);
  for (auto id : image.order) {
    SymbolValue value;
    value.type = elf::section;
    value.value = image.section(id).address.value;
    value.section = image.section(id).elfIndex;
    table.symbols.push_back({"", value});
  }
  for (const auto &resolved : resources.resolution().objects)
    for (uint32_t i = 1; i < resolved.object->firstGlobal; ++i) {
      const auto &symbol = resolved.object->symbols[i];
      if (symbol.kind == elf::SymbolSection::Undefined || symbol.type == elf::section)
        continue;
      if (symbol.kind == elf::SymbolSection::Regular &&
          !image.addresses.contains({resolved.id, symbol.sectionIndex}))
        continue;
      auto value = values.get(DefinitionRef{resolved.id, i}, AddressUse::Resolver);
      if (!value)
        return value.error();
      table.symbols.push_back({symbol.name, value.value()});
    }
  auto first = checkedIndex(table.symbols.size());
  if (!first)
    return first.error();
  table.firstGlobal = first.value();
  std::vector<SymbolId> globals;
  for (uint32_t i = 0; i < resources.resolution().symbols.all().size(); ++i)
    globals.push_back({i});
  std::sort(globals.begin(), globals.end(), [&](auto a, auto b) {
    return resources.resolution().symbols.name(a) < resources.resolution().symbols.name(b);
  });
  for (auto id : globals) {
    const auto &state = resources.resolution().symbols.get(id);
    if (state.definition.kind == DefinitionKind::Synthetic && !state.strongReference &&
        !state.weakReference)
      continue;
    auto value = values.get(SymbolKey{true, 0, id.index}, AddressUse::Resolver);
    if (!value)
      return value.error();
    table.symbols.push_back({std::string(resources.resolution().symbols.name(id)), value.value()});
  }
  std::map<std::string, uint32_t> offsets;
  table.strings.push_back(0);
  offsets[""] = 0;
  bool extended = false;
  for (const auto &symbol : table.symbols)
    if (symbol.value.section >= elf::shnLoReserve && !symbol.value.absolute)
      extended = true;
  for (const auto &symbol : table.symbols) {
    auto found = offsets.find(symbol.name);
    uint32_t name = 0;
    if (found != offsets.end())
      name = found->second;
    else {
      if (table.strings.size() + symbol.name.size() + 1 > UINT32_MAX)
        return bad("symbol strings exceed ELF limits");
      name = static_cast<uint32_t>(table.strings.size());
      offsets.emplace(symbol.name, name);
      table.strings.insert(table.strings.end(), symbol.name.begin(), symbol.name.end());
      table.strings.push_back(0);
    }
    uint32_t section = symbol.value.section;
    bool large = section >= elf::shnLoReserve && !symbol.value.absolute;
    for (auto field : std::vector<std::pair<uint64_t, uint8_t>>{
             {name, 4},
             {static_cast<uint8_t>((symbol.value.binding << 4) | symbol.value.type), 1},
             {symbol.value.visibility, 1},
             {large ? elf::shnXindex : section, 2},
             {symbol.value.value, 8},
             {symbol.value.size, 8}}) {
      auto done = appendInteger(table.entries, field.first, field.second);
      if (!done)
        return done.error();
    }
    if (extended) {
      auto done = appendInteger(table.extendedIndices, large ? section : 0, 4);
      if (!done)
        return done.error();
    }
  }
  return table;
}
} // namespace nvld
