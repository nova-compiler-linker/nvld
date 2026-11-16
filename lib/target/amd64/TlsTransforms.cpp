#include "nvld/target/TlsTransforms.h"
#include <algorithm>
#include <map>
namespace nvld::amd64 {
namespace {
Failure tlsError(std::string message, const elf::Relocation &r) {
  auto e = fail("NOVA-L-TLS", std::move(message), FailureClass::Input, Phase::Prepare);
  e.diagnostics[0].origin.offset = r.offset;
  e.diagnostics[0].origin.section = r.sourceSection;
  return e;
}
bool matches(Bytes bytes, uint64_t offset, std::initializer_list<uint8_t> pattern) {
  auto data = bytes.slice(offset, pattern.size());
  return data && std::equal(pattern.begin(), pattern.end(), data.value().begin());
}
std::optional<uint32_t> at(const elf::ObjectFile &object, uint32_t section, uint64_t offset) {
  for (uint32_t i = 0; i < object.relocations.size(); ++i) {
    const auto &r = object.relocations[i];
    if (r.sourceSection == section && r.offset == offset)
      return i;
  }
  return {};
}
bool resolverCall(const elf::ObjectFile &object, uint32_t index, bool direct) {
  const auto &r = object.relocations[index];
  bool type = direct ? r.type == 4 : (r.type == 9 || r.type == 41 || r.type == 42);
  return type && r.addend == -4 && object.symbols[r.symbol].name == "__tls_get_addr";
}
std::pair<uint64_t, uint64_t> functionRange(const elf::ObjectFile &object,
                                            const elf::Relocation &relocation) {
  uint64_t start = 0, end = object.sections[relocation.sourceSection].size;
  for (const auto &symbol : object.symbols) {
    if (symbol.kind != elf::SymbolSection::Regular || symbol.type != elf::function ||
        symbol.sectionIndex != relocation.sourceSection || symbol.size == 0)
      continue;
    if (relocation.offset >= symbol.value && relocation.offset - symbol.value < symbol.size &&
        symbol.size < end - start) {
      start = symbol.value;
      end = start + symbol.size;
    }
  }
  return {start, end};
}
} // namespace
Result<TlsNormalization> planTlsTransforms(const elf::ObjectFile &object,
                                           const std::vector<bool> &kept) {
  if (kept.size() != object.sections.size())
    return fail("NOVA-L-INTERNAL", "TLS section mask size mismatch", FailureClass::Internal);
  TlsNormalization plan;
  plan.consumed.resize(object.relocations.size(), false);
  plan.tpRelativeDtpoff.resize(object.relocations.size(), false);
  for (uint32_t i = 0; i < object.relocations.size(); ++i) {
    const auto &r = object.relocations[i];
    if (!kept[r.sourceSection] || !object.sections[r.sourceSection].allocated() || plan.consumed[i])
      continue;
    if (r.type != 19 && r.type != 20 && r.type != 34 && r.type != 35)
      continue;
    if (r.type == 35)
      return tlsError("unpaired TLSDESC_CALL", r);
    if (!object.sections[r.sourceSection].executable() || r.addend != -4 ||
        object.symbols[r.symbol].type != elf::tlsType)
      return tlsError("invalid TLS sequence relocation attributes", r);
    auto data = object.sectionData(r.sourceSection);
    if (!data)
      return data.error();
    auto bytes = data.value();
    TlsTransform t;
    t.section = r.sourceSection;
    t.primaryRelocation = i;
    t.consumedRelocations.push_back(i);
    t.valueAddend = r.addend + 4;
    std::optional<uint32_t> call;
    uint64_t size = 0;
    if (r.type == 19) {
      if (r.offset < 4 || !matches(bytes, r.offset - 4, {0x66, 0x48, 0x8d, 0x3d}))
        return tlsError("unrecognized TLSGD address instruction", r);
      t.kind = TlsTransformKind::GeneralDynamicToLocalExec;
      t.offset = r.offset - 4;
      size = 16;
      bool direct = matches(bytes, r.offset + 4, {0x66, 0x66, 0x48, 0xe8});
      bool indirect = matches(bytes, r.offset + 4, {0x66, 0x48, 0xff, 0x15});
      if (!direct && !indirect)
        return tlsError("unrecognized TLSGD call instruction", r);
      call = at(object, r.sourceSection, r.offset + 8);
      if (!call || !resolverCall(object, *call, direct))
        return tlsError("TLSGD missing matching resolver relocation", r);
      t.replacement = {0x64, 0x48, 0x8b, 0x04, 0x25, 0, 0, 0, 0, 0x48, 0x8d, 0x80, 0, 0, 0, 0};
      t.valueOffset = 12;
    } else if (r.type == 20) {
      if (r.offset < 3 || !matches(bytes, r.offset - 3, {0x48, 0x8d, 0x3d}))
        return tlsError("unrecognized TLSLD address instruction", r);
      t.kind = TlsTransformKind::LocalDynamicToLocalExec;
      t.offset = r.offset - 3;
      if (matches(bytes, r.offset + 4, {0xe8})) {
        size = 12;
        call = at(object, r.sourceSection, r.offset + 5);
        if (!call || !resolverCall(object, *call, true))
          return tlsError("TLSLD missing direct resolver relocation", r);
        t.replacement = {0x66, 0x66, 0x66, 0x64, 0x48, 0x8b, 0x04, 0x25, 0, 0, 0, 0};
      } else if (matches(bytes, r.offset + 4, {0xff, 0x15})) {
        size = 13;
        call = at(object, r.sourceSection, r.offset + 6);
        if (!call || !resolverCall(object, *call, false))
          return tlsError("TLSLD missing indirect resolver relocation", r);
        t.replacement = {0x66, 0x66, 0x66, 0x66, 0x64, 0x48, 0x8b, 0x04, 0x25, 0, 0, 0, 0};
      } else
        return tlsError("unrecognized TLSLD resolver call", r);
      auto range = functionRange(object, r);
      for (size_t n = 0; n < object.relocations.size(); ++n) {
        const auto &d = object.relocations[n];
        if (d.sourceSection == r.sourceSection && (d.type == 17 || d.type == 21) &&
            d.offset >= range.first && d.offset < range.second)
          plan.tpRelativeDtpoff[n] = true;
      }
    } else {
      if (r.offset < 3 || !matches(bytes, r.offset - 3, {0x48, 0x8d, 0x05}) ||
          !matches(bytes, r.offset + 4, {0xff, 0x10}))
        return tlsError("unrecognized GNU2 TLSDESC sequence", r);
      t.kind = TlsTransformKind::DescriptorToLocalExec;
      t.offset = r.offset - 3;
      size = 9;
      call = at(object, r.sourceSection, r.offset + 4);
      if (!call || object.relocations[*call].type != 35 ||
          object.relocations[*call].symbol != r.symbol || object.relocations[*call].addend != 0)
        return tlsError("TLSDESC call does not match descriptor", r);
      t.replacement = {0x48, 0xc7, 0xc0, 0, 0, 0, 0, 0x66, 0x90};
      t.valueOffset = 3;
    }
    auto original = bytes.slice(t.offset, size);
    if (!original)
      return tlsError("TLS sequence exceeds input section", r);
    t.original.assign(original.value().begin(), original.value().end());
    if (!call || plan.consumed[*call])
      return tlsError("TLS resolver relocation already consumed", r);
    t.consumedRelocations.push_back(*call);
    for (const auto &old : plan.transforms)
      if (old.section == t.section && t.offset < old.offset + old.original.size() &&
          old.offset < t.offset + t.original.size())
        return tlsError("overlapping TLS transformations", r);
    for (size_t n = 0; n < object.relocations.size(); ++n) {
      const auto &other = object.relocations[n];
      if (other.sourceSection == t.section && other.type != 0 && other.offset >= t.offset &&
          other.offset < t.offset + size && n != i && n != *call)
        return tlsError("unrelated relocation inside TLS sequence", other);
    }
    for (auto n : t.consumedRelocations)
      plan.consumed[n] = true;
    plan.transforms.push_back(std::move(t));
  }
  return plan;
}
Result<std::vector<uint8_t>> materializeTlsTransform(const TlsTransform &transform,
                                                     const elf::ObjectFile &object,
                                                     int64_t tpOffset) {
  auto data = object.sectionData(transform.section);
  if (!data)
    return data.error();
  auto original = data.value().slice(transform.offset, transform.original.size());
  if (!original || original.value().size() != transform.replacement.size() ||
      !std::equal(transform.original.begin(), transform.original.end(), original.value().begin()))
    return fail("NOVA-L-INTERNAL", "TLS source no longer matches planned bytes",
                FailureClass::Internal, Phase::Fixup);
  auto result = transform.replacement;
  if (transform.valueOffset) {
    auto value = encodeValue(__int128(tpOffset) + transform.valueAddend, 4, Range::Signed);
    if (!value)
      return value.error();
    if (!containsRange(result.size(), *transform.valueOffset, 4))
      return fail("NOVA-L-INTERNAL", "invalid TLS value field", FailureClass::Internal,
                  Phase::Fixup);
    std::copy(value.value().begin(), value.value().end(), result.begin() + *transform.valueOffset);
  }
  return result;
}
} // namespace nvld::amd64
