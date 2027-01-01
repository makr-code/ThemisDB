/**
 * @file process_worker_stop.h
 * @brief Interruptible stop signal for process-owned background workers.
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "server/host_readiness.h"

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

/// @brief Testable process-owned startup phases.
/// @note This is deliberately specific to the process composition root; it is
///       not a service registry or a cross-module lifecycle abstraction.
enum class ProcessStartupPhase {
    HsmProvider,
    WalOutboxRelay,
    WalShipper,
    HandlerProviders,
    ShardRepair,
    GrpcTransport,
    Resp3Transport,
    PostgresTransport,
    RetentionWorker,
    HttpTransport
};

/// @brief Owns reverse-order rollback for acquired process resources.
///
/// Cleanup actions are executed once, in strict LIFO order, and cleanup
/// failures do not prevent later actions from running. A fault after a
/// checkpoint is recorded in the existing host readiness owner, ensuring that
/// partial startup can never be reported as ready.
class ProcessStartupLifecycle {
public:
    using FaultInjector = std::function<void(ProcessStartupPhase)>;

    explicit ProcessStartupLifecycle(
        std::shared_ptr<HostReadiness> readiness,
        FaultInjector fault_injector = {})
        : readiness_(std::move(readiness)),
          fault_injector_(std::move(fault_injector)) {}

    ProcessStartupLifecycle(const ProcessStartupLifecycle&) = delete;
    ProcessStartupLifecycle& operator=(const ProcessStartupLifecycle&) = delete;
    ~ProcessStartupLifecycle() noexcept { rollback(); }

    /// @brief Register cleanup immediately after a resource is acquired.
    /// @param resource Operator-visible resource name for diagnostics.
    /// @param cleanup Idempotent, non-throwing-in-practice cleanup action.
    void acquire(std::string resource, std::function<void()> cleanup) {
        cleanups_.push_back({std::move(resource), std::move(cleanup)});
    }

    /// @brief Inject a deterministic failure after a named startup phase.
    /// @param phase Startup phase that has just acquired its resources.
    /// @param component Host readiness component representing the phase.
    void afterPhase(
        ProcessStartupPhase phase, const std::string& component) {
        if (!fault_injector_) {
            return;
        }
        try {
            fault_injector_(phase);
        } catch (const std::exception& exception) {
            if (readiness_) {
                readiness_->reportFailed(component, exception.what());
            }
            throw;
        } catch (...) {
            if (readiness_) {
                readiness_->reportFailed(
                    component, "Unknown startup phase failure");
            }
            throw;
        }
    }

    /// @brief Run all registered cleanup actions exactly once in reverse order.
    void rollback() noexcept {
        while (!cleanups_.empty()) {
            auto cleanup = std::move(cleanups_.back());
            cleanups_.pop_back();
            if (!cleanup.action) {
                continue;
            }
            try {
                cleanup.action();
            } catch (...) {
                // Resource cleanup must continue even when one owner reports an
                // error. Owners remain responsible for exposing durable error
                // detail through their existing diagnostic surfaces.
            }
        }
    }

    [[nodiscard]] std::size_t pendingCleanupCount() const noexcept {
        return cleanups_.size();
    }

private:
    struct CleanupAction {
        std::string resource;
        std::function<void()> action;
    };

    std::shared_ptr<HostReadiness> readiness_;
    FaultInjector fault_injector_;
    std::vector<CleanupAction> cleanups_;
};

}  // namespace themis::server::detail
