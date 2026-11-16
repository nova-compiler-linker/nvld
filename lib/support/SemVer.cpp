#include "nvld/support/SemVer.h"
#include <algorithm>
#include <limits>
#include <tuple>
namespace nvld {
namespace {
bool digits(std::string_view s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}
Result<uint64_t> component(std::string_view text) {
  if (!digits(text) || (text.size() > 1 && text[0] == '0'))
    return fail("NOVA-L-VERSION", "invalid numeric version component");
  uint64_t result = 0;
  for (char c : text) {
    unsigned d = static_cast<unsigned>(c - '0');
    if (result > (UINT64_MAX - d) / 10)
      return fail("NOVA-L-VERSION", "version component overflow");
    result = result * 10 + d;
  }
  return result;
}
Result<std::vector<std::string>> identifiers(std::string_view text, bool release) {
  std::vector<std::string> result;
  for (size_t start = 0;;) {
    size_t end = text.find('.', start);
    if (end == std::string_view::npos)
      end = text.size();
    auto part = text.substr(start, end - start);
    if (part.empty())
      return fail("NOVA-L-VERSION", "empty version identifier");
    for (char c : part)
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-'))
        return fail("NOVA-L-VERSION", "invalid version identifier");
    if (release && digits(part) && part.size() > 1 && part[0] == '0')
      return fail("NOVA-L-VERSION", "leading zero in prerelease identifier");
    result.emplace_back(part);
    if (end == text.size())
      break;
    start = end + 1;
  }
  return result;
}
} // namespace
Result<SemVer> parseSemVer(std::string_view text) {
  SemVer result;
  size_t plus = text.find('+');
  if (plus != std::string_view::npos) {
    auto r = identifiers(text.substr(plus + 1), false);
    if (!r)
      return r.error();
    result.build = std::move(r.value());
    text = text.substr(0, plus);
  }
  size_t dash = text.find('-');
  if (dash != std::string_view::npos) {
    auto r = identifiers(text.substr(dash + 1), true);
    if (!r)
      return r.error();
    result.prerelease = std::move(r.value());
    text = text.substr(0, dash);
  }
  size_t dot1 = text.find('.'),
         dot2 = dot1 == std::string_view::npos ? dot1 : text.find('.', dot1 + 1);
  if (dot1 == std::string_view::npos || dot2 == std::string_view::npos ||
      text.find('.', dot2 + 1) != std::string_view::npos)
    return fail("NOVA-L-VERSION", "version requires major.minor.patch");
  auto a = component(text.substr(0, dot1));
  if (!a)
    return a.error();
  auto b = component(text.substr(dot1 + 1, dot2 - dot1 - 1));
  if (!b)
    return b.error();
  auto c = component(text.substr(dot2 + 1));
  if (!c)
    return c.error();
  result.major = a.value();
  result.minor = b.value();
  result.patch = c.value();
  return result;
}
int compare(const SemVer &a, const SemVer &b) {
  auto x = std::tie(a.major, a.minor, a.patch), y = std::tie(b.major, b.minor, b.patch);
  if (x < y)
    return -1;
  if (y < x)
    return 1;
  if (a.prerelease.empty() || b.prerelease.empty())
    return a.prerelease.empty() ? (b.prerelease.empty() ? 0 : 1) : -1;
  for (size_t i = 0; i < std::min(a.prerelease.size(), b.prerelease.size()); ++i) {
    const auto &p = a.prerelease[i], &q = b.prerelease[i];
    if (p == q)
      continue;
    bool pn = digits(p), qn = digits(q);
    if (pn != qn)
      return pn ? -1 : 1;
    if (pn && p.size() != q.size())
      return p.size() < q.size() ? -1 : 1;
    return p < q ? -1 : 1;
  }
  return a.prerelease.size() == b.prerelease.size()
             ? 0
             : (a.prerelease.size() < b.prerelease.size() ? -1 : 1);
}
std::string SemVer::text() const {
  std::string result =
      std::to_string(major) + '.' + std::to_string(minor) + '.' + std::to_string(patch);
  auto add = [&](const std::vector<std::string> &parts, char prefix) {
    if (parts.empty())
      return;
    result += prefix;
    bool first = true;
    for (const auto &p : parts) {
      if (!first)
        result += '.';
      first = false;
      result += p;
    }
  };
  add(prerelease, '-');
  add(build, '+');
  return result;
}
} // namespace nvld
