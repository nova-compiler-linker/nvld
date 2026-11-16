#pragma once
#include "nvld/input/Snapshot.h"
namespace nvld {
// Resolves paths at the template location and binds the exact current bytes.
// Returned paths are absolute so writing the descriptor elsewhere is unambiguous.
Result<Json> bindSdkTemplate(const Json &value, const std::filesystem::path &templateDirectory,
                             const std::filesystem::path &output,
                             const InputStore *protectedInputs = nullptr);
struct BoundSdkDescriptor {
  std::filesystem::path path;
  Digest digest;
  uint64_t size = 0;
  PublishOutcome outcome;
};
Result<BoundSdkDescriptor> writeBoundSdk(const std::filesystem::path &templatePath,
                                         const std::filesystem::path &output);
} // namespace nvld
