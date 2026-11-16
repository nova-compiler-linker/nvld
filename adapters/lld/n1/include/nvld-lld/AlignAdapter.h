#pragma once
#include "nvld/algorithms/AlignScan.h"
#include <string_view>
namespace nvld::lld_adapter {
struct Settings {
  algorithms::ScanOptions scan;
  bool trace = false;
};
struct Input {
  uint64_t alignment = 1, size = 0;
  uint64_t *outSecOff = nullptr;
};
struct Outcome {
  bool applied = false;
  uint64_t startDot = 0, endDot = 0;
  algorithms::ScanMetrics metrics;
  std::string reason;
};
Result<Settings> parseSettings(std::string_view mode, std::string_view block,
                               std::string_view minimum, std::string_view trace);
Result<Settings> environmentSettings();
Outcome assignRun(const std::vector<Input> &inputs, uint64_t outputAddress, uint64_t startDot,
                  const Settings &settings, unsigned threads);
std::string traceLine(const Outcome &outcome);
} // namespace nvld::lld_adapter
