/**
 * @file changefeed_buffer.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/changefeed_buffer.h"
#include "cdc/cdc_error.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/zstd_codec.h"
#include <algorithm>

namespace themis {
using namespace themis::cdc;

namespace {

class LockedScopedTimer {
public:
    LockedScopedTimer(std::mutex& mutex, cdc::LatencyHistogram& histogram)
        : mutex_(mutex), histogram_(histogram),
          start_(std::chrono::steady_clock::now()) {}

    ~LockedScopedTimer() {
        const auto duration = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start_);
        std::lock_guard<std::mutex> lock(mutex_);
        histogram_.record(static_cast<uint64_t>(duration.count()));
    }

    LockedScopedTimer(const LockedScopedTimer&) = delete;
    LockedScopedTimer& operator=(const LockedScopedTimer&) = delete;

private:
    std::mutex& mutex_;
    cdc::LatencyHistogram& histogram_;
    std::chrono::steady_clock::time_point start_;
};

} // namespace

#ifdef THEMIS_TEST_BUILD
std::atomic<bool> ChangefeedBuffer::test_fail_feed_writes_{false};
std::atomic<bool> ChangefeedBuffer::test_fail_dlq_enqueue_{false};

void ChangefeedBuffer::TestHooks::failFeedWrites(bool enabled) noexcept {
    test_fail_feed_writes_.store(enabled);
}

void ChangefeedBuffer::TestHooks::failDlqEnqueue(bool enabled) noexcept {
    test_fail_dlq_enqueue_.store(enabled);
}
#endif

// ===== ChangefeedBuffer Implementation =====

ChangefeedBuffer::RecordOperationGuard::RecordOperationGuard(ChangefeedBuffer& buffer)
    : buffer_(buffer) {
    buffer_.beginRecordOperation();
    active_ = true;
}

ChangefeedBuffer::RecordOperationGuard::~RecordOperationGuard() {
    if (active_) {
        buffer_.endRecordOperation();
    }
}

ChangefeedBufferStats::ChangefeedBufferStats(const ChangefeedBufferStats& other) {
    *this = other;
}

ChangefeedBufferStats& ChangefeedBufferStats::operator=(const ChangefeedBufferStats& other) {
    if (this == &other) {
        return *this;
    }

    events_buffered.store(other.events_buffered.load());
    events_flushed.store(other.events_flushed.load());
    flush_count.store(other.flush_count.load());
    auto_flush_count.store(other.auto_flush_count.load());
    manual_flush_count.store(other.manual_flush_count.load());
    size_triggered_flush.store(other.size_triggered_flush.load());
    time_triggered_flush.store(other.time_triggered_flush.load());
    buffer_overflow_count.store(other.buffer_overflow_count.load());
    compressed_payloads.store(other.compressed_payloads.load());
    retry_attempts.store(other.retry_attempts.load());
    retry_successes.store(other.retry_successes.load());
    retry_failures.store(other.retry_failures.load());
    flush_errors.store(other.flush_errors.load());
    rate_limited_events.store(other.rate_limited_events.load());
    events_dead_lettered.store(other.events_dead_lettered.load());
    current_buffer_size = other.current_buffer_size;
    current_buffer_memory = other.current_buffer_memory;
    avg_compression_ratio = other.avg_compression_ratio;
    last_flush_time = other.last_flush_time;
    return *this;
}

ChangefeedBuffer::ChangefeedBuffer(Changefeed* changefeed, 
                                   ChangefeedBufferConfig config)
    : changefeed_(changefeed), config_(std::move(config)) {
    if (!changefeed_) {
        throw std::invalid_argument("ChangefeedBuffer: changefeed cannot be null");
    }
    stats_.last_flush_time = std::chrono::steady_clock::now();
    rate_limit_window_start_ = std::chrono::steady_clock::now();
}

ChangefeedBuffer::~ChangefeedBuffer() noexcept {
    try {
        if (running_.load()) {
            stop();
        } else {
            // A prior stop() can have reported a partial final flush while
            // retaining its unresolved tail. Retry even when a future disabled
            // state was requested so accepted events do not become unreachable.
            // setConfig() rejects disabling while events remain retained.
            flush();
        }
    } catch (...) {
        // Stop/flush did not transfer every accepted event. Attempt the durable
        // pre-destruction owner transfer before releasing volatile ownership.
    }
    if (getStats().current_buffer_size != 0) {
        if (persistRetainedToDeadLetterQueue()) {
            return;
        }
        THEMIS_ERROR(
            "ChangefeedBuffer destruction rejected with unresolved accepted "
            "events because publication and durable DLQ handoff both failed; "
            "terminating to preserve fail-closed ownership");
        std::terminate();
    }
}

/**
 * @brief Start.
 * @details Calls: exchange(), THEMIS_WARN(), THEMIS_INFO(), count(), std::thread().
 */
