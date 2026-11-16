#include "nvld/input/Elf.h"
#include <set>
namespace nvld::elf {
namespace {
Failure objectError(std::string message, uint64_t offset = 0) {
  auto f = fail("NOVA-L-OBJECT", std::move(message));
  f.diagnostics[0].origin.offset = offset;
  return f;
}
uint64_t u(Bytes bytes, uint64_t offset, unsigned width) {
  return bytes.integer(offset, width).value();
}
Result<Section> readSection(Bytes bytes, uint64_t offset) {
  auto entry = bytes.slice(offset, 64);
  if (!entry)
    return objectError("section header outside input", offset);
  auto b = entry.value();
  Section s;
  s.type = static_cast<uint32_t>(u(b, 4, 4));
  s.flags = u(b, 8, 8);
  s.address = u(b, 16, 8);
  s.offset = u(b, 24, 8);
  s.size = u(b, 32, 8);
  s.link = static_cast<uint32_t>(u(b, 40, 4));
  s.info = static_cast<uint32_t>(u(b, 44, 4));
  s.alignment = u(b, 48, 8);
  s.entrySize = u(b, 56, 8);
  return s;
}
Result<Bytes> stringTable(const ObjectFile &object, uint32_t index) {
  if (index >= object.sections.size() || object.sections[index].type != strtab)
    return objectError("invalid string table reference");
  auto data = object.sectionData(index);
  if (!data)
    return data.error();
  if (data.value().empty() || data.value()[0] != 0)
    return objectError("string table must begin with NUL");
  return data;
}
} // namespace
Result<Header> readHeader(Bytes bytes) {
  if (bytes.size() < 64)
    return objectError("truncated ELF64 header");
  if (bytes[0] != 0x7f || bytes[1] != 'E' || bytes[2] != 'L' || bytes[3] != 'F')
    return objectError("not an ELF input");
  if (bytes[4] != 2 || bytes[5] != 1 || bytes[6] != 1)
    return objectError("requires ELF64 little-endian version 1");
  if ((bytes[7] != 0 && bytes[7] != 3) || bytes[8] != 0)
    return objectError("unsupported ELF OS ABI");
  if (u(bytes, 20, 4) != 1 || u(bytes, 52, 2) != 64)
    return objectError("invalid ELF version or header size");
  Header h;
  h.osAbi = bytes[7];
  h.type = static_cast<uint16_t>(u(bytes, 16, 2));
  h.machine = static_cast<uint16_t>(u(bytes, 18, 2));
  h.entry = u(bytes, 24, 8);
  h.programOffset = u(bytes, 32, 8);
  h.sectionOffset = u(bytes, 40, 8);
  h.flags = static_cast<uint32_t>(u(bytes, 48, 4));
  h.programEntrySize = static_cast<uint16_t>(u(bytes, 54, 2));
  h.programCount = static_cast<uint16_t>(u(bytes, 56, 2));
  h.sectionEntrySize = static_cast<uint16_t>(u(bytes, 58, 2));
  h.sectionCount = u(bytes, 60, 2);
  h.sectionNames = u(bytes, 62, 2);
  if (h.machine != 62 || h.flags != 0)
    return objectError("requires baseline AMD64 ELF");
  if (h.sectionOffset == 0 || h.sectionEntrySize != 64)
    return objectError("missing or unsupported ELF section table");
  auto zero = readSection(bytes, h.sectionOffset);
  if (!zero)
    return zero.error();
  if (zero.value().type != null)
    return objectError("ELF section zero must be SHT_NULL");
  if (h.sectionCount == 0)
    h.sectionCount = zero.value().size;
  if (h.sectionNames == shnXindex)
    h.sectionNames = zero.value().link;
  if (h.sectionCount == 0 || h.sectionCount >= UINT32_MAX)
    return objectError("invalid section count");
  auto tableSize = checkedMultiply(h.sectionCount, 64);
  if (!tableSize || !containsRange(bytes.size(), h.sectionOffset, tableSize.value()))
    return objectError("section table outside input");
  if (h.sectionNames >= h.sectionCount)
    return objectError("section name table index out of range");
  if (h.programCount) {
    if (h.programEntrySize != 56)
      return objectError("invalid program entry size");
    auto size = checkedMultiply(h.programCount, 56);
    if (!size || !containsRange(bytes.size(), h.programOffset, size.value()))
      return objectError("program table outside input");
  }
  return h;
}
Result<Bytes> ObjectFile::sectionData(uint32_t index) const {
  if (index >= sections.size())
    return objectError("section index out of range");
  const auto &s = sections[index];
  if (s.type == nobits || s.type == null)
    return Bytes();
  return bytes.slice(s.offset, s.size);
}
Result<ObjectFile> readObject(Bytes bytes) {
  auto header = readHeader(bytes);
  if (!header)
    return header.error();
  if (header.value().type != 1 || header.value().programCount != 0 || header.value().entry != 0)
    return objectError("input must be relocatable ET_REL without program headers");
  ObjectFile result;
  result.bytes = bytes;
  result.header = header.value();
  result.sections.reserve(static_cast<size_t>(result.header.sectionCount));
  for (uint64_t i = 0; i < result.header.sectionCount; ++i) {
    auto parsedSection = readSection(bytes, result.header.sectionOffset + i * 64);
    if (!parsedSection)
      return parsedSection.error();
    auto s = std::move(parsedSection.value());
    if (i != 0) {
      if (s.alignment == 0)
        s.alignment = 1;
      if (!isPowerOfTwo(s.alignment))
        return objectError("non-power-of-two section alignment", i);
      if (s.type != nobits && !containsRange(bytes.size(), s.offset, s.size))
        return objectError("section content outside input", i);
      if (s.link >= result.header.sectionCount)
        return objectError("section sh_link out of range", i);
    }
    result.sections.push_back(std::move(s));
  }
  if (result.header.sectionNames != 0) {
    auto names = stringTable(result, static_cast<uint32_t>(result.header.sectionNames));
    if (!names)
      return names.error();
    for (size_t i = 0; i < result.sections.size(); ++i) {
      uint64_t name = u(bytes, result.header.sectionOffset + i * 64, 4);
      auto text = names.value().cString(name);
      if (!text)
        return objectError("invalid section name", i);
      result.sections[i].name = std::string(text.value());
    }
  }
  std::optional<uint32_t> extended;
  for (uint32_t i = 1; i < result.sections.size(); ++i) {
    const auto &s = result.sections[i];
    if (s.type == rel || s.type == crel || s.type == relr)
      return objectError("unsupported relocation encoding", i);
    if (s.type == symtab) {
      if (result.symbolTable)
        return objectError("multiple symbol tables are unsupported", i);
      result.symbolTable = i;
    }
    if (s.type == symtabShndx) {
      if (extended)
        return objectError("multiple extended symbol-index tables", i);
      extended = i;
    }
  }
  if (result.symbolTable) {
    const auto &table = result.sections[*result.symbolTable];
    if (table.entrySize != 24 || table.size % 24 || table.size == 0)
      return objectError("invalid ELF symbol table size");
    uint64_t count = table.size / 24;
    if (count >= UINT32_MAX || table.info > count)
      return objectError("invalid symbol count or local boundary");
    result.firstGlobal = table.info;
    auto names = stringTable(result, table.link);
    if (!names)
      return names.error();
    if (extended) {
      const auto &e = result.sections[*extended];
      if (e.link != *result.symbolTable || e.entrySize != 4 || e.size != count * 4)
        return objectError("invalid extended symbol-index table");
    }
    result.symbols.reserve(static_cast<size_t>(count));
    for (uint32_t i = 0; i < count; ++i) {
      uint64_t base = table.offset + uint64_t(i) * 24;
      Symbol symbol;
      auto name = names.value().cString(u(bytes, base, 4));
      if (!name)
        return objectError("invalid symbol name", base);
      symbol.name = std::string(name.value());
      uint8_t info = static_cast<uint8_t>(u(bytes, base + 4, 1));
      symbol.binding = info >> 4;
      symbol.type = info & 15;
      symbol.visibility = static_cast<uint8_t>(u(bytes, base + 5, 1));
      symbol.value = u(bytes, base + 8, 8);
      symbol.size = u(bytes, base + 16, 8);
      if (symbol.binding != local && symbol.binding != global && symbol.binding != weak &&
          symbol.binding != unique)
        return objectError("unsupported symbol binding", base);
      if (symbol.type != noType && symbol.type != object && symbol.type != function &&
          symbol.type != section && symbol.type != file && symbol.type != common &&
          symbol.type != tlsType && symbol.type != ifunc)
        return objectError("unsupported symbol type", base);
      if (symbol.visibility > 3)
        return objectError("unsupported symbol visibility", base);
      if ((i < table.info) != (symbol.binding == local))
        return objectError("symbol local/global boundary mismatch", base);
      uint32_t index = static_cast<uint32_t>(u(bytes, base + 6, 2));
      bool xindex = index == shnXindex;
      if (xindex) {
        if (!extended)
          return objectError("SHN_XINDEX without index table", base);
        index =
            static_cast<uint32_t>(u(bytes, result.sections[*extended].offset + uint64_t(i) * 4, 4));
      }
      if (!xindex && index == shnUndef)
        symbol.kind = SymbolSection::Undefined;
      else if (!xindex && index == shnAbs)
        symbol.kind = SymbolSection::Absolute;
      else if (!xindex && index == shnCommon) {
        symbol.kind = SymbolSection::Common;
        if (!isPowerOfTwo(symbol.value))
          return objectError("invalid COMMON alignment", base);
      } else {
        if (index == 0 || index >= result.sections.size() || (!xindex && index >= shnLoReserve))
          return objectError("symbol section index out of range", base);
        symbol.kind = SymbolSection::Regular;
        symbol.sectionIndex = index;
        const auto &target = result.sections[index];
        if (symbol.value > target.size || symbol.size > target.size - symbol.value)
          return objectError("symbol outside its section", base);
        if (symbol.type == tlsType && !target.isTls())
          return objectError("TLS symbol in non-TLS section", base);
      }
      if (i == 0 && (!symbol.name.empty() || info || symbol.visibility || index || symbol.value ||
                     symbol.size))
        return objectError("ELF symbol zero must be empty");
      result.symbols.push_back(std::move(symbol));
    }
  } else if (extended)
    return objectError("extended symbol table without symbols");
  for (uint32_t i = 1; i < result.sections.size(); ++i) {
    const auto &s = result.sections[i];
    if (s.type != rela)
      continue;
    if (!result.symbolTable || s.link != *result.symbolTable || s.info == 0 ||
        s.info >= result.sections.size() || s.entrySize != 24 || s.size % 24)
      return objectError("invalid RELA section", i);
    uint64_t count = s.size / 24;
    if (count >= UINT32_MAX || result.relocations.size() + count >= UINT32_MAX)
      return objectError("too many relocations", i);
    for (uint32_t n = 0; n < count; ++n) {
      uint64_t base = s.offset + uint64_t(n) * 24;
      Relocation r;
      r.relocationSection = i;
      r.sourceSection = s.info;
      r.offset = u(bytes, base, 8);
      uint64_t info = u(bytes, base + 8, 8);
      r.symbol = static_cast<uint32_t>(info >> 32);
      r.type = static_cast<uint32_t>(info);
      r.ordinal = n;
      uint64_t bits = u(bytes, base + 16, 8);
      std::memcpy(&r.addend, &bits, 8);
      if (r.symbol >= result.symbols.size())
        return objectError("relocation symbol index out of range", base);
      if (r.type != 0 && r.offset >= result.sections[r.sourceSection].size)
        return objectError("relocation offset outside target section", base);
      result.relocations.push_back(r);
    }
  }
  for (uint32_t i = 1; i < result.sections.size(); ++i) {
    const auto &s = result.sections[i];
    if (s.type != group)
      continue;
    if (!result.symbolTable || s.link != *result.symbolTable || s.info >= result.symbols.size() ||
        s.entrySize != 4 || s.size < 8 || s.size % 4)
      return objectError("invalid section group", i);
    uint64_t flags = u(bytes, s.offset, 4);
    if (flags > 1)
      return objectError("unsupported group flags", i);
    Group g;
    g.comdat = flags == 1;
    g.signature = result.symbols[s.info].name;
    // GNU objects can use an unnamed local STT_SECTION as the group signature
    // (e.g. GCC's .stapsdt.base). Its empty name is the actual COMDAT key,
    // matching pinned LLD; symbol zero or an undefined empty name is not valid.
    const auto &signature = result.symbols[s.info];
    if (g.signature.empty() &&
        (signature.type != section || signature.kind != SymbolSection::Regular))
      return objectError("empty group signature is not a defined section symbol", i);
    auto gi = checkedIndex(result.groups.size());
    if (!gi)
      return gi.error();
    std::set<uint32_t> seen;
    for (uint64_t p = 4; p < s.size; p += 4) {
      uint32_t index = static_cast<uint32_t>(u(bytes, s.offset + p, 4));
      if (index == 0 || index >= result.sections.size() || index == i ||
          result.sections[index].type == group || !seen.insert(index).second ||
          result.sections[index].groupIndex)
        return objectError("invalid or overlapping group member", s.offset + p);
      if (!(result.sections[index].flags & groupFlag))
        return objectError("group member lacks SHF_GROUP", s.offset + p);
      result.sections[index].groupIndex = gi.value();
      g.members.push_back(index);
    }
    result.groups.push_back(std::move(g));
  }
  for (size_t i = 1; i < result.sections.size(); ++i)
    if ((result.sections[i].flags & groupFlag) && !result.sections[i].groupIndex)
      return objectError("SHF_GROUP section has no group", i);
  return result;
}
} // namespace nvld::elf
