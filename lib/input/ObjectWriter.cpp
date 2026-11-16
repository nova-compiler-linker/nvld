#include "nvld/input/ObjectWriter.h"
#include "nvld/support/Checked.h"
#include "nvld/support/Utf8.h"
#include <set>
namespace nvld::elf {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-OBJECT-WRITE", message, FailureClass::Input, Phase::Prepare);
}
Failure budget() {
  return fail("NOVA-L-OBJECT-BUDGET", "metadata object exceeds output budget",
              FailureClass::Resource, Phase::Prepare);
}
struct Placement {
  uint64_t offset = 0, name = 0;
};
Result<uint64_t> advance(uint64_t &cursor, uint64_t alignment, uint64_t size, uint64_t limit) {
  auto start = alignUp(cursor, alignment);
  if (!start)
    return start.error();
  auto end = checkedAdd(start.value(), size);
  if (!end)
    return end.error();
  if (end.value() > limit || end.value() > SIZE_MAX)
    return budget();
  cursor = end.value();
  return start.value();
}
} // namespace
Result<ObjectRewrite> appendMetadata(Bytes original, const std::vector<MetadataSection> &added,
                                     uint64_t maxBytes) {
  auto decoded = readObject(original);
  if (!decoded)
    return decoded.error();
  const auto &inputObject = decoded.value();
  if (original.size() > maxBytes)
    return budget();
  ObjectRewrite result;
  if (added.empty()) {
    result.bytes.assign(original.data(), original.data() + original.size());
    return result;
  }
  if (added.size() > UINT32_MAX ||
      inputObject.sections.size() > uint64_t(UINT32_MAX) - added.size())
    return budget();
  const auto namesIndex = inputObject.header.sectionNames;
  if (namesIndex == 0 || namesIndex >= inputObject.sections.size() ||
      inputObject.sections[namesIndex].type != strtab)
    return bad("object has no usable section-name table");
  auto namesBytes = inputObject.sectionData(static_cast<uint32_t>(namesIndex));
  if (!namesBytes)
    return namesBytes.error();
  std::vector<uint8_t> names(namesBytes.value().data(),
                             namesBytes.value().data() + namesBytes.value().size());
  std::set<std::string> used;
  for (const auto &metadata : inputObject.sections)
    used.insert(metadata.name);
  std::vector<Placement> placements;
  uint64_t cursor = original.size();
  for (const auto &metadata : added) {
    if (metadata.name.empty() || metadata.name.find('\0') != std::string::npos)
      return bad("empty or NUL-containing metadata section name");
    auto utf8 = decodeUtf8(metadata.name);
    if (!utf8)
      return utf8.error();
    if (!used.insert(metadata.name).second)
      return bad("metadata section name already exists: " + metadata.name);
    if (!metadata.alignment || (metadata.alignment & (metadata.alignment - 1)))
      return bad("metadata alignment must be a power of two");
    if (names.size() > UINT32_MAX || metadata.name.size() >= UINT32_MAX - names.size())
      return budget();
    if (metadata.name.size() + 1 > maxBytes - names.size())
      return budget();
    auto offset = advance(cursor, metadata.alignment, metadata.bytes.size(), maxBytes);
    if (!offset)
      return offset.error();
    placements.push_back({offset.value(), names.size()});
    names.insert(names.end(), metadata.name.begin(), metadata.name.end());
    names.push_back(0);
  }
  auto nameOffset = advance(cursor, 1, names.size(), maxBytes);
  if (!nameOffset)
    return nameOffset.error();
  const uint64_t count = inputObject.sections.size() + added.size();
  auto tableSize = checkedMultiply(count, 64);
  if (!tableSize)
    return tableSize.error();
  auto tableOffset = advance(cursor, 8, tableSize.value(), maxBytes);
  if (!tableOffset)
    return tableOffset.error();
  result.bytes.resize(static_cast<size_t>(cursor), 0);
  std::copy(original.data(), original.data() + original.size(), result.bytes.begin());
  auto copy = [&](uint64_t offset, Bytes bytes) {
    std::copy(bytes.data(), bytes.data() + bytes.size(),
              result.bytes.begin() + static_cast<ptrdiff_t>(offset));
  };
  copy(nameOffset.value(), Bytes(names));
  auto oldTable =
      original.slice(inputObject.header.sectionOffset, inputObject.sections.size() * 64);
  if (!oldTable)
    return oldTable.error();
  copy(tableOffset.value(), oldTable.value());
  auto storeInteger = [&](uint64_t offset, auto value) -> Result<void> {
    return putInteger(result.bytes, offset, value, sizeof(value));
  };
  auto done = storeInteger(40, tableOffset.value());
  if (!done)
    return done.error();
  done = storeInteger(60, uint16_t(count >= shnLoReserve ? 0 : count));
  if (!done)
    return done.error();
  done = storeInteger(62, uint16_t(namesIndex >= shnLoReserve ? shnXindex : namesIndex));
  if (!done)
    return done.error();
  const auto nullHeader = tableOffset.value();
  done = storeInteger(nullHeader + 32, count >= shnLoReserve ? count : uint64_t{0});
  if (!done)
    return done.error();
  done = storeInteger(nullHeader + 40,
                      namesIndex >= shnLoReserve ? uint32_t(namesIndex) : uint32_t{0});
  if (!done)
    return done.error();
  const auto nameHeader = tableOffset.value() + namesIndex * 64;
  done = storeInteger(nameHeader + 24, nameOffset.value());
  if (!done)
    return done.error();
  done = storeInteger(nameHeader + 32, uint64_t(names.size()));
  if (!done)
    return done.error();
  for (size_t i = 0; i < added.size(); ++i) {
    const auto &metadata = added[i];
    const auto &placement = placements[i];
    if (!metadata.bytes.empty())
      copy(placement.offset, Bytes(metadata.bytes));
    const auto index = static_cast<uint32_t>(inputObject.sections.size() + i);
    result.addedSections.push_back(index);
    const auto header = tableOffset.value() + index * 64;
    for (auto field : std::vector<std::pair<uint64_t, uint64_t>>{
             {24, placement.offset}, {32, metadata.bytes.size()}, {48, metadata.alignment}}) {
      done = storeInteger(header + field.first, field.second);
      if (!done)
        return done.error();
    }
    done = storeInteger(header, uint32_t(placement.name));
    if (!done)
      return done.error();
    done = storeInteger(header + 4, uint32_t(progbits));
    if (!done)
      return done.error();
  }
  auto checked = readObject(Bytes(result.bytes));
  if (!checked)
    return checked.error();
  return result;
}
} // namespace nvld::elf
