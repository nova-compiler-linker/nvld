#include "nvld/support/TaskExecutor.h"
#include <algorithm>
#include <exception>
namespace nvld {
TaskExecutor::TaskExecutor(unsigned threads)
    : threads_(threads ? threads
                       : std::min(16u, std::max(1u, std::thread::hardware_concurrency()))) {}
Result<void> TaskExecutor::parallelFor(size_t count, const std::function<Result<void>(size_t)> &fn,
                                       const CancellationToken *cancel) const {
  if (cancel && cancel->cancelled())
    return fail("NOVA-L-CANCELLED", "operation cancelled", FailureClass::Resource);
  if (count == 0)
    return {};
  std::atomic<size_t> next{0};
  std::vector<std::optional<Failure>> errors(count);
  auto worker = [&]() {
    for (;;) {
      if (cancel && cancel->cancelled())
        break;
      size_t index = next.fetch_add(1, std::memory_order_relaxed);
      if (index >= count)
        break;
      try {
        auto result = fn(index);
        if (!result)
          errors[index] = result.error();
      } catch (const std::bad_alloc &) {
        errors[index] = fail("NOVA-L-RESOURCE", "worker allocation failed", FailureClass::Resource);
      } catch (const std::exception &e) {
        errors[index] = fail("NOVA-L-INTERNAL", std::string("worker exception: ") + e.what(),
                             FailureClass::Internal);
      } catch (...) {
        errors[index] = fail("NOVA-L-INTERNAL", "unknown worker exception", FailureClass::Internal);
      }
    }
  };
  // For a handful of tasks, thread creation/join is more expensive than the work.
  // Keep the result order deterministic by running the same worker loop serially.
  if (threads_ <= 1 || count <= std::max<size_t>(8, threads_)) {
    worker();
    if (cancel && cancel->cancelled())
      return fail("NOVA-L-CANCELLED", "operation cancelled", FailureClass::Resource);
    for (auto &error : errors)
      if (error)
        return std::move(*error);
    return {};
  }
  std::vector<std::thread> workers;
  try {
    for (size_t i = 1; i < std::min<size_t>(threads_, count); ++i)
      workers.emplace_back(worker);
  } catch (...) {
    for (auto &thread : workers)
      thread.join();
    return fail("NOVA-L-RESOURCE", "failed to start workers", FailureClass::Resource);
  }
  worker();
  for (auto &thread : workers)
    thread.join();
  if (cancel && cancel->cancelled())
    return fail("NOVA-L-CANCELLED", "operation cancelled", FailureClass::Resource);
  for (auto &error : errors)
    if (error)
      return std::move(*error);
  return {};
}
} // namespace nvld
