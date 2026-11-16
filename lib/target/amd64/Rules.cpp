#include "nvld/target/Amd64.h"
#include <algorithm>
namespace nvld::amd64 {
namespace {
constexpr Rule rules[] = {
    {0, "R_X86_64_NONE", Expression::None, 0, Range::Unsigned, SlotKind::None, false, false},
    {1, "R_X86_64_64", Expression::Absolute, 8, Range::Bits64},
    {2, "R_X86_64_PC32", Expression::PcRelative, 4, Range::Signed},
    {3, "R_X86_64_GOT32", Expression::GotOffset, 4, Range::Signed, SlotKind::Address},
    {4, "R_X86_64_PLT32", Expression::PcRelative, 4, Range::Signed},
    {9, "R_X86_64_GOTPCREL", Expression::GotPcRelative, 4, Range::Signed, SlotKind::Address},
    {10, "R_X86_64_32", Expression::Absolute, 4, Range::Unsigned},
    {11, "R_X86_64_32S", Expression::Absolute, 4, Range::Signed},
    {12, "R_X86_64_16", Expression::Absolute, 2, Range::SignedOrUnsigned},
    {13, "R_X86_64_PC16", Expression::PcRelative, 2, Range::Signed},
    {14, "R_X86_64_8", Expression::Absolute, 1, Range::SignedOrUnsigned},
    {15, "R_X86_64_PC8", Expression::PcRelative, 1, Range::Signed},
    {17, "R_X86_64_DTPOFF64", Expression::DtpRelative, 8, Range::Bits64, SlotKind::None, true},
    {18, "R_X86_64_TPOFF64", Expression::TpRelative, 8, Range::Bits64, SlotKind::None, true},
    {19, "R_X86_64_TLSGD", Expression::TlsGd, 4, Range::Signed, SlotKind::None, true, true},
    {20, "R_X86_64_TLSLD", Expression::TlsLd, 4, Range::Signed, SlotKind::None, true, true},
    {21, "R_X86_64_DTPOFF32", Expression::DtpRelative, 4, Range::Signed, SlotKind::None, true},
    {22, "R_X86_64_GOTTPOFF", Expression::GotPcRelative, 4, Range::Signed, SlotKind::TpOffset,
     true},
    {23, "R_X86_64_TPOFF32", Expression::TpRelative, 4, Range::Signed, SlotKind::None, true},
    {24, "R_X86_64_PC64", Expression::PcRelative, 8, Range::Bits64},
    {25, "R_X86_64_GOTOFF64", Expression::GotBaseRelative, 8, Range::Bits64},
    {26, "R_X86_64_GOTPC32", Expression::GotBasePc, 4, Range::Signed},
    {27, "R_X86_64_GOT64", Expression::GotOffset, 8, Range::Bits64, SlotKind::Address},
    {28, "R_X86_64_GOTPCREL64", Expression::GotPcRelative, 8, Range::Bits64, SlotKind::Address},
    {29, "R_X86_64_GOTPC64", Expression::GotBasePc, 8, Range::Bits64},
    {32, "R_X86_64_SIZE32", Expression::SymbolSize, 4, Range::Signed},
    {33, "R_X86_64_SIZE64", Expression::SymbolSize, 8, Range::Bits64},
    {34, "R_X86_64_GOTPC32_TLSDESC", Expression::TlsDesc, 4, Range::Signed, SlotKind::None, true,
     true},
    {35, "R_X86_64_TLSDESC_CALL", Expression::TlsDescCall, 0, Range::Unsigned, SlotKind::None, true,
     true},
    {41, "R_X86_64_GOTPCRELX", Expression::GotPcRelative, 4, Range::Signed, SlotKind::Address},
    {42, "R_X86_64_REX_GOTPCRELX", Expression::GotPcRelative, 4, Range::Signed, SlotKind::Address}};
}
Result<Rule> classify(uint32_t type) {
  for (const auto &rule : rules)
    if (rule.type == type)
      return rule;
  return fail("NOVA-L-RELOCATION", "unsupported AMD64 relocation type " + std::to_string(type),
              FailureClass::Input, Phase::Resources);
}
Result<void> validateSymbol(const Rule &rule, uint8_t type) {
  if (rule.expression == Expression::None)
    return {};
  if (rule.requiresTls && type != elf::tlsType)
    return fail("NOVA-L-RELOCATION", "TLS relocation requires STT_TLS", FailureClass::Input,
                Phase::Resources);
  if (!rule.requiresTls && type == elf::tlsType)
    return fail("NOVA-L-RELOCATION", "non-TLS expression applied to STT_TLS", FailureClass::Input,
                Phase::Resources);
  return {};
}
std::string wideString(__int128 value) {
  if (value == 0)
    return "0";
  bool negative = value < 0;
  unsigned __int128 magnitude = negative ? (~static_cast<unsigned __int128>(value) + 1)
                                         : static_cast<unsigned __int128>(value);
  std::string result;
  while (magnitude) {
    result.push_back(static_cast<char>('0' + magnitude % 10));
    magnitude /= 10;
  }
  if (negative)
    result.push_back('-');
  std::reverse(result.begin(), result.end());
  return result;
}
Result<std::vector<uint8_t>> encodeValue(__int128 value, uint8_t width, Range range) {
  if (width == 0)
    return std::vector<uint8_t>{};
  if (width != 1 && width != 2 && width != 4 && width != 8)
    return fail("NOVA-L-INTERNAL", "invalid relocation field width", FailureClass::Internal,
                Phase::Fixup);
  unsigned bits = width * 8;
  __int128 unsignedMax = (__int128(1) << bits) - 1, signedMin = -(__int128(1) << (bits - 1)),
           signedMax = (__int128(1) << (bits - 1)) - 1;
  bool valid = range == Range::Bits64 ||
               (range == Range::Signed && value >= signedMin && value <= signedMax) ||
               (range == Range::Unsigned && value >= 0 && value <= unsignedMax) ||
               (range == Range::SignedOrUnsigned && value >= signedMin && value <= unsignedMax);
  if (!valid)
    return fail("NOVA-L-RELOCATION-RANGE",
                "relocation value " + wideString(value) + " does not fit " + std::to_string(bits) +
                    "-bit field",
                FailureClass::Output, Phase::Fixup);
  std::vector<uint8_t> result;
  auto r = appendInteger(result, static_cast<uint64_t>(value), width);
  if (!r)
    return r.error();
  return result;
}
Result<std::vector<uint8_t>> evaluate(const Rule &rule, const Operands &o) {
  if (rule.transformation)
    return fail("NOVA-L-INTERNAL", "TLS sequence must be consumed by transform planner",
                FailureClass::Internal, Phase::Fixup);
  __int128 value = 0;
  switch (rule.expression) {
  case Expression::None:
    return std::vector<uint8_t>{};
  case Expression::Absolute:
    value = __int128(o.symbol) + o.addend;
    break;
  case Expression::PcRelative:
    value = __int128(o.symbol) + o.addend - o.place;
    break;
  case Expression::GotOffset:
    value = __int128(o.slot) - o.gotBase + o.addend;
    break;
  case Expression::GotPcRelative:
    value = __int128(o.slot) + o.addend - o.place;
    break;
  case Expression::GotBasePc:
    value = __int128(o.gotBase) + o.addend - o.place;
    break;
  case Expression::GotBaseRelative:
    value = __int128(o.symbol) + o.addend - o.gotBase;
    break;
  case Expression::SymbolSize:
    value = __int128(o.size) + o.addend;
    break;
  case Expression::TpRelative:
    value = __int128(o.tpOffset) + o.addend;
    break;
  case Expression::DtpRelative:
    value = (o.dtpToTp ? __int128(o.tpOffset) : __int128(o.tlsOffset)) + o.addend;
    break;
  default:
    return fail("NOVA-L-INTERNAL", "unexpected relocation expression", FailureClass::Internal,
                Phase::Fixup);
  }
  return encodeValue(value, rule.width, rule.range);
}
} // namespace nvld::amd64
