/**
 * @file outbox.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC Outbox Pattern
 *
 * Transactional outbox support for reliable change event publishing.
 *
 * The outbox pattern guarantees that application data mutations and their
 * corresponding CDC events are written atomically inside a single RocksDB
 * transaction.  A background relay then reads pending outbox records and
 * forwards them to the Changefeed, marking each record as PUBLISHED once the
 * forward succeeds.  This eliminates the dual-write problem where a process
 * crash between a DB commit and an event emit would silently drop events.
 *
 * Storage layout (RocksDB):
 *   Key:     "cdc_outbox:{20-digit-zero-padded-sequence}"
 *   Value:   JSON — OutboxRecord::toJson()
 *   Counter: "cdc_outbox_sequence"
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include "cdc/cdc_error.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>

// Forward declarations for RocksDB types
namespace rocksdb {
    class TransactionDB;
    class ColumnFamilyHandle;
    class Transaction;
}

namespace themis {
namespace cdc {

// ============================================================
// OutboxState
// ============================================================

enum class OutboxState {
    PENDING,    ///< Written to outbox; not yet forwarded to Changefeed
    PUBLISHED,  ///< Successfully forwarded to Changefeed and marked done
    FAILED      ///< Max relay attempts exhausted; record kept for inspection
};

// ============================================================
// OutboxRecord
// ============================================================

struct OutboxRecord {
    uint64_t     outbox_sequence{0};  ///< Monotonic outbox-internal sequence
    std::string  collection;          ///< Target collection / table name
    std::string  key;                 ///< Document key
    std::optional<std::string> value; ///< Serialised document value (nullopt = DELETE)
    Changefeed::ChangeEventType event_type{Changefeed::ChangeEventType::EVENT_PUT};
    OutboxState  state{OutboxState::PENDING};
    int64_t      created_at_ms{0};    ///< Wall-clock ms when enqueued
    int64_t      published_at_ms{0};  ///< Wall-clock ms when published (0 = not yet)
    int          relay_attempts{0};   ///< How many times relay has tried this record
    std::string  failure_reason;      ///< Last relay error (FAILED state)
    nlohmann::json metadata;          ///< Caller-supplied metadata (tx_id, user, …)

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
    static OutboxRecord fromJson(const nlohmann::json& j);
};

// ============================================================
// OutboxWriter
// ============================================================

class OutboxWriter {
public:
    explicit OutboxWriter(rocksdb::TransactionDB* db,
                          rocksdb::ColumnFamilyHandle* cf = nullptr);

    ~OutboxWriter() = default;

    OutboxWriter(const OutboxWriter&)            = delete;
    OutboxWriter& operator=(const OutboxWriter&) = delete;

    /**
     * @brief Reserve a sequence and stage an outbox record in a raw transaction.
     * @param[in,out] txn Active transaction, owned by the caller; must not be null.
     * @param[in,out] rec Record with a nonempty key; updated with the reserved sequence.
     * @return The updated record.
     * @throws cdc::CDCException for invalid input, read/write failure, malformed
     *         or exhausted counter, lock timeout, an unconfirmed reservation
     *         commit, or failed record staging.
     * @note Reservation is committed separately and can leave gaps after
     *       rollback or an unconfirmed commit. Raw writers using the same
     *       database and column family coordinate through the counter lock.
     *       The wrapper overload uses the default column family.
     *       Reservation order is not application-transaction commit order.
     */
    OutboxRecord& writeToOutbox(rocksdb::Transaction* txn, OutboxRecord& rec);
    /**
     * @brief Stage an outbox record in a Themis transaction wrapper.
     * @param[in,out] txn Transaction wrapper whose MVCC commit will atomically
     *                   include the application mutation and outbox record.
     * @param[in,out] rec Outbox record; sequence and pending state are assigned.
     * @return The updated pending outbox record.
     * @throws cdc::CDCException if the key is empty, a non-default column
     *         family was configured, the counter is malformed or exhausted,
     *         or sequence reservation or record staging fails.
     * @note This overload supports only the default column family. Reservation
     *       and record staging occur in the application transaction, so rollback
     *       releases both without persisting a gap.
     */
    OutboxRecord& writeToOutbox(RocksDBWrapper::TransactionWrapper& txn,
                                OutboxRecord& rec);

    /**
     * @brief Stage an outbox record using a transaction-local sequence cache.
     * @param[in,out] txn Active application transaction.
     * @param[in,out] rec Record receiving the next sequence.
     * @param[in,out] sequence Last sequence reserved in this transaction.
     * @param[in,out] sequence_loaded True after the shared counter has been
     *        locked and loaded. The transaction owner must publish @p sequence
     *        before committing.
     * @return The updated pending record.
     */
    OutboxRecord& writeToOutbox(
        RocksDBWrapper::TransactionWrapper& txn,
        OutboxRecord& rec,
        uint64_t& sequence,
        bool& sequence_loaded);

    /**
     * @brief Reserve a contiguous range of outbox sequence numbers.
     * @param count Number of records to reserve; must be greater than zero.
     * @return First sequence number in the reserved range.
     * @throws cdc::CDCException if the counter is malformed or exhausted, the
     *         reservation range overflows, or the reservation transaction fails.
     * @note Reservation is committed independently so application transactions
     *       never retain the shared counter lock. If an application transaction
     *       later aborts, the reserved range becomes a documented gap.
     */
    uint64_t reserveSequenceRange(size_t count);

    /**
     * @brief Stage a record with an already reserved sequence number.
     * @param[in,out] txn Active application transaction.
     * @param[in,out] rec Record receiving pending-state metadata.
     * @param sequence Sequence previously returned by reserveSequenceRange().
     * @return The staged record.
     * @throws cdc::CDCException if validation or record staging fails.
     * @note The application transaction still atomically commits the record
     *       with its associated entity mutations.
     */
    OutboxRecord& writeReservedToOutbox(
        RocksDBWrapper::TransactionWrapper& txn,
        OutboxRecord& rec,
        uint64_t sequence);

    /**
     * @brief Publish a transaction-local outbox sequence reservation.
     * @param[in,out] txn Active application transaction.
     * @param sequence Last sequence allocated by this transaction.
     * @throws cdc::CDCException when publication fails.
     */
    static void publishSequence(
        RocksDBWrapper::TransactionWrapper& txn,
        uint64_t sequence);

