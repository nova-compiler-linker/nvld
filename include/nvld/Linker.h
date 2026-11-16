#pragma once
#include "nvld/driver/Reports.h"
namespace nvld {
struct LinkOptions {
  unsigned threads = 0;
  InputProvider *inputs = nullptr;
  OutputProvider *outputs = nullptr;
  uint64_t inputBudget = uint64_t{8} << 30, outputBudget = uint64_t{8} << 30;
  const CancellationToken *cancellation = nullptr;
  std::optional<std::filesystem::path> mapPath, tracePath;
  std::vector<std::string> explain;
};
struct LinkResult {
  std::optional<std::string> requestId;
  std::optional<PublishedImage> primary;
  std::optional<Failure> failure;
  std::vector<Diagnostic> diagnostics;
  LinkStatistics statistics;
  Json trace;
  bool ok() const { return primary.has_value() && !failure; }
  int exitCode() const { return failure ? static_cast<int>(failure->category) : 0; }
  Json response() const;
};
LinkResult link(const std::filesystem::path &requestPath, const LinkOptions &options = {});
LinkResult linkLoaded(LoadedRequest request, const LinkOptions &options = {});
Json capabilities();
std::string producerBuild();
} // namespace nvld
