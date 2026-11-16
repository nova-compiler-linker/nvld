#pragma once
#include "nvld/image/AddressMap.h"
#include "nvld/support/Bytes.h"
namespace nvld {
struct Patch {
  FileOffset offset;
  std::vector<uint8_t> bytes;
  std::string owner;
  Origin origin;
};
// Every field has one owner, including transform windows and synthetic fields.
class PatchPlan {
  uint64_t fileSize_;
  bool frozen_ = false;
  std::vector<Patch> patches_;

public:
  explicit PatchPlan(uint64_t fileSize) : fileSize_(fileSize) {}
  Result<void> add(Patch patch);
  Result<void> freeze();
  Result<void> apply(std::vector<uint8_t> &image) const;
  const std::vector<Patch> &patches() const { return patches_; }
};
enum class ExtentKind { Copy, Generated, Fill };
struct WriteExtent {
  FileOffset offset;
  uint64_t size = 0;
  ExtentKind kind = ExtentKind::Fill;
  Bytes source;
  uint8_t fill = 0;
  std::string owner;
};
class ExtentPlan {
  uint64_t fileSize_;
  bool frozen_ = false;
  std::vector<WriteExtent> extents_;

public:
  explicit ExtentPlan(uint64_t fileSize) : fileSize_(fileSize) {}
  Result<void> add(WriteExtent extent);
  Result<void> freeze();
  Result<void> materialize(std::vector<uint8_t> &image) const;
  const std::vector<WriteExtent> &extents() const { return extents_; }
};
} // namespace nvld
