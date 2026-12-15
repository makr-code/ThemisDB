/**
 * @file continuous_query_engine.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.1
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "query/continuous_query_engine_impl.h"
#include "utils/logger.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <thread>

namespace {
static constexpr std::size_t kMaxRegisteredQueries = 1'000;

static constexpr std::size_t kMaxInjectQueueDepth = 100'000;
} // anonymous namespace

namespace themis {
namespace query {

// ──────────────────────────────────────────────────────────────────────────────
// ResultQueue
// ──────────────────────────────────────────────────────────────────────────────

ResultQueue::ResultQueue(size_t capacity) : capacity_(capacity) {}

/**
 * @brief Push.
 * @param[in] item Input parameter.
 * @details Calls: lock(), size(), pop_front(), push_back(), std::move(), notify_one().
 */
void ResultQueue::push(CQResult item) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (cancelled_.load(std::memory_order_acquire)) {
        return;
    }
    if (queue_.size() >= capacity_) {
        // Drop oldest to prevent unbounded growth
        queue_.pop_front();
    }
    queue_.push_back(std::move(item));
    cv_.notify_one();
}

/**
 * @brief Pop.
 * @param[in] timeout Input parameter.
 * @return Return value.
 * @details Calls: lock(), wait_for(), empty(), load(), std::move(), front(), pop_front().
 */
std::optional<CQResult> ResultQueue::pop(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_for(lock, timeout, [this] {
            return !queue_.empty() || cancelled_.load(std::memory_order_acquire);
        })) {
        return std::nullopt;  // timeout
    }
    if (cancelled_.load(std::memory_order_acquire) && queue_.empty()) {
        return std::nullopt;
    }
    auto item = std::move(queue_.front());
    queue_.pop_front();
    return item;
}

void ResultQueue::cancel() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_.store(true, std::memory_order_release);
    }
    cv_.notify_all();
}

size_t ResultQueue::depth() const noexcept {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

bool ResultQueue::isCancelled() const noexcept {
    return cancelled_.load(std::memory_order_acquire);
}

// ──────────────────────────────────────────────────────────────────────────────
// CQResultStreamImpl
// ──────────────────────────────────────────────────────────────────────────────

CQResultStreamImpl::CQResultStreamImpl(std::shared_ptr<ResultQueue> queue)
    : queue_(std::move(queue)) {}

bool CQResultStreamImpl::hasMore() const noexcept {
    return !queue_->isCancelled();
}

/**
 * @brief Next.
 * @param[in] timeout Input parameter.
 * @return Return value.
 * @details Calls: pop().
 */
std::optional<CQResult> CQResultStreamImpl::next(
    std::chrono::milliseconds timeout) {
    return queue_->pop(timeout);
}

void CQResultStreamImpl::cancel() noexcept {
    queue_->cancel();
}

size_t CQResultStreamImpl::queueDepth() const noexcept {
    return queue_->depth();
}

// ──────────────────────────────────────────────────────────────────────────────
// ContinuousQueryEngineImpl — lifecycle
// ──────────────────────────────────────────────────────────────────────────────

ContinuousQueryEngineImpl::ContinuousQueryEngineImpl(
    std::chrono::milliseconds tick_interval)
    : tick_interval_(tick_interval) {
    startLoop();
}

ContinuousQueryEngineImpl::~ContinuousQueryEngineImpl() {
    stopLoop();

    std::unordered_map<std::string, QueryRegistryEntry> retired;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        retired.swap(registry_);
    }

    std::vector<std::shared_ptr<ResultQueue>> subscribers;
    for (auto& [name, entry] : retired) {
        subscribers.insert(subscribers.end(),
                           std::make_move_iterator(entry.subscribers.begin()),
                           std::make_move_iterator(entry.subscribers.end()));
    }
    for (auto& queue : subscribers) {
        queue->cancel();
    }
}

/**
 * @brief Start Loop.
 * @details Calls: store(), std::thread(), load(), lock(), wait_for(), tickOnce().
 */
void ContinuousQueryEngineImpl::startLoop() {
    running_.store(true, std::memory_order_release);
    loop_thread_ = std::thread([this] {
        while (running_.load(std::memory_order_acquire)) {
            {
                std::unique_lock<std::mutex> lock(loop_mutex_);
                loop_cv_.wait_for(lock, tick_interval_, [this] {
                    return !running_.load(std::memory_order_acquire);
                });
            }
            if (running_.load(std::memory_order_acquire)) {
                tickOnce();
            }
        }
    });
}

