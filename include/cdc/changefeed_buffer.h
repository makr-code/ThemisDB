/**
 * @file changefeed_buffer.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB Changefeed Auto-Batching Buffer
 * 
 * Automatic buffering of CDC events for batch processing with compression.
 * Analogous to TSAutoBuffer for time series and VectorAutoBuffer for vectors.
 * 
 * Features:
 * - Configurable buffer size and flush intervals
 * - Per-event-type buffering
 * - Thread-safe operation
 * - Automatic flush on size/time thresholds
 * - Optional Zstd compression for event payloads
 * - Integration with existing Changefeed
 * 
 * Copyright (c) 2025 VCC-URN Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include "cdc/cdc_metrics.h"
#include "cdc/dead_letter_queue.h"
#include <deque>
#include <map>
#include <mutex>
#include <atomic>
#include <thread>
#include <condition_variable>
#include <chrono>
#include <memory>

namespace themis {
using namespace themis::cdc;

struct ChangefeedBufferConfig {
    // Canonical feature gate. A disabled buffer never starts, admits, flushes,
    // or retains a DLQ handoff path.
    bool enabled = true;

    // Buffer size thresholds
    size_t max_events_per_buffer = 500;       // Max events per buffer before flush
    size_t max_total_events = 5000;           // Max total buffered events across all types
    
    // Time-based flush
    std::chrono::milliseconds flush_interval{1000};  // Auto-flush every 1 second (low latency for CDC)
    
    // Memory management
    size_t max_memory_bytes = 50 * 1024 * 1024;  // 50 MB max buffer memory
    
    // Performance tuning
    bool async_flush = true;                  // Flush in background thread
    size_t flush_batch_size = 250;           // Events per flush operation
    
    // Compression for event payloads
    bool compress_payloads = true;            // Zstd compression for large payloads
    size_t compression_threshold_bytes = 1024;  // Compress payloads > 1KB
    
    // Retry and error handling
    int max_retry_attempts = 3;               // Max retries for failed flushes
    std::chrono::milliseconds retry_backoff_ms{100};  // Initial backoff for retries
    bool exponential_backoff = true;          // Use exponential backoff for retries
    
    // Rate limiting
    bool enable_rate_limiting = false;        // Enable rate limiting
    size_t max_events_per_second = 10000;    // Max events per second (0 = unlimited)
    std::chrono::milliseconds rate_limit_window{1000};  // Rate limit window
};

struct ChangefeedBufferStats {
    std::atomic<uint64_t> events_buffered{0};
    std::atomic<uint64_t> events_flushed{0};
    std::atomic<uint64_t> flush_count{0};
    std::atomic<uint64_t> auto_flush_count{0};
    std::atomic<uint64_t> manual_flush_count{0};
    std::atomic<uint64_t> size_triggered_flush{0};
    std::atomic<uint64_t> time_triggered_flush{0};
    std::atomic<uint64_t> buffer_overflow_count{0};
    std::atomic<uint64_t> compressed_payloads{0};
    std::atomic<uint64_t> retry_attempts{0};         // Total retry attempts
    std::atomic<uint64_t> retry_successes{0};        // Successful retries
    std::atomic<uint64_t> retry_failures{0};         // Failed retries (exhausted)
    std::atomic<uint64_t> flush_errors{0};           // Total flush errors
    std::atomic<uint64_t> rate_limited_events{0};    // Events delayed by rate limiting
    std::atomic<uint64_t> events_dead_lettered{0};    // Events durably transferred to a DLQ
    
    size_t current_buffer_size{0};
    size_t current_buffer_memory{0};
    double avg_compression_ratio{1.0};
    
    std::chrono::steady_clock::time_point last_flush_time;
    
    // Stats are returned as a value snapshot. Atomic counters retain their
    // existing accessor shape while the snapshot itself is isolated from
    // subsequent buffer mutations.
    ChangefeedBufferStats(const ChangefeedBufferStats& other);
    ChangefeedBufferStats& operator=(const ChangefeedBufferStats& other);
    ChangefeedBufferStats(ChangefeedBufferStats&&) noexcept = delete;
    ChangefeedBufferStats& operator=(ChangefeedBufferStats&&) noexcept = delete;
    ChangefeedBufferStats() = default;
};

class ChangefeedBuffer {
public:
#ifdef THEMIS_TEST_BUILD
    struct TestHooks {
        /**
         * @brief Force feed writes to fail for deterministic failure-path tests.
         * @param enabled Whether subsequent feed write attempts fail.
         */
        static void failFeedWrites(bool enabled) noexcept;

        /**
         * @brief Force DLQ enqueue to fail for deterministic failure-path tests.
         * @param enabled Whether subsequent DLQ enqueue attempts fail.
         */
        static void failDlqEnqueue(bool enabled) noexcept;
    };
