#pragma once
#include "nvld/input/Elf.h"
namespace nvld::amd64 {
enum class Expression {
  None,
  Absolute,
  PcRelative,
  GotOffset,
  GotPcRelative,
  GotBasePc,
  GotBaseRelative,
  SymbolSize,
  TpRelative,
  DtpRelative,
  TlsGd,
  TlsLd,
  TlsDesc,
  TlsDescCall
};
enum class Range { Bits64, Unsigned, Signed, SignedOrUnsigned };
enum class SlotKind { None, Address, TpOffset, IfuncResult };
struct Rule {
  uint32_t type = 0;
  const char *name = "";
  Expression expression = Expression::None;
  uint8_t width = 0;
  Range range = Range::Signed;
  SlotKind slot = SlotKind::None;
  bool requiresTls = false;
  bool transformation = false;
};
struct Operands {
  uint64_t symbol = 0, place = 0, gotBase = 0, slot = 0, size = 0, tlsOffset = 0;
  int64_t addend = 0, tpOffset = 0;
  bool dtpToTp = false;
};
Result<Rule> classify(uint32_t type);
Result<void> validateSymbol(const Rule &rule, uint8_t symbolType);
Result<std::vector<uint8_t>> evaluate(const Rule &rule, const Operands &operands);
Result<std::vector<uint8_t>> encodeValue(__int128 value, uint8_t width, Range range);
std::string wideString(__int128 value);
} // namespace nvld::amd64