/**
 * @brief Stop Loop.
 * @details Wakes the loop and joins it before engine state is destroyed.
 */
void ContinuousQueryEngineImpl::stopLoop() {
    {
        std::lock_guard<std::mutex> lock(loop_mutex_);
        running_.store(false, std::memory_order_release);
    }
    loop_cv_.notify_all();
    if (loop_thread_.joinable()) {
        loop_thread_.join();
    }
}

// ──────────────────────────────────────────────────────────────────────────────
// ContinuousQueryEngineImpl — registerQuery / dropQuery / subscribe
// ──────────────────────────────────────────────────────────────────────────────

Result<ContinuousQueryEngine::ContinuousQueryHandle>
ContinuousQueryEngineImpl::registerQuery(ContinuousQuerySpec spec) {
    // Compile plan (performs validation)
    auto plan_result = planner_.compile(spec);
    if (!plan_result) {
        return tl::unexpected(plan_result.error());
    }

    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(registry_mutex_);
    if (registry_.size() >= kMaxRegisteredQueries) {
        return Err<ContinuousQueryHandle>(
            errors::ErrorCode::ERR_QUERY_INVALID,
            "continuous query registry is full (max " +
                std::to_string(kMaxRegisteredQueries) + ")");
    }
    if (registry_.count(spec.name)) {
        return Err<ContinuousQueryHandle>(
            errors::ErrorCode::ERR_QUERY_INVALID,
            "continuous query already registered: " + spec.name);
    }

    QueryRegistryEntry entry;
    entry.spec     = spec;
    entry.plan     = std::move(*plan_result);
    entry.synopsis = std::make_unique<SynopsisStore>(
        spec.max_window_tuples, spec.max_window_bytes);
    entry.watermark = std::make_unique<CQWatermark>(spec.allowed_lateness_ms);

    // Populate info
    entry.info.name               = spec.name;
    entry.info.source_collection  = spec.source_collection;
    entry.info.window             = spec.window;
    entry.info.result_mode        = spec.result_mode;
    entry.info.registered_at      = std::chrono::system_clock::now();

    const auto name = spec.name;
    registry_.emplace(name, std::move(entry));
    return name;
}

/**
 * @brief Drop Query.
 * @param[in] name Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), ErrVoid(), cancel(), erase(), OkVoid().
 */
Result<void> ContinuousQueryEngineImpl::dropQuery(const std::string& name) {
    decltype(registry_)::node_type removed;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        auto it = registry_.find(name);
        if (it == registry_.end()) {
            return ErrVoid(errors::ErrorCode::ERR_QUERY_INVALID,
                           "continuous query not found: " + name);
        }
        removed = registry_.extract(it);
    }
    auto subscribers = std::move(removed.mapped().subscribers);
    for (auto& q : subscribers) {
        q->cancel();
    }
    return OkVoid();
}

Result<ContinuousQueryEngine::ResultStreamPtr>
ContinuousQueryEngineImpl::subscribe(const std::string& name,
                                      ResultMode /*mode*/) {
    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(registry_mutex_);
    auto it = registry_.find(name);
    if (it == registry_.end()) {
        return Err<ResultStreamPtr>(errors::ErrorCode::ERR_QUERY_INVALID,
                                    "continuous query not found: " + name);
    }
    auto queue  = std::make_shared<ResultQueue>();
    auto stream = std::make_shared<CQResultStreamImpl>(queue);
    it->second.subscribers.push_back(std::move(queue));
    return Ok(std::static_pointer_cast<CQResultStream>(stream));
}

std::vector<ContinuousQueryInfo>
ContinuousQueryEngineImpl::listQueries() const {
    std::vector<std::pair<ContinuousQueryInfo,
                          std::vector<std::shared_ptr<ResultQueue>>>> entries;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        entries.reserve(registry_.size());
        for (const auto& [name, entry] : registry_) {
            entries.emplace_back(entry.info, entry.subscribers);
        }
    }
    std::vector<ContinuousQueryInfo> result;
    result.reserve(entries.size());
    for (auto& [info, subscribers] : entries) {
        size_t total_depth = 0;
        for (const auto& q : subscribers) {
            total_depth += q->depth();
        }
        info.result_queue_depth = total_depth;
        result.push_back(info);
    }
    return result;
}

/**
 * @brief Inject Tuple.
 * @param[in] collection Input parameter.
 * @param[in] tuple Input parameter.
 * @param[in] event_ts Input parameter.
 * @details Calls: lock(), size(), pop_front(), push_back().
 */
