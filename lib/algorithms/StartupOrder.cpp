#include "nvld/algorithms/StartupOrder.h"
#include <algorithm>
namespace nvld::algorithms {
namespace {
SearchOrder encode(const ChunkOrder &order) {
  SearchOrder result;
  for (const auto &entry : order)
    for (auto id : entry.second)
      result[entry.first.index].push_back(id.index);
  return result;
}
ChunkOrder decode(const SearchOrder &order) {
  ChunkOrder result;
  for (const auto &entry : order) {
    auto &items = result[{entry.first}];
    for (auto id : entry.second)
      items.push_back({id});
  }
  return result;
}
} // namespace
Result<StartupOrdering> orderStartup(const ResourcePlan &resources, const StartupProfile &profile,
                                     const StartupOptions &options, const TaskExecutor &executor,
                                     const CancellationToken *cancellation) {
  SearchProblem problem;
  problem.candidateBudget = options.candidateBudget;
  problem.pageSize = pageSize;
  std::vector<SearchDomain> ro, rx;
  for (const auto &section : resources.sections) {
    auto &order = problem.initial[section.id.index];
    for (auto id : section.chunks) {
      order.push_back(id.index);
      problem.items[id.index] = {};
    }
    size_t begin = 0;
    while (begin < section.chunks.size()) {
      if (!resources.chunk(section.chunks[begin]).orderable) {
        ++begin;
        continue;
      }
      size_t end = begin + 1;
      while (end < section.chunks.size() && resources.chunk(section.chunks[end]).orderable)
        ++end;
      if (end - begin > 1)
        (section.segment == SegmentClass::Executable ? rx : ro)
            .push_back({section.id.index, begin, end});
      begin = end;
    }
  }
  for (size_t i = 0; i < std::max(ro.size(), rx.size()); ++i) {
    if (i < ro.size())
      problem.domains.push_back(ro[i]);
    if (i < rx.size())
      problem.domains.push_back(rx[i]);
  }
  for (size_t p = 0; p < profile.phases.size(); ++p)
    for (const auto &access : profile.phases[p].accesses) {
      auto found = resources.inputs.find(access.section);
      if (found == resources.inputs.end() || found->second.size() != 1)
        continue;
      auto id = found->second[0];
      if (!resources.chunk(id).orderable)
        continue;
      auto &item = problem.items.at(id.index);
      if (!item.hot)
        item.firstPhase = p;
      item.hot = true;
      item.heat += profile.phases[p].weight;
    }
  for (const auto &seed : profile.seeds) {
    auto order = problem.initial;
    for (auto &entry : encode(seed.order))
      order[entry.first] = std::move(entry.second);
    problem.seeds.push_back(std::move(order));
  }
  // A deterministic hot-first seed: keep cold items in their original relative order,
  // but put the hot items of each contiguous domain first, ordered by phase and heat.
  // The search only accepts it when it lowers the objective, so it cannot hurt.
  {
    SearchOrder hotFirst = problem.initial;
    for (const auto &domain : problem.domains) {
      auto &order = hotFirst[domain.output];
      const auto &base = problem.initial.at(domain.output);
      std::vector<uint32_t> hot, cold;
      for (size_t i = domain.begin; i < domain.end; ++i)
        (problem.items.at(base[i]).hot ? hot : cold).push_back(base[i]);
      std::stable_sort(hot.begin(), hot.end(), [&](uint32_t a, uint32_t b) {
        const auto &ia = problem.items.at(a), &ib = problem.items.at(b);
        if (ia.firstPhase != ib.firstPhase)
          return ia.firstPhase < ib.firstPhase;
        if (ia.heat != ib.heat)
          return ia.heat > ib.heat;
        return a < b;
      });
      std::vector<uint32_t> merged;
      merged.reserve(hot.size() + cold.size());
      merged.insert(merged.end(), hot.begin(), hot.end());
      merged.insert(merged.end(), cold.begin(), cold.end());
      for (size_t i = domain.begin; i < domain.end; ++i)
        order[i] = merged[i - domain.begin];
    }
    problem.seeds.push_back(std::move(hotFirst));
  }
  ScanOptions sequential;
  sequential.mode = ScanOptions::Mode::Off;
  sequential.cancellation = cancellation;
  std::optional<uint64_t> baselineSize;
  auto search = searchOrders(
      problem,
      [&](const SearchOrder &order) -> Result<std::optional<OrderEvaluation>> {
        auto layout = layoutImage(resources, sequential, executor, decode(order));
        if (!layout) {
          if (layout.error().category == FailureClass::Internal ||
              layout.error().category == FailureClass::Resource)
            return layout.error();
          return std::optional<OrderEvaluation>{};
        }
        auto size = measureImageSize(resources, layout.value());
        if (!size)
          return size.error();
        if (!baselineSize)
          baselineSize = size.value();
        if (size.value() > *baselineSize && size.value() - *baselineSize > options.maxGrowthBytes)
          return std::optional<OrderEvaluation>{};
        auto patches = planFixups(resources, layout.value(), size.value());
        if (!patches) {
          if (patches.error().category == FailureClass::Internal ||
              patches.error().category == FailureClass::Resource)
            return patches.error();
          return std::optional<OrderEvaluation>{};
        }
        auto cost = scoreStartup(profile, layout.value(), *baselineSize, size.value(), options);
        if (!cost)
          return cost.error();
        OrderEvaluation result;
        result.cost = std::move(cost.value());
        for (const auto &chunk : resources.chunks)
          result.addresses.emplace(chunk.id.index, layout.value().chunk(chunk.id).address.value);
        return std::optional<OrderEvaluation>{std::move(result)};
      },
      cancellation);
  if (!search)
    return search.error();
  StartupOrdering result;
  result.order = decode(search.value().order);
  result.baseline = std::move(search.value().baseline);
  result.independent = std::move(search.value().independent);
  result.final = std::move(search.value().final);
  result.evaluated = search.value().evaluated;
  result.rejected = search.value().rejected;
  result.accepted = search.value().accepted;
  result.improved = search.value().improved;
  return result;
}
} // namespace nvld::algorithms
