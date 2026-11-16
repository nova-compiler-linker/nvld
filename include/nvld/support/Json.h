#pragma once
#include "nvld/support/Result.h"
#include <string_view>
namespace nvld {
class Json {
public:
  using Array = std::vector<Json>;
  using Object = std::vector<std::pair<std::string, Json>>;
  static constexpr int64_t maxInteger = 9007199254740991LL;

private:
  std::variant<std::nullptr_t, bool, int64_t, std::string, Array, Object> value_;

public:
  Json() : value_(nullptr) {}
  Json(std::nullptr_t) : value_(nullptr) {}
  Json(bool v) : value_(v) {}
  Json(int64_t v) : value_(v) {}
  Json(std::string v) : value_(std::move(v)) {}
  Json(const char *v) : value_(std::string(v)) {}
  Json(Array v) : value_(std::move(v)) {}
  Json(Object v) : value_(std::move(v)) {}
  bool isNull() const { return std::holds_alternative<std::nullptr_t>(value_); }
  bool isBool() const { return std::holds_alternative<bool>(value_); }
  bool isInteger() const { return std::holds_alternative<int64_t>(value_); }
  bool isString() const { return std::holds_alternative<std::string>(value_); }
  bool isArray() const { return std::holds_alternative<Array>(value_); }
  bool isObject() const { return std::holds_alternative<Object>(value_); }
  bool boolean() const { return std::get<bool>(value_); }
  int64_t integer() const { return std::get<int64_t>(value_); }
  const std::string &string() const { return std::get<std::string>(value_); }
  const Array &array() const { return std::get<Array>(value_); }
  const Object &object() const { return std::get<Object>(value_); }
  const Json *get(std::string_view key) const;
};
struct JsonLimits {
  size_t maxBytes = 64 * 1024 * 1024;
  size_t maxNodes = 1000000;
  size_t maxString = 16 * 1024 * 1024;
  size_t maxDepth = 128;
};
Result<Json> parseJson(std::string_view text, JsonLimits limits = {});
Result<std::string> canonicalJson(const Json &value, JsonLimits limits = {});
// Structural comparison: object key order is immaterial, array order and types are exact.
// This compares already decoded values; it does not parse or canonicalize text.
// Validates a constructed value and measures canonical bytes without allocating the text.
Result<uint64_t> jsonEncodedSize(const Json &value, JsonLimits limits = {});
Result<bool> equalJson(const Json &a, const Json &b, JsonLimits limits = {});
Result<const Json *> required(const Json &object, std::string_view key);
Result<std::string> jsonString(const Json &object, std::string_view key);
Result<int64_t> jsonInteger(const Json &object, std::string_view key);
Result<void> rejectUnknownKeys(const Json &object, const std::vector<std::string_view> &keys);
} // namespace nvld
