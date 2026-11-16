#include "nvld/algorithms/StartupOrder.h"
#include <algorithm>
namespace nvld::algorithms {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-PROFILE", message, FailureClass::Input, Phase::Order);
}
constexpr WideUInt maximum = ~WideUInt{0};
Result<WideUInt> multiply(WideUInt a, WideUInt b) {
  if (a && b > maximum / a)
    return bad("startup objective exceeds 128-bit range");
  return a * b;
}
Result<WideUInt> add(WideUInt a, WideUInt b) {
  if (b > maximum - a)
    return bad("startup objective exceeds 128-bit range");
  return a + b;
}
uint64_t unionSize(std::vector<std::pair<uint64_t, uint64_t>> ranges) {
  std::sort(ranges.begin(), ranges.end());
  uint64_t count = 0, left = 0, right = 0;
  for (auto range : ranges) {
    if (range.first > right) {
      count += right - left;
      left = range.first;
      right = range.second;
    } else
      right = std::max(right, range.second);
  }
  return count + right - left;
}
} // namespace
std::string decimal(WideUInt value) {
  if (!value)
    return "0";
  std::string text;
  while (value) {
    text.push_back(static_cast<char>('0' + value % 10));
    value /= 10;
  }
  std::reverse(text.begin(), text.end());
  return text;
}
Result<uint64_t> measureImageSize(const ResourcePlan &resources, const ImageLayout &image) {
  auto symbols = buildStaticSymbols(resources, image);
  if (!symbols)
    return symbols.error();
  auto advance = [](uint64_t &cursor, uint64_t alignment, uint64_t size) -> Result<void> {
    auto start = alignUp(cursor, alignment);
    if (!start)
      return start.error();
    auto end = checkedAdd(start.value(), size);
    if (!end)
      return end.error();
    cursor = end.value();
    return {};
  };
  uint64_t cursor = image.loadFileEnd;
  size_t count = resources.sections.size() + 4;
  auto done = advance(cursor, 8, symbols.value().entries.size());
  if (!done)
    return done.error();
  done = advance(cursor, 1, symbols.value().strings.size());
  if (!done)
    return done.error();
  bool extended = !symbols.value().extendedIndices.empty();
  if (extended) {
    ++count;
    done = advance(cursor, 4, symbols.value().extendedIndices.size());
    if (!done)
      return done.error();
  }
  uint64_t names = 1;
  for (const auto &section : resources.sections) {
    auto size = checkedAdd(names, section.name.size() + 1);
    if (!size)
      return size.error();
    names = size.value();
  }
  names += sizeof(".symtab") + sizeof(".strtab") + sizeof(".shstrtab") +
           (extended ? sizeof(".symtab_shndx") : 0);
  done = advance(cursor, 1, names);
  if (!done)
    return done.error();
  auto headers = checkedMultiply(count, 64);
  if (!headers)
    return headers.error();
  done = advance(cursor, 8, headers.value());
  if (!done)
    return done.error();
  return cursor;
}
Result<StartupCost> scoreStartup(const StartupProfile &profile, const ImageLayout &image,
                                 uint64_t baselineFileSize, uint64_t currentFileSize,
                                 const StartupOptions &options) {
  StartupCost cost;
  cost.growth = currentFileSize > baselineFileSize ? currentFileSize - baselineFileSize : 0;
  for (const auto &phase : profile.phases) {
    std::vector<std::pair<uint64_t, uint64_t>> code, readonly;
    for (const auto &access : phase.accesses) {
      if (!access.length)
        continue;
      auto mapped = image.addresses.mapInput(access.section, {access.offset});
      if (!mapped)
        return mapped.error();
      auto last = checkedAdd(mapped.value().address.value, access.length - 1);
      if (!last)
        return bad("profile address range overflows");
      auto range =
          std::make_pair(mapped.value().address.value / pageSize, last.value() / pageSize + 1);
      (access.code ? code : readonly).push_back(range);
    }
    auto c = unionSize(std::move(code)), r = unionSize(std::move(readonly));
    cost.phasePages.emplace_back(c, r);
    WideUInt pages = WideUInt(c) + r, excess = pages > phase.budget ? pages - phase.budget : 0;
    auto weighted = multiply(pages, phase.weight), square = multiply(excess, excess);
    if (!weighted)
      return weighted.error();
    if (!square)
      return square.error();
    auto penalty = multiply(square.value(), phase.weight);
    if (!penalty)
      return penalty.error();
    auto total = add(cost.weightedPages, weighted.value());
    if (!total)
      return total.error();
    cost.weightedPages = total.value();
    total = add(cost.weightedExcessSquared, penalty.value());
    if (!total)
      return total.error();
    cost.weightedExcessSquared = total.value();
  }
  auto penalty = multiply(cost.weightedExcessSquared, options.lambda),
       growth = multiply(cost.growth, options.mu);
  if (!penalty)
    return penalty.error();
  if (!growth)
    return growth.error();
  auto total = add(cost.weightedPages, penalty.value());
  if (!total)
    return total.error();
  total = add(total.value(), growth.value());
  if (!total)
    return total.error();
  cost.objective = total.value();
  return cost;
}
} // namespace nvld::algorithms
