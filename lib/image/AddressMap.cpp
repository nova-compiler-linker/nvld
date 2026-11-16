#include "nvld/image/AddressMap.h"
#include "nvld/support/Checked.h"
#include <algorithm>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-ADDRESS-MAP", message, FailureClass::Input, Phase::Fixup);
}
Result<uint64_t> displaced(uint64_t base, __int128 delta) {
  __int128 result = static_cast<__int128>(base) + delta;
  if (result < 0 || result > UINT64_MAX)
    return bad("mapped coordinate overflow");
  return static_cast<uint64_t>(result);
}
Result<MappedLocation> move(MappedLocation location, uint64_t delta) {
  auto out = checkedAdd(location.offset.value, delta);
  auto va = checkedAdd(location.address.value, delta);
  if (!out || !va)
    return bad("mapped coordinate overflow");
  location.offset.value = out.value();
  location.address.value = va.value();
  if (location.file) {
    auto file = checkedAdd(location.file->value, delta);
    if (!file)
      return bad("mapped file coordinate overflow");
    location.file->value = file.value();
  }
  if (location.tls) {
    auto tls = checkedAdd(location.tls->value, delta);
    if (!tls)
      return bad("mapped TLS coordinate overflow");
    location.tls->value = tls.value();
  }
  return location;
}
} // namespace
Result<void> AddressMap::addAffine(SectionRef section, uint64_t inputSize,
                                   MappedLocation destination) {
  if (frozen_)
    return fail("NOVA-L-MAP-FROZEN", "address mappings are frozen", FailureClass::Internal,
                Phase::Layout);
  if (entries_.count(section))
    return bad("section mapped more than once");
  if (!section.object.valid() || !destination.output.valid())
    return bad("invalid section identity");
  auto end = move(destination, inputSize);
  if (!end)
    return end.error();
  entries_.emplace(section, Entry{inputSize, true, {{0, inputSize, destination}}});
  return {};
}
Result<void> AddressMap::addRewritten(SectionRef section, uint64_t inputSize,
                                      std::vector<MappingRange> ranges) {
  if (frozen_)
    return fail("NOVA-L-MAP-FROZEN", "address mappings are frozen", FailureClass::Internal,
                Phase::Layout);
  if (entries_.count(section) || !section.object.valid())
    return bad("duplicate or invalid section identity");
  std::sort(ranges.begin(), ranges.end(),
            [](const auto &a, const auto &b) { return a.input < b.input; });
  uint64_t end = 0;
  for (const auto &range : ranges) {
    if (!range.destination.output.valid() || range.input < end ||
        !containsRange(inputSize, range.input, range.size))
      return bad("rewritten intervals are empty, overlapping or out of bounds");
    end = range.input + range.size;
    auto destinationEnd = move(range.destination, range.size);
    if (!destinationEnd)
      return destinationEnd.error();
  }
  entries_.emplace(section, Entry{inputSize, false, std::move(ranges)});
  return {};
}
Result<void> AddressMap::freeze() {
  if (frozen_)
    return fail("NOVA-L-MAP-FROZEN", "address mappings already frozen", FailureClass::Internal,
                Phase::Layout);
  frozen_ = true;
  return {};
}
Result<MappedLocation> AddressMap::mapInput(SectionRef section, InputOffset offset) const {
  if (!frozen_)
    return fail("NOVA-L-MAP-UNFROZEN", "mapping queried before layout is frozen",
                FailureClass::Internal, Phase::Fixup);
  auto found = entries_.find(section);
  if (found == entries_.end())
    return bad("reference to discarded or unmapped input section");
  const auto &entry = found->second;
  if (entry.affine) {
    if (offset.value > entry.inputSize)
      return bad("input offset exceeds section size");
    return move(entry.ranges[0].destination, offset.value);
  }
  // A right-hand interval wins at a shared boundary. Only the original final
  // section endpoint may map one-past; an interior hole is never filled in.
  auto upper = std::upper_bound(entry.ranges.begin(), entry.ranges.end(), offset.value,
                                [](uint64_t value, const auto &r) { return value < r.input; });
  if (upper != entry.ranges.begin()) {
    const auto &range = *std::prev(upper);
    uint64_t delta = offset.value - range.input;
    if ((delta == 0 && range.size == 0) || delta < range.size ||
        (delta == range.size && offset.value == entry.inputSize))
      return move(range.destination, delta);
  }
  return bad("input offset falls in a removed interval");
}
Result<VirtualAddress> AddressMap::address(SectionRef section, InputOffset symbol,
                                           int64_t addend) const {
  if (!frozen_)
    return fail("NOVA-L-MAP-UNFROZEN", "mapping queried before layout is frozen",
                FailureClass::Internal, Phase::Fixup);
  auto found = entries_.find(section);
  if (found == entries_.end())
    return bad("reference to discarded or unmapped input section");
  const auto &entry = found->second;
  if (entry.affine) {
    auto base = mapInput(section, symbol);
    if (!base)
      return base.error();
    auto result = displaced(base.value().address.value, addend);
    if (!result)
      return result.error();
    return VirtualAddress{result.value()};
  }
  auto input = displaced(symbol.value, addend);
  if (!input)
    return input.error();
  auto mapped = mapInput(section, InputOffset{input.value()});
  if (!mapped)
    return mapped.error();
  return mapped.value().address;
}
Result<FileOffset> AddressMap::patchSite(SectionRef section, InputOffset offset,
                                         uint32_t width) const {
  auto site = mapInput(section, offset);
  if (!site)
    return site.error();
  if (!width || !site.value().file)
    return bad("patch has zero width or lies in NOBITS");
  const auto &entry = entries_.at(section);
  bool fits = false;
  for (const auto &range : entry.ranges)
    if (offset.value >= range.input &&
        containsRange(range.size, offset.value - range.input, width)) {
      fits = true;
      break;
    }
  if (!fits)
    return bad("patch crosses a mapping boundary");
  return *site.value().file;
}
} // namespace nvld
