#pragma once
#include "nvld/support/Bytes.h"
#include <optional>
namespace nvld::elf {
inline constexpr uint32_t null = 0, progbits = 1, symtab = 2, strtab = 3, rela = 4, nobits = 8,
                          rel = 9, initArray = 14, finiArray = 15, preinitArray = 16, group = 17,
                          symtabShndx = 18, relr = 19, crel = 20, note = 7,
                          amd64Unwind = 0x70000001;
inline constexpr uint64_t write = 1, alloc = 2, exec = 4, merge = 16, strings = 32, infoLink = 64,
                          linkOrder = 128, groupFlag = 512, tls = 1024, compressed = 2048,
                          exclude = 0x80000000u, retain = 0x200000u;
inline constexpr uint32_t shnUndef = 0, shnLoReserve = 0xff00, shnAbs = 0xfff1, shnCommon = 0xfff2,
                          shnXindex = 0xffff;
inline constexpr uint8_t local = 0, global = 1, weak = 2, unique = 10, noType = 0, object = 1,
                         function = 2, section = 3, file = 4, common = 5, tlsType = 6, ifunc = 10;
struct Header {
  uint16_t type = 0, machine = 0;
  uint8_t osAbi = 0;
  uint64_t entry = 0, programOffset = 0, sectionOffset = 0;
  uint32_t flags = 0;
  uint16_t programEntrySize = 0, programCount = 0, sectionEntrySize = 0;
  uint64_t sectionCount = 0, sectionNames = 0;
};
struct Section {
  std::string name;
  uint32_t type = 0, link = 0, info = 0;
  uint64_t flags = 0, address = 0, offset = 0, size = 0, alignment = 1, entrySize = 0;
  std::optional<uint32_t> groupIndex;
  bool allocated() const { return (flags & alloc) != 0; }
  bool executable() const { return (flags & exec) != 0; }
  bool writable() const { return (flags & write) != 0; }
  bool isTls() const { return (flags & tls) != 0; }
};
enum class SymbolSection { Undefined, Absolute, Common, Regular };
struct Symbol {
  std::string name;
  uint8_t binding = 0, type = 0, visibility = 0;
  SymbolSection kind = SymbolSection::Undefined;
  uint32_t sectionIndex = 0;
  uint64_t value = 0, size = 0;
  bool defined() const { return kind != SymbolSection::Undefined; }
  bool weakLike() const { return binding == weak || binding == unique; }
};
struct Relocation {
  uint32_t relocationSection = 0, sourceSection = 0, symbol = 0, type = 0, ordinal = 0;
  uint64_t offset = 0;
  int64_t addend = 0;
};
struct Group {
  std::string signature;
  bool comdat = false;
  std::vector<uint32_t> members;
};
struct ObjectFile {
  Bytes bytes;
  Header header;
  std::vector<Section> sections;
  std::vector<Symbol> symbols;
  std::vector<Relocation> relocations;
  std::vector<Group> groups;
  uint32_t firstGlobal = 0;
  std::optional<uint32_t> symbolTable;
  Result<Bytes> sectionData(uint32_t index) const;
};
Result<Header> readHeader(Bytes bytes);
Result<ObjectFile> readObject(Bytes bytes);
} // namespace nvld::elf