void ChangefeedBuffer::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (!isEnabled()) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "ChangefeedBuffer is disabled");
    }
    if (running_.exchange(true)) {
        THEMIS_WARN("ChangefeedBuffer already running");
        return;
    }
    
    const auto config = getConfig();
    THEMIS_INFO("Starting ChangefeedBuffer with max_events={}, flush_interval={}ms",
                config.max_events_per_buffer,
                config.flush_interval.count());

    if (config.async_flush) {
        try {
            flush_thread_ = std::thread(&ChangefeedBuffer::flushThread, this);
        } catch (...) {
            running_.store(false);
            throw;
        }
    }
}

/**
 * @brief Stop.
 * @details Calls: exchange(), THEMIS_INFO(), notify_all(), joinable(), join(), flush().
 */
void ChangefeedBuffer::stop() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    const bool was_running = running_.exchange(false);

    {
        std::unique_lock<std::mutex> operation_lock(record_lifecycle_mutex_);
        record_lifecycle_cv_.wait(operation_lock, [this] {
            return active_record_operations_ == 0;
        });
    }
    
    if (was_running) {
        THEMIS_INFO("Stopping ChangefeedBuffer...");
    }
    
    // Wake up flush thread
    if (was_running) {
        flush_cv_.notify_all();
    }
    
    // Safe blocking join: the worker only waits on flush_cv_. After clearing
    // running_ and notifying above, the thread wakes promptly and exits.
    if (flush_thread_.joinable()) {
        flush_thread_.join();
    }
    
    // Final flush of remaining events
    size_t flushed = flush();
    THEMIS_INFO("ChangefeedBuffer stopped, final flush: {} events", flushed);
}

std::string ChangefeedBuffer::makeBufferKey(const Changefeed::ChangeEvent& event) const {
    // Use event type as buffer key
    switch (event.type) {
        case Changefeed::ChangeEventType::EVENT_PUT: return "PUT";
        case Changefeed::ChangeEventType::EVENT_DELETE: return "DELETE";
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT: return "TX_COMMIT";
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK: return "TX_ROLLBACK";
        default: return "UNKNOWN";
    }
}

/**
 * @brief Record Event.
 * @param[in] event Input parameter.
 * @return Return value.
 * @details Calls: CDC_MEASURE_LATENCY(), Tracer::startSpan(), setAttribute(), makeBufferKey(), empty(), THEMIS_WARN(), checkRateLimit(), has_value().
 */
