#pragma once
#include "nvld/image/Patches.h"
#include "nvld/image/SymbolValues.h"
namespace nvld {
Result<PatchPlan> planFixups(const ResourcePlan &resources, const ImageLayout &image,
                             uint64_t fileSize);
} // namespace nvld
