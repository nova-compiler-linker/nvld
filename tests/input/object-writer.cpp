#include "../Test.h"
#include "nvld/input/ObjectWriter.h"
#include "nvld/support/File.h"
#include <cstring>
using namespace nvld;
using namespace nvld::elf;
void compare(const ObjectFile &before, const ObjectFile &after) {
  CHECK(before.symbols.size() == after.symbols.size());
  CHECK(before.relocations.size() == after.relocations.size());
  CHECK(before.groups.size() == after.groups.size());
  for (size_t i = 0; i < before.symbols.size(); ++i) {
    const auto &a = before.symbols[i], &b = after.symbols[i];
    CHECK(a.name == b.name && a.sectionIndex == b.sectionIndex && a.value == b.value &&
          a.size == b.size && a.binding == b.binding && a.type == b.type && a.kind == b.kind);
  }
  for (size_t i = 0; i < before.relocations.size(); ++i) {
    const auto &a = before.relocations[i], &b = after.relocations[i];
    CHECK(a.sourceSection == b.sourceSection && a.relocationSection == b.relocationSection &&
          a.symbol == b.symbol && a.type == b.type && a.offset == b.offset && a.addend == b.addend);
  }
  for (uint32_t i = 1; i < before.sections.size(); ++i) {
    const auto &a = before.sections[i], &b = after.sections[i];
    CHECK(a.name == b.name && a.type == b.type && a.flags == b.flags && a.alignment == b.alignment);
    if (i != before.header.sectionNames && a.type != nobits) {
      auto x = before.sectionData(i), y = after.sectionData(i);
      CHECK(x && y && x.value().size() == y.value().size());
      CHECK(std::memcmp(x.value().data(), y.value().data(), x.value().size()) == 0);
    }
  }
}
void run(const char *path) {
  auto input = readFile(path);
  CHECK(input);
  auto old = readObject(Bytes(input.value().bytes));
  CHECK(old);
  std::vector<MetadataSection> metadata{{".nova.abi", 8, {1, 2, 3}}, {".extra", 16, {}}};
  auto result = appendMetadata(Bytes(input.value().bytes), metadata);
  CHECK(result);
  auto current = readObject(Bytes(result.value().bytes));
  CHECK(current);
  compare(old.value(), current.value());
  CHECK(result.value().addedSections.size() == 2);
  auto index = result.value().addedSections[0];
  CHECK(current.value().sections[index].name == ".nova.abi");
  CHECK(current.value().sections[index].flags == 0 &&
        current.value().sections[index].alignment == 8);
  CHECK(current.value().sectionData(index).value().size() == 3);
  CHECK(!appendMetadata(Bytes(result.value().bytes), metadata));
  CHECK(!appendMetadata(Bytes(input.value().bytes), {{".bad", 3, {1}}}));
  CHECK(!appendMetadata(Bytes(input.value().bytes), {{std::string("a\0b", 3), 1, {}}}));
  CHECK(!appendMetadata(Bytes(input.value().bytes), {{std::string(1, char(0xff)), 1, {}}}));
  auto limited = appendMetadata(Bytes(input.value().bytes), metadata, input.value().bytes.size());
  CHECK(!limited && limited.error().category == FailureClass::Resource);
  auto unchanged = appendMetadata(Bytes(input.value().bytes), {});
  CHECK(unchanged && unchanged.value().bytes == input.value().bytes);
  auto repeated = appendMetadata(Bytes(input.value().bytes), metadata);
  CHECK(repeated && repeated.value().bytes == result.value().bytes);
  // Cross the ELF extended section-count boundary without moving any old index.
  auto extended = input.value().bytes;
  const uint64_t count = shnLoReserve - 1;
  const uint64_t offset = extended.size();
  extended.resize(static_cast<size_t>(offset + count * 64));
  auto table =
      old.value().bytes.slice(old.value().header.sectionOffset, old.value().sections.size() * 64);
  CHECK(table);
  std::copy(table.value().data(), table.value().data() + table.value().size(),
            extended.begin() + static_cast<ptrdiff_t>(offset));
  for (size_t i = old.value().sections.size(); i < count; ++i)
    CHECK(putInteger(extended, offset + i * 64 + 4, progbits, 4));
  CHECK(putInteger(extended, 40, offset, 8));
  CHECK(putInteger(extended, 60, count, 2));
  result = appendMetadata(Bytes(extended), {{".boundary", 1, {}}});
  CHECK(result);
  current = readObject(Bytes(result.value().bytes));
  CHECK(current && current.value().sections.size() == shnLoReserve);
  CHECK(Bytes(result.value().bytes).integer(60, 2).value() == 0);
  // Extended section-name index is retained in the null header's sh_link.
  extended = input.value().bytes;
  extended.resize(static_cast<size_t>(offset + (count + 2) * 64));
  std::copy(table.value().data(), table.value().data() + table.value().size(),
            extended.begin() + static_cast<ptrdiff_t>(offset));
  for (size_t i = old.value().sections.size(); i < count + 2; ++i)
    CHECK(putInteger(extended, offset + i * 64 + 4, progbits, 4));
  auto oldNameHeader = table.value().slice(old.value().header.sectionNames * 64, 64);
  CHECK(oldNameHeader);
  std::copy(oldNameHeader.value().data(), oldNameHeader.value().data() + 64,
            extended.begin() + static_cast<ptrdiff_t>(offset + shnLoReserve * 64));
  CHECK(putInteger(extended, 40, offset, 8));
  CHECK(putInteger(extended, 60, 0, 2));
  CHECK(putInteger(extended, 62, shnXindex, 2));
  CHECK(putInteger(extended, offset + 32, count + 2, 8));
  CHECK(putInteger(extended, offset + 40, shnLoReserve, 4));
  result = appendMetadata(Bytes(extended), {{".high-names", 1, {5}}});
  CHECK(result);
  current = readObject(Bytes(result.value().bytes));
  CHECK(current && current.value().header.sectionNames == shnLoReserve);
  CHECK(Bytes(result.value().bytes).integer(62, 2).value() == shnXindex);
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 2);
    run(argv[1]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
