#pragma once
#include "nvld/support/Ids.h"
#include "nvld/support/TaskExecutor.h"
namespace nvld::algorithms {
using WideUInt = unsigned __int128;
struct AlignTransform {
  WideUInt a = 1, b = 0, c = 0;
};
struct AlignItem {
  InputSectionId id;
  uint64_t alignment = 1, size = 0;
};
struct LayoutRun {
  OutputSectionId output;
  uint64_t initialOffset = 0;
  std::vector<AlignItem> items;
};
struct ScanOptions {
  enum class Mode { Off, On, Auto } mode = Mode::Auto;
  size_t blockSize = 4096, minSections = 16384;
  const CancellationToken *cancellation = nullptr;
};
struct ScanMetrics {
  uint64_t eligible = 0, scanned = 0, fallback = 0, blocks = 0, scratchBytes = 0;
  uint64_t reduceNanos = 0, prefixNanos = 0, fillNanos = 0;
  std::string fallbackReason;
};
struct RunPlacement {
  std::vector<uint64_t> inputOffsets;
  uint64_t endOffset = 0;
  ScanMetrics metrics;
};
Result<AlignTransform> compose(AlignTransform first, AlignTransform second);
Result<WideUInt> apply(AlignTransform transform, WideUInt cursor);
Result<RunPlacement> sequentialRun(const LayoutRun &run,
                                   const CancellationToken *cancellation = nullptr);
Result<RunPlacement> scanRun(const LayoutRun &run, const ScanOptions &options,
                             const TaskExecutor &executor);
} // namespace nvld::algorithms
