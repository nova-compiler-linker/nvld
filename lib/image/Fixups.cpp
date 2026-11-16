#include "nvld/image/Fixups.h"
#include <algorithm>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-FIXUP", message, FailureClass::Input, Phase::Fixup);
}
class Fixer {
  const ResourcePlan &resources_;
  const ImageLayout &image_;
  SymbolValues symbols_;
  PatchPlan patches_;
  Result<void> field(uint64_t file, __int128 value, uint8_t width, amd64::Range range,
                     std::string owner, Origin origin = {}) {
    auto bytes = amd64::encodeValue(value, width, range);
    if (!bytes)
      return bytes.error().withOrigin(origin);
    return patches_.add({{file}, std::move(bytes.value()), std::move(owner), std::move(origin)});
  }
  Result<void> relocs() {
    for (const auto &resolved : resources_.resolution().objects) {
      const auto &object = *resolved.object;
      for (uint32_t i = 0; i < object.relocations.size(); ++i) {
        if (!resolved.activeRelocations[i] || resolved.tls.consumed[i])
          continue;
        const auto &r = object.relocations[i];
        auto rule = amd64::classify(r.type);
        if (!rule)
          return rule.error();
        auto site = image_.addresses.patchSite({resolved.id, r.sourceSection}, {r.offset},
                                               rule.value().width);
        if (!site)
          return site.error();
        auto place = image_.addresses.mapInput({resolved.id, r.sourceSection}, {r.offset});
        if (!place)
          return place.error();
        auto binding = bindSymbol(resources_.resolution(), {resolved.id, r.symbol});
        if (!binding)
          return binding.error();
        amd64::Operands operands;
        operands.place = place.value().address.value;
        operands.addend = r.addend;
        operands.size = binding.value().size;
        operands.dtpToTp = resolved.tls.tpRelativeDtpoff[i];
        if (binding.value().type == elf::tlsType) {
          auto value = symbols_.get(binding.value().key);
          if (!value)
            return value.error();
          operands.tpOffset = value.value().tpOffset;
          operands.tlsOffset = value.value().value;
        }
        auto expression = rule.value().expression;
        if (expression == amd64::Expression::Absolute ||
            expression == amd64::Expression::PcRelative ||
            expression == amd64::Expression::GotBaseRelative) {
          auto address = symbols_.relocationAddress({resolved.id, r.symbol}, operands.addend);
          if (!address)
            return address.error();
          operands.symbol = address.value();
        }
        if (resources_.got)
          operands.gotBase = image_.section(*resources_.got).address.value;
        if (rule.value().slot != amd64::SlotKind::None) {
          auto found =
              std::find_if(resources_.slots.begin(), resources_.slots.end(), [&](const auto &slot) {
                return slot.symbol == binding.value().key && slot.kind == rule.value().slot;
              });
          if (found == resources_.slots.end() || !resources_.got)
            return bad("relocation requests an unfrozen GOT slot");
          operands.slot = operands.gotBase + found->offset;
        }
        auto bytes = amd64::evaluate(rule.value(), operands);
        if (!bytes)
          return bytes.error().withOrigin(
              {resolved.key.memberName, r.offset, r.sourceSection, binding.value().name});
        auto added = patches_.add(
            {site.value(),
             std::move(bytes.value()),
             "relocation " + std::to_string(resolved.id.index) + ":" + std::to_string(i),
             {resolved.key.memberName, r.offset, r.sourceSection, binding.value().name}});
        if (!added)
          return added;
      }
      for (const auto &transform : resolved.tls.transforms) {
        auto site = image_.addresses.patchSite({resolved.id, transform.section}, {transform.offset},
                                               static_cast<uint32_t>(transform.original.size()));
        if (!site)
          return site.error();
        int64_t tp = 0;
        if (transform.valueOffset) {
          const auto &r = object.relocations[transform.primaryRelocation];
          auto value = symbols_.get(DefinitionRef{resolved.id, r.symbol});
          if (!value)
            return value.error();
          if (!value.value().tls)
            return bad("TLS transform has a non-TLS provider");
          tp = value.value().tpOffset;
        }
        auto bytes = amd64::materializeTlsTransform(transform, object, tp);
        if (!bytes)
          return bytes.error();
        auto added =
            patches_.add({site.value(),
                          std::move(bytes.value()),
                          "TLS transform",
                          {resolved.key.memberName, transform.offset, transform.section, {}}});
        if (!added)
          return added;
      }
    }
    return {};
  }
  Result<void> gotAndIfunc() {
    for (const auto &slot : resources_.slots) {
      if (!resources_.got)
        return bad("missing frozen GOT");
      auto value = symbols_.get(slot.symbol);
      if (!value)
        return value.error();
      __int128 bits = slot.kind == amd64::SlotKind::TpOffset ? __int128(value.value().tpOffset)
                                                             : __int128(value.value().value);
      auto added = field(image_.section(*resources_.got).file.value + slot.offset, bits, 8,
                         amd64::Range::Bits64, "GOT slot");
      if (!added)
        return added;
    }
    for (const auto &ifunc : resources_.ifuncs) {
      auto resolver = symbols_.get(ifunc.symbol, AddressUse::Resolver);
      if (!resolver)
        return resolver.error();
      const auto &stub = image_.section(*resources_.iplt), &slot = image_.section(*resources_.igot),
                 &rel = image_.section(*resources_.relaIplt);
      std::vector<uint8_t> code(16, 0xcc);
      code[0] = 0xff;
      code[1] = 0x25;
      auto disp = amd64::encodeValue(__int128(slot.address.value + ifunc.slotOffset) -
                                         (stub.address.value + ifunc.stubOffset + 6),
                                     4, amd64::Range::Signed);
      if (!disp)
        return disp.error();
      std::copy(disp.value().begin(), disp.value().end(), code.begin() + 2);
      auto added = patches_.add(
          {{stub.file.value + ifunc.stubOffset}, std::move(code), "IFUNC canonical stub", {}});
      if (!added)
        return added;
      std::vector<uint8_t> rela;
      for (auto value :
           {slot.address.value + ifunc.slotOffset, uint64_t{37}, resolver.value().value}) {
        added = appendInteger(rela, value, 8);
        if (!added)
          return added;
      }
      added = patches_.add(
          {{rel.file.value + ifunc.relaOffset}, std::move(rela), "IRELATIVE record", {}});
      if (!added)
        return added;
    }
    return {};
  }
  Result<void> validatePointer(const ResolvedObject &resolved, uint32_t section,
                               const EhPointer &pointer, bool initial) {
    const auto &object = *resolved.object;
    size_t count = 0;
    for (uint32_t i = 0; i < object.relocations.size(); ++i) {
      const auto &r = object.relocations[i];
      if (!resolved.activeRelocations[i] || r.sourceSection != section ||
          r.offset != pointer.offset)
        continue;
      ++count;
      auto rule = amd64::classify(r.type);
      if (!rule)
        return rule.error();
      auto expected = (pointer.encoding & 0x70) == 0x10 ? amd64::Expression::PcRelative
                                                        : amd64::Expression::Absolute;
      if (rule.value().width != pointer.width || rule.value().expression != expected)
        return bad("EH pointer encoding disagrees with ELF relocation");
    }
    if (count > 1)
      return bad("multiple relocations own one EH pointer");
    if (initial && (pointer.encoding & 0x80))
      return bad("indirect FDE initial PC is unsupported by the static EH header");
    if (!count && (pointer.encoding & 0x70)) {
      auto data = object.sectionData(section);
      if (!data)
        return data.error();
      auto bits = data.value().integer(pointer.offset, pointer.width);
      if (!bits)
        return bits.error();
      if (initial || bits.value() != 0)
        return bad("PC-relative EH address lacks an ELF relocation");
    }
    return {};
  }
  Result<uint64_t> initialPc(const ResolvedObject &resolved, uint32_t section,
                             const EhPointer &pointer) {
    const auto &object = *resolved.object;
    for (uint32_t i = 0; i < object.relocations.size(); ++i) {
      const auto &r = object.relocations[i];
      if (!resolved.activeRelocations[i] || r.sourceSection != section ||
          r.offset != pointer.offset)
        continue;
      int64_t addend = r.addend;
      auto value = symbols_.relocationAddress({resolved.id, r.symbol}, addend);
      if (!value)
        return value.error();
      __int128 pc = __int128(value.value()) + addend;
      if (pc < 0 || pc > UINT64_MAX)
        return bad("FDE initial PC overflows address domain");
      return static_cast<uint64_t>(pc);
    }
    auto data = object.sectionData(section);
    if (!data)
      return data.error();
    return data.value().integer(pointer.offset, pointer.width);
  }
  Result<void> eh() {
    std::vector<std::pair<uint64_t, uint64_t>> entries;
    for (const auto &piece : resources_.eh) {
      const auto &resolved = resources_.resolution().objects[piece.object.index];
      const auto &frame = resolved.eh[piece.frame];
      const auto &record = frame.records[piece.record];
      const auto &location = image_.chunk(piece.chunk);
      const auto &chunk = resources_.chunk(piece.chunk);
      auto file = location.file->value;
      auto length =
          field(file + (record.lengthWidth == 12 ? 4 : 0), chunk.size - record.lengthWidth,
                record.lengthWidth == 12 ? 8 : 4, amd64::Range::Unsigned, "EH record length");
      if (!length)
        return length;
      if (piece.cie) {
        const auto &cie = image_.chunk(*piece.cie);
        uint64_t id = location.address.value + (record.idOffset - record.offset);
        auto added =
            field(file + (record.idOffset - record.offset), __int128(id) - cie.address.value,
                  record.idWidth, amd64::Range::Unsigned, "FDE CIE pointer");
        if (!added)
          return added;
      }
      for (const auto &pointer : {record.personality, record.initialLocation, record.lsda})
        if (pointer) {
          auto valid = validatePointer(resolved, frame.section, *pointer,
                                       record.initialLocation &&
                                           pointer->offset == record.initialLocation->offset);
          if (!valid)
            return valid;
        }
      if (record.initialLocation) {
        auto pc = initialPc(resolved, frame.section, *record.initialLocation);
        if (!pc)
          return pc.error();
        entries.emplace_back(pc.value(), location.address.value);
      }
    }
    if (resources_.ehHeader) {
      const auto &header = image_.section(*resources_.ehHeader),
                 &frame = image_.section(*resources_.ehFrame);
      std::stable_sort(entries.begin(), entries.end(),
                       [](auto a, auto b) { return a.first < b.first; });
      std::vector<uint8_t> bytes{1, 0x1b, 0x03, 0x3b};
      auto appendField = [&](__int128 value, amd64::Range range) -> Result<void> {
        auto encoded = amd64::encodeValue(value, 4, range);
        if (!encoded)
          return encoded.error();
        bytes.insert(bytes.end(), encoded.value().begin(), encoded.value().end());
        return {};
      };
      auto added = appendField(__int128(frame.address.value) - (header.address.value + 4),
                               amd64::Range::Signed);
      if (!added)
        return added;
      added = appendField(entries.size(), amd64::Range::Unsigned);
      if (!added)
        return added;
      for (auto entry : entries) {
        added = appendField(__int128(entry.first) - header.address.value, amd64::Range::Signed);
        if (!added)
          return added;
        added = appendField(__int128(entry.second) - header.address.value, amd64::Range::Signed);
        if (!added)
          return added;
      }
      if (bytes.size() != header.size)
        return bad("EH header size differs from frozen recipe");
      return patches_.add({header.file, std::move(bytes), "EH search header", {}});
    }
    return {};
  }

public:
  Fixer(const ResourcePlan &resources, const ImageLayout &image, uint64_t fileSize)
      : resources_(resources), image_(image), symbols_(resources, image), patches_(fileSize) {}
  Result<PatchPlan> run() {
    for (auto action : {&Fixer::relocs, &Fixer::gotAndIfunc, &Fixer::eh}) {
      auto done = (this->*action)();
      if (!done)
        return done.error();
    }
    auto done = patches_.freeze();
    if (!done)
      return done.error();
    return std::move(patches_);
  }
};
} // namespace
Result<PatchPlan> planFixups(const ResourcePlan &resources, const ImageLayout &image,
                             uint64_t fileSize) {
  return Fixer(resources, image, fileSize).run();
}
} // namespace nvld
