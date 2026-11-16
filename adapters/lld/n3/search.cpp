#include "nvld/algorithms/OrderSearch.h"
#include "nvld/algorithms/PageCosts.h"
#include "nvld/support/Json.h"
#include <iostream>
#include <stdexcept>
using namespace nvld;
using namespace nvld::algorithms;
namespace {
template <class T> T unwrap(Result<T> result) {
  if (!result)
    throw std::runtime_error(result.error().diagnostics.at(0).message);
  return std::move(result.value());
}
const Json &field(const Json &value, const char *key) { return *unwrap(required(value, key)); }
const Json::Array &array(const Json &value) {
  if (!value.isArray())
    throw std::runtime_error("expected array");
  return value.array();
}
uint64_t number(const Json &value) {
  if (!value.isInteger() || value.integer() < 0)
    throw std::runtime_error("expected safe unsigned integer");
  return static_cast<uint64_t>(value.integer());
}
uint32_t id(const Json &value) {
  auto n = number(value);
  if (n >= UINT32_MAX)
    throw std::runtime_error("identity exceeds range");
  return static_cast<uint32_t>(n);
}
uint64_t address(const Json &value) {
  if (!value.isString())
    throw std::runtime_error("expected hexadecimal address");
  const auto &s = value.string();
  if (s.size() < 3 || s.size() > 18 || s.substr(0, 2) != "0x")
    throw std::runtime_error("invalid hexadecimal address");
  uint64_t result = 0;
  for (size_t i = 2; i < s.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      throw std::runtime_error("invalid hexadecimal digit");
    result = (result << 4) | static_cast<uint64_t>(c <= '9' ? c - '0' : c - 'a' + 10);
  }
  return result;
}
Json read() {
  std::string line;
  constexpr size_t limit = 4 * 1024 * 1024;
  char c;
  while (std::cin.get(c)) {
    if (c == '\n')
      return unwrap(parseJson(line, {limit, 300000, limit, 32}));
    if (line.size() == limit)
      throw std::runtime_error("search frame exceeds 4 MiB");
    line.push_back(c);
  }
  throw std::runtime_error("search peer closed before a complete frame");
}
void send(const Json &value) {
  std::cout << unwrap(canonicalJson(value)) << '\n' << std::flush;
  if (!std::cout)
    throw std::runtime_error("cannot write search frame");
}
SearchOrder parseOrder(const Json &value) {
  SearchOrder result;
  for (const auto &entry : array(value)) {
    auto key = id(field(entry, "output"));
    if (result.count(key))
      throw std::runtime_error("duplicate output identity");
    auto &items = result[key];
    for (const auto &item : array(field(entry, "items")))
      items.push_back(id(item));
  }
  return result;
}
Json orderJson(const SearchOrder &order) {
  Json::Array outputs;
  for (const auto &entry : order) {
    Json::Array items;
    for (auto value : entry.second)
      items.emplace_back(int64_t(value));
    outputs.emplace_back(
        Json::Object{{"output", int64_t(entry.first)}, {"items", std::move(items)}});
  }
  return outputs;
}
Json costJson(const OrderCost &cost) {
  Json::Array pages;
  for (const auto &phase : cost.phasePages)
    pages.emplace_back(
        Json::Object{{"code", int64_t(phase.first)}, {"readonly", int64_t(phase.second)}});
  return Json::Object{{"objective", decimal(cost.objective)},
                      {"weighted-pages", decimal(cost.weightedPages)},
                      {"weighted-excess-squared", decimal(cost.weightedExcessSquared)},
                      {"growth", int64_t(cost.growth)},
                      {"phases", std::move(pages)}};
}
void run() {
  auto input = read();
  if (number(field(input, "schema")) != 1)
    throw std::runtime_error("unknown search protocol");
  SearchProblem problem;
  problem.initial = parseOrder(field(input, "initial"));
  problem.candidateBudget = number(field(input, "candidate-budget"));
  if (problem.candidateBudget > 1000000)
    throw std::runtime_error("search budget exceeds adapter limit");
  for (const auto &domain : array(field(input, "domains")))
    problem.domains.push_back({id(field(domain, "output")),
                               static_cast<size_t>(number(field(domain, "begin"))),
                               static_cast<size_t>(number(field(domain, "end")))});
  for (const auto &item : array(field(input, "items"))) {
    auto key = id(field(item, "id"));
    if (problem.items.count(key))
      throw std::runtime_error("duplicate item metadata");
    const auto &hot = field(item, "hot");
    if (!hot.isBool())
      throw std::runtime_error("hot must be boolean");
    problem.items[key] = {hot.boolean(), static_cast<size_t>(number(field(item, "first-phase"))),
                          number(field(item, "heat"))};
  }
  for (const auto &seed : array(field(input, "seeds")))
    problem.seeds.push_back(parseOrder(seed));
  uint64_t lambda = number(field(input, "lambda")), mu = number(field(input, "mu"));
  auto report = unwrap(searchOrders(
      problem, [&](const SearchOrder &order) -> Result<std::optional<OrderEvaluation>> {
        send(Json::Object{{"kind", "evaluate"}, {"order", orderJson(order)}});
        auto response = read();
        const auto &valid = field(response, "valid");
        if (!valid.isBool())
          throw std::runtime_error("valid must be boolean");
        if (!valid.boolean())
          return std::optional<OrderEvaluation>{};
        OrderEvaluation result;
        std::vector<PhasePageCount> phases;
        for (const auto &phase : array(field(response, "phases"))) {
          PhasePageCount count{number(field(phase, "code")), number(field(phase, "readonly")),
                               number(field(phase, "weight")), number(field(phase, "budget"))};
          phases.push_back(count);
          result.cost.phasePages.emplace_back(count.code, count.readonly);
        }
        result.cost.growth = number(field(response, "growth"));
        auto objective = pageObjective(phases, result.cost.growth, lambda, mu);
        if (!objective)
          return objective.error();
        result.cost.objective = objective.value().objective;
        result.cost.weightedPages = objective.value().weightedPages;
        result.cost.weightedExcessSquared = objective.value().weightedExcessSquared;
        for (const auto &entry : array(field(response, "addresses")))
          if (!result.addresses.emplace(id(field(entry, "id")), address(field(entry, "address")))
                   .second)
            throw std::runtime_error("duplicate item address");
        return std::optional<OrderEvaluation>{std::move(result)};
      }));
  send(Json::Object{{"kind", "result"},
                    {"schema", int64_t(1)},
                    {"order", orderJson(report.order)},
                    {"baseline", costJson(report.baseline)},
                    {"independent", costJson(report.independent)},
                    {"final", costJson(report.final)},
                    {"evaluated", int64_t(report.evaluated)},
                    {"rejected", int64_t(report.rejected)},
                    {"accepted", int64_t(report.accepted)},
                    {"improved", report.improved}});
}
} // namespace
int main() {
  try {
    run();
    return 0;
  } catch (const std::exception &e) {
    try {
      send(Json::Object{{"kind", "error"}, {"message", e.what()}});
    } catch (...) {
    }
    return 2;
  }
}
