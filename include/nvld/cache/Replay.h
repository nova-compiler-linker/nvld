#pragma once
#include "nvld/cache/Certificate.h"
namespace nvld::cache {
struct ReplayAttempt {
  std::optional<ResolvedLink> link;
  std::string reason;
  uint64_t checkedReads = 0, shapeObjects = 0, skippedSelections = 0;
};
// A miss is expected control flow; current input errors are diagnosed by full resolution.
ReplayAttempt validateAndReplay(const Certificate &certificate, const InputStore &store,
                                const InputGraph &graph, const ResolutionOptions &options,
                                const Json &environment, const std::string &producerBuild,
                                PreparedInputs *prepared = nullptr);
ReplayAttempt replayFast(const Json &summary, const InputStore &store, const InputGraph &graph,
                         const ResolutionOptions &options, const Json &environment,
                         const std::string &producerBuild, PreparedInputs *prepared = nullptr);
} // namespace nvld::cache
