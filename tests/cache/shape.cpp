#include "nvld/cache/Shape.h"
#include "../Test.h"
using namespace nvld;
void run() {
  CHECK(cache::parseUnsignedHex(cache::unsignedHex(UINT64_MAX)).value() == UINT64_MAX);
  CHECK(!cache::parseUnsignedHex("0x000000000000000A"));
  elf::ObjectFile object;
  object.sections.resize(2);
  object.sections[1].name = ".text";
  object.sections[1].flags = elf::alloc | elf::exec;
  object.symbols.resize(2);
  object.symbols[1].name = "work";
  object.symbols[1].kind = elf::SymbolSection::Regular;
  object.symbols[1].sectionIndex = 1;
  object.symbols[1].binding = elf::global;
  auto old = cache::resolutionShape(object);
  CHECK(old && old.value().unsupported.empty());
  object.sections[1].size = 100;
  object.sections[1].alignment = 64;
  object.symbols[1].value = 32;
  object.symbols[1].size = 42;
  auto changed = cache::resolutionShape(object);
  CHECK(changed && old.value().digest == changed.value().digest);
  object.symbols[1].binding = elf::weak;
  changed = cache::resolutionShape(object);
  CHECK(changed && old.value().digest != changed.value().digest);
  object.symbols[1].kind = elf::SymbolSection::Common;
  changed = cache::resolutionShape(object);
  CHECK(changed && changed.value().unsupported == std::vector<std::string>{"common"});
  object.symbols[1].size++;
  auto common = cache::resolutionShape(object);
  CHECK(common && common.value().digest != changed.value().digest);
  SymbolState state;
  auto json = cache::symbolState(state);
  CHECK(cache::jsonDigest(json));
  state.weakReference = true;
  CHECK(cache::jsonDigest(json).value() != cache::jsonDigest(cache::symbolState(state)).value());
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