Changefeed::ChangeEvent ChangefeedBuffer::recordEvent(Changefeed::ChangeEvent event) {
    RecordOperationGuard operation_guard(*this);
    LockedScopedTimer latency_timer(metrics_mutex_, metrics_.record_event_latency);
    
    auto span = Tracer::startSpan("ChangefeedBuffer.recordEvent");
    span.setAttribute("key", event.key);
    span.setAttribute("type", makeBufferKey(event));

    if (event.key.empty()) {
        THEMIS_WARN("ChangefeedBuffer: Event key cannot be empty");
        {
            std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
            metrics_.errors++;
        }
        return event;  // Return as-is
    }
    
    ChangefeedBufferConfig config;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        config = config_;
    }

    // Apply rate limiting if enabled
    if (config.enable_rate_limiting) {
        checkRateLimit();
    }
    
    // Compress large payloads if enabled
    bool compressed_payload = false;
    size_t original_payload_size = 0;
    size_t compressed_payload_size = 0;
    if (config.compress_payloads && event.value.has_value()) {
        size_t payload_size = event.value->size();
        if (payload_size > config.compression_threshold_bytes) {
            LockedScopedTimer compression_timer(
                metrics_mutex_, metrics_.compression_latency);
            try {
                auto compressed_data = utils::zstd_compress(*event.value, 3);
                if (!compressed_data.empty() && compressed_data.size() < payload_size) {
                    event.value = std::string(compressed_data.begin(), compressed_data.end());
                    event.metadata["_compressed"] = true;
                    compressed_payload_size = compressed_data.size();
                    original_payload_size = payload_size;
                    compressed_payload = true;
                }
            } catch (const std::exception& e) {
                THEMIS_WARN("Compression failed for event (key={}): {}. Storing uncompressed.",
                           event.key, e.what());
                {
                    std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                    metrics_.errors++;
                }
                // Continue with uncompressed payload
            }
        }
    }

    BufferedEvent buffered_event(event);
    const size_t buffered_size = buffered_event.memory_bytes;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        config = config_;

        const bool count_limit_exceeded =
            config.max_total_events > 0 &&
            stats_.current_buffer_size >= config.max_total_events;
        const bool memory_limit_exceeded =
            config.max_memory_bytes > 0 &&
            (buffered_size > config.max_memory_bytes ||
             stats_.current_buffer_memory > config.max_memory_bytes - buffered_size);

        if (count_limit_exceeded) {
            stats_.buffer_overflow_count++;
            {
                std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                metrics_.errors++;
            }
            throw error::bufferOverflow(stats_.current_buffer_size + 1,
                                        config.max_total_events);
        }
        if (memory_limit_exceeded) {
            stats_.buffer_overflow_count++;
            {
                std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                metrics_.errors++;
            }
            throw error::bufferOverflow(stats_.current_buffer_memory,
                                        config.max_memory_bytes);
        }

        if (compressed_payload) {
            stats_.compressed_payloads++;
            {
                std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                metrics_.compression_count++;
            }
            const double ratio =
                static_cast<double>(original_payload_size) / compressed_payload_size;
            const auto compressed_count = stats_.compressed_payloads.load();
            stats_.avg_compression_ratio =
                (stats_.avg_compression_ratio * (compressed_count - 1) + ratio) /
                compressed_count;
        }

        buffered_event.admission_order = next_admission_order_++;
        auto& buffer = buffers_[event.type];
        buffer.add(std::move(buffered_event));

        stats_.events_buffered++;
        stats_.current_buffer_size++;
        stats_.current_buffer_memory += buffered_size;

        // Track throughput only for admitted events.
        size_t event_size = event.value.has_value() ? event.value->size() : 0;
        {
            std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
            metrics_.throughput.recordEvent(event_size);
            metrics_.events_recorded++;
        }

        if (config.max_events_per_buffer > 0 &&
            buffer.events.size() >= config.max_events_per_buffer) {
            stats_.size_triggered_flush++;
        }
    }

    if (config.async_flush && running_.load()) {
        flush_cv_.notify_one();
    }

    // Preserve synchronous per-event-buffer thresholds without making
    // max_total_events/max_memory_bytes a post-check best-effort limit.
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        const auto it = buffers_.find(event.type);
        if (it != buffers_.end() &&
            config.max_events_per_buffer > 0 &&
            it->second.events.size() >= config.max_events_per_buffer) {
            // Capacity has already been reserved by this admission. Flush
            // outside the buffer lock through the public serialization path.
        } else {
            event.sequence = 0;
            return event;
        }
    }
    try {
        flush();
    } catch (const CDCException& error) {
        THEMIS_WARN(
            "ChangefeedBuffer: threshold flush failed after event acceptance "
            "(key='{}', code={}): {}",
            event.key,
            static_cast<int>(error.code()),
            error.what());
        event.sequence = 0;
        event.metadata["_cdc_flush_pending"] = true;
        return event;
    }

    event.sequence = 0;
    return event;
}

/**
 * @brief Flush.
 * @return Return value.
 * @details Calls: flushInternal().
 */
size_t ChangefeedBuffer::flush() {
    if (!isEnabled()) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "ChangefeedBuffer is disabled");
    }
    auto flushed = flushInternal();
    if (flushed > 0) {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        stats_.manual_flush_count++;
    }
    return flushed;
}

/**
 * @brief Flush For.
 * @param[in] event_type Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), empty(), flushBuffer().
 */
