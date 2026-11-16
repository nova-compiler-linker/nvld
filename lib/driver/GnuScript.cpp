#include "nvld/driver/GnuSdk.h"
#include "nvld/support/Utf8.h"
namespace nvld {
namespace {
enum class TokenKind { Word, Left, Right, Comma, Semicolon, End };
struct Token {
  TokenKind kind = TokenKind::End;
  std::string text;
  size_t offset = 0;
  bool quoted = false;
};
class ScriptParser {
  std::string_view input_;
  size_t cursor_ = 0, tokens_ = 0;
  Token token_;
  StaticArchiveScript result_;
  Failure bad(const std::string &message, size_t offset) const {
    auto failure = fail("NOVA-L-SDK-SCRIPT", message, FailureClass::Input, Phase::Prepare);
    failure.diagnostics[0].origin.offset = offset;
    return failure;
  }
  Result<void> next() {
    if (++tokens_ > 65536)
      return bad("SDK script token limit exceeded", cursor_);
    while (cursor_ < input_.size()) {
      char c = input_[cursor_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++cursor_;
        continue;
      }
      if (input_.substr(cursor_, 2) == "/*") {
        auto end = input_.find("*/", cursor_ + 2);
        if (end == std::string_view::npos)
          return bad("unterminated SDK script comment", cursor_);
        cursor_ = end + 2;
        continue;
      }
      if (c == '#') {
        auto end = input_.find('\n', cursor_);
        cursor_ = end == std::string_view::npos ? input_.size() : end + 1;
        continue;
      }
      break;
    }
    token_ = {};
    token_.offset = cursor_;
    if (cursor_ == input_.size())
      return {};
    char c = input_[cursor_++];
    if (c == '(') {
      token_.kind = TokenKind::Left;
      return {};
    }
    if (c == ')') {
      token_.kind = TokenKind::Right;
      return {};
    }
    if (c == ',') {
      token_.kind = TokenKind::Comma;
      return {};
    }
    if (c == ';') {
      token_.kind = TokenKind::Semicolon;
      return {};
    }
    token_.kind = TokenKind::Word;
    if (c == '\'' || c == '"') {
      token_.quoted = true;
      const char quote = c;
      bool closed = false;
      while (cursor_ < input_.size()) {
        c = input_[cursor_++];
        if (c == quote) {
          closed = true;
          break;
        }
        if (c == '\\') {
          if (cursor_ == input_.size())
            return bad("truncated quoted SDK path", token_.offset);
          c = input_[cursor_++];
          if (c != '\\' && c != quote)
            return bad("unsupported SDK path escape", cursor_ - 1);
        }
        token_.text.push_back(c);
      }
      if (!closed)
        return bad("unterminated quoted SDK path", token_.offset);
    } else {
      token_.text.push_back(c);
      while (cursor_ < input_.size()) {
        c = input_[cursor_];
        if (c == '(' || c == ')' || c == ',' || c == ';' || c == ' ' || c == '\t' || c == '\r' ||
            c == '\n' || input_.substr(cursor_, 2) == "/*")
          break;
        if (c == '\'' || c == '"' || c == '{' || c == '}' || c == '*')
          return bad("unsupported SDK script token", cursor_);
        token_.text.push_back(c);
        ++cursor_;
      }
    }
    if (token_.text.empty())
      return bad("empty SDK script token", token_.offset);
    return {};
  }
  Result<void> require(TokenKind kind, const std::string &message) {
    if (token_.kind != kind)
      return bad(message, token_.offset);
    return next();
  }
  Result<void> paths(unsigned depth) {
    if (depth > 16)
      return bad("SDK script nesting limit exceeded", token_.offset);
    auto done = require(TokenKind::Left, "expected '(' in SDK script");
    if (!done)
      return done;
    size_t begin = result_.paths.size();
    bool afterComma = false;
    while (token_.kind != TokenKind::Right) {
      if (token_.kind != TokenKind::Word)
        return bad("expected static archive path", token_.offset);
      if (!token_.quoted && token_.text == "AS_NEEDED") {
        done = next();
        if (!done)
          return done;
        done = paths(depth + 1);
        if (!done)
          return done;
      } else {
        if (token_.text[0] == '-' || token_.text.find('\0') != std::string::npos ||
            token_.text == "GROUP" || token_.text == "INPUT")
          return bad("library search options and nested commands are unsupported", token_.offset);
        if (result_.paths.size() >= 16384)
          return bad("SDK script archive limit exceeded", token_.offset);
        result_.paths.push_back(token_.text);
        done = next();
        if (!done)
          return done;
      }
      afterComma = token_.kind == TokenKind::Comma;
      if (afterComma) {
        done = next();
        if (!done)
          return done;
        if (token_.kind == TokenKind::Right)
          return bad("trailing SDK path comma", token_.offset);
      }
    }
    if (result_.paths.size() == begin)
      return bad("empty SDK archive list", token_.offset);
    return next();
  }

public:
  explicit ScriptParser(std::string_view input) : input_(input) {}
  Result<StaticArchiveScript> run() {
    if (input_.size() > (1 << 20))
      return bad("SDK script exceeds 1 MiB", 0);
    if (input_.find('\0') != std::string_view::npos)
      return bad("NUL in SDK script", 0);
    auto utf8 = decodeUtf8(input_);
    if (!utf8)
      return utf8.error();
    auto done = next();
    if (!done)
      return done.error();
    if (token_.kind == TokenKind::Word && !token_.quoted && token_.text == "OUTPUT_FORMAT") {
      done = next();
      if (!done)
        return done.error();
      done = require(TokenKind::Left, "expected OUTPUT_FORMAT argument");
      if (!done)
        return done.error();
      if (token_.kind != TokenKind::Word || token_.text != "elf64-x86-64")
        return bad("SDK script target is not elf64-x86-64", token_.offset);
      done = next();
      if (!done)
        return done.error();
      done = require(TokenKind::Right, "expected OUTPUT_FORMAT close");
      if (!done)
        return done.error();
      if (token_.kind == TokenKind::Semicolon) {
        done = next();
        if (!done)
          return done.error();
      }
    }
    if (token_.kind != TokenKind::Word || token_.quoted ||
        (token_.text != "GROUP" && token_.text != "INPUT"))
      return bad("SDK script requires one GROUP or INPUT command", token_.offset);
    result_.grouped = token_.text == "GROUP";
    done = next();
    if (!done)
      return done.error();
    done = paths(0);
    if (!done)
      return done.error();
    if (token_.kind == TokenKind::Semicolon) {
      done = next();
      if (!done)
        return done.error();
    }
    if (token_.kind != TokenKind::End)
      return bad("extra commands in SDK archive script", token_.offset);
    return std::move(result_);
  }
};
} // namespace
Result<StaticArchiveScript> parseStaticArchiveScript(std::string_view text) {
  return ScriptParser(text).run();
}
} // namespace nvld
