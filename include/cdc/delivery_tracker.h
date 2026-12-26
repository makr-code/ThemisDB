/**
 * @file delivery_tracker.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC At-Least-Once Delivery Tracker
 *
 * Tracks in-flight change events delivered to consumers and provides
 * redelivery of unacknowledged events, implementing at-least-once delivery
 * semantics for CDC streams.
 *
 * Design:
 *  - Caller delivers events to a named consumer via trackDelivery().
 *  - Consumer acknowledges receipt via acknowledge() or acknowledgeUpTo().
 *  - Events not acknowledged within the configured ack_timeout are returned
 *    by getPendingRedelivery() so the caller can re-send them.
 *  - With RocksDB storage, pending events, retry attempts, ACK progress and
 *    wall-clock delivery times are restored after reconnect/restart.
 *  - An optional redelivery callback is invoked by a background thread when
 *    events exceed their ack deadline.
 *
 * Durable schema: `cdc_delivery_state:v1:<id-length>:<scoped-id>` stores one
 * versioned JSON record containing the ACK cursor, highest delivered sequence,
 * pending ChangeEvents, retry attempts and Unix-millisecond delivery times.
 * The older `cdc_delivery_ack:v1:` record is written atomically as migration
 * evidence but is never consulted when versioned state exists.
 *
 * Thread-safety: all public methods are thread-safe.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"

#include <chrono>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <condition_variable>
#include <atomic>
#include <vector>
#include <cstdint>
#include <optional>

namespace rocksdb {
class TransactionDB;
}

namespace themis {
namespace cdc {

struct DeliveryTrackerConfig {
    std::chrono::milliseconds ack_timeout{30000};

    std::chrono::milliseconds recheck_interval{5000};

    uint32_t max_redelivery_attempts{0};

    size_t max_pending_per_consumer{10000};
};

struct ConsumerDeliveryStats {
    std::string consumer_id;
    size_t pending_count{0};           ///< Events awaiting acknowledgement
    uint64_t total_accepted{0};        ///< Cumulative events admitted in-flight
    uint64_t total_delivered{0};       ///< Cumulative events delivered
    uint64_t total_acknowledged{0};    ///< Cumulative events acknowledged
    uint64_t total_redeliveries{0};    ///< Cumulative redelivery attempts
    uint64_t total_expired{0};         ///< Events dropped after max_redelivery_attempts
};

class DeliveryTracker {
public:
    using RedeliveryCallback =
        std::function<void(const std::string& consumer_id,
                           const std::vector<Changefeed::ChangeEvent>& events)>;

    explicit DeliveryTracker(DeliveryTrackerConfig config = {},
                             RedeliveryCallback callback = nullptr,
                             rocksdb::TransactionDB* storage_db = nullptr);

    /**
     * @brief Return the last durable cumulative ACK for a consumer.
     *
     * The versioned consumer state is authoritative. The legacy ACK-only key
     * is consulted only when no versioned state exists, as migration evidence.
     *
     * @param consumer_id Identifier of the consumer.
     * @return Durable ACK sequence, or zero if no offset is recorded.
     * @throws std::runtime_error if storage cannot be read or durable state is
     *         malformed.
     */
    [[nodiscard]] uint64_t getAcknowledgedUpTo(
        const std::string& consumer_id) const;

    ~DeliveryTracker();

    // Non-copyable, non-movable (owns thread + mutex state)
    DeliveryTracker(const DeliveryTracker&) = delete;
    DeliveryTracker& operator=(const DeliveryTracker&) = delete;

    /**
     * @brief Start.
     */
    void start();

    /**
     * @brief Stop.
     */
    void stop();

    /**
     * @brief Durably admit delivered events for a scoped consumer.
     * @param consumer_id Stable tenant/principal/collection-scoped identity.
     * @param events Events emitted to the consumer.
     * @return True when the operation succeeds, including durable commit.
     * @note Durable state is committed before in-memory pending state changes.
     *       Duplicate and already-acknowledged sequences are ignored.
     */
    bool trackDelivery(const std::string& consumer_id,
                       const std::vector<Changefeed::ChangeEvent>& events);

    /**
     * @brief Cumulatively acknowledge one delivered sequence.
     * @param consumer_id Stable scoped consumer identity.
     * @param sequence Highest sequence to acknowledge cumulatively.
     * @return True only when the ACK and pending removal were committed.
     * @note Unknown, stale, duplicate or undelivered sequences return false.
     *       Storage state remains unchanged when persistence fails.
     */
    bool acknowledge(const std::string& consumer_id, uint64_t sequence);

    /**
     * @brief Durably acknowledge and remove all pending sequences through a cursor.
     * @param consumer_id Stable scoped consumer identity.
     * @param up_to_sequence Cumulative ACK boundary.
     * @return Number of pending events removed by this committed ACK.
     * @throws std::invalid_argument if the sequence exceeds events delivered to
     *         this scoped consumer or its durable acknowledged sequence.
     * @throws std::runtime_error if durable state cannot be loaded or committed.
     */
    size_t acknowledgeUpTo(const std::string& consumer_id, uint64_t up_to_sequence);

    /**
     * @brief Claim bounded eligible pending events for redelivery.
     * @param consumer_id Stable scoped consumer identity.
     * @param timeout_override Optional replacement for the configured timeout.
     * @param max_events Maximum number of events admitted to the claim.
     * @param max_serialized_bytes Maximum serialized SSE frame bytes.
     * @return Claimed events in sequence order.
     * @throws std::runtime_error if durable state cannot be loaded or the claim
     *         (including attempt/timestamp advancement or expiry removal)
     *         cannot be committed.
     * @note A successful claim durably advances its wall-clock delivery time
     *       and attempt count before events are returned to the caller.
     */
    std::vector<Changefeed::ChangeEvent> getPendingRedelivery(
        const std::string& consumer_id,
       std::optional<std::chrono::milliseconds> timeout_override = std::nullopt,
       size_t max_events = std::numeric_limits<size_t>::max(),
       size_t max_serialized_bytes =
           std::numeric_limits<size_t>::max());

    /// @brief Return all currently unacknowledged sequences without mutating
    ///        retry timestamps or attempt counts.
    /// @throws std::runtime_error if durable consumer state is unreadable or
    ///         malformed.
    [[nodiscard]] std::vector<uint64_t> getPendingSequences(
       const std::string& consumer_id) const;

    /// @brief Check whether every eligible redelivery fits one response.
    /// @param consumer_id Scoped consumer identity.
    /// @param timeout_override Optional ACK timeout override.
    /// @param max_events Maximum admitted event count.
    /// @param max_serialized_bytes Maximum serialized SSE frame bytes.
    /// @return True when no eligible event is omitted; no retry state mutates.
    [[nodiscard]] bool pendingRedeliveryFits(
       const std::string& consumer_id,
       std::optional<std::chrono::milliseconds> timeout_override,
       size_t max_events,
       size_t max_serialized_bytes) const;

    /**
     * @brief Remove a consumer and both durable versioned and migration keys.
     * @param consumer_id Stable scoped consumer identity.
     * @throws std::runtime_error if the durable deletion cannot be committed.
     * @note In-memory state is erased only after the durable deletion commits.
     */
    void removeConsumer(const std::string& consumer_id);

    /**
     * @brief Return consumer statistics, loading durable state on first access.
     * @param consumer_id Stable scoped consumer identity.
     * @return Statistics, or no value for an unknown consumer.
     * @throws std::runtime_error if durable state is unreadable or malformed.
     */
    std::optional<ConsumerDeliveryStats> getStats(const std::string& consumer_id) const;

    /**
     * @brief Get All Stats.
     * @return Return value.
     */
    std::vector<ConsumerDeliveryStats> getAllStats() const;

    /**
     * @brief Consumer Count.
     * @return Return value.
     */
    size_t consumerCount() const;

