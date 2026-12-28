/**
 * @file shared_worker_pool.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.18
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <mutex>
#include <functional>
#include <atomic>
#include <vector>
#include <memory>
#include <nlohmann/json.hpp>
#include <tbb/task_arena.h>
#include <tbb/task_group.h>

using json = nlohmann::json;

namespace themis {
namespace llm {

class SharedWorkerPool {
public:
    struct Config {
        size_t num_threads    = 0;
        size_t max_queue_size = 10000;
    };

    SharedWorkerPool();
    /**
     * @brief Shared Worker Pool.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit SharedWorkerPool(const Config& config);
    ~SharedWorkerPool();

    SharedWorkerPool(const SharedWorkerPool&)            = delete;
    SharedWorkerPool& operator=(const SharedWorkerPool&) = delete;

    bool submit(std::function<void()> task, int priority = 0);

    /**
     * @brief Queue Depth.
     * @return Return value.
     */
    size_t   queueDepth()      const;
    /**
     * @brief Tasks Completed.
     * @return Return value.
     */
    uint64_t tasksCompleted()  const;
    /**
     * @brief Num Threads.
     * @return Return value.
     */
    size_t   numThreads()      const;

    /**
     * @brief Get Metrics.
     * @return Return value.
     */
    json getMetrics() const;

    /**
     * @brief Shutdown.
     */
    void shutdown();
    /**
     * @brief Is Running.
     * @return True when the operation succeeds.
     */
    bool isRunning() const;

private:
    std::unique_ptr<oneapi::tbb::task_arena> arena_;
    std::unique_ptr<oneapi::tbb::task_group> tasks_;
    mutable std::mutex task_group_mutex_;
    std::atomic<bool>        running_{true};
    std::atomic<size_t>      tasks_pending_{0};
    std::atomic<uint64_t>    tasks_completed_{0};

    Config config_;
};

} // namespace llm
} // namespace themis
