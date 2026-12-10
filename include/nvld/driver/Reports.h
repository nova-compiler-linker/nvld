#pragma once
#include "nvld/algorithms/StartupOrder.h"
#include "nvld/cache/Store.h"
#include "nvld/input/Preparation.h"
#include <chrono>
namespace nvld {
const char *phaseName(Phase phase);
const char *roleName(InputRole role);
struct PhaseTiming {
  Phase phase;
  uint64_t nanos = 0;
};
class TraceRecorder {
  std::vector<PhaseTiming> timings_;
  bool complete_ = true;

public:
  class Scope {
    TraceRecorder *trace_;
    Phase phase_;
    std::chrono::steady_clock::time_point start_;

  public:
    Scope(TraceRecorder &trace, Phase phase);
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
    ~Scope();
  };
  const std::vector<PhaseTiming> &timings() const { return timings_; }
  bool complete() const { return complete_; }
  Json json() const;
};
struct LinkStatistics {
  uint64_t inputBytes = 0, inputFiles = 0, objects = 0, archiveMembers = 0, keptSections = 0;
  uint64_t outputBytes = 0, symbols = 0, patches = 0, peakRssBytes = 0;
  algorithms::ScanMetrics scan;
  PreparationStatistics preparation;
  ResolutionStatistics resolution;
  std::string cacheStatus = "off", cacheReason;
  uint64_t cacheReads = 0, cacheShapes = 0, cacheSkipped = 0, certificateBytes = 0;
  std::optional<algorithms::StartupOrdering> startup;
  Json json() const;
};
uint64_t peakResidentBytes();
Json targetJson(const TargetDescriptor &target);
Result<Json> buildLinkMap(const ResourcePlan &resources, const ImageLayout &layout,
                          const ImageArtifact &artifact, const InputStore &inputs);
Result<Json> explainSymbol(const std::string &name, const ResourcePlan &resources,
                           const ImageLayout &layout, const InputStore &inputs);
Json successResponse(const std::string &requestId, const PublishedImage &image,
                     const std::vector<Diagnostic> &diagnostics);
Result<void> verifyAuxiliaryPaths(const std::vector<std::filesystem::path> &paths,
                                  const std::filesystem::path &primary, const InputStore &inputs);
Result<PublishOutcome> saveJsonArtifact(const std::filesystem::path &path, const Json &document,
                                        const std::filesystem::path &primary,
                                        const InputStore &inputs, JsonLimits limits = {});
} // namespace nvld
