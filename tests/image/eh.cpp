#include "../Test.h"
#include "nvld/image/EhFrame.h"
#include "nvld/support/File.h"
using namespace nvld;
void dwarf64() {
  std::vector<uint8_t> bytes;
  CHECK(appendInteger(bytes, 0xffffffffu, 4));
  CHECK(appendInteger(bytes, 16, 8));
  CHECK(appendInteger(bytes, 0, 8));
  const uint8_t body[] = {1, 'z', 'R', 0, 1, 0x78, 16, 1, 0x1b};
  // Nine body bytes require an eight-byte identifier plus nine bytes.
  CHECK(putInteger(bytes, 4, 17, 8));
  bytes.insert(bytes.end(), body, body + sizeof(body));
  elf::ObjectFile object;
  object.bytes = Bytes(bytes);
  elf::Section section;
  section.name = ".eh_frame";
  section.type = elf::progbits;
  section.size = bytes.size();
  object.sections.push_back(section);
  auto decoded = decodeEhFrame(object, 0);
  CHECK(decoded && decoded.value().records.size() == 1);
  CHECK(decoded.value().records[0].lengthWidth == 12);
  CHECK(decoded.value().records[0].idWidth == 8);
  bytes[20] = 7;
  CHECK(!decodeEhFrame(object, 0));
}
void run(const char *fixture) {
  dwarf64();
  auto contents = readFile(fixture);
  CHECK(contents);
  auto object = elf::readObject(Bytes(contents.value().bytes));
  CHECK(object);
  bool found = false;
  for (uint32_t i = 0; i < object.value().sections.size(); ++i) {
    if (object.value().sections[i].name != ".eh_frame")
      continue;
    found = true;
    auto eh = decodeEhFrame(object.value(), i);
    CHECK(eh);
    CHECK(!eh.value().records.empty());
    std::vector<bool> kept(object.value().sections.size(), true);
    auto live = liveEhRecords(eh.value(), kept);
    CHECK(live);
    CHECK(live.value()[0]);
    std::fill(kept.begin(), kept.end(), false);
    auto dead = liveEhRecords(eh.value(), kept);
    CHECK(dead);
    for (bool v : dead.value())
      CHECK(!v);
    auto damaged = contents.value().bytes;
    CHECK(putInteger(damaged, object.value().sections[i].offset, 0xfffffff0, 4));
    auto obj = elf::readObject(Bytes(damaged));
    CHECK(obj);
    CHECK(!decodeEhFrame(obj.value(), i));
  }
  CHECK(found);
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
