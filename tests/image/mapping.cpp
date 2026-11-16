#include "../Test.h"
#include "nvld/image/Patches.h"
using namespace nvld;
MappedLocation at(uint64_t offset, bool file = true) {
  MappedLocation value{{1}, {offset}, {0x400000 + offset}, {}, {}};
  if (file)
    value.file = FileOffset{offset};
  return value;
}
void run() {
  AddressMap map;
  CHECK(map.addAffine({{0}, 1}, 24, at(4096)));
  CHECK(map.addAffine({{0}, 2}, 64, at(8192, false)));
  CHECK(map.addRewritten({{1}, 3}, 100, {{0, 20, at(100)}, {40, 60, at(120)}}));
  CHECK(!map.mapInput({{0}, 1}, {0}));
  CHECK(map.freeze());
  CHECK(map.mapInput({{0}, 1}, {24}).value().file->value == 4120);
  CHECK(map.address({{0}, 1}, {0}, -4).value().value == 0x400ffc);
  CHECK(map.address({{1}, 3}, {0}, 40).value().value == 0x400078);
  CHECK(!map.address({{1}, 3}, {0}, 30));
  CHECK(!map.mapInput({{1}, 3}, {20}));
  CHECK(map.mapInput({{1}, 3}, {100}));
  CHECK(!map.patchSite({{0}, 1}, {24}, 1));
  CHECK(!map.patchSite({{0}, 2}, {0}, 8));
  CHECK(!map.patchSite({{1}, 3}, {18}, 4));
  CHECK(map.patchSite({{1}, 3}, {40}, 4).value().value == 120);
  CHECK(!map.addAffine({{2}, 1}, 1, at(0)));
  AddressMap invalid;
  CHECK(!invalid.addRewritten({{0}, 1}, 10, {{0, 8, at(0)}, {7, 3, at(8)}}));
  CHECK(!invalid.addAffine({{0}, 1}, UINT64_MAX, at(2)));
  PatchPlan patches(32);
  CHECK(patches.add({{4}, {1, 2, 3, 4}, "relocation", {}}));
  CHECK(patches.add({{8}, {5, 6}, "synthetic", {}}));
  CHECK(patches.freeze());
  std::vector<uint8_t> bytes(32);
  CHECK(patches.apply(bytes));
  CHECK(bytes[4] == 1 && bytes[9] == 6);
  CHECK(!patches.add({{0}, {1}, "late", {}}));
  PatchPlan overlap(32);
  CHECK(overlap.add({{4}, {1, 2, 3, 4}, "transform", {}}));
  CHECK(overlap.add({{6}, {3, 4}, "relocation", {}}));
  CHECK(!overlap.freeze());
  ExtentPlan extents(8);
  std::vector<uint8_t> source{4, 5, 6};
  CHECK(extents.add({{0}, 3, ExtentKind::Copy, Bytes(source), 0, "input"}));
  CHECK(extents.add({{3}, 5, ExtentKind::Fill, {}, 0xcc, "padding"}));
  CHECK(extents.freeze());
  bytes.resize(8);
  CHECK(extents.materialize(bytes));
  CHECK(bytes[0] == 4 && bytes[2] == 6 && bytes[7] == 0xcc);
  ExtentPlan holes(4);
  CHECK(holes.add({{1}, 3, ExtentKind::Fill, {}, 0, "hole"}));
  CHECK(!holes.freeze());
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
