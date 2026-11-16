#include "nvld/support/Json.h"
#include <unordered_set>
namespace nvld {
namespace {
class Equality {
  const JsonLimits &limits_;
  size_t nodes_ = 0;
  Failure resource() const {
    return fail("NOVA-L-RESOURCE", "JSON comparison limit exceeded", FailureClass::Resource);
  }
  Result<void> unique(const Json::Object &object) {
    if (object.size() > limits_.maxNodes - nodes_)
      return resource();
    std::unordered_set<std::string_view> names;
    for (size_t i = 0; i < object.size(); ++i) {
      if (object[i].first.size() > limits_.maxString)
        return resource();
      if (object.size() > 32) {
        if (!names.insert(object[i].first).second)
          return fail("NOVA-L-JSON", "duplicate key during JSON comparison");
      } else
        for (size_t j = 0; j < i; ++j)
          if (object[i].first == object[j].first)
            return fail("NOVA-L-JSON", "duplicate key during JSON comparison");
    }
    return {};
  }

public:
  explicit Equality(const JsonLimits &limits) : limits_(limits) {}
  Result<bool> compare(const Json &a, const Json &b, size_t depth = 0) {
    if (depth > limits_.maxDepth || ++nodes_ > limits_.maxNodes)
      return resource();
    if (a.isNull())
      return b.isNull();
    if (a.isBool())
      return b.isBool() && a.boolean() == b.boolean();
    if (a.isInteger())
      return b.isInteger() && a.integer() == b.integer();
    if (a.isString()) {
      if (a.string().size() > limits_.maxString ||
          (b.isString() && b.string().size() > limits_.maxString))
        return resource();
      return b.isString() && a.string() == b.string();
    }
    if (a.isArray()) {
      if (!b.isArray() || a.array().size() != b.array().size())
        return false;
      for (size_t i = 0; i < a.array().size(); ++i) {
        auto same = compare(a.array()[i], b.array()[i], depth + 1);
        if (!same || !same.value())
          return same;
      }
      return true;
    }
    if (!b.isObject() || a.object().size() != b.object().size())
      return false;
    auto valid = unique(a.object());
    if (!valid)
      return valid.error();
    valid = unique(b.object());
    if (!valid)
      return valid.error();
    for (const auto &entry : a.object()) {
      const auto *other = b.get(entry.first);
      if (!other)
        return false;
      auto same = compare(entry.second, *other, depth + 1);
      if (!same || !same.value())
        return same;
    }
    return true;
  }
};
} // namespace
Result<bool> equalJson(const Json &a, const Json &b, JsonLimits limits) {
  return Equality(limits).compare(a, b);
}
} // namespace nvld
