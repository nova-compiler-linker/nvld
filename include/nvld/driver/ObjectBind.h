#pragma once
#include "nvld/support/File.h"
namespace nvld {
struct BoundObjectFile {
  std::filesystem::path path;
  Digest digest{};
  uint64_t size = 0;
  bool alreadyBound = false;
  PublishOutcome outcome;
};
Result<BoundObjectFile> writeBoundObject(const std::filesystem::path &objectPath,
                                         const std::filesystem::path &recordPath,
                                         const std::filesystem::path &outputPath,
                                         uint64_t maxBytes = uint64_t{1} << 32,
                                         bool declarations = false);
} // namespace nvld