size_t ChangefeedBuffer::flushFor(Changefeed::ChangeEventType event_type) {
    std::lock_guard<std::recursive_mutex> flush_lock(flush_mutex_);
    if (!isEnabled()) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "ChangefeedBuffer is disabled");
    }

    ChangefeedBufferConfig config;
    EventTypeBuffer pending;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        config = config_;
        auto it = buffers_.find(event_type);
        if (it == buffers_.end() || it->second.events.empty()) {
            return 0;
        }
        pending.events.swap(it->second.events);
        pending.memory_bytes = it->second.memory_bytes;
        pending.first_event_time = it->second.first_event_time;
        it->second.memory_bytes = 0;
    }

    cdc::DeadLetterQueue* dlq;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        dlq = dlq_;
    }
    auto result = flushBuffer(pending, config, dlq);
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        stats_.events_flushed += result.flushed;
        stats_.events_dead_lettered += result.dead_lettered;
        stats_.current_buffer_size -= result.flushed + result.dead_lettered;
        stats_.current_buffer_memory -= result.memory_flushed;
        auto& live_buffer = buffers_[event_type];
        for (auto it = pending.events.rbegin(); it != pending.events.rend(); ++it) {
            live_buffer.events.push_front(std::move(*it));
        }
        live_buffer.memory_bytes += pending.memory_bytes;
        stats_.flush_count++;
        stats_.manual_flush_count++;
        stats_.last_flush_time = std::chrono::steady_clock::now();
    }

    if (result.failed > 0) {
        throw CDCException(ErrorCode::BUFFER_FLUSH_FAILED, ErrorSeverity::FAILURE,
                           "Failed to flush buffered CDC events",
                           "failed=" + std::to_string(result.failed));
    }
    return result.flushed;
}

/**
 * @brief Flush Internal.
 * @param[in] lock_held Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), lock(), empty(), flushBuffer(), std::chrono::steady_clock::now(), THEMIS_DEBUG(), size().
 */
size_t ChangefeedBuffer::flushInternal() {
    auto span = Tracer::startSpan("ChangefeedBuffer.flush");

    std::lock_guard<std::recursive_mutex> flush_lock(flush_mutex_);
    ChangefeedBufferConfig config;
    EventTypeBuffer pending;
    size_t pending_event_types = 0;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        config = config_;
        for (auto& [event_type, buffer] : buffers_) {
            if (buffer.events.empty()) {
                continue;
            }
            ++pending_event_types;
            if (pending.first_event_time == std::chrono::steady_clock::time_point{} ||
                buffer.first_event_time < pending.first_event_time) {
                pending.first_event_time = buffer.first_event_time;
            }
            pending.memory_bytes += buffer.memory_bytes;
            while (!buffer.events.empty()) {
                pending.events.push_back(std::move(buffer.events.front()));
                buffer.events.pop_front();
            }
            buffer.memory_bytes = 0;
        }
    }

    if (pending.events.empty()) {
        return 0;
    }

    std::sort(pending.events.begin(), pending.events.end(),
              [](const BufferedEvent& lhs, const BufferedEvent& rhs) {
                  return lhs.admission_order < rhs.admission_order;
              });

    cdc::DeadLetterQueue* dlq;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        dlq = dlq_;
    }
    const auto result = flushBuffer(pending, config, dlq);

    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        for (auto it = pending.events.rbegin(); it != pending.events.rend(); ++it) {
            auto& live_buffer = buffers_[it->event.type];
            live_buffer.events.push_front(std::move(*it));
            live_buffer.memory_bytes += it->memory_bytes;
            if (live_buffer.first_event_time == std::chrono::steady_clock::time_point{}) {
                live_buffer.first_event_time = pending.first_event_time;
            }
        }

        stats_.events_flushed += result.flushed;
        stats_.events_dead_lettered += result.dead_lettered;
        stats_.current_buffer_size -= result.flushed + result.dead_lettered;
        stats_.current_buffer_memory -= result.memory_flushed;
        stats_.flush_count++;
        stats_.last_flush_time = std::chrono::steady_clock::now();
    }

    THEMIS_DEBUG("Flushed {} total events from {} buffers ({} failed)",
                 result.flushed, pending_event_types, result.failed);

    if (result.failed > 0) {
        throw CDCException(ErrorCode::BUFFER_FLUSH_FAILED, ErrorSeverity::FAILURE,
                           "Failed to flush buffered CDC events",
                           "failed=" + std::to_string(result.failed));
    }
    return result.flushed;
}

