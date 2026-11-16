#include "../Test.h"
#include "nvld/image/SectionPolicy.h"
using namespace nvld;
void run() {
  elf::Section s;
  s.name = ".text.work";
  s.type = elf::progbits;
  s.flags = elf::alloc | elf::exec;
  auto p = classifySection(s);
  CHECK(p && p.value().name == ".text" && p.value().orderable);
  s.flags |= elf::write;
  CHECK(!classifySection(s));
  s.name = ".rodata.bad";
  CHECK(!classifySection(s));
  s.name = ".init_array.00101";
  s.flags = elf::alloc | elf::write;
  s.type = elf::initArray;
  s.size = 16;
  s.entrySize = 8;
  p = classifySection(s);
  CHECK(p && p.value().priority == 101 && p.value().segment == SegmentClass::Relro);
  s.size = 15;
  CHECK(!classifySection(s));
  s.size = 16;
  s.name = ".init_array.bad";
  CHECK(!classifySection(s));
  s.name = ".tbss.x";
  s.flags |= elf::tls;
  s.type = elf::nobits;
  s.entrySize = 0;
  p = classifySection(s);
  CHECK(p && p.value().segment == SegmentClass::TlsBss);
  s.name = ".gnu.linkonce.t.x";
  CHECK(!classifySection(s));
  s = {};
  s.name = ".note.GNU-stack";
  s.flags = elf::exec;
  CHECK(!classifySection(s));
  NoteRecord abi{"GNU", 1, {}};
  for (uint64_t value : {0, 3, 2, 0})
    CHECK(appendInteger(abi.description, value, 4));
  auto bytes = encodeNotes({abi, {"GNU", 3, {1, 2, 3}}, {"vendor", 7, {4, 5}}});
  CHECK(bytes);
  NoteMerger notes;
  CHECK(notes.add(Bytes(bytes.value()), false));
  auto merged = notes.ordinary(parseSemVer("5.0.0").value());
  CHECK(merged);
  auto decoded = decodeNotes(Bytes(merged.value()));
  CHECK(decoded && decoded.value().size() == 2);
  CHECK(!notes.ordinary(parseSemVer("2.6.0").value()));
  NoteRecord prop{"GNU", 5, {}};
  for (uint64_t value : {0xc0000002u, 4u, 3u, 0u, 0xc0008002u, 4u, 1u, 0u})
    CHECK(appendInteger(prop.description, value, 4));
  bytes = encodeNotes({prop}, 8);
  CHECK(bytes);
  CHECK(notes.add(Bytes(bytes.value()), true));
  auto properties = notes.properties();
  CHECK(properties);
  decoded = decodeNotes(Bytes(properties.value()), 8);
  CHECK(decoded && decoded.value()[0].description.size() == 16);
  CHECK(putInteger(prop.description, 24, 2, 4));
  bytes = encodeNotes({prop}, 8);
  CHECK(!notes.add(Bytes(bytes.value()), true));
  for (size_t n = 1; n < merged.value().size(); ++n) {
    auto truncated = Bytes(merged.value()).slice(0, n);
    CHECK(truncated);
    auto r = decodeNotes(truncated.value());
    if (r)
      CHECK(n % 4 == 0); // A prefix ending at an entire note is valid.
  }
}
int main() {
  try {
    run();
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
