#include "nvld/algorithms/OrderSearch.h"
#include <algorithm>
#include <set>
namespace nvld::algorithms {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-STARTUP-ORDER", message, FailureClass::Input, Phase::Order);
}
struct Trial {
  SearchOrder order;
  OrderEvaluation evaluation;
};
class Search {
  const SearchProblem &problem_;
  const OrderEvaluator &evaluate_;
  const CancellationToken *cancellation_;
  OrderSearchResult report_;
  std::optional<Failure> error_;
  bool hot(uint32_t id) const { return problem_.items.at(id).hot; }
  bool coldOrder(const SearchDomain &domain, const std::vector<uint32_t> &order) const {
    std::vector<uint32_t> original, current;
    const auto &base = problem_.initial.at(domain.output);
    for (size_t i = domain.begin; i < domain.end; ++i) {
      if (!hot(base[i]))
        original.push_back(base[i]);
      if (!hot(order[i]))
        current.push_back(order[i]);
    }
    return original == current;
  }
  Result<bool> validateOrder(const SearchOrder &order) const {
    if (order.size() != problem_.initial.size())
      return bad("order output set differs from baseline");
    for (const auto &entry : problem_.initial) {
      auto found = order.find(entry.first);
      if (found == order.end() || found->second.size() != entry.second.size())
        return bad("order output size differs from baseline");
      std::vector<bool> movable(entry.second.size(), false);
      for (const auto &domain : problem_.domains) {
        if (domain.output != entry.first)
          continue;
        std::set<uint32_t> expected, actual;
        for (size_t i = domain.begin; i < domain.end; ++i) {
          expected.insert(entry.second[i]);
          actual.insert(found->second[i]);
          movable[i] = true;
        }
        if (expected != actual || !coldOrder(domain, found->second))
          return bad("order crosses a domain or changes cold-item order");
      }
      for (size_t i = 0; i < entry.second.size(); ++i)
        if (!movable[i] && found->second[i] != entry.second[i])
          return bad("order moves a fixed item");
    }
    return true;
  }
  Result<bool> validateProblem() const {
    if (!problem_.candidateBudget || !problem_.pageSize ||
        (problem_.pageSize & (problem_.pageSize - 1)))
      return bad("invalid search budget or page size");
    if (!evaluate_)
      return bad("missing layout evaluator");
    std::set<uint32_t> seen;
    for (const auto &entry : problem_.initial)
      for (auto item : entry.second)
        if (!seen.insert(item).second || !problem_.items.count(item))
          return bad("duplicate item identity or missing item metadata");
    std::set<std::pair<uint32_t, size_t>> positions;
    for (const auto &domain : problem_.domains) {
      auto found = problem_.initial.find(domain.output);
      if (found == problem_.initial.end() || domain.begin >= domain.end ||
          domain.end > found->second.size())
        return bad("invalid order domain range");
      for (size_t i = domain.begin; i < domain.end; ++i)
        if (!positions.emplace(domain.output, i).second)
          return bad("overlapping order domains");
    }
    for (const auto &seed : problem_.seeds) {
      auto valid = validateOrder(seed);
      if (!valid)
        return valid.error();
    }
    return true;
  }
  Result<std::optional<Trial>> trial(SearchOrder order) {
    if (cancellation_ && cancellation_->cancelled())
      return fail("NOVA-L-CANCELLED", "startup search cancelled", FailureClass::Resource,
                  Phase::Order);
    ++report_.evaluated;
    auto result = evaluate_(order);
    if (!result)
      return result.error();
    if (!result.value()) {
      ++report_.rejected;
      return std::optional<Trial>{};
    }
    for (const auto &domain : problem_.domains)
      for (size_t i = domain.begin; i < domain.end; ++i)
        if (!result.value()->addresses.count(order.at(domain.output)[i]))
          return fail("NOVA-L-STARTUP-ORDER", "layout evaluator omitted a domain item",
                      FailureClass::Internal, Phase::Order);
    return std::optional<Trial>{Trial{std::move(order), std::move(*result.value())}};
  }
  WideUInt objective(const Trial &trial, bool independent) const {
    return independent ? trial.evaluation.cost.weightedPages : trial.evaluation.cost.objective;
  }
  Result<Trial> improve(Trial current, uint64_t limit, bool independent) {
    while (report_.evaluated < limit) {
      std::optional<Trial> best;
      for (const auto &domain : problem_.domains) {
        const auto &order = current.order.at(domain.output);
        auto consider = [&](std::vector<uint32_t> candidate) -> bool {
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
            if (!hot(order[i]) && !hot(order[j]))
              continue;
            auto candidate = order;
            std::swap(candidate[i], candidate[j]);
            if (!consider(std::move(candidate)))
              break;
          }
        for (size_t i = domain.begin; i < domain.end && report_.evaluated < limit && !error_; ++i) {
          if (!hot(order[i]))
            continue;
          size_t first = i > 64 ? std::max(domain.begin, i - 64) : domain.begin,
                 last = std::min(domain.end, i + 65);
          for (size_t j = first; j < last && report_.evaluated < limit && !error_; ++j) {
            bool boundary = j == domain.begin || j + 1 == domain.end ||
                            current.evaluation.addresses.at(order[j]) / problem_.pageSize !=
                                current.evaluation.addresses.at(order[j - 1]) / problem_.pageSize;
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
          auto page = current.evaluation.addresses.at(order[begin]) / problem_.pageSize;
          size_t end = begin + 1;
          while (end < domain.end && end - begin < 64 &&
                 current.evaluation.addresses.at(order[end]) / problem_.pageSize <= page + 1)
            ++end;
          auto candidate = order;
          std::stable_sort(candidate.begin() + static_cast<ptrdiff_t>(begin),
                           candidate.begin() + static_cast<ptrdiff_t>(end), [&](auto a, auto b) {
                             bool ha = hot(a) != 0, hb = hot(b) != 0;
                             if (ha != hb)
                               return ha;
                             if (!ha)
                               return false;
                             if (problem_.items.at(a).firstPhase != problem_.items.at(b).firstPhase)
                               return problem_.items.at(a).firstPhase <
                                      problem_.items.at(b).firstPhase;
                             if (problem_.items.at(a).heat != problem_.items.at(b).heat)
                               return problem_.items.at(a).heat > problem_.items.at(b).heat;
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
  Search(const SearchProblem &problem, const OrderEvaluator &evaluate,
         const CancellationToken *cancellation)
      : problem_(problem), evaluate_(evaluate), cancellation_(cancellation) {}
  Result<OrderSearchResult> run() {
    auto valid = validateProblem();
    if (!valid)
      return valid.error();
    auto base = trial(problem_.initial);
    if (!base)
      return base.error();
    if (!base.value())
      return bad("baseline fails image constraints");
    Trial baseline = std::move(*base.value());
    report_.baseline = baseline.evaluation.cost;
    std::vector<Trial> seeds;
    for (const auto &seed : problem_.seeds) {
      if (report_.evaluated >= problem_.candidateBudget)
        break;
      auto value = trial(seed);
      if (!value)
        return value.error();
      if (value.value())
        seeds.push_back(std::move(*value.value()));
    }
    auto independent = improve(
        baseline, report_.evaluated + (problem_.candidateBudget - report_.evaluated) / 2, true);
    if (!independent)
      return independent.error();
    report_.independent = independent.value().evaluation.cost;
    Trial best = std::move(baseline);
    if (independent.value().evaluation.cost.objective < best.evaluation.cost.objective)
      best = std::move(independent.value());
    for (auto &seed : seeds)
      if (seed.evaluation.cost.objective < best.evaluation.cost.objective)
        best = std::move(seed);
    auto final = improve(std::move(best), problem_.candidateBudget, false);
    if (!final)
      return final.error();
    report_.order = std::move(final.value().order);
    report_.final = std::move(final.value().evaluation.cost);
    report_.improved = report_.final.objective < report_.baseline.objective;
    return std::move(report_);
  }
};
} // namespace
Result<OrderSearchResult> searchOrders(const SearchProblem &problem, const OrderEvaluator &evaluate,
                                       const CancellationToken *cancellation) {
  return Search(problem, evaluate, cancellation).run();
}
} // namespace nvld::algorithms
