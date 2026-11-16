#pragma once
#include "nvld/driver/Reports.h"
namespace nvld {
struct SdkInspectionOptions {
  unsigned threads = 0;
  uint64_t inputBudget = uint64_t{8} << 30, maxObjects = 1000000;
};
struct SdkInspection {
  Json report;
  uint64_t files = 0, objects = 0, unsupported = 0, selectedUnsupported = 0;
};
Result<SdkInspection> inspectSdk(const SdkRecipe &sdk, const std::optional<Json> &linkMap = {},
                                 const SdkInspectionOptions &options = {});
} // namespace nvld
