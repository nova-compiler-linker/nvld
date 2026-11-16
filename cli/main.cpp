#include "nvld/driver/CommandLine.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>
namespace {
std::atomic<nvld::CancellationToken *> activeCancellation{nullptr};
static_assert(std::atomic<bool>::is_always_lock_free,
              "signal cancellation requires lock-free atomic bool");
static_assert(std::atomic<nvld::CancellationToken *>::is_always_lock_free,
              "signal cancellation requires lock-free pointer");
void cancel(int) {
  auto token = activeCancellation.load(std::memory_order_relaxed);
  if (token)
    token->cancel();
}
class Signals {
  using Handler = void (*)(int);
  Handler interrupt_, terminate_;

public:
  explicit Signals(nvld::CancellationToken &token) {
    activeCancellation.store(&token, std::memory_order_relaxed);
    interrupt_ = std::signal(SIGINT, cancel);
    terminate_ = std::signal(SIGTERM, cancel);
  }
  ~Signals() {
    activeCancellation.store(nullptr, std::memory_order_relaxed);
    if (interrupt_ != SIG_ERR)
      std::signal(SIGINT, interrupt_);
    if (terminate_ != SIG_ERR)
      std::signal(SIGTERM, terminate_);
  }
};
int print(const nvld::Json &response, int code) {
  auto text = nvld::canonicalJson(response);
  if (!text) {
    std::fputs("{\"schema\":1,\"request-id\":null,\"status\":\"error\",\"diagnostics\":[{\"code\":"
               "\"NOVA-L-INTERNAL\",\"message\":\"response encoding "
               "failed\",\"severity\":\"error\"}],\"outputs\":[]}\n",
               stdout);
    return 6;
  }
  std::cout << text.value() << '\n';
  std::cout.flush();
  return std::cout ? code : 5;
}
} // namespace
int main(int argc, char **argv) {
  try {
    std::vector<std::string_view> arguments;
    for (int i = 1; i < argc; ++i)
      arguments.emplace_back(argv[i]);
    std::error_code error;
    auto cwd = std::filesystem::current_path(error);
    if (error)
      return print(nvld::failureResponse(nvld::fail("NOVA-L-PATH", "cannot read working directory",
                                                    nvld::FailureClass::Request),
                                         {}),
                   2);
    auto command = nvld::parseCommandLine(arguments, cwd);
    if (!command)
      return print(nvld::failureResponse(command.error(), {}), 2);
    if (command.value().command == nvld::Command::Capabilities)
      return print(nvld::capabilities(), 0);
    if (command.value().command == nvld::Command::Help) {
      std::cerr << nvld::commandHelp();
      return 0;
    }
    nvld::CancellationToken cancellation;
    Signals signals(cancellation);
    command.value().options.cancellation = &cancellation;
    auto result = nvld::link(command.value().request, command.value().options);
    return print(result.response(), result.exitCode());
  } catch (const std::bad_alloc &) {
    std::fputs("{\"schema\":1,\"request-id\":null,\"status\":\"error\",\"diagnostics\":[{\"code\":"
               "\"NOVA-L-RESOURCE\",\"message\":\"memory allocation "
               "failed\",\"severity\":\"error\"}],\"outputs\":[]}\n",
               stdout);
    return 7;
  } catch (const std::exception &exception) {
    return print(
        nvld::failureResponse(
            nvld::fail("NOVA-L-INTERNAL", exception.what(), nvld::FailureClass::Internal), {}),
        6);
  }
}
