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
 *   Record:          "cdc_outbox:{20-digit-zero-padded-sequence}"
 *   Pending index:   "cdc_outbox_pending:{20-digit-zero-padded-sequence}"
 *   Publish marker:  "cdc_outbox_publish:{envelope_id}"
 *   Record value:    JSON — OutboxRecord::toJson()
 *   Sequence counter: "cdc_outbox_sequence"
 *
 * The relay uses the pending index for bounded reads. Publication atomically
 * writes the Changefeed sequence/event, publish marker, and PUBLISHED record.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include "cdc/cdc_error.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/ntp_clock_provider.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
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
    std::string  envelope_id;         ///< Stable identity carried across relay retries
    std::string  collection;          ///< Target collection / table name
    std::string  key;                 ///< Document key
    std::optional<std::string> value; ///< Serialised document value (nullopt = DELETE)
    std::optional<std::string> before_snapshot; ///< Document state before mutation
    std::optional<std::string> after_snapshot;  ///< Document state after mutation
    Changefeed::ChangeEventType event_type{Changefeed::ChangeEventType::EVENT_PUT};
    OutboxState  state{OutboxState::PENDING};
    int64_t      created_at_ms{0};    ///< Wall-clock ms when enqueued
    int64_t      published_at_ms{0};  ///< Wall-clock ms when published (0 = not yet)
    int          relay_attempts{0};   ///< How many times relay has tried this record
    std::string  failure_reason;      ///< Last relay error (FAILED state)
    nlohmann::json metadata;          ///< Caller-supplied metadata (tx_id, user, …)

    /**
     * @brief Serialize the record using the current persisted schema.
     * @return JSON object containing all envelope, payload, and relay fields.
     */
    nlohmann::json toJson() const;
    /**
     * @brief Decode a persisted outbox record.
     * @param j Serialized current-schema or pre-envelope record.
     * @return Decoded record. A missing legacy envelope receives
     *         @ref legacyEnvelopeId based on @c outbox_sequence.
     * @throws CDCException if the sequence, identity, or state is invalid.
     */
    static OutboxRecord fromJson(const nlohmann::json& j);

    /**
     * @brief Derive the stable identity for a pre-envelope persisted record.
     * @param outbox_sequence Persisted outbox sequence; must be nonzero.
     * @return Deterministic identity, independent of relay process or time.
     * @throws std::invalid_argument if @p outbox_sequence is zero.
     */
    static std::string legacyEnvelopeId(uint64_t outbox_sequence);
};

// ============================================================
// OutboxWriter
// ============================================================

class OutboxWriter {
public:
    explicit OutboxWriter(rocksdb::TransactionDB* db,
                          rocksdb::ColumnFamilyHandle* cf = nullptr,
                          bool enabled = true);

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

    void setEnabled(bool enabled);
    bool isEnabled() const;

private:
    rocksdb::TransactionDB*      db_;
    rocksdb::ColumnFamilyHandle* cf_;
    std::atomic<bool> enabled_{true};
    mutable std::recursive_mutex enabled_mutex_;

    static constexpr const char* KEY_PREFIX    = "cdc_outbox:";
    static constexpr const char* PENDING_KEY_PREFIX = "cdc_outbox_pending:";
    static constexpr const char* SEQUENCE_KEY  = "cdc_outbox_sequence";

    /**
     * @brief Make Key.
     * @param[in] seq Input parameter.
     * @return Return value.
     */
    std::string  makeKey(uint64_t seq) const;
    /**
     * @brief Build the bounded relay-index key for an outbox record.
     * @param seq Outbox sequence.
     * @return Lexicographically ordered pending-index key.
     */
    std::string makePendingKey(uint64_t seq) const;
    /**
     * @brief Next Sequence.
     * @return Return value.
     */
    uint64_t     nextSequence();
    void requireEnabled() const;
};

// ============================================================
// OutboxRelayConfig
// ============================================================

struct OutboxRelayConfig {
    std::chrono::milliseconds poll_interval{100};

    size_t batch_size{100};

    int max_relay_attempts{5};

    /// @brief Durable ownership TTL. Expiry permits a different relay to fence
    ///        this instance and resume pending publication.
    std::chrono::milliseconds publication_lease_ms{5000};

    /// @brief Stable owner identity for this process instance. Empty selects a
    ///        generated UUID; callers that supply a value must keep it unique
    ///        across concurrently running relay instances.
    std::string instance_id;

    /// @brief Canonical CDC outbox feature gate. Disabled relays never admit or
    ///        publish outbox work.
    bool enabled{true};
};

// ============================================================
// OutboxRelay
// ============================================================

class OutboxRelay {
public:
#ifdef THEMIS_TEST_BUILD
    /// @brief Test-only deterministic atomic-publication fault controls.
    struct TestHooks {
        /// @brief Abort the next outbox atomic publication before commit.
        static void failNextOutcomeWrite() noexcept;
        /// @brief Clear a pending publication fault.
        static void clearOutcomeWriteFailure() noexcept;
        /// @brief Pause the next failure transaction before it locks outbox state.
        static void pauseNextFailurePersistence() noexcept;
        /// @brief Wait until failure persistence reaches its test pause point.
        static bool waitForFailurePersistencePause(
            std::chrono::milliseconds timeout) noexcept;
        /// @brief Resume a paused failure persistence transaction.
        static void resumeFailurePersistence() noexcept;
        /// @brief Clear and release any pending failure-persistence pause.
        static void clearFailurePersistencePause() noexcept;
        /// @brief Pause the next publication immediately before its durable
        ///        lease-fencing check.
        static void pauseNextPublicationBeforeLeaseFence() noexcept;
        /// @brief Wait until publication reaches the lease-fence pause.
        static bool waitForPublicationLeaseFencePause(
            std::chrono::milliseconds timeout) noexcept;
        /// @brief Resume a publication paused before lease fencing.
        static void resumePublicationLeaseFence() noexcept;
        /// @brief Clear and release any publication lease-fence pause.
        static void clearPublicationLeaseFencePause() noexcept;
    };
#endif

