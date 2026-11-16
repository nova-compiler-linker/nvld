#pragma once
#include "nvld/input/Archive.h"
#include "nvld/input/Elf.h"
#include "nvld/input/Snapshot.h"
#include "nvld/support/TaskExecutor.h"
#include <atomic>
#include <mutex>
namespace nvld {
struct PreparationStatistics {
  uint64_t explicitObjects = 0, archiveIndexes = 0, memberDecodes = 0, memberHits = 0;
};
class PreparedInputs {
  struct File {
    SnapshotId snapshot;
    InputKind kind;
    std::shared_ptr<const elf::ObjectFile> object;
    std::optional<ArchiveIndex> archive;
  };
  const InputStore &store_;
  const InputGraph &graph_;
  std::vector<File> files_;
  std::map<SnapshotId, size_t> bySnapshot_;
  mutable std::mutex mutex_;
  mutable std::map<std::pair<SnapshotId, uint64_t>, std::shared_ptr<const elf::ObjectFile>>
      members_;
  mutable std::atomic<uint64_t> memberDecodes_{0}, memberHits_{0};
  PreparedInputs(const InputStore &store, const InputGraph &graph) : store_(store), graph_(graph) {}
  friend Result<std::unique_ptr<PreparedInputs>> prepareInputs(const InputStore &,
                                                               const InputGraph &,
                                                               const TaskExecutor &,
                                                               const CancellationToken *);

public:
  Result<const ArchiveIndex *> archive(InputOccurrenceId occurrence) const;
  Result<std::shared_ptr<const elf::ObjectFile>> object(InputOccurrenceId occurrence,
                                                        std::optional<uint32_t> member = {}) const;
  PreparationStatistics statistics() const;
};
Result<std::unique_ptr<PreparedInputs>>
prepareInputs(const InputStore &store, const InputGraph &graph, const TaskExecutor &executor,
              const CancellationToken *cancellation = nullptr);
} // namespace nvld
