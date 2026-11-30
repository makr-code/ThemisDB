#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace themis::query::detail {

// The task group and cancellation callback are borrowed until the watchdog is
// joined. wait() may throw; the guard still stops and joins the watchdog
// before either borrowed object can leave this scope.
template <typename TaskGroup, typename Cancel>
std::chrono::milliseconds waitForTaskGroup(
    TaskGroup& group, std::chrono::milliseconds timeout, Cancel&& cancel) {
    std::mutex mutex;
    std::condition_variable wake;
    bool done = false;
    std::thread watchdog([&]() noexcept {
        std::unique_lock<std::mutex> lock(mutex);
        if (!wake.wait_for(lock, timeout, [&] { return done; })) {
            // Cancellation may acquire task-group locks; never nest them here.
            lock.unlock();
            cancel();
        }
    });

    struct JoinWatchdog {
        std::mutex& mutex;
        std::condition_variable& wake;
        bool& done;
        std::thread& watchdog;
        ~JoinWatchdog() {
            {
                std::lock_guard<std::mutex> lock(mutex);
                done = true;
            }
            wake.notify_one();
            watchdog.join();
        }
    };
    [[maybe_unused]] JoinWatchdog joiner{mutex, wake, done, watchdog};

    const auto start = std::chrono::high_resolution_clock::now();
    group.wait();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::high_resolution_clock::now() - start);
}

} // namespace themis::query::detail
