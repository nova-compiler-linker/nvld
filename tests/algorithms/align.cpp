#include "../Test.h"
#include "nvld/algorithms/AlignScan.h"
#include <random>
using namespace nvld;
using namespace nvld::algorithms;
void run() {
  TaskExecutor executor(4);
  ScanOptions options;
  options.mode = ScanOptions::Mode::On;
  LayoutRun run;
  run.initialOffset = 1;
  run.items = {{{0}, 1, 1}, {{1}, 8, 1}};
  options.blockSize = 2;
  CHECK(scanRun(run, options, executor).value().endOffset == 9);
  std::mt19937_64 rng(0x4e564c44);
  for (size_t trial = 0; trial < 130; ++trial) {
    run.items.clear();
    run.initialOffset = rng() % 8192;
    size_t count = trial < 10 ? trial : rng() % 1600;
    for (size_t i = 0; i < count; ++i)
      run.items.push_back({{static_cast<uint32_t>(i)}, uint64_t{1} << (rng() % 18), rng() % 4096});
    auto baseline = sequentialRun(run);
    CHECK(baseline);
    for (size_t block : {size_t{1}, size_t{7}, size_t{64}, size_t{257}, size_t{4096}}) {
      options.blockSize = block;
      auto scanned = scanRun(run, options, executor);
      CHECK(scanned);
      CHECK(scanned.value().inputOffsets == baseline.value().inputOffsets);
      CHECK(scanned.value().endOffset == baseline.value().endOffset);
      CHECK(scanned.value().metrics.fallback == 0);
      CHECK(scanned.value().metrics.scanned == count);
    }
  }
  for (size_t trial = 0; trial < 20000; ++trial) {
    AlignTransform a{WideUInt{1} << (rng() % 20), rng() % 2000, rng() % 2000};
    AlignTransform b{WideUInt{1} << (rng() % 20), rng() % 2000, rng() % 2000};
    AlignTransform c{WideUInt{1} << (rng() % 20), rng() % 2000, rng() % 2000};
    auto ab = compose(a, b), bc = compose(b, c);
    CHECK(ab && bc);
    auto left = compose(ab.value(), c), right = compose(a, bc.value());
    CHECK(left && right);
    auto x = rng() % 1000000;
    CHECK(apply(left.value(), x).value() == apply(right.value(), x).value());
    CHECK(apply(ab.value(), x).value() == apply(b, apply(a, x).value()).value());
  }
  run.initialOffset = UINT64_MAX - 10;
  run.items = {{{0}, 1, 11}};
  auto sequential = sequentialRun(run), scanned = scanRun(run, options, executor);
  CHECK(!sequential && !scanned);
  CHECK(sequential.error().diagnostics[0].code == scanned.error().diagnostics[0].code);
  run.initialOffset = 3;
  run.items = {{{0}, 3, 0}};
  CHECK(!scanRun(run, options, executor));
  CHECK(!compose({0, 0, 0}, {}));
  CHECK(!compose({1, 0, ~WideUInt{0}}, {2, 1, 1}));
  CancellationToken cancelled;
  cancelled.cancel();
  options.cancellation = &cancelled;
  auto interrupted = scanRun(run, options, executor);
  CHECK(!interrupted && interrupted.error().category == FailureClass::Resource);
  options.cancellation = nullptr;
  options.blockSize = 0;
  CHECK(!scanRun(run, options, executor));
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
