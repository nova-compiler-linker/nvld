#include "nvld/resolve/Reason.h"
#include <algorithm>
namespace nvld {
Result<ReasonId> ReasonGraph::append(Reason reason) {
  if (reason.parent.valid() && reason.parent.index >= nodes_.size())
    return fail("NOVA-L-INTERNAL", "reason parent is not an earlier event", FailureClass::Internal,
                Phase::Resolve);
  auto index = checkedIndex(nodes_.size());
  if (!index)
    return index.error();
  ReasonId id{index.value()};
  nodes_.push_back(std::move(reason));
  return id;
}
Result<std::vector<ReasonId>> ReasonGraph::chain(ReasonId end, size_t maxDepth) const {
  std::vector<ReasonId> result;
  while (end.valid()) {
    if (end.index >= nodes_.size())
      return fail("NOVA-L-INTERNAL", "unknown reason id", FailureClass::Internal, Phase::Resolve);
    if (result.size() >= maxDepth)
      return fail("NOVA-L-RESOURCE", "explanation depth limit", FailureClass::Resource,
                  Phase::Resolve);
    result.push_back(end);
    end = nodes_[end.index].parent;
  }
  std::reverse(result.begin(), result.end());
  return result;
}
} // namespace nvld
