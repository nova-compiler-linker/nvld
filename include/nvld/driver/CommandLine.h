#pragma once
#include "nvld/Linker.h"
namespace nvld {
enum class Command { Link, Capabilities, Help };
struct CommandLine {
  Command command = Command::Link;
  std::filesystem::path request;
  LinkOptions options;
};
Result<CommandLine> parseCommandLine(const std::vector<std::string_view> &arguments,
                                     const std::filesystem::path &workingDirectory);
std::string commandHelp();
} // namespace nvld
