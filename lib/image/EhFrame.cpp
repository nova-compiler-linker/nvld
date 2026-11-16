#include "nvld/image/EhFrame.h"
#include <algorithm>
#include <map>
namespace nvld {
namespace {
Failure ehError(std::string message, uint64_t offset = 0) {
  auto e = fail("NOVA-L-EHFRAME", std::move(message));
  e.diagnostics[0].origin.offset = offset;
  return e;
}
Result<EhPointer> pointer(ByteReader &reader, uint8_t encoding, uint64_t base,
                          uint8_t addressSize) {
  if (encoding == 0xff)
    return EhPointer{base + reader.position(), encoding, 0};
  uint8_t format = encoding & 15, application = encoding & 0x70, width = 0;
  if (application != 0 && application != 0x10)
    return ehError("unsupported EH pointer base", base + reader.position());
  switch (format) {
  case 0:
    width = addressSize;
    break;
  case 2:
  case 10:
    width = 2;
    break;
  case 3:
  case 11:
    width = 4;
    break;
  case 4:
  case 12:
    width = 8;
    break;
  default:
    return ehError("unsupported variable-length EH pointer", base + reader.position());
  }
  uint64_t offset = base + reader.position();
  auto value = reader.take(width);
  if (!value)
    return ehError("truncated encoded EH pointer", offset);
  return EhPointer{offset, encoding, width};
}
Result<void> decodeCie(Bytes body, uint64_t base, EhRecord &record) {
  ByteReader reader(body);
  auto v = reader.integer(1);
  if (!v)
    return v.error();
  record.version = static_cast<uint8_t>(v.value());
  if (record.version != 1 && record.version != 3 && record.version != 4)
    return ehError("unsupported CIE version", base);
  auto augmentation = body.cString(reader.position());
  if (!augmentation)
    return ehError("unterminated CIE augmentation", base + reader.position());
  auto skip = reader.seek(reader.position() + augmentation.value().size() + 1);
  if (!skip)
    return skip.error();
  if (record.version == 4) {
    auto address = reader.integer(1);
    if (!address)
      return address.error();
    auto segment = reader.integer(1);
    if (!segment)
      return segment.error();
    if (address.value() != 8 || segment.value() != 0)
      return ehError("unsupported CIE address/segment size", base);
    record.addressSize = 8;
  }
  auto code = reader.uleb();
  if (!code)
    return code.error();
  if (code.value() == 0)
    return ehError("zero CIE code alignment", base);
  auto data = reader.sleb();
  if (!data)
    return data.error();
  auto reg = record.version == 1 ? reader.integer(1) : reader.uleb();
  if (!reg)
    return reg.error();
  auto aug = augmentation.value();
  record.augmented = !aug.empty() && aug.front() == 'z';
  if (!record.augmented) {
    if (!aug.empty())
      return ehError("unsupported CIE augmentation", base);
    return {};
  }
  auto length = reader.uleb();
  if (!length)
    return length.error();
  auto bytes = reader.take(length.value());
  if (!bytes)
    return ehError("CIE augmentation exceeds record", base + reader.position());
  ByteReader extra(bytes.value());
  uint64_t extraBase = base + reader.position() - length.value();
  for (char c : aug.substr(1)) {
    if (c == 'R') {
      auto r = extra.integer(1);
      if (!r)
        return r.error();
      record.fdeEncoding = static_cast<uint8_t>(r.value());
    } else if (c == 'L') {
      auto r = extra.integer(1);
      if (!r)
        return r.error();
      record.lsdaEncoding = static_cast<uint8_t>(r.value());
    } else if (c == 'P') {
      auto encoding = extra.integer(1);
      if (!encoding)
        return encoding.error();
      auto p =
          pointer(extra, static_cast<uint8_t>(encoding.value()), extraBase, record.addressSize);
      if (!p)
        return p.error();
      record.personality = p.value();
    } else if (c != 'S')
      return ehError("unknown CIE augmentation flag", base);
  }
  if (extra.remaining() != 0)
    return ehError("unexpected CIE augmentation data", extraBase + extra.position());
  return {};
}
} // namespace
Result<EhFrame> decodeEhFrame(const elf::ObjectFile &object, uint32_t sectionIndex) {
  if (sectionIndex >= object.sections.size() || object.sections[sectionIndex].name != ".eh_frame")
    return ehError("not an EH input section");
  auto data = object.sectionData(sectionIndex);
  if (!data)
    return data.error();
  EhFrame result;
  result.section = sectionIndex;
  result.relocationRecord.resize(object.relocations.size());
  std::map<uint64_t, uint32_t> cieOffsets;
  uint64_t offset = 0;
  while (offset < data.value().size()) {
    auto first = data.value().integer(offset, 4);
    if (!first)
      return ehError("truncated EH length", offset);
    if (first.value() == 0) {
      for (uint64_t i = offset; i < data.value().size(); ++i)
        if (data.value()[static_cast<size_t>(i)] != 0)
          return ehError("nonzero bytes after EH terminator", i);
      break;
    }
    EhRecord record;
    record.offset = offset;
    uint64_t length = first.value();
    if (length == 0xffffffffu) {
      auto wide = data.value().integer(offset + 4, 8);
      if (!wide)
        return ehError("truncated DWARF64 EH length", offset);
      length = wide.value();
      record.lengthWidth = 12;
      record.idWidth = 8;
    }
    if (length < record.idWidth)
      return ehError("short EH record", offset);
    auto total = checkedAdd(length, record.lengthWidth);
    if (!total || !containsRange(data.value().size(), offset, total.value()))
      return ehError("EH record outside section", offset);
    record.size = total.value();
    record.idOffset = offset + record.lengthWidth;
    auto id = data.value().integer(record.idOffset, record.idWidth);
    if (!id)
      return id.error();
    record.cie = id.value() == 0;
    auto body = data.value().slice(record.idOffset + record.idWidth, length - record.idWidth);
    if (!body)
      return body.error();
    uint64_t bodyBase = record.idOffset + record.idWidth;
    if (record.cie) {
      auto status = decodeCie(body.value(), bodyBase, record);
      if (!status)
        return status.error();
      cieOffsets[offset] = static_cast<uint32_t>(result.records.size());
    } else {
      if (id.value() > record.idOffset)
        return ehError("FDE CIE pointer underflow", record.idOffset);
      auto cie = cieOffsets.find(record.idOffset - id.value());
      if (cie == cieOffsets.end())
        return ehError("FDE points to missing/forward CIE", record.idOffset);
      record.cieIndex = cie->second;
      const auto &c = result.records[cie->second];
      record.fdeEncoding = c.fdeEncoding;
      record.lsdaEncoding = c.lsdaEncoding;
      record.addressSize = c.addressSize;
      record.augmented = c.augmented;
      ByteReader reader(body.value());
      auto initial = pointer(reader, c.fdeEncoding, bodyBase, c.addressSize);
      if (!initial)
        return initial.error();
      if (initial.value().width == 0)
        return ehError("FDE initial location cannot be omitted", bodyBase);
      record.initialLocation = initial.value();
      auto range = pointer(reader, c.fdeEncoding & 15, bodyBase, c.addressSize);
      if (!range)
        return range.error();
      record.addressRange = range.value();
      if (c.augmented) {
        auto size = reader.uleb();
        if (!size)
          return size.error();
        auto aug = reader.take(size.value());
        if (!aug)
          return ehError("FDE augmentation outside record", bodyBase + reader.position());
        if (c.lsdaEncoding != 0xff) {
          ByteReader extra(aug.value());
          auto lsda = pointer(extra, c.lsdaEncoding, bodyBase + reader.position() - size.value(),
                              c.addressSize);
          if (!lsda)
            return lsda.error();
          record.lsda = lsda.value();
          if (extra.remaining())
            return ehError("unexpected FDE augmentation data", bodyBase + reader.position());
        } else if (size.value() != 0)
          return ehError("unexpected FDE augmentation payload", bodyBase + reader.position());
      }
    }
    result.records.push_back(std::move(record));
    offset += total.value();
  }
  for (size_t i = 0; i < object.relocations.size(); ++i) {
    const auto &r = object.relocations[i];
    if (r.sourceSection != sectionIndex || r.type == 0)
      continue;
    auto found = std::upper_bound(
        result.records.begin(), result.records.end(), r.offset,
        [](uint64_t value, const EhRecord &record) { return value < record.offset; });
    if (found == result.records.begin())
      return ehError("EH relocation before records", r.offset);
    --found;
    if (r.offset >= found->offset + found->size)
      return ehError("EH relocation outside records", r.offset);
    if (r.offset < found->idOffset + found->idWidth)
      return ehError("ELF relocation overlaps EH record header", r.offset);
    uint32_t index = static_cast<uint32_t>(found - result.records.begin());
    result.relocationRecord[i] = index;
    if (found->initialLocation && r.offset == found->initialLocation->offset) {
      const auto &symbol = object.symbols[r.symbol];
      if (symbol.kind == elf::SymbolSection::Regular)
        found->codeSection = symbol.sectionIndex;
    }
  }
  return result;
}
Result<std::vector<bool>> liveEhRecords(const EhFrame &frame, const std::vector<bool> &kept) {
  std::vector<bool> result(frame.records.size(), false);
  for (size_t i = 0; i < frame.records.size(); ++i) {
    const auto &r = frame.records[i];
    if (r.cie)
      continue;
    if (r.codeSection && *r.codeSection >= kept.size())
      return ehError("FDE code section outside object");
    if (r.codeSection && !kept[*r.codeSection])
      continue;
    if (!r.cieIndex || *r.cieIndex >= frame.records.size())
      return ehError("FDE missing CIE");
    result[i] = true;
    result[*r.cieIndex] = true;
  }
  return result;
}
} // namespace nvld
