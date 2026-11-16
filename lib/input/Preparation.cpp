#include "nvld/input/Preparation.h"
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-PREPARATION", message, FailureClass::Internal, Phase::Prepare);
}
Failure origin(Failure error, const std::filesystem::path &path) {
  for (auto &d : error.diagnostics) {
    d.origin.path = path.string();
    d.phase = Phase::Prepare;
  }
  return error;
}
} // namespace
Result<std::unique_ptr<PreparedInputs>> prepareInputs(const InputStore &store,
                                                      const InputGraph &graph,
                                                      const TaskExecutor &executor,
                                                      const CancellationToken *cancellation) {
  auto result = std::unique_ptr<PreparedInputs>(new PreparedInputs(store, graph));
  for (size_t i = 0; i < graph.occurrences.size(); ++i) {
    const auto &o = graph.occurrences[i];
    if (o.id.index != i || o.snapshot.index >= store.size())
      return bad("invalid preparation occurrence");
    auto found = result->bySnapshot_.find(o.snapshot);
    if (found != result->bySnapshot_.end()) {
      if (result->files_[found->second].kind != o.kind)
        return fail("NOVA-L-LINK-REQUEST",
                    "one physical input has conflicting object/archive kinds",
                    FailureClass::Request, Phase::Prepare);
      continue;
    }
    result->bySnapshot_[o.snapshot] = result->files_.size();
    result->files_.push_back({o.snapshot, o.kind, {}, {}});
  }
  auto prepared = executor.parallelFor(
      result->files_.size(),
      [&](size_t index) -> Result<void> {
        auto &file = result->files_[index];
        const auto &snapshot = store.get(file.snapshot).contents;
        if (file.kind == InputKind::Object) {
          auto object = elf::readObject(Bytes(snapshot.bytes));
          if (!object)
            return origin(object.error(), snapshot.path);
          file.object = std::make_shared<const elf::ObjectFile>(std::move(object.value()));
        } else {
          auto archive = readArchive(Bytes(snapshot.bytes));
          if (!archive)
            return origin(archive.error(), snapshot.path);
          file.archive = std::move(archive.value());
        }
        return {};
      },
      cancellation);
  if (!prepared)
    return prepared.error();
  return result;
}
Result<const ArchiveIndex *> PreparedInputs::archive(InputOccurrenceId occurrence) const {
  if (occurrence.index >= graph_.occurrences.size())
    return bad("archive occurrence out of bounds");
  const auto &input = graph_.occurrences[occurrence.index];
  auto found = bySnapshot_.find(input.snapshot);
  if (input.kind != InputKind::Archive || found == bySnapshot_.end() ||
      !files_[found->second].archive)
    return bad("archive was not prepared");
  return &*files_[found->second].archive;
}
Result<std::shared_ptr<const elf::ObjectFile>>
PreparedInputs::object(InputOccurrenceId occurrence, std::optional<uint32_t> member) const {
  if (occurrence.index >= graph_.occurrences.size())
    return bad("object occurrence out of bounds");
  const auto &input = graph_.occurrences[occurrence.index];
  if (!member) {
    auto found = bySnapshot_.find(input.snapshot);
    if (input.kind != InputKind::Object || found == bySnapshot_.end() ||
        !files_[found->second].object)
      return bad("object was not prepared");
    return files_[found->second].object;
  }
  auto index = archive(occurrence);
  if (!index)
    return index.error();
  if (*member >= index.value()->members.size())
    return bad("member index out of bounds");
  auto key = std::make_pair(input.snapshot, index.value()->members[*member].headerOffset);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = members_.find(key);
    if (found != members_.end()) {
      memberHits_.fetch_add(1, std::memory_order_relaxed);
      return found->second;
    }
  }
  auto bytes = index.value()->memberData(*member);
  if (!bytes)
    return bytes.error();
  auto parsed = elf::readObject(bytes.value());
  if (!parsed) {
    auto error = origin(parsed.error(), store_.get(input.snapshot).contents.path);
    for (auto &d : error.diagnostics)
      d.origin.path += "(" + index.value()->members[*member].name + ")";
    return error;
  }
  auto object = std::make_shared<const elf::ObjectFile>(std::move(parsed.value()));
  std::lock_guard<std::mutex> lock(mutex_);
  auto inserted = members_.emplace(key, std::move(object));
  if (inserted.second)
    memberDecodes_.fetch_add(1, std::memory_order_relaxed);
  else
    memberHits_.fetch_add(1, std::memory_order_relaxed);
  return inserted.first->second;
}
PreparationStatistics PreparedInputs::statistics() const {
  PreparationStatistics stats;
  for (const auto &file : files_)
    if (file.kind == InputKind::Object)
      ++stats.explicitObjects;
    else
      ++stats.archiveIndexes;
  stats.memberDecodes = memberDecodes_.load(std::memory_order_relaxed);
  stats.memberHits = memberHits_.load(std::memory_order_relaxed);
  return stats;
}
} // namespace nvld