/**
 * @brief Flush Buffer.
 * @param[in] event_type Input parameter.
 * @param[in,out] buffer Input/output parameter.
 * @return Return value.
 * @details Calls: CDC_MEASURE_LATENCY(), empty(), Tracer::startSpan(), setAttribute(), size(), contains(), has_value(), compressed_data().
 */
ChangefeedBuffer::FlushResult ChangefeedBuffer::flushBuffer(
    EventTypeBuffer& buffer,
    const ChangefeedBufferConfig& config,
    cdc::DeadLetterQueue* dlq) {
    LockedScopedTimer latency_timer(metrics_mutex_, metrics_.flush_latency);
    
    if (buffer.events.empty()) {
        return {};
    }
    
    auto span = Tracer::startSpan("ChangefeedBuffer.flushBuffer");
    span.setAttribute("events", static_cast<int64_t>(buffer.events.size()));
    
    // The detached queue remains the capacity reservation while I/O runs.
    // Successful entries are removed permanently; failed entries are rebuilt
    // in their original order and returned to the live queue by the caller.
    FlushResult result;
    EventTypeBuffer failed_events;
    while (!buffer.events.empty()) {
        BufferedEvent buffered_event = std::move(buffer.events.front());
        buffer.events.pop_front();
        bool recorded = false;
        int retry_count = 0;
        std::string last_error = {};
        Changefeed::ChangeEvent delivery_event = buffered_event.event;

        // Canonicalize compressed payloads before either destination observes
        // the event. A decoding failure cannot be repaired by feed retries and
        // therefore keeps ownership in this buffer unless a later operator
        // repair/retry succeeds.
        bool canonical_payload = true;
        if (delivery_event.metadata.contains("_compressed") &&
            delivery_event.metadata["_compressed"] == true) {
            if (!delivery_event.value.has_value()) {
                canonical_payload = false;
                last_error = "compressed event has no payload";
            } else {
                LockedScopedTimer decompression_timer(
                    metrics_mutex_, metrics_.decompression_latency);
                try {
                    const std::vector<uint8_t> compressed_data(
                        delivery_event.value->begin(), delivery_event.value->end());
                    const auto decompressed = utils::zstd_decompress(compressed_data);
                    if (decompressed.empty()) {
                        canonical_payload = false;
                        last_error = "decompression returned empty result";
                    } else {
                        delivery_event.value =
                            std::string(decompressed.begin(), decompressed.end());
                        delivery_event.metadata.erase("_compressed");
                        {
                            std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                            metrics_.decompression_count++;
                        }
                    }
                } catch (const std::exception& e) {
                    canonical_payload = false;
                    last_error = e.what();
                }
            }
            if (!canonical_payload) {
                {
                    std::lock_guard<std::mutex> lock(buffers_mutex_);
                    stats_.flush_errors++;
                }
                {
                    std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                    metrics_.errors++;
                }
                THEMIS_ERROR("Decompression failed for event key={}: {}",
                             delivery_event.key, last_error);
            }
        }

        while (canonical_payload && !recorded &&
               retry_count <= config.max_retry_attempts) {
            try {
                // Try to record the event
#ifdef THEMIS_TEST_BUILD
                if (test_fail_feed_writes_.load()) {
                    throw std::runtime_error("forced feed write failure");
                }
#endif
                changefeed_->recordEvent(delivery_event);
                result.flushed++;
                result.memory_flushed += buffered_event.memory_bytes;
                recorded = true;
                {
                    std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                    metrics_.events_flushed++;
                }
                
                if (retry_count > 0) {
                    {
                        std::lock_guard<std::mutex> lock(buffers_mutex_);
                        stats_.retry_successes++;
                    }
                    {
                        std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                        metrics_.retries++;
                    }
                    THEMIS_DEBUG("Successfully recorded event after {} retries", retry_count);
                }
            } catch (const std::exception& e) {
                retry_count++;
                {
                    std::lock_guard<std::mutex> lock(buffers_mutex_);
                    stats_.retry_attempts++;
                }
                {
                    std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                    metrics_.retries++;
                }
                last_error = e.what();
                
                if (retry_count <= config.max_retry_attempts) {
                    // Calculate backoff duration with maximum cap
                    auto backoff = config.retry_backoff_ms;
                    if (config.exponential_backoff && retry_count > 1) {
                        // Cap exponential backoff to prevent overflow (max 30 seconds)
                        int exponent = std::min(retry_count - 1, 8);  // 2^8 = 256
                        long long exponential_backoff_ms = static_cast<long long>(config.retry_backoff_ms.count()) * (1LL << exponent);
                        backoff = std::chrono::milliseconds(
                            std::min(exponential_backoff_ms, 30000LL)
                        );
                    }
                    
                    THEMIS_WARN("Failed to record event (attempt {}/{}): {}. Retrying after {}ms",
                               retry_count, config.max_retry_attempts + 1, e.what(), backoff.count());
                    
                    std::this_thread::sleep_for(backoff);
                } else {
                    THEMIS_ERROR("Failed to record event after {} attempts: {}", retry_count, e.what());
                    {
                        std::lock_guard<std::mutex> lock(buffers_mutex_);
                        stats_.retry_failures++;
                        stats_.flush_errors++;
                    }
                    {
                        std::lock_guard<std::mutex> metrics_lock(metrics_mutex_);
                        metrics_.errors++;
                    }
                    // Note: failed++ will be done below if !recorded
                }
            }
        }
        
        if (!recorded) {
            bool durably_handed_off = false;
            // A compressed event that could not be canonicalized remains
            // buffer-owned. Otherwise, a successful DLQ enqueue transfers
            // ownership and removes this entry from the retry queue.
            if (canonical_payload && dlq) {
                try {
#ifdef THEMIS_TEST_BUILD
                    if (test_fail_dlq_enqueue_.load()) {
                        throw std::runtime_error("forced DLQ enqueue failure");
                    }
#endif
                    dlq->enqueue(delivery_event, last_error, retry_count);
                    durably_handed_off = true;
                    result.dead_lettered++;
                    result.memory_flushed += buffered_event.memory_bytes;
                } catch (const std::exception& dlq_ex) {
                    THEMIS_ERROR("DeadLetterQueue enqueue failed for event key={}: {}",
                                 buffered_event.event.key, dlq_ex.what());
                }
            }
            if (!durably_handed_off) {
                result.failed = 1 + buffer.events.size();
                failed_events.add(std::move(buffered_event));
                while (!buffer.events.empty()) {
                    failed_events.add(std::move(buffer.events.front()));
                    buffer.events.pop_front();
                }
                break;
            }
        }
    }

    buffer.events.swap(failed_events.events);
    buffer.memory_bytes = failed_events.memory_bytes;
    buffer.first_event_time = failed_events.first_event_time;

    if (result.failed > 0) {
        THEMIS_WARN("Failed to flush {} event(s); retained them for retry",
                    result.failed);
    }

    return result;
}

