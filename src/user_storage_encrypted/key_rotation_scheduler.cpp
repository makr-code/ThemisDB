/**
 * @file key_rotation_scheduler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.13
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "key_rotation_scheduler.hpp"
#include <stdexcept>
#include <thread>
#include <chrono>
#include <map>
#include <mutex>
#include <atomic>
#include <condition_variable>
#include <nlohmann/json.hpp>

namespace themis {
namespace plugins {
namespace user_storage {

struct RotationSchedule {
    SecurityLevel level;
    int interval_days = {};
    bool auto_rotate = {};
    KeyRotationScheduler::RotationCallback callback;
    int64_t last_check_ms;

    RotationSchedule()
        : level(SecurityLevel::OFFEN)
        , interval_days(90)
        , auto_rotate(false)
        , last_check_ms(0)
    {}
};

struct KeyRotationScheduler::Impl {
    std::map<SecurityLevel, RotationSchedule> schedules;
    std::mutex mutex;
    std::atomic<bool> running;
    std::thread scheduler_thread;
    int check_interval_seconds = {};
    std::shared_ptr<IRotationStore> store;  // optional persistence backend

    // Condition variable used by shutdown() to interrupt the sleep.
    std::condition_variable cv;
    std::mutex cv_mutex;

    Impl() : running(false), check_interval_seconds(3600),
             store(std::make_shared<NullRotationStore>()) {}
};

KeyRotationScheduler::KeyRotationScheduler()
    : impl_(std::make_unique<Impl>()) {
}

KeyRotationScheduler::~KeyRotationScheduler() {
    shutdown();
}

/**
 * @brief Set Rotation Store.
 * @param[in] store Input parameter.
 * @details Calls: lock(), std::move().
 */
void KeyRotationScheduler::setRotationStore(std::shared_ptr<IRotationStore> store) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (store) {
        impl_->store = std::move(store);
    }
}

/**
 * @brief Initialize.
 * @param[in] check_interval_seconds Input parameter.
 * @param[in] store Input parameter.
 * @return Return value.
 * @details Calls: error(), std::move(), std::thread(), schedulerLoop().
 */
Result<void> KeyRotationScheduler::initialize(
    int check_interval_seconds,
    std::shared_ptr<IRotationStore> store
) {
    if (check_interval_seconds <= 0) {
        return Result<void>::error("check_interval_seconds must be positive");
    }
    if (impl_->running) {
        return Result<void>::error("Scheduler already running");
    }

    impl_->check_interval_seconds = check_interval_seconds;
    // Only replace the store when a non-null store is provided so that a prior
    // call to setRotationStore() is not silently discarded.
    if (store) {
        impl_->store = std::move(store);
    }
    impl_->running = true;

    try {
        impl_->scheduler_thread = std::thread([this]() {
            schedulerLoop();
        });
    } catch (const std::exception& e) {
        impl_->running = false;
        return Result<void>::error(
            std::string("Failed to start scheduler thread: ") + e.what());
    }

    return Result<void>();
}

/**
 * @brief Shutdown.
 * @details Calls: notify_all(), joinable(), join().
 */
void KeyRotationScheduler::shutdown() {
    if (impl_->running) {
        impl_->running = false;
        // Wake the scheduler thread so it exits promptly.
        impl_->cv.notify_all();
        if (impl_->scheduler_thread.joinable()) {
            impl_->scheduler_thread.join();
        }
    }
}

/**
 * @brief Schedule Rotation.
 * @param[in] level Input parameter.
 * @param[in] interval_days Input parameter.
 * @param[in] auto_rotate Input parameter.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Calls: lock(), getCurrentTimeMs(), securityLevelToString(), get(), nlohmann::json::parse(), contains().
 */
Result<void> KeyRotationScheduler::scheduleRotation(
    SecurityLevel level,
    int interval_days,
    bool auto_rotate,
    RotationCallback callback
) {
    if (interval_days <= 0) {
        return Result<void>::error("interval_days must be positive");
    }
    if (auto_rotate && !callback) {
        return Result<void>::error(
            "Automatic rotation requires a callback for the scheduled level");
    }

    std::lock_guard<std::mutex> lock(impl_->mutex);

    RotationSchedule schedule;
    schedule.level        = level;
    schedule.interval_days = interval_days;
    schedule.auto_rotate  = auto_rotate;
    schedule.callback     = callback;
    schedule.last_check_ms = getCurrentTimeMs();

    // Load previously persisted last_check_ms if available.
    if (impl_->store) {
        const std::string key =
            "user_storage:rotation_state:" + securityLevelToString(level);
        std::string json_value = {};
        if (impl_->store->get(key, json_value)) {
            try {
                auto j = nlohmann::json::parse(json_value);
                if (j.contains("last_check_ms")) {
                    const auto last_check_ms = j["last_check_ms"].get<int64_t>();
                    if (last_check_ms < 0) {
                        return Result<void>::error(
                            "Persisted rotation timestamp must not be negative");
                    }
                    schedule.last_check_ms = last_check_ms;
                }
                if (j.contains("interval_days")) {
                    const auto persisted_interval = j["interval_days"].get<int>();
                    if (persisted_interval <= 0) {
                        return Result<void>::error(
                            "Persisted rotation interval must be positive");
                    }
                    schedule.interval_days = persisted_interval;
                }
            } catch (const std::exception& e) {
                return Result<void>::error(
                    std::string("Persisted rotation state is invalid: ") + e.what());
            } catch (...) {
                return Result<void>::error(
                    "Persisted rotation state is invalid");
            }
        }
    }

    impl_->schedules[level] = std::move(schedule);
    return Result<void>();
}

