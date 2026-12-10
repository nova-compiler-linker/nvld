// N1 layout-only microbenchmark.
//
// Measures sequentialRun, single-thread scanRun and multi-thread scanRun on a
// deterministic synthetic run, and verifies that all three produce identical
// input offsets.  This is a mechanism benchmark, not an end-to-end link
// benchmark; see benchmarks/README.md for the reporting rules.

#include "nvld/algorithms/AlignScan.h"
#include "nvld/support/TaskExecutor.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

using namespace nvld;
using namespace nvld::algorithms;

namespace {
double elapsedMs(std::chrono::steady_clock::time_point a,
                 std::chrono::steady_clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

double median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  if (values.empty())
    return 0.0;
  const size_t middle = values.size() / 2;
  return values.size() % 2 ? values[middle]
                           : (values[middle - 1] + values[middle]) / 2.0;
}

bool parseSize(const char *text, size_t *value) {
  try {
    size_t consumed = 0;
    const auto parsed = std::stoull(text, &consumed);
    if (consumed != std::string(text).size())
      return false;
    *value = static_cast<size_t>(parsed);
    return true;
  } catch (const std::exception &) {
    return false;
  }
}

bool parseUnsigned(const char *text, unsigned *value) {
  size_t parsed = 0;
  if (!parseSize(text, &parsed) || parsed > 0xffffffffu)
    return false;
  *value = static_cast<unsigned>(parsed);
  return true;
}
} // namespace

int main(int argc, char **argv) {
  size_t items = 10000000;
  size_t iterations = 5;
  unsigned threads = 16;
  size_t blockSize = 4096;
  size_t minSections = 1;
  if (argc > 1 && !parseSize(argv[1], &items))
    return 64;
  if (argc > 2 && !parseSize(argv[2], &iterations))
    return 64;
  if (argc > 3 && !parseUnsigned(argv[3], &threads))
    return 64;
  if (argc > 4 && !parseSize(argv[4], &blockSize))
    return 64;
  if (argc > 5 && !parseSize(argv[5], &minSections))
    return 64;
  if (items == 0 || iterations == 0 || threads == 0 || blockSize == 0)
    return 64;

  LayoutRun run;
  run.initialOffset = 1;
  run.items.reserve(items);
  for (size_t i = 0; i < items; ++i)
    run.items.push_back({{static_cast<uint32_t>(i)}, uint64_t{1} << (i % 12),
                         (i * 37) % 4096});

  ScanOptions options;
  options.mode = ScanOptions::Mode::On;
  options.blockSize = blockSize;
  options.minSections = minSections;

  auto reference = sequentialRun(run);
  if (!reference) {
    std::fprintf(stderr, "sequential baseline failed\n");
    return 1;
  }

  std::vector<double> sequential, scanOne, scanMany;
  for (size_t iteration = 0; iteration <= iterations; ++iteration) {
    auto start = std::chrono::steady_clock::now();
    auto result = sequentialRun(run);
    auto end = std::chrono::steady_clock::now();
    if (!result || result.value().inputOffsets != reference.value().inputOffsets) {
      std::fprintf(stderr, "sequential result mismatch\n");
      return 2;
    }
    if (iteration)
      sequential.push_back(elapsedMs(start, end));

    TaskExecutor one(1);
    start = std::chrono::steady_clock::now();
    result = scanRun(run, options, one);
    end = std::chrono::steady_clock::now();
    if (!result || result.value().inputOffsets != reference.value().inputOffsets) {
      std::fprintf(stderr, "single-thread scan mismatch\n");
      return 3;
    }
    if (iteration)
      scanOne.push_back(elapsedMs(start, end));

    TaskExecutor many(threads);
    start = std::chrono::steady_clock::now();
    result = scanRun(run, options, many);
    end = std::chrono::steady_clock::now();
    if (!result || result.value().inputOffsets != reference.value().inputOffsets) {
      std::fprintf(stderr, "parallel scan mismatch\n");
      return 4;
    }
    if (iteration)
      scanMany.push_back(elapsedMs(start, end));
  }

  const double sequentialMs = median(sequential);
  const double scanOneMs = median(scanOne);
  const double scanManyMs = median(scanMany);
  std::printf(
      "{\"items\":%zu,\"iterations\":%zu,\"threads\":%u,"
      "\"block_size\":%zu,\"min_sections\":%zu,"
      "\"sequential_ms\":%.3f,\"scan_1_ms\":%.3f,\"scan_n_ms\":%.3f,"
      "\"speedup_n\":%.3f,\"byte_equal\":true}\n",
      items, iterations, threads, blockSize, minSections, sequentialMs,
      scanOneMs, scanManyMs, scanManyMs > 0 ? sequentialMs / scanManyMs : 0.0);
  return 0;
}