    /**
     * @brief Construct a relay over an existing Changefeed database.
     * @param db Transaction database containing the Changefeed and outbox keys.
     * @param cf Optional column family; must match @p changefeed.
     * @param changefeed Changefeed whose normal sequence allocator is used.
     * @param config Polling, bounded batch, and retry policy.
     * @throws error::invalidArgument if @p db is null.
     */
    explicit OutboxRelay(rocksdb::TransactionDB* db,
                         rocksdb::ColumnFamilyHandle* cf,
                         Changefeed& changefeed,
                         OutboxRelayConfig config = {});

    /**
     * @brief Construct using the host-owned synchronized clock provider.
     * @param wall_clock Non-null provider; publication lease operations fail
     *        closed while synchronization is stale or invalid.
     * @note The relay consumes only the clock contract and does not own NTP
     *       server configuration or refresh lifecycle.
     */
    OutboxRelay(rocksdb::TransactionDB* db,
                rocksdb::ColumnFamilyHandle* cf,
                Changefeed& changefeed,
                OutboxRelayConfig config,
                std::shared_ptr<utils::IWallClockProvider> wall_clock);

    ~OutboxRelay();

    OutboxRelay(const OutboxRelay&)            = delete;
    OutboxRelay& operator=(const OutboxRelay&) = delete;

    /**
     * @brief Start the background relay thread.
     * @note Repeated calls while running are no-ops.
     */
    void start();

    /**
     * @brief Stop the background relay thread and attempt a final bounded drain.
     */
    void stop();

    /**
     * @brief Relay one bounded batch of pending records.
     * @return Number of records durably transitioned to PUBLISHED.
     * @note The relay first claims a durable, expiring publication lease.
     *       Another live owner causes this method to publish nothing. Each
     *       publication revalidates the owner and fencing epoch atomically
     *       with the Changefeed event, cdc_outbox_publish:<envelope> marker,
     *       and outbox outcome. Delivery remains at-least-once.
     */
    size_t relayOnce();

    /**
     * @brief List records in a single state.
     * @param state State to match.
     * @param limit Maximum records to return, or zero for no limit.
     * @return Matching records in outbox-sequence order.
     */
    std::vector<OutboxRecord> listRecords(OutboxState state,
                                          size_t limit = 0) const;

    /**
     * @brief List records in all states.
     * @param limit Maximum records to return, or zero for no limit.
     * @return Records in outbox-sequence order.
     */
    std::vector<OutboxRecord> listAllRecords(size_t limit = 0) const;

    /**
     * @brief Remove one outbox record and any pending index entry.
     * @param outbox_sequence Outbox identity to remove.
     * @return True when the removal write succeeds.
     */
    bool removeRecord(uint64_t outbox_sequence);

    /**
     * @brief Remove all PUBLISHED records.
     * @return Number of records removed.
     */
    size_t purgePublished();

    /**
     * @brief Return records published by this relay instance.
     */
    uint64_t totalRelayed() const;

    /**
     * @brief Return records exhausted by this relay instance.
     */
    uint64_t totalFailed() const;
    void setEnabled(bool enabled);
    bool isEnabled() const;

private:
    rocksdb::TransactionDB*      db_;
    rocksdb::ColumnFamilyHandle* cf_;
    Changefeed&                  changefeed_;
    OutboxRelayConfig            config_;

    std::atomic<bool>       running_{false};
    std::atomic<bool>       enabled_{true};
    std::thread             relay_thread_;
    std::condition_variable cv_;
    std::mutex              cv_mutex_;
    mutable std::mutex      relay_mutex_;
    std::mutex              lifecycle_mutex_;

    std::atomic<uint64_t>   total_relayed_{0};
    std::atomic<uint64_t>   total_failed_{0};
    std::string             instance_id_;
    uint64_t                lease_epoch_{0};
    std::function<std::chrono::system_clock::time_point()> wall_clock_;

    static constexpr const char* KEY_PREFIX   = "cdc_outbox:";
    static constexpr const char* PENDING_KEY_PREFIX = "cdc_outbox_pending:";
    static constexpr const char* PUBLISH_KEY_PREFIX = "cdc_outbox_publish:";
    static constexpr const char* MIGRATION_CURSOR_KEY =
        "cdc_outbox_relay_migration_cursor";
    static constexpr const char* PUBLICATION_LEASE_KEY =
        "cdc_outbox_relay_publication_lease";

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
    std::string makePublishKey(const std::string& envelope_id) const;
    std::string makePendingKey(uint64_t seq) const;
    std::optional<uint64_t> findPublishedSequence(
        const OutboxRecord& rec) const;
    bool loadRecord(uint64_t outbox_sequence, OutboxRecord& rec) const;
    std::vector<uint64_t> scanPendingSequences(size_t limit) const;
    size_t migrateLegacyRecords(size_t limit);
    bool relayRecord(uint64_t outbox_sequence);
    bool persistFailure(uint64_t outbox_sequence,
                        const std::string& failure_reason);
    bool acquirePublicationLease();
    bool fencePublicationTransaction(rocksdb::Transaction& transaction,
                                     bool& lease_lost);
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
