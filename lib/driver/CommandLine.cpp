#include "nvld/driver/CommandLine.h"
#include "nvld/support/Utf8.h"
#include <charconv>
#include <set>
namespace nvld {
namespace {
Failure bad(std::string message) {
  return fail("NOVA-L-COMMAND-LINE", std::move(message), FailureClass::Request, Phase::Request);
}
Result<uint64_t> number(std::string_view value) {
  uint64_t result = 0;
  auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
  if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
    return bad("expected unsigned decimal number");
  return result;
}
} // namespace
Result<CommandLine> parseCommandLine(const std::vector<std::string_view> &arguments,
                                     const std::filesystem::path &cwd) {
  if (!cwd.is_absolute())
    return bad("working directory must be absolute");
  if (arguments.empty())
    return bad("expected --request FILE or --capabilities");
  if (arguments.size() == 1 && arguments[0] == "--capabilities")
    return CommandLine{Command::Capabilities, {}, {}};
  if (arguments.size() == 1 && (arguments[0] == "--help" || arguments[0] == "-h"))
    return CommandLine{Command::Help, {}, {}};
  CommandLine result;
  std::set<std::string_view> seen;
  std::set<std::string> explanations;
  for (size_t i = 0; i < arguments.size(); ++i) {
    auto flag = arguments[i];
    if (flag != "--request" && flag != "--threads" && flag != "--map" && flag != "--trace" &&
        flag != "--explain-symbol" && flag != "--max-input-bytes" && flag != "--max-output-bytes")
      return bad("unknown or misplaced argument: " + std::string(flag));
    if (flag != "--explain-symbol" && !seen.insert(flag).second)
      return bad("duplicate option: " + std::string(flag));
    if (++i == arguments.size())
      return bad("missing value for " + std::string(flag));
    auto value = arguments[i];
    if (flag == "--threads" || flag == "--max-input-bytes" || flag == "--max-output-bytes") {
      auto parsed = number(value);
      if (!parsed)
        return parsed.error();
      if (flag == "--threads") {
        if (parsed.value() > 256)
          return bad("thread count must be at most 256 (zero selects automatic)");
        result.options.threads = static_cast<unsigned>(parsed.value());
      } else {
        if (!parsed.value())
          return bad("byte budget must be positive");
        if (flag == "--max-input-bytes")
          result.options.inputBudget = parsed.value();
        else
          result.options.outputBudget = parsed.value();
      }
    } else {
      auto utf8 = decodeUtf8(value);
      if (!utf8)
        return bad("command-line text must be UTF-8");
      if (flag == "--explain-symbol") {
        if (value.empty() || !explanations.insert(std::string(value)).second)
          return bad("empty or duplicate explanation symbol");
        result.options.explain.emplace_back(value);
        continue;
      }
      auto path = absolutePath(cwd, value);
      if (!path)
        return path.error();
      if (flag == "--request")
        result.request = std::move(path.value());
      else if (flag == "--map")
        result.options.mapPath = std::move(path.value());
      else
        result.options.tracePath = std::move(path.value());
    }
  }
  if (result.request.empty())
    return bad("--request is required for a link invocation");
  if (!result.options.explain.empty() && !result.options.tracePath)
    return bad("--explain-symbol requires --trace to save the explanation");
  return result;
}
std::string commandHelp() {
  return "nvld --capabilities\n"
         "nvld --request FILE [--threads N] [--map FILE] [--trace FILE]\n"
         "     [--explain-symbol NAME] [--max-input-bytes N] [--max-output-bytes N]\n"
         "\nLink Linux x86-64 static ELF from a schema 1 Nova request.\n"
         "stdout contains one JSON response; auxiliary reports use their own files.\n";
}
} // namespace nvld
