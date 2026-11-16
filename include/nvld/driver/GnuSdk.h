#pragma once
#include "nvld/driver/SdkBind.h"
namespace nvld {
struct StaticArchiveScript {
  bool grouped = false;
  std::vector<std::string> paths;
};
// SDK preparation only: the production linker still never interprets GNU scripts.
Result<StaticArchiveScript> parseStaticArchiveScript(std::string_view text);
struct ImportedSdk {
  Json descriptor;
  Json sources;
};
// A descriptor template plus an explicit sysroot. Absolute script paths are
// rooted under sysroot, relative paths under their script; no host library search.
Result<ImportedSdk> importGnuSdk(const Json &sdkTemplate, const std::filesystem::path &sysroot,
                                 const std::filesystem::path &output,
                                 const InputStore *protectedInputs = nullptr);
Result<BoundSdkDescriptor> writeImportedGnuSdk(const std::filesystem::path &templatePath,
                                               const std::filesystem::path &sysroot,
                                               const std::filesystem::path &output);
} // namespace nvld
