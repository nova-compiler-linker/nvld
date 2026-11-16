#pragma once
#include "nvld/algorithms/Wide.h"
#include "nvld/support/TaskExecutor.h"
#include <functional>
#include <map>
#include <optional>
#include <vector>
namespace nvld::algorithms {
// Adapter-local integer identities; no object format or virtual addresses are persisted.
using SearchOrder = std::map<uint32_t, std::vector<uint32_t>>;
struct SearchDomain {
  uint32_t output = 0;
  size_t begin = 0, end = 0;
};
struct SearchItem {
  bool hot = false;
  size_t firstPhase = 0;
  WideUInt heat = 0;
};
struct OrderCost {
  WideUInt objective = 0, weightedPages = 0, weightedExcessSquared = 0;
  uint64_t growth = 0;
  std::vector<std::pair<uint64_t, uint64_t>> phasePages;
};
struct OrderEvaluation {
  OrderCost cost;
  std::map<uint32_t, uint64_t> addresses;
};
struct SearchProblem {
  SearchOrder initial;
  std::vector<SearchDomain> domains;
  std::map<uint32_t, SearchItem> items;
  std::vector<SearchOrder> seeds;
  uint64_t pageSize = 4096, candidateBudget = 4096;
};
struct OrderSearchResult {
  SearchOrder order;
  OrderCost baseline, independent, final;
  uint64_t evaluated = 0, rejected = 0, accepted = 0;
  bool improved = false;
};
// nullopt means a legal proposal cannot be laid out (e.g. a relocation is out of range).
// An error stops the search. Evaluations must describe this exact order, without side effects.
using OrderEvaluator = std::function<Result<std::optional<OrderEvaluation>>(const SearchOrder &)>;
Result<OrderSearchResult> searchOrders(const SearchProblem &problem, const OrderEvaluator &evaluate,
                                       const CancellationToken *cancellation = nullptr);
} // namespace nvld::algorithms
