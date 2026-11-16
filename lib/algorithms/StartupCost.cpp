#include "nvld/algorithms/PageCosts.h"
#include "nvld/algorithms/StartupOrder.h"
#include <algorithm>
namespace nvld::algorithms {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-PROFILE", message, FailureClass::Input, Phase::Order);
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
  std::vector<PhasePageCount> counts;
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
    counts.push_back({c, r, phase.weight, phase.budget});
  }
  auto objective = pageObjective(counts, cost.growth, options.lambda, options.mu);
  if (!objective)
    return objective.error();
  cost.objective = objective.value().objective;
  cost.weightedPages = objective.value().weightedPages;
  cost.weightedExcessSquared = objective.value().weightedExcessSquared;
  return cost;
}
} // namespace nvld::algorithms