#endif

    explicit ChangefeedBuffer(Changefeed* changefeed, 
                              ChangefeedBufferConfig config = ChangefeedBufferConfig{});
    
    ~ChangefeedBuffer() noexcept;
    
    // Non-copyable, non-movable (contains threads)
    ChangefeedBuffer(const ChangefeedBuffer&) = delete;
    ChangefeedBuffer& operator=(const ChangefeedBuffer&) = delete;
    ChangefeedBuffer(ChangefeedBuffer&&) = delete;
    ChangefeedBuffer& operator=(ChangefeedBuffer&&) = delete;
    
    /**
     * @brief Start.
     */
    void start();
    
    /**
     * @brief Stop admission and worker processing, then perform a final flush.
     * @throws CDCException when any accepted event remains without Changefeed
     *         publication or durable DLQ handoff. Resolved entries are removed
     *         and unresolved entries stay buffered for retry.
     */
    void stop();
    
    /**
     * @brief Accept an event into the bounded, volatile in-memory buffer.
     * @param[in] event Event to accept. Its key must be non-empty and the
     *        admission must fit the configured count and byte bounds.
     * @return The accepted event with sequence zero. Sequence zero means the
     *         event has not yet been published to the Changefeed. If an
     *         in-admission threshold flush fails, `_cdc_flush_pending=true`
     *         explicitly marks the retained event as pending.
     * @throws CDCException with BUFFER_NOT_RUNNING outside the started
     *         lifecycle or BUFFER_OVERFLOW when admission fails. A post-admission
     *         threshold-flush failure is not an admission rejection and is
     *         returned as pending metadata.
     * @note Acceptance alone is not an at-least-once guarantee. The buffer
     *       retains ownership until feed publication or durable DLQ transfer.
     * @thread_safety Concurrent calls are admitted in one serialized order.
     */
    Changefeed::ChangeEvent recordEvent(Changefeed::ChangeEvent event);
    
    /**
     * @brief Publish buffered events in admission order.
     * @return Number published to the Changefeed; durable DLQ handoffs are not
     *         included.
     * @throws CDCException when an event remains without either durable outcome.
     */
    size_t flush();
    
    /**
     * @brief Flush For.
     * @param[in] event_type Input parameter.
     * @return Return value.
     */
    size_t flushFor(Changefeed::ChangeEventType event_type);
    
    /**
     * @brief Get Stats.
     * @return Return value.
     */
    ChangefeedBufferStats getStats() const;
    
    const CDCMetrics& getMetrics() const { return metrics_; }

    /**
     * @brief Return a coherent metrics value snapshot.
     * @return JSON snapshot isolated from later metric mutations.
     * @thread_safety Safe concurrently with record and flush operations.
     */
    nlohmann::json getMetricsSnapshot() const;
    
    /**
     * @brief Reset Metrics.
     * @details Calls: reset().
     */
    void resetMetrics();
    
    ChangefeedBufferConfig getConfig() const;
    
    /**
     * @brief Set Config.
     * @param[in] config Input parameter.
     */
    void setConfig(const ChangefeedBufferConfig& config);
    
    bool isRunning() const { return running_.load(); }
    bool isEnabled() const;

    /**
     * @brief Set Dead Letter Queue.
     * @param[in,out] dlq Input/output parameter.
     * @details Implements setDeadLetterQueue without additional internal calls.
     */
    /**
     * @brief Attach or detach the borrowed dead-letter queue.
     * @param[in] dlq Borrowed queue; must outlive active flush operations.
     * @thread_safety May be called concurrently with snapshot and flush calls.
     */
    void setDeadLetterQueue(cdc::DeadLetterQueue* dlq);

    /**
     * @brief Return the currently attached borrowed dead-letter queue.
     * @return The queue pointer snapshot, or nullptr.
     * @thread_safety Returns a synchronized pointer snapshot; the caller owns its lifetime.
     */
    cdc::DeadLetterQueue* getDeadLetterQueue() const;

private:
#ifdef THEMIS_TEST_BUILD
    static std::atomic<bool> test_fail_feed_writes_;
    static std::atomic<bool> test_fail_dlq_enqueue_;
