#pragma once
#include "nvld/support/Result.h"
#include <atomic>
#include <functional>
#include <thread>
namespace nvld {
class CancellationToken {
  std::atomic<bool> cancelled_{false};

public:
  void cancel() noexcept { cancelled_.store(true, std::memory_order_relaxed); }
  bool cancelled() const noexcept { return cancelled_.load(std::memory_order_relaxed); }
};
class TaskExecutor {
  unsigned threads_;

public:
  explicit TaskExecutor(unsigned threads = 0);
  unsigned threads() const { return threads_; }
  Result<void> parallelFor(size_t count, const std::function<Result<void>(size_t)> &fn,
                           const CancellationToken *cancel = nullptr) const;
};
} // namespace nvld
