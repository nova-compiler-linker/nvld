#pragma once
#include "nvld/support/Result.h"
#include <string_view>
namespace nvld {
struct SemVer {
  uint64_t major = 0, minor = 0, patch = 0;
  std::vector<std::string> prerelease;
  std::vector<std::string> build;
  std::string text() const;
};
Result<SemVer> parseSemVer(std::string_view text);
int compare(const SemVer &a, const SemVer &b);
} // namespace nvld