private:
    rocksdb::TransactionDB*      db_;
    rocksdb::ColumnFamilyHandle* cf_;

    static constexpr const char* KEY_PREFIX    = "cdc_outbox:";
    static constexpr const char* SEQUENCE_KEY  = "cdc_outbox_sequence";

    /**
     * @brief Make Key.
     * @param[in] seq Input parameter.
     * @return Return value.
     */
    std::string  makeKey(uint64_t seq) const;
    /**
     * @brief Next Sequence.
     * @return Return value.
     */
    uint64_t     nextSequence();
};

// ============================================================
// OutboxRelayConfig
// ============================================================

struct OutboxRelayConfig {
    std::chrono::milliseconds poll_interval{100};

    size_t batch_size{100};

    int max_relay_attempts{5};
};

// ============================================================
// OutboxRelay
// ============================================================

class OutboxRelay {
public:
    explicit OutboxRelay(rocksdb::TransactionDB* db,
                         rocksdb::ColumnFamilyHandle* cf,
                         Changefeed& changefeed,
                         OutboxRelayConfig config = {});

    ~OutboxRelay();

    OutboxRelay(const OutboxRelay&)            = delete;
    OutboxRelay& operator=(const OutboxRelay&) = delete;

    /**
     * @brief Start.
     */
    void start();

    /**
     * @brief Stop.
     */
    void stop();

    /**
     * @brief Relay Once.
     * @return Return value.
     */
    size_t relayOnce();

    std::vector<OutboxRecord> listRecords(OutboxState state,
                                          size_t limit = 0) const;

    std::vector<OutboxRecord> listAllRecords(size_t limit = 0) const;

    /**
     * @brief Remove Record.
     * @param[in] outbox_sequence Input parameter.
     * @return True when the operation succeeds.
     */
    bool removeRecord(uint64_t outbox_sequence);

    /**
     * @brief Purge Published.
     * @return Return value.
     */
    size_t purgePublished();

    /**
     * @brief Total Relayed.
     * @return Return value.
     */
    uint64_t totalRelayed() const;

    /**
     * @brief Total Failed.
     * @return Return value.
     */
    uint64_t totalFailed() const;

private:
    rocksdb::TransactionDB*      db_;
    rocksdb::ColumnFamilyHandle* cf_;
    Changefeed&                  changefeed_;
    OutboxRelayConfig            config_;

    std::atomic<bool>       running_{false};
    std::thread             relay_thread_;
    std::condition_variable cv_;
    std::mutex              cv_mutex_;

    std::atomic<uint64_t>   total_relayed_{0};
    std::atomic<uint64_t>   total_failed_{0};

    static constexpr const char* KEY_PREFIX   = "cdc_outbox:";
    static constexpr const char* SEQUENCE_KEY = "cdc_outbox_sequence";

    /**
     * @brief Make Key.
     * @param[in] seq Input parameter.
     * @return Return value.
     */
    std::string makeKey(uint64_t seq) const;
    /**
     * @brief Relay Thread Func.
     */
    void        relayThreadFunc();
    /**
     * @brief Update Record.
     * @param[in] rec Input parameter.
     */
    /**
     * @brief Persist an outbox state transition.
     * @param rec Outbox record including PENDING, PUBLISHED or FAILED state.
     * @return true only when RocksDB accepts the state write.
     */
    bool updateRecord(const OutboxRecord &rec);
    /**
     * @brief Scan Records.
     * @param[in] limit Input parameter.
     * @param[in] filter_state Input parameter.
     * @param[in] all_states Input parameter.
     * @return Return value.
     */
    std::vector<OutboxRecord> scanRecords(size_t limit,
                                          OutboxState filter_state,
                                          bool all_states) const;
};

} // namespace cdc
} // namespace themis
