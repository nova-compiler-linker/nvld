#include "nvld/support/Json.h"
#include "nvld/support/Utf8.h"
#include <unordered_set>
namespace nvld {
namespace {
class Measurement {
  JsonLimits limits_;
  size_t nodes_ = 0;
  uint64_t bytes_ = 0;
  Failure resource() const {
    return fail("NOVA-L-RESOURCE", "JSON value exceeds measurement budget", FailureClass::Resource);
  }
  Result<void> add(uint64_t bytes) {
    if (bytes > limits_.maxBytes - bytes_)
      return resource();
    bytes_ += bytes;
    return {};
  }
  Result<void> string(std::string_view text) {
    if (text.size() > limits_.maxString)
      return resource();
    auto valid = validateUtf8(text);
    if (!valid)
      return valid;
    auto done = add(2);
    if (!done)
      return done;
    for (char raw : text) {
      auto c = static_cast<unsigned char>(raw);
      uint64_t width = 1;
      if (c == '"' || c == '\\' || c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t')
        width = 2;
      else if (c < 32)
        width = 6;
      done = add(width);
      if (!done)
        return done;
    }
    return {};
  }
  Result<void> visit(const Json &value, size_t depth) {
    if (depth > limits_.maxDepth || ++nodes_ > limits_.maxNodes)
      return resource();
    if (value.isNull())
      return add(4);
    if (value.isBool())
      return add(value.boolean() ? 4 : 5);
    if (value.isString())
      return string(value.string());
    if (value.isInteger()) {
      auto integer = value.integer();
      if (integer < -Json::maxInteger || integer > Json::maxInteger)
        return fail("NOVA-L-JSON", "integer exceeds exact protocol range");
      uint64_t magnitude = integer < 0 ? uint64_t(-integer) : uint64_t(integer);
      uint64_t digits = integer < 0 ? 2 : 1;
      while (magnitude >= 10) {
        ++digits;
        magnitude /= 10;
      }
      return add(digits);
    }
    const auto count = value.isArray() ? value.array().size() : value.object().size();
    if (count > limits_.maxNodes - nodes_)
      return resource();
    auto done = add(2);
    if (!done)
      return done;
    bool first = true;
    if (value.isArray()) {
      for (const auto &item : value.array()) {
        if (!first) {
          done = add(1);
          if (!done)
            return done;
        }
        first = false;
        done = visit(item, depth + 1);
        if (!done)
          return done;
      }
    } else {
      std::unordered_set<std::string_view> names;
      for (size_t i = 0; i < value.object().size(); ++i) {
        const auto &item = value.object()[i];
        if (count > 32) {
          if (!names.insert(item.first).second)
            return fail("NOVA-L-JSON", "duplicate constructed JSON key");
        } else
          for (size_t j = 0; j < i; ++j)
            if (item.first == value.object()[j].first)
              return fail("NOVA-L-JSON", "duplicate constructed JSON key");
        if (!first) {
          done = add(1);
          if (!done)
            return done;
        }
        first = false;
        done = string(item.first);
        if (!done)
          return done;
        done = add(1);
        if (!done)
          return done;
        done = visit(item.second, depth + 1);
        if (!done)
          return done;
      }
    }
    return {};
  }

public:
  explicit Measurement(JsonLimits limits) : limits_(limits) {}
  Result<uint64_t> run(const Json &value) {
    auto done = visit(value, 0);
    if (!done)
      return done.error();
    return bytes_;
  }
};
} // namespace
Result<uint64_t> jsonEncodedSize(const Json &value, JsonLimits limits) {
  return Measurement(limits).run(value);
}
} // namespace nvld