bool ChangefeedBuffer::shouldFlushBuffer(const EventTypeBuffer& buffer) const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    // Size threshold
    if (buffer.events.size() >= static_cast<size_t>(config_.max_events_per_buffer)) {
        return true;
    }
    
    // Time threshold
    auto age = std::chrono::steady_clock::now() - buffer.first_event_time;
    if (age >= config_.flush_interval) {
        return true;
    }
    
    return false;
}

bool ChangefeedBuffer::shouldFlushGlobal() const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    // Total events threshold
    if (config_.max_total_events > 0 &&
        stats_.current_buffer_size >= config_.max_total_events) {
        return true;
    }
    
    // Memory threshold
    if (config_.max_memory_bytes > 0 &&
        stats_.current_buffer_memory >= config_.max_memory_bytes) {
        return true;
    }
    
    // Time-based: check if oldest buffer is ready
    auto now = std::chrono::steady_clock::now();
    auto time_since_flush = now - stats_.last_flush_time;
    if (time_since_flush >= config_.flush_interval) {
        return true;
    }
    
    return false;
}

/**
 * @brief Flush Thread.
 * @details Calls: THEMIS_INFO(), load(), lock(), wait_for(), shouldFlushGlobal(), unlock(), flushInternal(), THEMIS_DEBUG().
 */
