#pragma once
#include "nvld/image/Fixups.h"
#include "nvld/image/Inspector.h"
namespace nvld {
struct ImageArtifact {
  std::vector<uint8_t> bytes;
  Digest digest;
  uint64_t symbolCount = 0, patchCount = 0, sectionHeaderOffset = 0;
};
Result<ImageArtifact> buildImage(const ResourcePlan &resources, const ImageLayout &layout,
                                 uint64_t maxBytes = uint64_t{8} << 30);
struct PublishedImage {
  std::filesystem::path path;
  Digest digest;
  uint64_t size = 0;
  PublishOutcome outcome;
};
Result<PublishedImage> publishImage(const ResourcePlan &resources, const ImageLayout &layout,
                                    const ImageArtifact &artifact, const InputStore &inputs,
                                    const std::filesystem::path &output,
                                    OutputProvider *provider = nullptr,
                                    const CancellationToken *cancellation = nullptr);
} // namespace nvld
