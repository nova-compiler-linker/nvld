#include "nvld/algorithms/StartupOrder.h"
#include <algorithm>
#include <functional>
#include <set>
namespace nvld::algorithms {
namespace {
struct Domain {
  OutputSectionId output;
  size_t begin = 0, end = 0;
};
struct Trial {
  ChunkOrder order;
  ImageLayout layout;
  StartupCost cost;
};
Failure bad(const std::string &message) {
  return fail("NOVA-L-STARTUP-ORDER", message, FailureClass::Input, Phase::Order);
}
class Search {
  const ResourcePlan &resources_;
  const StartupProfile &profile_;
  const StartupOptions &options_;
  const TaskExecutor &executor_;
  const CancellationToken *cancellation_;
  StartupOrdering report_;
  uint64_t baselineSize_ = 0;
  std::vector<Domain> domains_;
  std::set<ChunkId> hot_;
  std::map<ChunkId, WideUInt> heat_;
  std::map<ChunkId, size_t> firstPhase_;
  ScanOptions sequential_;
  std::optional<Failure> error_;
  ChunkOrder initialOrder() const {
    ChunkOrder result;
    for (const auto &s : resources_.sections)
      result[s.id] = s.chunks;
    return result;
  }
  void domains() {
    for (size_t p = 0; p < profile_.phases.size(); ++p)
      for (const auto &access : profile_.phases[p].accesses) {
        auto found = resources_.inputs.find(access.section);
        if (found == resources_.inputs.end() || found->second.size() != 1)
          continue;
        auto id = found->second[0];
        if (!resources_.chunk(id).orderable)
          continue;
        hot_.insert(id);
        heat_[id] += profile_.phases[p].weight;
        if (!firstPhase_.count(id))
          firstPhase_[id] = p;
      }
    std::vector<Domain> ro, rx;
    for (const auto &s : resources_.sections) {
      size_t begin = 0;
      while (begin < s.chunks.size()) {
        if (!resources_.chunk(s.chunks[begin]).orderable) {
          ++begin;
          continue;
        }
        size_t end = begin + 1;
        while (end < s.chunks.size() && resources_.chunk(s.chunks[end]).orderable)
          ++end;
        if (end - begin > 1)
          (s.segment == SegmentClass::Executable ? rx : ro).push_back({s.id, begin, end});
        begin = end;
      }
    }
    for (size_t i = 0; i < std::max(ro.size(), rx.size()); ++i) {
      if (i < ro.size())
        domains_.push_back(ro[i]);
      if (i < rx.size())
        domains_.push_back(rx[i]);
    }
  }
  bool coldOrder(const Domain &domain, const std::vector<ChunkId> &order) const {
    std::vector<ChunkId> original, current;
    const auto &base = resources_.section(domain.output).chunks;
    for (size_t i = domain.begin; i < domain.end; ++i) {
      if (!hot_.count(base[i]))
        original.push_back(base[i]);
      if (!hot_.count(order[i]))
        current.push_back(order[i]);
    }
    return original == current;
  }
  Result<std::optional<Trial>> trial(ChunkOrder order) {
    if (cancellation_ && cancellation_->cancelled())
      return fail("NOVA-L-CANCELLED", "startup search cancelled", FailureClass::Resource,
                  Phase::Order);
    ++report_.evaluated;
    auto layout = layoutImage(resources_, sequential_, executor_, order);
    if (!layout) {
      if (layout.error().category == FailureClass::Internal)
        return layout.error();
      ++report_.rejected;
      return std::optional<Trial>{};
    }
    auto size = measureImageSize(resources_, layout.value());
    if (!size) {
      ++report_.rejected;
      return std::optional<Trial>{};
    }
    if (size.value() > baselineSize_ && size.value() - baselineSize_ > options_.maxGrowthBytes) {
      ++report_.rejected;
      return std::optional<Trial>{};
    }
    // This is the same expression/range planner used by final output. No bytes are written.
    auto patches = planFixups(resources_, layout.value(), size.value());
    if (!patches) {
      if (patches.error().category == FailureClass::Internal)
        return patches.error();
      ++report_.rejected;
      return std::optional<Trial>{};
    }
    auto cost = scoreStartup(profile_, layout.value(), baselineSize_, size.value(), options_);
    if (!cost)
      return cost.error();
    return std::optional<Trial>{
        Trial{std::move(order), std::move(layout.value()), std::move(cost.value())}};
  }
  WideUInt objective(const Trial &trial, bool independent) const {
    return independent ? trial.cost.weightedPages : trial.cost.objective;
  }
  Result<Trial> improve(Trial current, uint64_t limit, bool independent) {
    while (report_.evaluated < limit) {
      std::optional<Trial> best;
      for (const auto &domain : domains_) {
        const auto &order = current.order.at(domain.output);
        auto consider = [&](std::vector<ChunkId> candidate) -> bool {
          if (report_.evaluated >= limit || error_)
            return false;
          if (candidate == order || !coldOrder(domain, candidate))
            return true;
          auto proposal = current.order;
          proposal[domain.output] = std::move(candidate);
          auto evaluated = trial(std::move(proposal));
          if (!evaluated) {
            error_ = evaluated.error();
            return false;
          }
          if (evaluated.value() &&
              objective(*evaluated.value(), independent) < objective(current, independent) &&
              (!best || objective(*evaluated.value(), independent) < objective(*best, independent)))
            best = std::move(*evaluated.value());
          return report_.evaluated < limit;
        };
        // Deterministic bounded swaps, followed by moves near existing page boundaries.
        for (size_t i = domain.begin; i < domain.end && report_.evaluated < limit && !error_; ++i)
          for (size_t j = i + 1;
               j < domain.end && j - i <= 64 && report_.evaluated < limit && !error_; ++j) {
            if (!hot_.count(order[i]) && !hot_.count(order[j]))
              continue;
            auto candidate = order;
            std::swap(candidate[i], candidate[j]);
            if (!consider(std::move(candidate)))
              break;
          }
        for (size_t i = domain.begin; i < domain.end && report_.evaluated < limit && !error_; ++i) {
          if (!hot_.count(order[i]))
            continue;
          size_t first = i > 64 ? std::max(domain.begin, i - 64) : domain.begin,
                 last = std::min(domain.end, i + 65);
          for (size_t j = first; j < last && report_.evaluated < limit && !error_; ++j) {
            bool boundary = j == domain.begin || j + 1 == domain.end ||
                            current.layout.chunk(order[j]).address.value / pageSize !=
                                current.layout.chunk(order[j - 1]).address.value / pageSize;
            if (!boundary || i == j)
              continue;
            auto candidate = order;
            auto chunk = candidate[i];
            candidate.erase(candidate.begin() + static_cast<ptrdiff_t>(i));
            candidate.insert(candidate.begin() + static_cast<ptrdiff_t>(j), chunk);
            if (!consider(std::move(candidate)))
              break;
          }
        }
        // One-page windows: put common-phase hot items together, preserving cold order.
        for (size_t begin = domain.begin;
             begin < domain.end && report_.evaluated < limit && !error_;) {
          auto page = current.layout.chunk(order[begin]).address.value / pageSize;
          size_t end = begin + 1;
          while (end < domain.end && end - begin < 64 &&
                 current.layout.chunk(order[end]).address.value / pageSize <= page + 1)
            ++end;
          auto candidate = order;
          std::stable_sort(candidate.begin() + static_cast<ptrdiff_t>(begin),
                           candidate.begin() + static_cast<ptrdiff_t>(end), [&](auto a, auto b) {
                             bool ha = hot_.count(a) != 0, hb = hot_.count(b) != 0;
                             if (ha != hb)
                               return ha;
                             if (!ha)
                               return false;
                             if (firstPhase_.at(a) != firstPhase_.at(b))
                               return firstPhase_.at(a) < firstPhase_.at(b);
                             if (heat_.at(a) != heat_.at(b))
                               return heat_.at(a) > heat_.at(b);
                             return a < b;
                           });
          if (!consider(std::move(candidate)))
            break;
          begin = end;
        }
        if (error_ || report_.evaluated >= limit)
          break;
      }
      if (error_)
        return *error_;
      if (!best)
        break;
      current = std::move(*best);
      ++report_.accepted;
    }
    return current;
  }

public:
  Search(const ResourcePlan &resources, const StartupProfile &profile,
         const StartupOptions &options, const TaskExecutor &executor,
         const CancellationToken *cancellation)
      : resources_(resources), profile_(profile), options_(options), executor_(executor),
        cancellation_(cancellation) {
    sequential_.mode = ScanOptions::Mode::Off;
    sequential_.cancellation = cancellation;
  }
  Result<StartupOrdering> run() {
    if (!options_.candidateBudget)
      return bad("candidate budget must be positive");
    domains();
    auto order = initialOrder();
    auto layout = layoutImage(resources_, sequential_, executor_, order);
    if (!layout)
      return layout.error();
    auto size = measureImageSize(resources_, layout.value());
    if (!size)
      return size.error();
    baselineSize_ = size.value();
    auto base = trial(order);
    if (!base)
      return base.error();
    if (!base.value())
      return bad("baseline fails image constraints");
    Trial baseline = std::move(*base.value());
    report_.baseline = baseline.cost;
    // Independent and joint searches share one candidate-evaluation budget.
    std::vector<Trial> seeds;
    for (const auto &seed : profile_.seeds) {
      if (report_.evaluated >= options_.candidateBudget)
        break;
      auto value = trial([&] {
        auto result = order;
        for (const auto &entry : seed.order)
          result[entry.first] = entry.second;
        return result;
      }());
      if (!value)
        return value.error();
      if (value.value())
        seeds.push_back(std::move(*value.value()));
    }
    auto independentLayout = layoutImage(resources_, sequential_, executor_, baseline.order);
    if (!independentLayout)
      return independentLayout.error();
    auto independent =
        improve(Trial{baseline.order, std::move(independentLayout.value()), baseline.cost},
                report_.evaluated + (options_.candidateBudget - report_.evaluated) / 2, true);
    // improve needs the current trial placement for page-boundary proposals.
    if (!independent)
      return independent.error();
    report_.independent = independent.value().cost;
    Trial best = std::move(baseline);
    if (independent.value().cost.objective < best.cost.objective)
      best = std::move(independent.value());
    for (auto &seed : seeds)
      if (seed.cost.objective < best.cost.objective)
        best = std::move(seed);
    auto final = improve(std::move(best), options_.candidateBudget, false);
    if (!final)
      return final.error();
    report_.order = std::move(final.value().order);
    report_.final = final.value().cost;
    report_.improved = report_.final.objective < report_.baseline.objective;
    return std::move(report_);
  }
};
} // namespace
Result<StartupOrdering> orderStartup(const ResourcePlan &resources, const StartupProfile &profile,
                                     const StartupOptions &options, const TaskExecutor &executor,
                                     const CancellationToken *cancellation) {
  return Search(resources, profile, options, executor, cancellation).run();
}
} // namespace nvld::algorithms
