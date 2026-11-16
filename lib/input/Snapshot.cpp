#include "nvld/input/Snapshot.h"
#include <set>
namespace nvld {
Result<SnapshotId> InputStore::adopt(FileContents file, const std::optional<Digest> &expected) {
  if (expected && file.digest != *expected)
    return fail("NOVA-L-DIGEST", "input digest mismatch: " + file.path.string(),
                FailureClass::Input, Phase::Snapshot);
  auto key = std::make_pair(file.identity.device, file.identity.inode);
  auto found = identities_.find(key);
  if (found != identities_.end()) {
    const auto &old = get(found->second).contents;
    if (old.digest != file.digest)
      return fail("NOVA-L-SNAPSHOT", "same physical file changed between input occurrences",
                  FailureClass::Input, Phase::Snapshot);
    return found->second;
  }
  if (totalBytes_ > budget_ || file.bytes.size() > budget_ - totalBytes_)
    return fail("NOVA-L-RESOURCE", "total input snapshot budget exceeded", FailureClass::Resource,
                Phase::Snapshot);
  auto index = checkedIndex(snapshots_.size());
  if (!index)
    return index.error();
  SnapshotId id{index.value()};
  totalBytes_ += file.bytes.size();
  identities_[key] = id;
  snapshots_.push_back(std::make_unique<Snapshot>(Snapshot{id, std::move(file)}));
  return id;
}
Result<SnapshotId> InputStore::load(const FileSpec &file) {
  auto id = inputIdentity(provider_, file.path);
  if (!id)
    return id.error();
  if (id.value()) {
    auto found = identities_.find({id.value()->device, id.value()->inode});
    if (found != identities_.end()) {
      if (get(found->second).contents.digest != file.digest)
        return fail("NOVA-L-DIGEST", "aliases specify different input digests", FailureClass::Input,
                    Phase::Snapshot);
      return found->second;
    }
  }
  auto contents = readInput(provider_, file.path, budget_ - totalBytes_);
  if (!contents)
    return contents.error();
  return adopt(std::move(contents.value()), file.digest);
}
Result<void> InputStore::protectOutput(const std::filesystem::path &path) const {
  auto output = inputIdentity(provider_, path);
  if (!output)
    return output.error();
  if (output.value() && identities_.count({output.value()->device, output.value()->inode}))
    return fail("NOVA-L-LINK-REQUEST", "output aliases a protected input", FailureClass::Request,
                Phase::Request);
  for (const auto &snapshot : snapshots_)
    if (snapshot->contents.path.lexically_normal() == path.lexically_normal())
      return fail("NOVA-L-LINK-REQUEST", "output reuses input path", FailureClass::Request,
                  Phase::Request);
  return {};
}
Result<SnapshottedInputs> snapshotInputs(const LoadedRequest &request, uint64_t budget,
                                         InputProvider *provider) {
  SnapshottedInputs result{InputStore(budget, provider), {}};
  auto sdk = result.store.adopt(request.sdkSnapshot, request.request.sdk.digest);
  if (!sdk)
    return sdk.error();
  result.graph.sdk = sdk.value();
  if (request.requestSnapshot) {
    auto snapshot = result.store.adopt(*request.requestSnapshot);
    if (!snapshot)
      return snapshot.error();
  }
  std::set<uint32_t> explicitObjects;
  auto append = [&](const FileSpec &file) -> Result<InputOccurrenceId> {
    auto snapshot = result.store.load(file);
    if (!snapshot)
      return snapshot.error();
    if (file.kind == InputKind::Object && !explicitObjects.insert(snapshot.value().index).second)
      return fail("NOVA-L-LINK-REQUEST", "duplicate physical object input", FailureClass::Request,
                  Phase::Request);
    auto index = checkedIndex(result.graph.occurrences.size());
    if (!index)
      return index.error();
    InputOccurrenceId id{index.value()};
    result.graph.occurrences.push_back({id, snapshot.value(), file.kind, file.role});
    return id;
  };
  auto ordinary = [&](const FileSpec &file) -> Result<void> {
    auto id = append(file);
    if (!id)
      return id.error();
    result.graph.nodes.push_back({false, {id.value()}});
    return {};
  };
  for (const auto &file : request.sdk.before) {
    auto r = ordinary(file);
    if (!r)
      return r.error();
  }
  for (const auto &file : request.request.inputs) {
    auto r = ordinary(file);
    if (!r)
      return r.error();
  }
  for (const auto &group : request.sdk.libraries) {
    InputNode node;
    node.group = group.grouped;
    for (const auto &file : group.archives) {
      auto id = append(file);
      if (!id)
        return id.error();
      node.occurrences.push_back(id.value());
    }
    result.graph.nodes.push_back(std::move(node));
  }
  for (const auto &file : request.sdk.after) {
    auto r = ordinary(file);
    if (!r)
      return r.error();
  }
  if (request.request.optimizations.profile) {
    auto profile = result.store.load(*request.request.optimizations.profile);
    if (!profile)
      return profile.error();
    result.graph.profile = profile.value();
  }
  auto safe = result.store.protectOutput(request.request.output);
  if (!safe)
    return safe.error();
  return result;
}
} // namespace nvld
