#pragma once
#include "nvld/driver/Request.h"
namespace nvld {
struct CompilerInput {
  std::filesystem::path path;
  InputRole role = InputRole::Application;
};
struct CompilerLink {
  std::filesystem::path sdk, output;
  std::string rootPackage, requestId = "compiler-link";
  std::vector<CompilerInput> inputs;
  // These are ordinary schema 1 optimization fields, validated by the same parser.
  Json optimizations = Json::Object{};
};
// Construct the existing request protocol from explicit paths and current bytes.
// No search paths, implicit SDK, native-role inference, or alternate linker.
Result<Json> compilerLinkRequest(const CompilerLink &options);
} // namespace nvld
