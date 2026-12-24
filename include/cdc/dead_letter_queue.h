/**
 * @file dead_letter_queue.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC Dead-Letter Queue
 *
 * Persistent storage for CDC change events that could not be delivered
 * after exhausting all retry attempts. Entries can be inspected, replayed
 * (re-recorded to the originating Changefeed), or removed.
 *
 * Storage layout (RocksDB):
 *   Key:   "dlq:{20-digit-zero-padded-sequence}"
 *   Value: JSON — DLQEntry::toJson()
 *   Counter key: "dlq_sequence"
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include <cstdint>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>

// Forward declarations for RocksDB types
namespace rocksdb {
    class TransactionDB;
    class ColumnFamilyHandle;
}

namespace themis {
namespace cdc {

struct DLQEntry {
    uint64_t    dlq_sequence = 0;       ///< DLQ-internal sequence (unique within DLQ)
    Changefeed::ChangeEvent event;  ///< Original change event that failed delivery
    std::string failure_reason;     ///< Human-readable reason (last error message)
    int         attempt_count;      ///< Number of delivery attempts that were made
    int64_t     enqueued_at_ms;     ///< Wall-clock timestamp when enqueued (ms since epoch)

    /**
     * @brief To Json.
     * @return Return value.
     */
    nlohmann::json toJson() const;
    /**
     * @brief From Json.
     * @param[in] j Input parameter.
     * @return Return value.
     */
    static DLQEntry fromJson(const nlohmann::json& j);
};

class DeadLetterQueue {
public:
    explicit DeadLetterQueue(rocksdb::TransactionDB* db,
                             rocksdb::ColumnFamilyHandle* cf = nullptr);

#ifdef THEMIS_TEST_BUILD
    struct TestHooks {
        static void failNextRemove() noexcept;
    };
#endif

    ~DeadLetterQueue() = default;

    // Non-copyable, non-movable (contains a mutex)
    DeadLetterQueue(const DeadLetterQueue&)             = delete;
    DeadLetterQueue& operator=(const DeadLetterQueue&)  = delete;
    DeadLetterQueue(DeadLetterQueue&&)                  = delete;
    DeadLetterQueue& operator=(DeadLetterQueue&&)       = delete;

    // ------------------------------------------------------------------ //
    // Write operations
    // ------------------------------------------------------------------ //

    /**
     * @brief Atomically and durably append a failed event.
     * @param[in] event Canonical, uncompressed event retained for retry.
     * @param[in] failure_reason Last publication failure.
     * @param[in] attempt_count Number of publication attempts already made.
     * @return Persisted DLQ entry with a durable sequence.
     * @throws CDCException if the sequence, entry or durable write fails.
     * @note Successful return transfers failure ownership to the DLQ.
     */
    DLQEntry enqueue(const Changefeed::ChangeEvent& event,
                     const std::string& failure_reason,
                     int attempt_count);

    /**
     * @brief Publish a DLQ entry and remove it only after publication.
     * @param[in] dlq_sequence Durable DLQ sequence to replay.
     * @param[in,out] changefeed Destination feed.
     * @return Event returned by the destination feed with a fresh sequence.
     * @throws CDCException or std::exception on read, decode, publication or
     *         removal failure. The DLQ entry remains retry-owned whenever
     *         removal fails, so callers must tolerate duplicate publication
     *         after an ambiguous replay/remove boundary.
     */
    Changefeed::ChangeEvent replay(uint64_t dlq_sequence,
                                   Changefeed& changefeed);

    /**
     * @brief Remove.
     * @param[in] dlq_sequence Input parameter.
     * @return True when the operation succeeds.
     */
    bool remove(uint64_t dlq_sequence);

    /**
     * @brief Drain.
     * @return Return value.
     */
    size_t drain();

    // ------------------------------------------------------------------ //
    // Read operations
    // ------------------------------------------------------------------ //

    std::vector<DLQEntry> listEntries(size_t limit = 0) const;

    /**
     * @brief Get Entry.
     * @param[in] dlq_sequence Input parameter.
     * @return Return value.
     */
    DLQEntry getEntry(uint64_t dlq_sequence) const;

    /**
     * @brief Size.
     * @return Return value.
     */
    size_t size() const;

private:
    rocksdb::TransactionDB*     db_;
    rocksdb::ColumnFamilyHandle* cf_;

    static constexpr const char* KEY_PREFIX    = "dlq:";
    static constexpr const char* SEQUENCE_KEY  = "dlq_sequence";

    mutable std::mutex sequence_mutex_;

#ifdef THEMIS_TEST_BUILD
    static std::atomic<bool> test_fail_next_remove_;
#endif

    /**
     * @brief Make Key.
     * @param[in] dlq_sequence Input parameter.
     * @return Return value.
     */
    std::string makeKey(uint64_t dlq_sequence) const;
};

} // namespace cdc
} // namespace themis
