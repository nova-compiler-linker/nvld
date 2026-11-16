#include "nvld/support/Json.h"
#include "nvld/support/Utf8.h"
#include <algorithm>
#include <unordered_set>
namespace nvld {
namespace {
class Serializer {
  JsonLimits limits_;
  size_t nodes_ = 0;
  std::string out_;
  Result<void> string(std::string_view value) {
    if (value.size() > limits_.maxString)
      return fail("NOVA-L-RESOURCE", "JSON string exceeds limit", FailureClass::Resource);
    auto valid = validateUtf8(value);
    if (!valid)
      return valid.error();
    out_ += '"';
    constexpr char hex[] = "0123456789abcdef";
    for (char raw : value) {
      auto c = static_cast<unsigned char>(raw);
      switch (c) {
      case '"':
        out_ += "\\\"";
        break;
      case '\\':
        out_ += "\\\\";
        break;
      case '\b':
        out_ += "\\b";
        break;
      case '\f':
        out_ += "\\f";
        break;
      case '\n':
        out_ += "\\n";
        break;
      case '\r':
        out_ += "\\r";
        break;
      case '\t':
        out_ += "\\t";
        break;
      default:
        if (c < 32) {
          out_ += "\\u00";
          out_ += hex[c >> 4];
          out_ += hex[c & 15];
        } else
          out_ += static_cast<char>(c);
      }
    }
    out_ += '"';
    return {};
  }
  Result<void> visit(const Json &value, size_t depth) {
    if (depth > limits_.maxDepth || ++nodes_ > limits_.maxNodes)
      return fail("NOVA-L-RESOURCE", "JSON serialization limit exceeded", FailureClass::Resource);
    if (value.isNull())
      out_ += "null";
    else if (value.isBool())
      out_ += value.boolean() ? "true" : "false";
    else if (value.isInteger()) {
      if (value.integer() < -Json::maxInteger || value.integer() > Json::maxInteger)
        return fail("NOVA-L-JSON", "integer outside exact JSON range");
      out_ += std::to_string(value.integer());
    } else if (value.isString()) {
      auto r = string(value.string());
      if (!r)
        return r.error();
    } else if (value.isArray()) {
      out_ += '[';
      bool first = true;
      for (const auto &item : value.array()) {
        if (!first)
          out_ += ',';
        first = false;
        auto r = visit(item, depth + 1);
        if (!r)
          return r.error();
      }
      out_ += ']';
    } else {
      struct Key {
        std::u16string sort;
        const std::pair<std::string, Json> *entry;
      };
      std::vector<Key> entries;
      std::unordered_set<std::string> names;
      for (const auto &entry : value.object()) {
        if (!names.insert(entry.first).second)
          return fail("NOVA-L-JSON", "duplicate key during canonical serialization");
        auto key = utf16Key(entry.first);
        if (!key)
          return key.error();
        entries.push_back({std::move(key.value()), &entry});
      }
      std::sort(entries.begin(), entries.end(),
                [](const Key &a, const Key &b) { return a.sort < b.sort; });
      out_ += '{';
      bool first = true;
      for (const auto &key : entries) {
        if (!first)
          out_ += ',';
        first = false;
        auto r = string(key.entry->first);
        if (!r)
          return r.error();
        out_ += ':';
        r = visit(key.entry->second, depth + 1);
        if (!r)
          return r.error();
      }
      out_ += '}';
    }
    if (out_.size() > limits_.maxBytes)
      return fail("NOVA-L-RESOURCE", "canonical JSON exceeds byte limit", FailureClass::Resource);
    return {};
  }

public:
  explicit Serializer(JsonLimits limits) : limits_(limits) {}
  Result<std::string> run(const Json &value) {
    auto r = visit(value, 0);
    if (!r)
      return r.error();
    return std::move(out_);
  }
};
} // namespace
Result<std::string> canonicalJson(const Json &value, JsonLimits limits) {
  return Serializer(limits).run(value);
}
} // namespace nvld
