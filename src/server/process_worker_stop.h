/**
 * @file process_worker_stop.h
 * @brief Interruptible stop signal for process-owned background workers.
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace themis::server::detail {

/// @brief Coordinates a one-way stop request with an interruptible wait.
/// @note This is process-local shutdown infrastructure, not a reusable public
///       service API. Once requested, the stopped state is permanent.
class ProcessWorkerStop {
public:
    /// @brief Request worker shutdown and wake any deadline wait immediately.
    void requestStop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            requested_ = true;
        }
        cv_.notify_all();
    }

    /// @brief Return whether shutdown has been requested.
    [[nodiscard]] bool requested() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return requested_;
    }

    /// @brief Wait until a monotonic deadline or a stop request.
    /// @param deadline Absolute monotonic deadline at which waiting completes.
    /// @return true if the deadline elapsed, false if stop was requested.
    /// @note Clock changes do not affect the deadline.
    [[nodiscard]] bool waitUntil(std::chrono::steady_clock::time_point deadline) const {
        std::unique_lock<std::mutex> lock(mutex_);
        return !cv_.wait_until(lock, deadline, [this] { return requested_; });
    }

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable cv_;
    bool requested_{false};
};

}  // namespace themis::server::detail