void ChangefeedBuffer::flushThread() {
    THEMIS_INFO("ChangefeedBuffer flush thread started");
    
    while (running_.load()) {
        std::unique_lock<std::mutex> lock(flush_wait_mutex_);
        const auto config = getConfig();

        // Wait for flush interval or notification
        flush_cv_.wait_for(lock, config.flush_interval, [this] {
            return !running_.load() || shouldFlushGlobal();
        });
        
        if (!running_.load()) {
            break;
        }
        
        // Check if we need to flush
        if (shouldFlushGlobal()) {
            lock.unlock();  // Release before flushing
            
            try {
                size_t flushed = flushInternal();
                if (flushed > 0) {
                    {
                        std::lock_guard<std::mutex> lock(buffers_mutex_);
                        stats_.auto_flush_count++;
                        stats_.time_triggered_flush++;
                    }
                    THEMIS_DEBUG("Auto-flushed {} events", flushed);
                }
            } catch (const std::exception& e) {
                THEMIS_ERROR("Background ChangefeedBuffer flush failed: {}", e.what());
            }
        }
    }
    
    THEMIS_INFO("ChangefeedBuffer flush thread stopped");
}

ChangefeedBufferStats ChangefeedBuffer::getStats() const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    return ChangefeedBufferStats(stats_);
}

ChangefeedBufferConfig ChangefeedBuffer::getConfig() const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    return config_;
}

nlohmann::json ChangefeedBuffer::getMetricsSnapshot() const {
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    return metrics_.toJson();
}

void ChangefeedBuffer::resetMetrics() {
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    metrics_.reset();
}

void ChangefeedBuffer::setDeadLetterQueue(cdc::DeadLetterQueue* dlq) {
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    if (dlq && !config_.enabled) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "Cannot attach a DLQ while ChangefeedBuffer is disabled");
    }
    dlq_ = dlq;
}

cdc::DeadLetterQueue* ChangefeedBuffer::getDeadLetterQueue() const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    return dlq_;
}

void ChangefeedBuffer::beginRecordOperation() {
    std::lock_guard<std::mutex> lock(record_lifecycle_mutex_);
    if (!running_.load()) {
        throw CDCException(ErrorCode::BUFFER_NOT_RUNNING, ErrorSeverity::FAILURE,
                           "ChangefeedBuffer not running");
    }
    ++active_record_operations_;
}

void ChangefeedBuffer::endRecordOperation() noexcept {
    {
        std::lock_guard<std::mutex> lock(record_lifecycle_mutex_);
        if (active_record_operations_ > 0) {
            --active_record_operations_;
        }
    }
    record_lifecycle_cv_.notify_all();
}

/**
 * @brief Set Config.
 * @param[in] config Input parameter.
 * @details Calls: lock(), THEMIS_INFO(), count().
 */
void ChangefeedBuffer::setConfig(const ChangefeedBufferConfig& config) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::lock_guard<std::recursive_mutex> flush_lock(flush_mutex_);
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    if (running_.load() && config.enabled != config_.enabled) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "ChangefeedBuffer feature state cannot change while running");
    }
    if (!config.enabled && stats_.current_buffer_size != 0) {
        throw CDCException(
            ErrorCode::BUFFER_FLUSH_FAILED,
            ErrorSeverity::FAILURE,
            "Cannot disable ChangefeedBuffer with retained accepted events",
            "events=" + std::to_string(stats_.current_buffer_size) +
            "; bytes=" + std::to_string(stats_.current_buffer_memory));
    }
    config_ = config;
    if (!config_.enabled) {
        dlq_ = nullptr;
    }
    
    THEMIS_INFO("ChangefeedBuffer config updated: max_events={}, flush_interval={}ms",
                config_.max_events_per_buffer,
                config_.flush_interval.count());
}

bool ChangefeedBuffer::isEnabled() const {
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    return config_.enabled;
}

