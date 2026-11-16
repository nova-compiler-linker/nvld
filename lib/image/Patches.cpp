#include "nvld/image/Patches.h"
#include "nvld/support/Checked.h"
#include <algorithm>
namespace nvld {
namespace {
Failure ownership(const std::string &message) {
  return fail("NOVA-L-WRITE-OWNERSHIP", message, FailureClass::Input, Phase::Fixup);
}
Failure state() {
  return fail("NOVA-L-PLAN-STATE", "write plan queried in the wrong state", FailureClass::Internal,
              Phase::Write);
}
} // namespace
Result<void> PatchPlan::add(Patch patch) {
  if (frozen_)
    return state();
  if (patch.bytes.empty() || !containsRange(fileSize_, patch.offset.value, patch.bytes.size()) ||
      patch.owner.empty())
    return ownership("patch has invalid extent or no owner").withOrigin(patch.origin);
  patches_.push_back(std::move(patch));
  return {};
}
Result<void> PatchPlan::freeze() {
  if (frozen_)
    return state();
  std::stable_sort(patches_.begin(), patches_.end(),
                   [](const auto &a, const auto &b) { return a.offset.value < b.offset.value; });
  uint64_t end = 0;
  std::string previous;
  for (const auto &patch : patches_) {
    if (patch.offset.value < end)
      return ownership("patch owned by " + patch.owner + " overlaps " + previous)
          .withOrigin(patch.origin);
    end = patch.offset.value + patch.bytes.size();
    previous = patch.owner;
  }
  frozen_ = true;
  return {};
}
Result<void> PatchPlan::apply(std::vector<uint8_t> &image) const {
  if (!frozen_ || image.size() != fileSize_)
    return state();
  for (const auto &patch : patches_)
    std::copy(patch.bytes.begin(), patch.bytes.end(),
              image.begin() + static_cast<ptrdiff_t>(patch.offset.value));
  return {};
}
Result<void> ExtentPlan::add(WriteExtent extent) {
  if (frozen_)
    return state();
  if (!containsRange(fileSize_, extent.offset.value, extent.size) || extent.owner.empty() ||
      (extent.kind != ExtentKind::Fill && extent.source.size() != extent.size))
    return ownership("write extent has invalid bounds or no owner");
  if (extent.size)
    extents_.push_back(std::move(extent));
  return {};
}
Result<void> ExtentPlan::freeze() {
  if (frozen_)
    return state();
  std::stable_sort(extents_.begin(), extents_.end(),
                   [](const auto &a, const auto &b) { return a.offset.value < b.offset.value; });
  uint64_t end = 0;
  for (const auto &extent : extents_) {
    if (extent.offset.value != end)
      return ownership(extent.offset.value < end ? "write extents overlap"
                                                 : "unowned output bytes");
    end += extent.size;
  }
  if (end != fileSize_)
    return ownership("unowned output tail");
  frozen_ = true;
  return {};
}
Result<void> ExtentPlan::materialize(std::vector<uint8_t> &image) const {
  if (!frozen_ || image.size() != fileSize_)
    return state();
  for (const auto &extent : extents_) {
    auto out = image.begin() + static_cast<ptrdiff_t>(extent.offset.value);
    if (extent.kind == ExtentKind::Fill)
      std::fill_n(out, static_cast<size_t>(extent.size), extent.fill);
    else
      std::copy_n(extent.source.data(), static_cast<size_t>(extent.size), out);
  }
  return {};
}
} // namespace nvld
