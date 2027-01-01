#ifndef THEMIS_GPU_TIMEOUT_H_
#define THEMIS_GPU_TIMEOUT_H_

// gpu_timeout.h
// ASCII-sanitized Kernel SLA enforcement header
// Restored minimal documentation and the KernelSLAGuard API.

#include <chrono>
#include <cstdint>
#include <string>

namespace themis {
namespace gpu {

/// @brief Enforces a kernel execution deadline while preserving the exact
///        configured SLA precision.
/// @note Guards are non-copyable and independent. Moved guards retain the
///       original start time and deadline.
class KernelSLAGuard {
 public:
  using TimeoutDuration = std::chrono::steady_clock::duration;
  static constexpr auto DEFAULT_SLA_DURATION = std::chrono::seconds{5};

  /// @brief Starts tracking a kernel timeout budget.
  /// @param timeout_duration Positive or zero SLA duration; sub-second
  ///        precision is retained.
  explicit KernelSLAGuard(
      std::chrono::steady_clock::duration timeout_duration = DEFAULT_SLA_DURATION) noexcept
      : start_time_(std::chrono::steady_clock::now()),
        deadline_(start_time_ + timeout_duration),
        timeout_duration_(timeout_duration) {}

  KernelSLAGuard(const KernelSLAGuard&) = delete;
  KernelSLAGuard& operator=(const KernelSLAGuard&) = delete;

  KernelSLAGuard(KernelSLAGuard&& other) noexcept
      : start_time_(other.start_time_),
        deadline_(other.deadline_),
        timeout_duration_(other.timeout_duration_) {}

  KernelSLAGuard& operator=(KernelSLAGuard&& other) noexcept {
    if (this != &other) {
      start_time_ = other.start_time_;
      deadline_ = other.deadline_;
      timeout_duration_ = other.timeout_duration_;
    }
    return *this;
  }

  ~KernelSLAGuard() noexcept = default;

  bool checkTimeoutDeadline() const noexcept {
    auto now = std::chrono::steady_clock::now();
    return now >= deadline_;
  }

  std::chrono::steady_clock::duration getElapsedTime() const noexcept {
    return std::chrono::steady_clock::now() - start_time_;
  }

  std::chrono::steady_clock::duration getRemainingTime() const noexcept {
    return deadline_ - std::chrono::steady_clock::now();
  }

  /// @brief Returns the original SLA duration without truncating its precision.
  /// @return Configured deadline duration in the steady-clock duration type.
  TimeoutDuration getSLADuration() const noexcept {
    return timeout_duration_;
  }

  std::chrono::steady_clock::time_point getDeadline() const noexcept { return deadline_; }
  std::chrono::steady_clock::time_point getStartTime() const noexcept { return start_time_; }

 private:
  std::chrono::steady_clock::time_point start_time_;
  std::chrono::steady_clock::time_point deadline_;
  TimeoutDuration timeout_duration_;
};

}  // namespace gpu
}  // namespace themis

#endif  // THEMIS_GPU_TIMEOUT_H_