/**
 * @brief Cancel Rotation.
 * @param[in] level Input parameter.
 * @details Calls: lock(), erase().
 */
void KeyRotationScheduler::cancelRotation(SecurityLevel level) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->schedules.erase(level);
}

/**
 * @brief Is Rotation Due.
 * @param[in] level Input parameter.
 * @param[in] last_rotation_ms Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), getCurrentTimeMs().
 */
bool KeyRotationScheduler::isRotationDue(SecurityLevel level, int64_t last_rotation_ms) {
    std::lock_guard<std::mutex> lock(impl_->mutex);

    auto it = impl_->schedules.find(level);
    if (it == impl_->schedules.end()) {
        return false;
    }

    const auto& schedule = it->second;
    const int64_t interval_ms =
        static_cast<int64_t>(schedule.interval_days) * 24 * 3600 * 1000;
    const int64_t elapsed_ms = getCurrentTimeMs() - last_rotation_ms;

    return elapsed_ms >= interval_ms;
}

/**
 * @brief Get Next Rotation Time.
 * @param[in] level Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end().
 */
int64_t KeyRotationScheduler::getNextRotationTime(SecurityLevel level) {
    std::lock_guard<std::mutex> lock(impl_->mutex);

    auto it = impl_->schedules.find(level);
    if (it == impl_->schedules.end()) {
        return 0;
    }

    const auto& schedule = it->second;
    const int64_t interval_ms =
        static_cast<int64_t>(schedule.interval_days) * 24 * 3600 * 1000;

    return schedule.last_check_ms + interval_ms;
}

/**
 * @brief Trigger Rotation.
 * @param[in] level Input parameter.
 * @details Calls: lock(), find(), end(), getCurrentTimeMs(), callback(), persistRotationState().
 */
void KeyRotationScheduler::triggerRotation(SecurityLevel level) {
    std::lock_guard<std::mutex> lock(impl_->mutex);

    auto it = impl_->schedules.find(level);
    if (it == impl_->schedules.end()) {
        return;
    }

    auto& schedule = it->second;
    const int64_t now = getCurrentTimeMs();
    schedule.last_check_ms = now;

    if (schedule.callback) {
        try {
            schedule.callback(level, true, "");
        } catch (...) {}
    }

    persistRotationState(level);
}

/**
 * @brief Scheduler Loop.
 * @details Calls: lock(), getCurrentTimeMs(), callback(), persistRotationState(), cv_lock(), wait_for(), std::chrono::seconds(), load().
 */
void KeyRotationScheduler::schedulerLoop() {
    while (impl_->running) {
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);

            const int64_t now_ms = getCurrentTimeMs();
            for (auto& pair : impl_->schedules) {
                auto& schedule = pair.second;

                if (!schedule.auto_rotate || !schedule.callback) {
                    continue;
                }

                const int64_t interval_ms =
                    static_cast<int64_t>(schedule.interval_days) * 24 * 3600 * 1000;

                if (now_ms - schedule.last_check_ms >= interval_ms) {
                    try {
                        schedule.callback(schedule.level, true, "");
                    } catch (...) {
                        // Callback must not propagate exceptions.
                    }

                    schedule.last_check_ms = now_ms;
                    persistRotationState(schedule.level);
                }
            }
        }

        std::unique_lock<std::mutex> cv_lock(impl_->cv_mutex);
        impl_->cv.wait_for(
            cv_lock,
            std::chrono::seconds(impl_->check_interval_seconds),
            [this]() { return !impl_->running.load(); }
        );
    }
}

int64_t KeyRotationScheduler::getCurrentTimeMs() const {
    auto now = std::chrono::system_clock::now();
    auto duration = now.time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

/**
 * @brief --------------------------------------------------------------------------- Persistence helpers (called with mutex held) ---------------------------------------------------------------------------
 * @param[in] level Input parameter.
 * @details Calls: find(), end(), securityLevelToString(), put(), dump().
 */

void KeyRotationScheduler::persistRotationState(SecurityLevel level) {
    if (!impl_->store) {
      return;
    }

    auto it = impl_->schedules.find(level);
    if (it == impl_->schedules.end()) {
      return;
    }

    const auto& sched = it->second;
    nlohmann::json j;
    j["last_check_ms"] = sched.last_check_ms;
    j["interval_days"] = sched.interval_days;

    const std::string key =
        "user_storage:rotation_state:" + securityLevelToString(level);
    impl_->store->put(key, j.dump());
}

/**
 * @brief Load Rotation State.
 * @param[in] level Input parameter.
 * @details Calls: find(), end(), securityLevelToString(), get(), nlohmann::json::parse(), contains().
 */
void KeyRotationScheduler::loadRotationState(SecurityLevel level) {
    if (!impl_->store) {
      return;
    }

    auto it = impl_->schedules.find(level);
    if (it == impl_->schedules.end()) {
      return;
    }

    const std::string key =
        "user_storage:rotation_state:" + securityLevelToString(level);
    std::string json_value = {};
    if (!impl_->store->get(key, json_value)) {
      return;
    }

    try {
        auto j = nlohmann::json::parse(json_value);
        if (j.contains("last_check_ms")) {
            it->second.last_check_ms = j["last_check_ms"].get<int64_t>();
        }
        if (j.contains("interval_days")) {
            it->second.interval_days = j["interval_days"].get<int>();
        }
    } catch (...) {
        // Ignore corrupted persisted state.
    }
}

} // namespace user_storage
} // namespace plugins
} // namespace themis
