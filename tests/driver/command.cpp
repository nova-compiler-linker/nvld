#include "../Test.h"
#include "nvld/driver/CommandLine.h"
using namespace nvld;
void run() {
  CHECK(parseCommandLine({"--capabilities"}, "/work").value().command == Command::Capabilities);
  CHECK(!parseCommandLine({}, "/work"));
  CHECK(!parseCommandLine({"--request"}, "/work"));
  CHECK(!parseCommandLine({"--request", "a", "--request", "b"}, "/work"));
  CHECK(!parseCommandLine({"--request", "a", "--threads", "-1"}, "/work"));
  CHECK(!parseCommandLine({"--request", "a", "--threads", "257"}, "/work"));
  CHECK(!parseCommandLine({"--request", "a", "--max-output-bytes", "0"}, "/work"));
  CHECK(!parseCommandLine({"--request", "a", "--explain-symbol", "work"}, "/work"));
  auto command =
      parseCommandLine({"--request", "req.json", "--threads", "3", "--map", "maps/link.json",
                        "--trace", "trace.json", "--explain-symbol", "work"},
                       "/work");
  CHECK(command);
  CHECK(command.value().request == "/work/req.json" && command.value().options.threads == 3);
  CHECK(command.value().options.mapPath == "/work/maps/link.json");
  CHECK(!commandHelp().empty());
  CHECK(canonicalJson(capabilities()));
}
int main() {
  try {
    run();
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
