#include "nvld-lld/AlignAdapter.h"
#include <charconv>
#include <cstdlib>
#include <set>
namespace nvld::lld_adapter {
namespace {
Result<size_t> number(std::string_view text, size_t fallback) {
  if (text.empty())
    return fallback;
  uint64_t value = 0;
  auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value > SIZE_MAX)
    return fail("NVLD-N1-CONFIG", "invalid scan resource parameter", FailureClass::Request);
  return static_cast<size_t>(value);
}
std::string_view env(const char *name) {
  auto value = std::getenv(name);
  return value ? std::string_view(value) : std::string_view{};
}
} // namespace
Result<Settings> parseSettings(std::string_view mode, std::string_view block,
                               std::string_view minimum, std::string_view trace) {
  Settings settings;
  settings.scan.mode = algorithms::ScanOptions::Mode::Off;
  if (mode == "on")
    settings.scan.mode = algorithms::ScanOptions::Mode::On;
  else if (mode == "auto")
    settings.scan.mode = algorithms::ScanOptions::Mode::Auto;
  else if (!mode.empty() && mode != "off")
    return fail("NVLD-N1-CONFIG", "scan mode must be off, on or auto", FailureClass::Request);
  auto b = number(block, 4096), n = number(minimum, 16384);
  if (!b)
    return b.error();
  if (!n)
    return n.error();
  if (!b.value() || b.value() > (size_t{1} << 20))
    return fail("NVLD-N1-CONFIG", "block size must be in [1,1048576]", FailureClass::Request);
  if (!trace.empty() && trace != "0" && trace != "1")
    return fail("NVLD-N1-CONFIG", "trace must be zero or one", FailureClass::Request);
  settings.scan.blockSize = b.value();
  settings.scan.minSections = n.value();
  settings.trace = trace == "1";
  return settings;
}
Result<Settings> environmentSettings() {
  return parseSettings(env("NVLD_LLD_N1"), env("NVLD_LLD_N1_BLOCK"), env("NVLD_LLD_N1_MIN"),
                       env("NVLD_LLD_N1_TRACE"));
}
Outcome assignRun(const std::vector<Input> &inputs, uint64_t outputAddress, uint64_t startDot,
                  const Settings &settings, unsigned threads) {
  Outcome outcome;
  outcome.startDot = outcome.endDot = startDot;
  if (settings.scan.mode == algorithms::ScanOptions::Mode::Off) {
    outcome.reason = "off";
    return outcome;
  }
  if (inputs.empty()) {
    outcome.reason = "empty";
    return outcome;
  }
  outcome.metrics.eligible = inputs.size();
  if (settings.scan.mode == algorithms::ScanOptions::Mode::Auto &&
      inputs.size() < settings.scan.minSections) {
    outcome.reason = "threshold";
    return outcome;
  }
  if (startDot < outputAddress || inputs.size() >= UINT32_MAX) {
    outcome.reason = "coordinate";
    return outcome;
  }
  try {
    algorithms::LayoutRun run;
    run.initialOffset = startDot;
    std::set<uint64_t *> owners;
    for (size_t i = 0; i < inputs.size(); ++i) {
      const auto &input = inputs[i];
      if (!input.outSecOff || !owners.insert(input.outSecOff).second) {
        outcome.reason = "field-ownership";
        return outcome;
      }
      run.items.push_back({{static_cast<uint32_t>(i)}, input.alignment, input.size});
    }
    auto placement = algorithms::scanRun(run, settings.scan, TaskExecutor(threads));
    if (!placement) {
      outcome.reason = "range-or-resource";
      return outcome;
    }
    for (auto offset : placement.value().inputOffsets)
      if (offset < outputAddress) {
        outcome.reason = "coordinate";
        return outcome;
      }
    // All checks finish before the first LLD field changes.
    for (size_t i = 0; i < inputs.size(); ++i)
      *inputs[i].outSecOff = placement.value().inputOffsets[i] - outputAddress;
    outcome.applied = true;
    outcome.endDot = placement.value().endOffset;
    outcome.metrics = std::move(placement.value().metrics);
    return outcome;
  } catch (const std::bad_alloc &) {
    outcome.reason = "resource";
    return outcome;
  }
}
std::string traceLine(const Outcome &outcome) {
  return "NVLD_N1 {\"applied\":" + std::string(outcome.applied ? "true" : "false") +
         ",\"start-dot\":\"" + std::to_string(outcome.startDot) + "\",\"end-dot\":\"" +
         std::to_string(outcome.endDot) +
         "\",\"eligible\":" + std::to_string(outcome.metrics.eligible) +
         ",\"scanned\":" + std::to_string(outcome.metrics.scanned) +
         ",\"fallback\":" + std::to_string(outcome.metrics.fallback) +
         ",\"blocks\":" + std::to_string(outcome.metrics.blocks) + ",\"reason\":\"" +
         outcome.reason + "\"}";
}
} // namespace nvld::lld_adapter
