#pragma once
#include "nvld/support/Checked.h"
#include "nvld/support/Ids.h"
namespace nvld {
enum class ReasonKind {
  Input,
  Root,
  Reference,
  ArchiveQuery,
  ArchiveMember,
  Definition,
  GroupDiscard
};
struct Reason {
  ReasonKind kind = ReasonKind::Input;
  ReasonId parent;
  ObjectId object;
  std::optional<uint32_t> section;
  std::optional<uint64_t> offset;
  std::string symbol, detail;
};
class ReasonGraph {
  std::vector<Reason> nodes_;

public:
  Result<ReasonId> append(Reason reason);
  const Reason &get(ReasonId id) const { return nodes_.at(id.index); }
  const std::vector<Reason> &all() const { return nodes_; }
  Result<std::vector<ReasonId>> chain(ReasonId end, size_t maxDepth = 1024) const;
};
} // namespace nvld
