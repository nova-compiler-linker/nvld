#pragma once
#include "nvld/driver/Reports.h"
namespace nvld {
struct ProfileImportStatistics {
  uint64_t samples = 0, mappedSamples = 0, unmappedSamples = 0, mappedBytes = 0, unmappedBytes = 0;
  uint64_t outputIntervals = 0, orderableSamples = 0;
  Json json() const;
};
struct ImportedProfile {
  Json profile;
  ProfileImportStatistics statistics;
};
Result<ImportedProfile> importStartupSamples(const Json &linkMap, const Json &samples);
} // namespace nvld