private:
    struct PendingEvent {
        Changefeed::ChangeEvent event;
        std::chrono::system_clock::time_point delivered_at;
        uint32_t attempt{1};  ///< Delivery attempt count (1 = first delivery)
    };

    struct ConsumerState {
        std::map<uint64_t, PendingEvent> pending;
        uint64_t acknowledged_up_to{0};
        uint64_t highest_delivered_sequence{0};
        uint64_t total_accepted{0};
        uint64_t total_delivered{0};
        uint64_t total_acknowledged{0};
        uint64_t total_redeliveries{0};
        uint64_t total_expired{0};
    };

    DeliveryTrackerConfig config_;
    RedeliveryCallback redelivery_callback_;
    rocksdb::TransactionDB* storage_db_{nullptr};

    mutable std::mutex mutex_;
    mutable std::map<std::string, ConsumerState> consumers_;

    std::atomic<bool> running_{false};
    std::thread redelivery_thread_;
    std::condition_variable cv_;
    std::mutex cv_mutex_;

    std::string ackKey(const std::string& consumer_id) const;
    std::string stateKey(const std::string& consumer_id) const;
    [[nodiscard]] std::optional<ConsumerState> loadConsumerState(
        const std::string& consumer_id) const;
    [[nodiscard]] bool loadOrCacheConsumerState(
        const std::string& consumer_id,
        ConsumerState& state) const;
    [[nodiscard]] std::string serializeConsumerState(
        const ConsumerState& state) const;
    [[nodiscard]] ConsumerState deserializeConsumerState(
        const std::string& serialized,
        const std::string& consumer_id) const;
    void persistConsumerState(const std::string& consumer_id,
                              const ConsumerState& state) const;
    void deleteConsumerState(const std::string& consumer_id) const;

    /**
     * @brief Redelivery Thread Func.
     */
    void redeliveryThreadFunc();
    /**
     * @brief Check And Redeliver.
     */
    void checkAndRedeliver();
};

} // namespace cdc
} // namespace themis
