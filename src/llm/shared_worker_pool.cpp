#include "llm/shared_worker_pool.h"

#include <tbb/task_arena.h>
#include <tbb/task_group.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <utility>

namespace themis::llm {

SharedWorkerPool::SharedWorkerPool()
    : SharedWorkerPool(Config{}) {}

SharedWorkerPool::SharedWorkerPool(const Config& config)
    : config_(config) {
    const auto available = oneapi::tbb::this_task_arena::max_concurrency();
    config_.num_threads =
        config_.num_threads == 0
            ? static_cast<size_t>(std::max(1, available))
            : config_.num_threads;
    arena_ = std::make_unique<oneapi::tbb::task_arena>(
        static_cast<int>(config_.num_threads));
    tasks_ = std::make_unique<oneapi::tbb::task_group>();
    spdlog::info("SharedWorkerPool started with {} oneTBB workers",
                 config_.num_threads);
}

SharedWorkerPool::~SharedWorkerPool() {
    shutdown();
}

bool SharedWorkerPool::submit(std::function<void()> task, int priority) {
    (void)priority; // TBB owns CPU scheduling and work stealing.
    if (!task) return false;

    std::lock_guard<std::mutex> lock(task_group_mutex_);
    if (!running_.load(std::memory_order_acquire) ||
        tasks_pending_.load(std::memory_order_relaxed) >=
            config_.max_queue_size) {
        return false;
    }
    tasks_pending_.fetch_add(1, std::memory_order_relaxed);
    arena_->execute([this, callable = std::move(task)] {
        tasks_->run([this, callable = std::move(callable)]() {
            try {
                callable();
            } catch (const std::exception& error) {
                spdlog::error("SharedWorkerPool oneTBB task failed: {}",
                              error.what());
            } catch (...) {
                spdlog::error(
                    "SharedWorkerPool oneTBB task failed with unknown error");
            }
            tasks_completed_.fetch_add(1, std::memory_order_relaxed);
            tasks_pending_.fetch_sub(1, std::memory_order_relaxed);
        });
    });
    return true;
}

size_t SharedWorkerPool::queueDepth() const {
    return tasks_pending_.load(std::memory_order_relaxed);
}

uint64_t SharedWorkerPool::tasksCompleted() const {
    return tasks_completed_.load(std::memory_order_relaxed);
}

size_t SharedWorkerPool::numThreads() const {
    return config_.num_threads;
}

json SharedWorkerPool::getMetrics() const {
    return {
        {"backend", "intel-onetbb"},
        {"num_threads", config_.num_threads},
        {"queue_depth", queueDepth()},
        {"tasks_completed", tasks_completed_.load(std::memory_order_relaxed)},
        {"running", isRunning()}
    };
}

void SharedWorkerPool::shutdown() {
    {
        std::lock_guard<std::mutex> lock(task_group_mutex_);
        if (!running_.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
    }
    arena_->execute([this] { tasks_->wait(); });
}

bool SharedWorkerPool::isRunning() const {
    return running_.load(std::memory_order_acquire);
}

} // namespace themis::llm
