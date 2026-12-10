#include "nvld/algorithms/AlignScan.h"
#include "nvld/support/Checked.h"
#include <chrono>
#include <limits>
#include <new>
#include <stdexcept>
namespace nvld::algorithms {
namespace {
Failure error(FailureClass category, std::string code, std::string message, Phase phase) {
  return fail(std::move(code), std::move(message), category, phase);
}
Failure cancelled() {
  return fail("NOVA-L-CANCELLED", "layout cancelled", FailureClass::Resource, Phase::Layout);
}
constexpr WideUInt maximum = ~WideUInt{0};
Failure overflow() {
  return error(FailureClass::Input, "layout.overflow",
               "alignment cursor exceeds representable range", Phase::Layout);
}
Result<WideUInt> add(WideUInt a, WideUInt b) {
  if (b > maximum - a)
    return overflow();
  return a + b;
}
bool valid(WideUInt a) { return a && !(a & (a - 1)); }
Result<WideUInt> align(WideUInt x, WideUInt a) {
  if (!valid(a))
    return error(FailureClass::Input, "layout.alignment", "alignment must be a power of two",
                 Phase::Layout);
  auto sum = add(x, a - 1);
  if (!sum)
    return sum.error();
  return sum.value() & ~(a - 1);
}
Result<void> validate(AlignTransform t) {
  if (!valid(t.a))
    return error(FailureClass::Input, "layout.transform", "invalid transform alignment",
                 Phase::Layout);
  return {};
}
using Clock = std::chrono::steady_clock;
uint64_t elapsed(Clock::time_point start) {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}
Result<void> fill(const LayoutRun &run, size_t begin, size_t end, uint64_t cursor,
                  std::vector<uint64_t> &offsets, uint64_t &last,
                  const CancellationToken *cancellation = nullptr) {
  for (size_t i = begin; i < end; ++i) {
    if ((i == begin || !(i % 2048)) && cancellation && cancellation->cancelled())
      return cancelled();
    const auto &item = run.items[i];
    if (!isPowerOfTwo(item.alignment))
      return error(FailureClass::Input, "layout.alignment",
                   "input section " + std::to_string(item.id.index) + " has invalid alignment",
                   Phase::Layout);
    auto position = alignUp(cursor, item.alignment);
    if (!position)
      return overflow();
    auto next = checkedAdd(position.value(), item.size);
    if (!next)
      return overflow();
    offsets[i] = position.value();
    cursor = next.value();
  }
  last = cursor;
  return {};
}
} // namespace
Result<AlignTransform> compose(AlignTransform first, AlignTransform second) {
  auto vf = validate(first), vs = validate(second);
  if (!vf)
    return vf.error();
  if (!vs)
    return vs.error();
  auto ce = add(first.c, second.b);
  if (!ce)
    return ce.error();
  AlignTransform result;
  if (first.a >= second.a) {
    auto rounded = align(ce.value(), second.a);
    if (!rounded)
      return rounded.error();
    auto tail = add(rounded.value(), second.c);
    if (!tail)
      return tail.error();
    result = {first.a, first.b, tail.value()};
  } else {
    auto rounded = align(ce.value(), first.a);
    if (!rounded)
      return rounded.error();
    auto bias = add(first.b, rounded.value());
    if (!bias)
      return bias.error();
    result = {second.a, bias.value(), second.c};
  }
  // Pull whole alignment units out of b, keeping the representation canonical.
  auto tail = add(result.c, result.b & ~(result.a - 1));
  if (!tail)
    return tail.error();
  result.c = tail.value();
  result.b &= result.a - 1;
  return result;
}
Result<WideUInt> apply(AlignTransform transform, WideUInt cursor) {
  auto v = validate(transform);
  if (!v)
    return v.error();
  auto biased = add(cursor, transform.b);
  if (!biased)
    return biased.error();
  auto rounded = align(biased.value(), transform.a);
  if (!rounded)
    return rounded.error();
  return add(rounded.value(), transform.c);
}
Result<RunPlacement> sequentialRun(const LayoutRun &run, const CancellationToken *cancellation) {
  RunPlacement result;
  result.inputOffsets.resize(run.items.size());
  auto done = fill(run, 0, run.items.size(), run.initialOffset, result.inputOffsets,
                   result.endOffset, cancellation);
  if (!done)
    return done.error();
  result.metrics.eligible = run.items.size();
  return result;
}
Result<RunPlacement> scanRun(const LayoutRun &run, const ScanOptions &options,
                             const TaskExecutor &executor) {
  if (options.cancellation && options.cancellation->cancelled())
    return cancelled();
  if (options.blockSize == 0)
    return error(FailureClass::Request, "layout.block-size", "scan block size must be positive",
                 Phase::Layout);
  if (options.mode == ScanOptions::Mode::Off || run.items.empty() ||
      (options.mode == ScanOptions::Mode::Auto && run.items.size() < options.minSections))
    return sequentialRun(run, options.cancellation);
  auto fallback = [&](const std::string &why) -> Result<RunPlacement> {
    auto result = sequentialRun(run, options.cancellation);
    if (result) {
      result.value().metrics.fallback = run.items.size();
      result.value().metrics.fallbackReason = why;
    }
    return result;
  };
  try {
    size_t blocks = 1 + (run.items.size() - 1) / options.blockSize;
    size_t leaves = 1;
    while (leaves < blocks) {
      if (leaves > std::numeric_limits<size_t>::max() / 2)
        return fallback("scratch-size");
      leaves *= 2;
    }
    if (leaves > std::numeric_limits<size_t>::max() / (2 * sizeof(AlignTransform)))
      return fallback("scratch-size");
    std::vector<AlignTransform> tree(leaves * 2);
    std::vector<uint64_t> starts(blocks), ends(blocks);
    RunPlacement result;
    result.inputOffsets.resize(run.items.size());
    auto start = Clock::now();
    auto reduced = executor.parallelFor(
        blocks,
        [&](size_t block) -> Result<void> {
          AlignTransform summary;
          size_t begin = block * options.blockSize;
          size_t end = begin + std::min(options.blockSize, run.items.size() - begin);
          for (size_t i = begin; i < end; ++i) {
            auto next = compose(summary, {run.items[i].alignment, 0, run.items[i].size});
            if (!next)
              return next.error();
            summary = next.value();
          }
          tree[leaves + block] = summary;
          return {};
        },
        options.cancellation);
    if (options.cancellation && options.cancellation->cancelled())
      return cancelled();
    if (!reduced)
      return fallback("summary-range");
    result.metrics.reduceNanos = elapsed(start);
    start = Clock::now();
    // Ordered upsweep and exclusive downsweep; each level owns disjoint tree nodes.
    for (size_t width = leaves / 2; width; width /= 2) {
      auto level = executor.parallelFor(
          width,
          [&](size_t i) -> Result<void> {
            size_t node = width + i;
            auto next = compose(tree[node * 2], tree[node * 2 + 1]);
            if (!next)
              return next.error();
            tree[node] = next.value();
            return {};
          },
          options.cancellation);
      if (options.cancellation && options.cancellation->cancelled())
        return cancelled();
      if (!level)
        return fallback("prefix-range");
    }
    tree[1] = {};
    for (size_t width = 1; width < leaves; width *= 2) {
      auto level = executor.parallelFor(
          width,
          [&](size_t i) -> Result<void> {
            size_t node = width + i;
            auto prefix = tree[node];
            auto right = compose(prefix, tree[node * 2]);
            if (!right)
              return right.error();
            tree[node * 2] = prefix;
            tree[node * 2 + 1] = right.value();
            return {};
          },
          options.cancellation);
      if (options.cancellation && options.cancellation->cancelled())
        return cancelled();
      if (!level)
        return fallback("prefix-range");
    }
    for (size_t block = 0; block < blocks; ++block) {
      auto cursor = apply(tree[leaves + block], run.initialOffset);
      if (!cursor || cursor.value() > std::numeric_limits<uint64_t>::max())
        return fallback("cursor-range");
      starts[block] = static_cast<uint64_t>(cursor.value());
    }
    result.metrics.prefixNanos = elapsed(start);
    start = Clock::now();
    auto filled = executor.parallelFor(
        blocks,
        [&](size_t block) -> Result<void> {
          size_t begin = block * options.blockSize;
          size_t end = begin + std::min(options.blockSize, run.items.size() - begin);
          return fill(run, begin, end, starts[block], result.inputOffsets, ends[block],
                      options.cancellation);
        },
        options.cancellation);
    if (options.cancellation && options.cancellation->cancelled())
      return cancelled();
    if (!filled)
      return fallback("cursor-range");
    for (size_t block = 0; block + 1 < blocks; ++block)
      if (ends[block] != starts[block + 1])
        return error(FailureClass::Internal, "layout.scan-invariant",
                     "block end differs from exact prefix", Phase::Layout);
    result.endOffset = ends.back();
    result.metrics.fillNanos = elapsed(start);
    result.metrics.eligible = result.metrics.scanned = run.items.size();
    result.metrics.blocks = blocks;
    result.metrics.scratchBytes =
        tree.size() * sizeof(AlignTransform) + (starts.size() + ends.size()) * sizeof(uint64_t);
    return result;
  } catch (const std::bad_alloc &) {
    return fallback("scratch-allocation");
  } catch (const std::length_error &) {
    return fallback("scratch-size");
  }
}
} // namespace nvld::algorithms