bool ChangefeedBuffer::persistRetainedToDeadLetterQueue() noexcept {
    try {
        std::lock_guard<std::recursive_mutex> flush_lock(flush_mutex_);
        std::vector<BufferedEvent> retained;
        cdc::DeadLetterQueue* attached_dlq = nullptr;
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            attached_dlq = dlq_;
            for (auto& [type, buffer] : buffers_) {
                retained.insert(
                    retained.end(),
                    std::make_move_iterator(buffer.events.begin()),
                    std::make_move_iterator(buffer.events.end()));
            }
        }
        std::sort(
            retained.begin(), retained.end(),
            [](const BufferedEvent& lhs, const BufferedEvent& rhs) {
                return lhs.admission_order < rhs.admission_order;
            });

        std::vector<Changefeed::ChangeEvent> events;
        events.reserve(retained.size());
        for (const auto& buffered : retained) {
            Changefeed::ChangeEvent delivery_event = buffered.event;
            delivery_event.sequence = 0;
            events.push_back(std::move(delivery_event));
        }
        const auto persist_batch =
            [&](cdc::DeadLetterQueue& queue) {
                return queue.enqueueBatch(
                    events,
                    "buffer teardown before successful publication",
                    0);
            };
        if (attached_dlq) {
            try {
                (void)persist_batch(*attached_dlq);
            } catch (...) {
                cdc::DeadLetterQueue emergency_dlq(
                    changefeed_->db_, changefeed_->cf_);
                (void)persist_batch(emergency_dlq);
            }
        } else {
            cdc::DeadLetterQueue emergency_dlq(
                changefeed_->db_, changefeed_->cf_);
            (void)persist_batch(emergency_dlq);
        }

        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            for (auto& [type, buffer] : buffers_) {
                buffer.clear();
            }
            stats_.events_dead_lettered += retained.size();
            stats_.current_buffer_size = 0;
            stats_.current_buffer_memory = 0;
        }
        return true;
    } catch (const std::exception& error) {
        THEMIS_ERROR(
            "ChangefeedBuffer: pre-destruction DLQ ownership transfer failed: {}",
            error.what());
    } catch (...) {
        THEMIS_ERROR(
            "ChangefeedBuffer: pre-destruction DLQ ownership transfer failed "
            "with an unknown error");
    }
    return false;
}

/**
 * @brief Compress Payload.
 * @param[in] payload Input parameter.
 * @return Return value.
 * @details Calls: utils::zstd_compress(), empty(), std::string(), begin(), end().
 */
std::string ChangefeedBuffer::compressPayload(const std::string& payload) {
    auto compressed = utils::zstd_compress(payload, 3);
    if (compressed.empty()) {
        return payload;  // Return original if compression fails
    }
    return std::string(compressed.begin(), compressed.end());
}

/**
 * @brief Decompress Payload.
 * @param[in] compressed Input parameter.
 * @return Return value.
 * @details Calls: compressed_data(), begin(), end(), utils::zstd_decompress(), empty(), std::string().
 */
std::string ChangefeedBuffer::decompressPayload(const std::string& compressed) {
    std::vector<uint8_t> compressed_data(compressed.begin(), compressed.end());
    auto decompressed = utils::zstd_decompress(compressed_data);
    if (decompressed.empty()) {
        return compressed;  // Return original if decompression fails
    }
    return std::string(decompressed.begin(), decompressed.end());
}

/**
 * @brief Check whether a user exceeds the current rate limit.
 * @return True when the user remains within the configured limit.
 * @details Calls: lock(), std::chrono::steady_clock::now(), store(), load(), count(), THEMIS_DEBUG(), std::this_thread::sleep_for().
 */
bool ChangefeedBuffer::checkRateLimit() {
    const auto config = getConfig();
    if (!config.enable_rate_limiting || config.max_events_per_second == 0) {
        return true;  // Rate limiting disabled
    }
    
    std::lock_guard<std::mutex> lock(rate_limit_mutex_);
    
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - rate_limit_window_start_
    );
    
    // Reset window if it has expired
    if (elapsed >= config.rate_limit_window) {
        rate_limit_window_start_ = now;
        events_in_current_window_.store(0);
    }
    
    // Check if we're within the limit
    size_t current_count = events_in_current_window_.load();
    if (current_count >= config.max_events_per_second) {
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            stats_.rate_limited_events++;
        }
        
        // Calculate how long to wait
        auto wait_time = config.rate_limit_window - elapsed;
        if (wait_time.count() > 0) {
            THEMIS_DEBUG("Rate limit reached, waiting {}ms", wait_time.count());
            std::this_thread::sleep_for(wait_time);
            
            // Reset window after waiting
            rate_limit_window_start_ = std::chrono::steady_clock::now();
            events_in_current_window_.store(0);
        }
    }
    
    events_in_current_window_++;
    return true;
}

} // namespace themis
