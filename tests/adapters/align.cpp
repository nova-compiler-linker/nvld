#include "../Test.h"
#include "nvld-lld/AlignAdapter.h"
#include <random>
using namespace nvld;
using namespace nvld::lld_adapter;
void run() {
  auto settings = parseSettings("on", "7", "0", "1");
  CHECK(settings && settings.value().trace);
  CHECK(!parseSettings("unknown", "1", "1", "0"));
  CHECK(!parseSettings("on", "0", "1", "0"));
  std::mt19937_64 rng(0x4c4c44);
  for (unsigned trial = 0; trial < 100; ++trial) {
    uint64_t base = rng() % 8192, start = base + rng() % 10000, cursor = start;
    std::vector<uint64_t> fields(100, UINT64_MAX), expected;
    std::vector<Input> inputs;
    for (size_t i = 0; i < fields.size(); ++i) {
      uint64_t alignment = uint64_t{1} << (rng() % 16), size = rng() % 2000;
      cursor = (cursor + alignment - 1) & ~(alignment - 1);
      expected.push_back(cursor - base);
      cursor += size;
      inputs.push_back({alignment, size, &fields[i]});
    }
    auto result = assignRun(inputs, base, start, settings.value(), 4);
    CHECK(result.applied && result.endDot == cursor && fields == expected);
    CHECK(result.metrics.scanned == inputs.size() && traceLine(result).find("NVLD_N1 {") == 0);
  }
  uint64_t first = 99, second = 100;
  auto invalid = assignRun({{1, 1, &first}, {3, 4, &second}}, 0, 0, settings.value(), 2);
  CHECK(!invalid.applied && first == 99 && second == 100);
  CHECK(!assignRun({{1, 1, &first}, {1, 1, &first}}, 0, 0, settings.value(), 1).applied &&
        first == 99);
  CHECK(!assignRun({{1, 11, &first}}, 0, UINT64_MAX - 10, settings.value(), 1).applied &&
        first == 99);
  auto off = parseSettings("off", "1", "1", "0");
  CHECK(off);
  CHECK(!assignRun({{1, 1, &first}}, 0, 0, off.value(), 1).applied && first == 99);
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