void ContinuousQueryEngineImpl::injectTuple(const std::string& collection,
                                             const std::string& tuple,
                                             int64_t            event_ts) {
    std::lock_guard<std::mutex> lock(inject_mutex_);
    if (inject_queue_.size() >= kMaxInjectQueueDepth) {
        // Drop oldest entry to prevent unbounded memory growth
        inject_queue_.pop_front();
    }
    inject_queue_.push_back({collection, tuple, event_ts});
}


/**
 * @brief Tick Once.
 * @details Calls: inj_lock(), empty(), reg_lock(), observe(), insert(), std::move(), push(), clear().
 */
void ContinuousQueryEngineImpl::tickOnce() {
    // [WAVE3B-FIX: lock-order deadlock in tickOnce()]
    // Refactor to avoid holding inject_mutex_ and registry_mutex_ simultaneously.
    // First, extract pending injections with only inject_mutex_ held.
    // Then, process them and run evaluation with only registry_mutex_ held.
    // This eliminates the lock-order deadlock risk that occurs when:
    //   Thread A: holds inject_mutex_, waits for registry_mutex_
    //   Thread B: holds registry_mutex_, tries to acquire inject_mutex_

    // Step 1: Drain the injection queue (requires only inject_mutex_)
    std::deque<IncomingTuple> pending_injections;
    {
        std::lock_guard<std::mutex> inj_lock(inject_mutex_);
        if (!inject_queue_.empty()) {
            pending_injections = std::move(inject_queue_);
            inject_queue_.clear();
        }
    }  // Release inject_mutex_ before acquiring registry_mutex_

    std::unordered_map<std::shared_ptr<ResultQueue>, std::deque<CQResult>> deliveries;
    auto stage = [&deliveries](const std::shared_ptr<ResultQueue>& queue,
                               const CQResult& result) {
        auto& pending = deliveries[queue];
        if (pending.size() >= kDefaultResultQueueCapacity) {
            pending.pop_front();
        }
        pending.push_back(result);
    };
    // Step 2: Process injections and run evaluation (requires only registry_mutex_)
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        
        // Process pending injections
        for (auto& incoming : pending_injections) {
            for (auto& [name, entry] : registry_) {
                if (entry.spec.source_collection == incoming.collection) {
                    entry.watermark->observe(incoming.event_ts_us);
                    SynopsisTuple st{incoming.event_ts_us, incoming.payload};
                    const bool ok = entry.synopsis->insert(std::move(st));
                    if (ok) {
                        // Emit addition to all subscribers (DELTA / CHANGES)
                        if (entry.spec.result_mode == ResultMode::DELTA ||
                            entry.spec.result_mode == ResultMode::CHANGES) {
                            CQResult r{incoming.payload, false};
                            for (auto& q : entry.subscribers) {
                                stage(q, r);
                            }
                        }
                        entry.info.tuples_processed++;
                    }
                }
            }
        }

        // Run the evaluation plan for each registered query
        for (auto& [name, entry] : registry_) {
            // Build a transient ContinuousQueryState by temporarily
            // transferring real ownership into state.  The RAII guard
            // restores ownership unconditionally on exit (normal or exception),
            // preventing double-free from aliased unique_ptr ownership.
            ContinuousQueryState state;
            state.spec      = entry.spec;
            state.info      = entry.info;
            state.synopsis  = std::move(entry.synopsis);
            state.watermark = std::move(entry.watermark);

            struct OwnershipGuard {
                ContinuousQueryState& state;
                QueryRegistryEntry&   entry;
                ~OwnershipGuard() noexcept {
                    entry.synopsis  = std::move(state.synopsis);
                    entry.watermark = std::move(state.watermark);
                }
            } guard{state, entry};

            std::vector<CQResult> tick_results;
            entry.plan.evaluate(state, tick_results);

            entry.info = state.info;
            // Push results to all subscriber queues
            for (const auto& r : tick_results) {
                for (auto& q : entry.subscribers) {
                    stage(q, r);
                }
            }

        }
    }
    for (auto& [queue, results] : deliveries) {
        for (auto& result : results) {
            queue->push(std::move(result));
        }
    }
}


/**
 * @brief Make Continuous Query Engine.
 * @param[in] tick_interval Input parameter.
 * @return Return value.
 * @details Implements makeContinuousQueryEngine without additional internal calls.
 */
std::unique_ptr<ContinuousQueryEngine> makeContinuousQueryEngine(
    std::chrono::milliseconds tick_interval) {
    return std::make_unique<ContinuousQueryEngineImpl>(tick_interval);
}

}  // namespace query
}  // namespace themis
