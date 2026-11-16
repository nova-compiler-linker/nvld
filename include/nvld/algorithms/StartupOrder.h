#pragma once
#include "nvld/image/Writer.h"
namespace nvld::algorithms {
std::string profileObjectKey(const ResolvedObject &object);
struct StartupAccess {
  SectionRef section;
  uint64_t offset = 0, length = 0;
  bool code = false;
};
struct StartupPhase {
  std::string id;
  uint64_t weight = 1, budget = 0;
  std::vector<StartupAccess> accesses;
};
struct StartupSeed {
  std::string name;
  ChunkOrder order;
};
struct StartupProfile {
  std::vector<StartupPhase> phases;
  std::vector<StartupSeed> seeds;
  uint64_t accesses = 0, filtered = 0, orderable = 0;
};
struct StartupCost {
  WideUInt objective = 0, weightedPages = 0, weightedExcessSquared = 0;
  uint64_t growth = 0;
  std::vector<std::pair<uint64_t, uint64_t>> phasePages;
};
struct StartupOptions {
  uint32_t candidateBudget = 4096;
  uint64_t lambda = 1, mu = 0, maxGrowthBytes = 65536;
};
struct StartupOrdering {
  ChunkOrder order;
  StartupCost baseline, independent, final;
  uint64_t evaluated = 0, rejected = 0, accepted = 0;
  bool improved = false;
};
Result<StartupProfile> parseStartupProfile(const Json &value, const ResourcePlan &resources);
Result<uint64_t> measureImageSize(const ResourcePlan &resources, const ImageLayout &image);
Result<StartupCost> scoreStartup(const StartupProfile &profile, const ImageLayout &image,
                                 uint64_t baselineFileSize, uint64_t currentFileSize,
                                 const StartupOptions &options);
Result<StartupOrdering> orderStartup(const ResourcePlan &resources, const StartupProfile &profile,
                                     const StartupOptions &options, const TaskExecutor &executor,
                                     const CancellationToken *cancellation = nullptr);
std::string decimal(WideUInt value);
} // namespace nvld::algorithms
