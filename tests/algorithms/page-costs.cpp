#include "../Test.h"
#include "nvld/algorithms/PageCosts.h"
using namespace nvld;
using namespace nvld::algorithms;
void run() {
  auto cost = pageObjective({{2, 2, 1, 3}, {1, 1, 2, 3}}, 0, 1, 0);
  CHECK(cost);
  CHECK(cost.value().weightedPages == 8 && cost.value().weightedExcessSquared == 1 &&
        cost.value().objective == 9);
  cost = pageObjective({{2, 2, 1, 3}}, 7, 2, 3);
  CHECK(cost && cost.value().objective == 27);
  auto separate = pageObjective({{2, 2, 1, 3}}, 0, 1, 0);
  auto reduced = pageObjective({{1, 2, 1, 3}}, 0, 1, 0);
  CHECK(separate && reduced);
  CHECK(separate.value().objective - reduced.value().objective == 2);
  auto under = pageObjective({{1, 1, 1, 3}}, 0, 1, 0);
  CHECK(under && reduced.value().objective - under.value().objective == 1);
  CHECK(!pageObjective({{1, 1, 0, 0}}, 0, 1, 0));
  CHECK(!pageObjective({{UINT64_MAX, UINT64_MAX, UINT64_MAX, 0}}, 0, UINT64_MAX, UINT64_MAX));
  auto exact = pageObjective({{UINT64_MAX, 0, 1, UINT64_MAX}}, UINT64_MAX, 0, 1);
  CHECK(exact);
  CHECK(exact.value().objective == WideUInt(UINT64_MAX) * 2);
  CHECK(decimal(exact.value().objective) == "36893488147419103230");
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
