#pragma once
#include "nvld/algorithms/Wide.h"
#include "nvld/support/Result.h"
namespace nvld::algorithms {
struct PhasePageCount {
  uint64_t code = 0, readonly = 0, weight = 1, budget = 0;
};
struct PageObjective {
  WideUInt objective = 0, weightedPages = 0, weightedExcessSquared = 0;
};
Result<PageObjective> pageObjective(const std::vector<PhasePageCount> &phases,
                                    uint64_t positiveFileGrowth, uint64_t lambda, uint64_t mu);
} // namespace nvld::algorithms
