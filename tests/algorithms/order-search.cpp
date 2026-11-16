#include "../Test.h"
#include "nvld/algorithms/OrderSearch.h"
using namespace nvld;
using namespace nvld::algorithms;
void run() {
  SearchProblem problem;
  problem.initial = {{0, {0, 1, 2, 3, 4}}};
  problem.domains = {{0, 1, 4}};
  for (uint32_t i = 0; i < 5; ++i)
    problem.items[i] = {i == 3, 0, 1};
  problem.candidateBudget = 100;
  size_t calls = 0;
  OrderEvaluator evaluate =
      [&](const SearchOrder &order) -> Result<std::optional<OrderEvaluation>> {
    ++calls;
    OrderEvaluation result;
    for (size_t i = 0; i < order.at(0).size(); ++i) {
      auto id = order.at(0)[i];
      result.addresses[id] = i * 4096;
      if (id == 3)
        result.cost.objective = result.cost.weightedPages = i;
    }
    return std::optional<OrderEvaluation>{result};
  };
  auto result = searchOrders(problem, evaluate);
  CHECK(result && result.value().improved);
  CHECK(result.value().order.at(0) == std::vector<uint32_t>({0, 3, 1, 2, 4}));
  CHECK(result.value().evaluated == calls && calls <= problem.candidateBudget);
  auto again = searchOrders(problem, evaluate);
  CHECK(again && again.value().order == result.value().order);
  problem.candidateBudget = 1;
  result = searchOrders(problem, evaluate);
  CHECK(result && result.value().evaluated == 1 && !result.value().improved);
  problem.candidateBudget = 100;
  problem.seeds = {{{0, {0, 2, 3, 1, 4}}}}; // Cold items 1 and 2 cannot exchange.
  calls = 0;
  CHECK(!searchOrders(problem, evaluate) && calls == 0);
  problem.seeds = {{{0, {3, 1, 2, 0, 4}}}}; // Cannot cross the fixed prefix.
  CHECK(!searchOrders(problem, evaluate));
  problem.seeds.clear();
  problem.domains.push_back({0, 3, 5});
  CHECK(!searchOrders(problem, evaluate));
  problem.domains.pop_back();
  problem.items.erase(1);
  CHECK(!searchOrders(problem, evaluate));
  problem.items[1] = {};
  CancellationToken cancel;
  cancel.cancel();
  calls = 0;
  result = searchOrders(problem, evaluate, &cancel);
  CHECK(!result && result.error().category == FailureClass::Resource && calls == 0);
  result = searchOrders(problem, [](const SearchOrder &) -> Result<std::optional<OrderEvaluation>> {
    return std::optional<OrderEvaluation>{OrderEvaluation{}};
  });
  CHECK(!result && result.error().category == FailureClass::Internal);
  result = searchOrders(problem, [](const SearchOrder &) -> Result<std::optional<OrderEvaluation>> {
    return std::optional<OrderEvaluation>{};
  });
  CHECK(!result);
  result = searchOrders(problem, [](const SearchOrder &) -> Result<std::optional<OrderEvaluation>> {
    return fail("TEST-EVALUATOR", "fatal evaluation failure");
  });
  CHECK(!result && result.error().diagnostics[0].code == "TEST-EVALUATOR");
  calls = 0;
  result = searchOrders(problem,
                        [&](const SearchOrder &order) -> Result<std::optional<OrderEvaluation>> {
                          if (order != problem.initial)
                            return std::optional<OrderEvaluation>{};
                          return evaluate(order);
                        });
  CHECK(result && result.value().rejected > 0 && result.value().order == problem.initial);
}
int main() {
  try {
    run();
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
