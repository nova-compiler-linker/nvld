#pragma once
#include "nvld/support/File.h"
#include "nvld/support/Json.h"
#include "nvld/support/SemVer.h"
namespace nvld {
class InputProvider;
inline constexpr const char *novaAbi = "nvc-nova-2.0-elf-v1";
inline constexpr const char *runtimeFamily = "nova-runtime-v1";
inline constexpr const char *targetTriple = "x86_64-unknown-linux-gnu";
enum class InputRole { Application, Package, Native, Crt };
enum class InputKind { Object, Archive };
struct RuntimeRequirement {
  std::string family;
  SemVer minimum;
};
struct TargetDescriptor {
  std::string profile, os, arch, environment, abi;
  std::vector<std::string> cpuFeatures;
  SemVer minimumOs, minimumLibc;
  RuntimeRequirement runtime;
};
struct FileSpec {
  std::filesystem::path path;
  Digest digest;
  InputKind kind = InputKind::Object;
  InputRole role = InputRole::Native;
};
enum class ScanMode { Off, On, Auto };
enum class CacheMode { Off, ReadOnly, ReadWrite, Refresh };
struct OptimizationOptions {
  ScanMode scan = ScanMode::Auto;
  uint32_t blockSize = 4096, minSections = 16384;
  CacheMode cache = CacheMode::Off;
  std::filesystem::path cacheDirectory;
  std::optional<FileSpec> profile;
  uint32_t candidateBudget = 4096;
  uint64_t lambda = 1, mu = 0, maxGrowthBytes = 65536;
};
struct NormalizedRequest {
  std::string requestId, abi, rootPackage;
  std::filesystem::path baseDirectory, output;
  TargetDescriptor target;
  RuntimeRequirement runtime;
  std::vector<FileSpec> inputs;
  FileSpec sdk;
  OptimizationOptions optimizations;
};
struct ArchiveGroupSpec {
  bool grouped = false;
  std::vector<FileSpec> archives;
};
struct BoundaryRecipe {
  std::string name, section;
  bool end = false;
};
struct SdkRecipe {
  TargetDescriptor target;
  SemVer runtimeVersion;
  std::vector<FileSpec> before, after;
  std::vector<ArchiveGroupSpec> libraries;
  std::vector<BoundaryRecipe> boundaries;
  Json provides;
};
struct LoadedRequest {
  NormalizedRequest request;
  SdkRecipe sdk;
  FileContents sdkSnapshot;
  std::optional<FileContents> requestSnapshot;
};
Result<RuntimeRequirement> parseRuntime(const Json &value);
Result<TargetDescriptor> parseTarget(const Json &value);
Result<NormalizedRequest> normalizeRequest(const Json &value);
Result<SdkRecipe> parseSdk(const Json &value, const std::filesystem::path &directory);
Result<void> validateSdk(const NormalizedRequest &request, const SdkRecipe &sdk);
Result<LoadedRequest> loadRequestJson(const Json &value, InputProvider *provider = nullptr);
Result<LoadedRequest> loadRequest(const std::filesystem::path &path);
Json diagnosticJson(const Diagnostic &diagnostic);
Json failureResponse(const Failure &failure, const std::optional<std::string> &requestId);
} // namespace nvld
