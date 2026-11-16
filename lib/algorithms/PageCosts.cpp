#include "nvld/algorithms/PageCosts.h"
namespace nvld::algorithms {
namespace {
constexpr WideUInt maximum = ~WideUInt{0};
Failure overflow() {
  return fail("NOVA-L-PROFILE", "startup objective exceeds 128-bit range", FailureClass::Input,
              Phase::Order);
}
Result<WideUInt> multiply(WideUInt a, WideUInt b) {
  if (a && b > maximum / a)
    return overflow();
  return a * b;
}
Result<WideUInt> add(WideUInt a, WideUInt b) {
  if (b > maximum - a)
    return overflow();
  return a + b;
}
} // namespace
Result<PageObjective> pageObjective(const std::vector<PhasePageCount> &phases, uint64_t growth,
                                    uint64_t lambda, uint64_t mu) {
  PageObjective result;
  for (const auto &phase : phases) {
    if (!phase.weight)
      return fail("NOVA-L-PROFILE", "startup phase weight must be positive", FailureClass::Input,
                  Phase::Order);
    WideUInt pages = WideUInt(phase.code) + phase.readonly,
             excess = pages > phase.budget ? pages - phase.budget : 0;
    auto weighted = multiply(pages, phase.weight), square = multiply(excess, excess);
    if (!weighted)
      return weighted.error();
    if (!square)
      return square.error();
    auto penalty = multiply(square.value(), phase.weight);
    if (!penalty)
      return penalty.error();
    auto total = add(result.weightedPages, weighted.value());
    if (!total)
      return total.error();
    result.weightedPages = total.value();
    total = add(result.weightedExcessSquared, penalty.value());
    if (!total)
      return total.error();
    result.weightedExcessSquared = total.value();
  }
  auto penalty = multiply(result.weightedExcessSquared, lambda),
       growthPenalty = multiply(growth, mu);
  if (!penalty)
    return penalty.error();
  if (!growthPenalty)
    return growthPenalty.error();
  auto total = add(result.weightedPages, penalty.value());
  if (!total)
    return total.error();
  total = add(total.value(), growthPenalty.value());
  if (!total)
    return total.error();
  result.objective = total.value();
  return result;
}
} // namespace nvld::algorithms
