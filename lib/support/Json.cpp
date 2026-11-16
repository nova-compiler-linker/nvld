#include "nvld/support/Json.h"
#include "nvld/support/Utf8.h"
#include <unordered_set>
namespace nvld {
const Json *Json::get(std::string_view key) const {
  if (!isObject())
    return nullptr;
  for (const auto &entry : object())
    if (entry.first == key)
      return &entry.second;
  return nullptr;
}
namespace {
class Parser {
  std::string_view text_;
  JsonLimits limits_;
  size_t pos_ = 0, nodes_ = 0;
  Failure syntax(std::string message) const {
    auto e = fail("NOVA-L-JSON", std::move(message), FailureClass::Request, Phase::Request);
    e.diagnostics[0].origin.offset = pos_;
    return e;
  }
  Failure resource(std::string message) const {
    return fail("NOVA-L-RESOURCE", std::move(message), FailureClass::Resource, Phase::Request);
  }
  void whitespace() {
    while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' ||
                                   text_[pos_] == '\n' || text_[pos_] == '\r'))
      ++pos_;
  }
  bool consume(char c) {
    if (pos_ < text_.size() && text_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }
  Result<uint32_t> hex4() {
    if (text_.size() - pos_ < 4)
      return syntax("truncated Unicode escape");
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
      char c = text_[pos_++];
      unsigned n;
      if (c >= '0' && c <= '9')
        n = static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f')
        n = static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F')
        n = static_cast<unsigned>(c - 'A' + 10);
      else
        return syntax("invalid Unicode escape");
      value = (value << 4) | n;
    }
    return value;
  }
  Result<std::string> stringValue() {
    if (!consume('"'))
      return syntax("expected string");
    std::string out;
    while (pos_ < text_.size()) {
      uint8_t c = static_cast<uint8_t>(text_[pos_++]);
      if (c == '"') {
        auto valid = validateUtf8(out);
        if (!valid)
          return syntax("invalid UTF-8 in string");
        return out;
      }
      if (c < 32)
        return syntax("unescaped control character");
      if (c != '\\')
        out.push_back(static_cast<char>(c));
      else {
        if (pos_ == text_.size())
          return syntax("truncated escape");
        char e = text_[pos_++];
        switch (e) {
        case '"':
          out.push_back('"');
          break;
        case '\\':
          out.push_back('\\');
          break;
        case '/':
          out.push_back('/');
          break;
        case 'b':
          out.push_back('\b');
          break;
        case 'f':
          out.push_back('\f');
          break;
        case 'n':
          out.push_back('\n');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'u': {
          auto high = hex4();
          if (!high)
            return high.error();
          uint32_t scalar = high.value();
          if (scalar >= 0xd800 && scalar <= 0xdbff) {
            if (!consume('\\') || !consume('u'))
              return syntax("missing low surrogate");
            auto low = hex4();
            if (!low)
              return low.error();
            if (low.value() < 0xdc00 || low.value() > 0xdfff)
              return syntax("invalid low surrogate");
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low.value() - 0xdc00);
          } else if (scalar >= 0xdc00 && scalar <= 0xdfff)
            return syntax("unpaired low surrogate");
          auto r = appendUtf8(out, scalar);
          if (!r)
            return r.error();
          break;
        }
        default:
          return syntax("unknown string escape");
        }
      }
      if (out.size() > limits_.maxString)
        return resource("JSON string exceeds limit");
    }
    return syntax("unterminated string");
  }
  Result<Json> number() {
    bool negative = consume('-');
    size_t begin = pos_;
    if (pos_ == text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
      return syntax("expected integer digits");
    uint64_t value = 0;
    if (text_[pos_] == '0') {
      ++pos_;
      if (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
        return syntax("leading zero in integer");
    } else {
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
        unsigned digit = static_cast<unsigned>(text_[pos_++] - '0');
        if (value > (static_cast<uint64_t>(Json::maxInteger) - digit) / 10)
          return syntax("integer outside exact JSON range");
        value = value * 10 + digit;
      }
    }
    if (pos_ == begin)
      return syntax("empty integer");
    if (pos_ < text_.size() && (text_[pos_] == '.' || text_[pos_] == 'e' || text_[pos_] == 'E'))
      return syntax("protocol accepts exact integers only");
    int64_t signedValue = static_cast<int64_t>(value);
    return Json(negative ? -signedValue : signedValue);
  }
  Result<Json> value(size_t depth) {
    if (depth > limits_.maxDepth)
      return resource("JSON depth exceeds limit");
    if (++nodes_ > limits_.maxNodes)
      return resource("JSON node count exceeds limit");
    whitespace();
    if (pos_ == text_.size())
      return syntax("expected JSON value");
    char c = text_[pos_];
    if (c == '"') {
      auto r = stringValue();
      if (!r)
        return r.error();
      return Json(std::move(r.value()));
    }
    if (c == '-' || (c >= '0' && c <= '9'))
      return number();
    if (c == 'n' && text_.substr(pos_, 4) == "null") {
      pos_ += 4;
      return Json();
    }
    if (c == 't' && text_.substr(pos_, 4) == "true") {
      pos_ += 4;
      return Json(true);
    }
    if (c == 'f' && text_.substr(pos_, 5) == "false") {
      pos_ += 5;
      return Json(false);
    }
    if (consume('[')) {
      Json::Array array;
      whitespace();
      if (consume(']'))
        return Json(std::move(array));
      for (;;) {
        auto item = value(depth + 1);
        if (!item)
          return item.error();
        array.push_back(std::move(item.value()));
        whitespace();
        if (consume(']'))
          return Json(std::move(array));
        if (!consume(','))
          return syntax("expected array comma");
      }
    }
    if (consume('{')) {
      Json::Object object;
      std::unordered_set<std::string> names;
      whitespace();
      if (consume('}'))
        return Json(std::move(object));
      for (;;) {
        whitespace();
        auto key = stringValue();
        if (!key)
          return key.error();
        if (!names.insert(key.value()).second)
          return syntax("duplicate object key: " + key.value());
        whitespace();
        if (!consume(':'))
          return syntax("expected object colon");
        auto item = value(depth + 1);
        if (!item)
          return item.error();
        object.emplace_back(std::move(key.value()), std::move(item.value()));
        whitespace();
        if (consume('}'))
          return Json(std::move(object));
        if (!consume(','))
          return syntax("expected object comma");
      }
    }
    return syntax("invalid JSON value");
  }

public:
  Parser(std::string_view text, JsonLimits limits) : text_(text), limits_(limits) {}
  Result<Json> parse() {
    if (text_.size() > limits_.maxBytes)
      return resource("JSON document exceeds limit");
    auto result = value(0);
    if (!result)
      return result.error();
    whitespace();
    if (pos_ != text_.size())
      return syntax("trailing data");
    return result;
  }
};
} // namespace
Result<Json> parseJson(std::string_view text, JsonLimits limits) {
  return Parser(text, limits).parse();
}
Result<const Json *> required(const Json &object, std::string_view key) {
  if (!object.isObject())
    return fail("NOVA-L-SCHEMA", "expected JSON object", FailureClass::Request, Phase::Request);
  const auto *value = object.get(key);
  if (!value)
    return fail("NOVA-L-SCHEMA", "missing field: " + std::string(key), FailureClass::Request,
                Phase::Request);
  return value;
}
Result<std::string> jsonString(const Json &object, std::string_view key) {
  auto r = required(object, key);
  if (!r)
    return r.error();
  if (!r.value()->isString())
    return fail("NOVA-L-SCHEMA", "expected string: " + std::string(key), FailureClass::Request,
                Phase::Request);
  return r.value()->string();
}
Result<int64_t> jsonInteger(const Json &object, std::string_view key) {
  auto r = required(object, key);
  if (!r)
    return r.error();
  if (!r.value()->isInteger())
    return fail("NOVA-L-SCHEMA", "expected integer: " + std::string(key), FailureClass::Request,
                Phase::Request);
  return r.value()->integer();
}
Result<void> rejectUnknownKeys(const Json &object, const std::vector<std::string_view> &keys) {
  if (!object.isObject())
    return fail("NOVA-L-SCHEMA", "expected object", FailureClass::Request, Phase::Request);
  for (const auto &entry : object.object()) {
    bool found = false;
    for (auto key : keys)
      if (entry.first == key) {
        found = true;
        break;
      }
    if (!found)
      return fail("NOVA-L-SCHEMA", "unknown field: " + entry.first, FailureClass::Request,
                  Phase::Request);
  }
  return {};
}
} // namespace nvld