#endif

    class RecordOperationGuard {
    public:
        explicit RecordOperationGuard(ChangefeedBuffer& buffer);
        ~RecordOperationGuard();
        RecordOperationGuard(const RecordOperationGuard&) = delete;
        RecordOperationGuard& operator=(const RecordOperationGuard&) = delete;

    private:
        ChangefeedBuffer& buffer_;
        bool active_ = false;
    };

    // Dead-letter queue (optional, not owned)
    cdc::DeadLetterQueue* dlq_ = nullptr;
    // Buffered event wrapper
    struct BufferedEvent {
        Changefeed::ChangeEvent event;
        std::chrono::steady_clock::time_point timestamp;
        uint64_t admission_order = 0;
        size_t memory_bytes = 0;
        bool compressed = false;
        
        BufferedEvent(const Changefeed::ChangeEvent& e, uint64_t order = 0)
            : event(e), timestamp(std::chrono::steady_clock::now()),
              admission_order(order) {
            // Rough memory estimate
            memory_bytes = sizeof(Changefeed::ChangeEvent) + 
                          event.key.size() + 
                          (event.value.has_value() ? event.value->size() : 0) +
                          (event.before_snapshot.has_value() ? event.before_snapshot->size() : 0) +
                          (event.after_snapshot.has_value() ? event.after_snapshot->size() : 0) +
                          event.metadata.dump().size();
        }
    };
    
    // Per-event-type buffer
    struct EventTypeBuffer {
        std::deque<BufferedEvent> events;
        std::chrono::steady_clock::time_point first_event_time;
        size_t memory_bytes = 0;
        
        /**
         * @brief Add.
         * @param[in] event Input parameter.
         * @details Calls: empty(), std::chrono::steady_clock::now(), push_back(), std::move().
         */
        void add(BufferedEvent&& event) {
            if (events.empty()) {
                first_event_time = std::chrono::steady_clock::now();
            }
            memory_bytes += event.memory_bytes;
            events.push_back(std::move(event));
        }
        
        /**
         * @brief Clear.
         * @details Implements clear without additional internal calls.
         */
        void clear() {
            events.clear();
            memory_bytes = 0;
        }
    };
    
    Changefeed* changefeed_;
    ChangefeedBufferConfig config_;
    
    // Buffer storage: map[event_type -> buffer]
    std::map<Changefeed::ChangeEventType, EventTypeBuffer> buffers_;
    mutable std::mutex buffers_mutex_;
    uint64_t next_admission_order_ = 1;
    
    // Background flush thread
    std::atomic<bool> running_{false};
    std::thread flush_thread_;
    std::condition_variable flush_cv_;
    std::recursive_mutex flush_mutex_;
    std::mutex flush_wait_mutex_;
    
    // Statistics
    ChangefeedBufferStats stats_;
    
    // Enhanced metrics (P1 feature)
    CDCMetrics metrics_;
    mutable std::mutex metrics_mutex_;
    
    // Helper functions
    /**
     * @brief Make Buffer Key.
     * @param[in] event Input parameter.
     * @return Return value.
     */
    std::string makeBufferKey(const Changefeed::ChangeEvent& event) const;
    /**
     * @brief Flush Thread.
     */
    void flushThread();
    size_t flushInternal();
    /**
     * @brief Flush Buffer.
     * @param[in] event_type Input parameter.
     * @param[in,out] buffer Input/output parameter.
     * @return Return value.
     */
    struct FlushResult {
        size_t flushed = 0;
        size_t failed = 0;
        size_t dead_lettered = 0;
        size_t memory_flushed = 0;
    };
    FlushResult flushBuffer(EventTypeBuffer& buffer,
                            const ChangefeedBufferConfig& config,
                            cdc::DeadLetterQueue* dlq);
    /**
     * @brief Should Flush Buffer.
     * @param[in] buffer Input parameter.
     * @return True when the operation succeeds.
     */
    bool shouldFlushBuffer(const EventTypeBuffer& buffer) const;
    /**
     * @brief Should Flush Global.
     * @return True when the operation succeeds.
     */
    bool shouldFlushGlobal() const;
    
    // Rate limiting helper
    /**
     * @brief Check whether a user exceeds the current rate limit.
     * @return True when the user remains within the configured limit.
     */
    bool checkRateLimit();
    void beginRecordOperation();
    void endRecordOperation() noexcept;
    bool persistRetainedToDeadLetterQueue() noexcept;
    
    // Compression helpers
    /**
     * @brief Compress Payload.
     * @param[in] payload Input parameter.
     * @return Return value.
     */
    std::string compressPayload(const std::string& payload);
    /**
     * @brief Decompress Payload.
     * @param[in] compressed Input parameter.
     * @return Return value.
     */
    std::string decompressPayload(const std::string& compressed);
    
    // Rate limiting state
    std::chrono::steady_clock::time_point rate_limit_window_start_;
    std::atomic<size_t> events_in_current_window_{0};
    std::mutex rate_limit_mutex_;

    // Lifecycle operations are admitted independently of the data lock so
    // stop() can wait for producers without holding a lock across callbacks.
    std::mutex lifecycle_mutex_;
    std::mutex record_lifecycle_mutex_;
    std::condition_variable record_lifecycle_cv_;
    size_t active_record_operations_{0};
};

} // namespace themis
