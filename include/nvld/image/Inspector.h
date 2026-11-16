#pragma once
#include "nvld/image/Layout.h"
namespace nvld {
struct InspectedImage {
  uint64_t entry = 0, sectionOffset = 0, sectionNames = 0;
  std::vector<SegmentPlacement> segments;
  std::vector<elf::Section> sections;
};
Result<InspectedImage> inspectImage(Bytes bytes);
Result<void> compareImage(const InspectedImage &actual, const ResourcePlan &resources,
                          const ImageLayout &layout);
} // namespace nvld
