#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace nvld {
enum class FailureClass : int { Request = 2, Input = 4, Output = 5, Internal = 6, Resource = 7 };
enum class Phase : uint8_t {
  Request,
  Snapshot,
  Prepare,
  Resolve,
  Abi,
  Resources,
  Order,
  Layout,
  Fixup,
  Write,
  Publish
};
enum class Severity : uint8_t { Warning, Error };
struct Origin {
  std::string path;
  std::optional<uint64_t> offset;
  std::optional<uint32_t> section;
  std::string symbol;
};
struct SourcePoint {
  uint64_t byte = 0, line = 1, column = 1;
};
struct SourceLocation {
  std::string path;
  SourcePoint start, end;
};
struct Diagnostic {
  std::string code;
  std::string message;
  Severity severity = Severity::Error;
  Phase phase = Phase::Prepare;
  Origin origin;
  std::optional<SourceLocation> location;
};
struct Failure {
  FailureClass category = FailureClass::Input;
  std::vector<Diagnostic> diagnostics;
  Failure withOrigin(Origin origin) const {
    Failure copy = *this;
    for (auto &d : copy.diagnostics)
      d.origin = origin;
    return copy;
  }
};
inline Failure fail(std::string code, std::string message,
                    FailureClass category = FailureClass::Input, Phase phase = Phase::Prepare) {
  Diagnostic diagnostic;
  diagnostic.code = std::move(code);
  diagnostic.message = std::move(message);
  diagnostic.phase = phase;
  return {category, {std::move(diagnostic)}};
}
template <class T> class Result {
  std::variant<T, Failure> storage_;

public:
  Result(T value) : storage_(std::move(value)) {}
  Result(Failure error) : storage_(std::move(error)) {}
  bool ok() const noexcept { return std::holds_alternative<T>(storage_); }
  explicit operator bool() const noexcept { return ok(); }
  T &value() & { return std::get<T>(storage_); }
  const T &value() const & { return std::get<T>(storage_); }
  T &&value() && { return std::get<T>(std::move(storage_)); }
  Failure &error() & { return std::get<Failure>(storage_); }
  const Failure &error() const & { return std::get<Failure>(storage_); }
};
template <> class Result<void> {
  std::optional<Failure> error_;

public:
  Result() = default;
  Result(Failure error) : error_(std::move(error)) {}
  bool ok() const noexcept { return !error_; }
  explicit operator bool() const noexcept { return ok(); }
  Failure &error() { return error_.value(); }
  const Failure &error() const { return error_.value(); }
};
} // namespace nvld
