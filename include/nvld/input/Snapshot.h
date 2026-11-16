#pragma once
#include "nvld/driver/Request.h"
#include "nvld/support/Ids.h"
#include "nvld/support/Io.h"
#include <map>
#include <memory>
namespace nvld {
struct Snapshot {
  SnapshotId id;
  FileContents contents;
};
class InputStore {
  std::vector<std::unique_ptr<Snapshot>> snapshots_;
  std::map<std::pair<uint64_t, uint64_t>, SnapshotId> identities_;
  uint64_t totalBytes_ = 0, budget_;
  InputProvider *provider_;

public:
  explicit InputStore(uint64_t budget = uint64_t(8) << 30, InputProvider *provider = nullptr)
      : budget_(budget), provider_(provider) {}
  InputStore(InputStore &&) = default;
  InputStore &operator=(InputStore &&) = default;
  Result<SnapshotId> adopt(FileContents file, const std::optional<Digest> &expected = {});
  Result<SnapshotId> load(const FileSpec &file);
  const Snapshot &get(SnapshotId id) const { return *snapshots_.at(id.index); }
  size_t size() const { return snapshots_.size(); }
  uint64_t totalBytes() const { return totalBytes_; }
  Result<void> protectOutput(const std::filesystem::path &path) const;
};
struct InputOccurrence {
  InputOccurrenceId id;
  SnapshotId snapshot;
  InputKind kind = InputKind::Object;
  InputRole role = InputRole::Native;
};
struct InputNode {
  bool group = false;
  std::vector<InputOccurrenceId> occurrences;
};
struct InputGraph {
  std::vector<InputOccurrence> occurrences;
  std::vector<InputNode> nodes;
  SnapshotId sdk;
  std::optional<SnapshotId> profile;
};
struct SnapshottedInputs {
  InputStore store;
  InputGraph graph;
};
Result<SnapshottedInputs> snapshotInputs(const LoadedRequest &request,
                                         uint64_t budget = uint64_t(8) << 30,
                                         InputProvider *provider = nullptr);
} // namespace nvld
