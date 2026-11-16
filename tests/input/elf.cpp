#include "nvld/input/Elf.h"
#include "../Test.h"
#include "nvld/support/File.h"
using namespace nvld;
std::vector<uint8_t> minimal() {
  std::vector<uint8_t> data(64 + 64);
  data[0] = 0x7f;
  data[1] = 'E';
  data[2] = 'L';
  data[3] = 'F';
  data[4] = 2;
  data[5] = 1;
  data[6] = 1;
  CHECK(putInteger(data, 16, 1, 2));
  CHECK(putInteger(data, 18, 62, 2));
  CHECK(putInteger(data, 20, 1, 4));
  CHECK(putInteger(data, 40, 64, 8));
  CHECK(putInteger(data, 52, 64, 2));
  CHECK(putInteger(data, 58, 64, 2));
  CHECK(putInteger(data, 60, 1, 2));
  return data;
}
void run(const char *fixture) {
  auto bytes = minimal();
  CHECK(elf::readObject(Bytes(bytes)));
  auto bad = bytes;
  bad.resize(63);
  CHECK(!elf::readObject(Bytes(bad)));
  bad = bytes;
  bad[5] = 2;
  CHECK(!elf::readObject(Bytes(bad)));
  bad = bytes;
  CHECK(putInteger(bad, 40, UINT64_MAX, 8));
  CHECK(!elf::readObject(Bytes(bad)));
  bad = bytes;
  CHECK(putInteger(bad, 60, 0, 2));
  CHECK(putInteger(bad, 64 + 32, 1, 8));
  CHECK(elf::readObject(Bytes(bad)));
  bad = bytes;
  CHECK(putInteger(bad, 60, 0, 2));
  CHECK(!elf::readObject(Bytes(bad)));
  auto file = readFile(fixture);
  CHECK(file);
  auto object = elf::readObject(Bytes(file.value().bytes));
  CHECK(object);
  bool sawText = false, sawBss = false, sawTls = false;
  for (const auto &s : object.value().sections) {
    sawText |= s.name == ".text";
    sawBss |= s.type == elf::nobits;
    sawTls |= s.isTls();
  }
  CHECK(sawText && sawBss && sawTls);
  CHECK(!object.value().relocations.empty());
  CHECK(!object.value().groups.empty());
  for (const auto &s : object.value().sections)
    if (s.type == elf::nobits) {
      {
        auto extended = file.value().bytes;
        CHECK(putInteger(extended, 60, 0, 2));
        CHECK(putInteger(extended, 62, elf::shnXindex, 2));
        CHECK(putInteger(extended, object.value().header.sectionOffset + 32,
                         object.value().sections.size(), 8));
        CHECK(putInteger(extended, object.value().header.sectionOffset + 40,
                         object.value().header.sectionNames, 4));
        CHECK(elf::readObject(Bytes(extended)));
      }
      for (const auto &section : object.value().sections) {
        if (section.type == elf::rela && section.size) {
          auto damaged = file.value().bytes;
          CHECK(putInteger(damaged, section.offset + 8, uint64_t(UINT32_MAX) << 32, 8));
          CHECK(!elf::readObject(Bytes(damaged)));
        }
        if (section.type == elf::group) {
          auto damaged = file.value().bytes;
          CHECK(putInteger(damaged, section.offset + 4, UINT32_MAX, 4));
          CHECK(!elf::readObject(Bytes(damaged)));
          // GCC uses nameless section symbols for .stapsdt.base COMDAT groups.
          bool tested = false;
          for (uint32_t j = 1; j < object.value().symbols.size(); ++j)
            if (object.value().symbols[j].type == elf::section &&
                object.value().symbols[j].name.empty()) {
              auto unnamed = file.value().bytes;
              auto groupIndex = static_cast<uint64_t>(&section - object.value().sections.data());
              CHECK(putInteger(unnamed, object.value().header.sectionOffset + groupIndex * 64 + 44,
                               j, 4));
              auto accepted = elf::readObject(Bytes(unnamed));
              CHECK(accepted);
              bool empty = false;
              for (const auto &group : accepted.value().groups)
                empty |= group.signature.empty();
              CHECK(empty);
              tested = true;
              break;
            }
          CHECK(tested);
          auto zero = file.value().bytes;
          auto groupIndex = static_cast<uint64_t>(&section - object.value().sections.data());
          CHECK(putInteger(zero, object.value().header.sectionOffset + groupIndex * 64 + 44, 0, 4));
          CHECK(!elf::readObject(Bytes(zero)));
        }
      }
      auto changed = file.value().bytes;
      uint64_t index = static_cast<uint64_t>(&s - object.value().sections.data());
      CHECK(putInteger(changed, object.value().header.sectionOffset + index * 64 + 24, UINT64_MAX,
                       8));
      CHECK(elf::readObject(Bytes(changed)));
    }
  auto changed = file.value().bytes;
  CHECK(putInteger(changed, object.value().header.sectionOffset + 64 + 48, 3, 8));
  CHECK(!elf::readObject(Bytes(changed)));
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
