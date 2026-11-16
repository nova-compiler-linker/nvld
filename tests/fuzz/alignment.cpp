#include "nvld/algorithms/AlignScan.h"
#include "nvld/support/Bytes.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  using namespace nvld::algorithms;
  if (size < 9 || size > 256)
    return 0;
  Bytes bytes(data, size);
  LayoutRun run;
  run.initialOffset = bytes.integer(0, 8).value();
  for (size_t i = 9; i + 1 < size && run.items.size() < 32; i += 2)
    run.items.push_back({{static_cast<uint32_t>(i)}, uint64_t{1} << (data[i] % 64), data[i + 1]});
  ScanOptions options;
  options.mode = ScanOptions::Mode::On;
  options.blockSize = 1 + data[8] % 8;
  auto reference = sequentialRun(run), scanned = scanRun(run, options, TaskExecutor(2));
  if (bool(reference) != bool(scanned))
    __builtin_trap();
  if (reference && (reference.value().endOffset != scanned.value().endOffset ||
                    reference.value().inputOffsets != scanned.value().inputOffsets))
    __builtin_trap();
  if (!reference && reference.error().diagnostics[0].code != scanned.error().diagnostics[0].code)
    __builtin_trap();
  return 0;
}
