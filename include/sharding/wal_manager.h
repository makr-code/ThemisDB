/**
 * @file wal_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

// Prevent/clean Windows macro pollution that can break enum/identifiers
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#ifdef LSN
#undef LSN
#endif
#ifdef DELETE
#undef DELETE
#endif
#ifdef INSERT
#undef INSERT
#endif
#ifdef UPDATE
#undef UPDATE
#endif
#ifdef BEGIN
#undef BEGIN
#endif
#ifdef COMMIT
#undef COMMIT
#endif
#ifdef ABORT
#undef ABORT
#endif
#ifdef CHECKPOINT
#undef CHECKPOINT
#endif
#endif

#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <functional>
#include <atomic>
#include <array>
#include <mutex>
#include <fstream>
#include <filesystem>
#include <optional>
#include <cstdint>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include "storage/wal_storage.h"

namespace themis::sharding {

struct WALEntry;
class WALManagerSharedOwner;
namespace detail {
struct ParticipantWALSharedRecoveryState;
struct CoordinatorWALSharedRecoveryState;
struct WALCapacityReservationState;
}

/** Versioned codec identity for 2PC participant shared-WAL records. */
inline constexpr std::string_view kParticipant2PCSharedWALCodec =
    "themis.2pc-participant/v1";

/** Versioned codec identity for metadata shared-WAL records. */
inline constexpr std::string_view kMetadataSharedWALCodec =
    "themis.metadata/v1";

/** Versioned codec identity for canonical 2PC coordinator shared-WAL records. */
inline constexpr std::string_view kCoordinator2PCSharedWALCodec =
    "themis.2pc-coordinator/v1";

/** Versioned codec identity for transaction lifecycle shared-WAL records. */
inline constexpr std::string_view kTransactionSharedWALCodec =
    "themis.transaction/v1";

/** Versioned codec identity for canonical entity/graph shared-WAL records. */
inline constexpr std::string_view kCanonicalEntitySharedWALCodec =
    "themis.canonical/v1";

/** Versioned codec identity for distributed HTTP coordinator recovery records. */
inline constexpr std::string_view kDistributedCoordinatorSharedWALCodec =
    "themis.distributed-coordinator/v1";

/** Versioned codec identity for Raft journal shared-WAL records. */
inline constexpr std::string_view kRaftSharedWALCodec =
    "themis.raft/v1";

/**
 * @brief One explicitly registered logical stream in a shared physical WAL.
 *
 * The three identities are persisted with every record and matched byte-for-byte during
 * recovery. Shared mode never infers a stream identity from a directory,
 * shard identifier, or legacy record shape.
 */
struct WALManagerStreamRegistration {
    std::string stream_id; ///< Non-empty stable logical stream identity.
    std::string codec_id;  ///< Non-empty versioned payload codec identity.
    std::string shard_id;  ///< Immutable shard identity for this stream.
};

/**
 * @brief Durable-directory configuration for bounded explicit shared WAL streams.
 *
 * The complete registration set is a startup authority: every physical record
 * is validated against it before any WALManager consumer is published. This
 * supported pilot accepts the exact participant, metadata, coordinator, and
 * transaction codec identities declared above. A single versioned, checksummed manifest at physical
 * sequence 1 binds every
 * stream/codec/shard identity, including empty streams. The initial manifest
 * is flushed before the owner is published even when sync_on_write is false;
 * strict reopen repeats that barrier. Older segments rely on their
 * successful rotation fsync; the publication flush synchronizes the active
 * segment.
 */
struct WALManagerSharedConfig {
    std::string wal_directory; ///< Exclusive physical directory owned by the returned object.
    size_t segment_size = 16 * 1024 * 1024; ///< Physical segment rotation threshold.
    size_t max_entry_bytes = 16 * 1024 * 1024; ///< Maximum codec payload bytes.
    uint64_t max_recovery_records = 100'000; ///< Full-scan physical record limit.
    uint64_t max_recovery_bytes = 256ULL * 1024 * 1024; ///< Full-scan payload-byte limit.
    bool sync_on_write = true; ///< Require fsync before append acknowledgement.
    uint32_t max_manifest_bytes = 1024 * 1024; ///< One-frame manifest allocation bound.
    /** Complete set of streams that may occur in the physical directory. */
    std::vector<WALManagerStreamRegistration> streams;
};

/**
 * @brief Single physical WALStorage owner for explicitly registered streams.
 *
 * Ownership is RAII based and may be shared only by consumers in one process.
 * The owner holds the only WALStorage for its directory; concurrent appends are
 * serialized. The owner assigns and serializes the authoritative physical
 * sequence while holding the same lock used for I/O, so interleaved streams
 * never persist a speculative consumer-local LSN. A failed or exceptional
 * append after possible I/O, a flush failure, or a consumer recovery-publication
 * failure makes the owner permanently unusable until strict reopen recovery.
 * Live record/byte capacity is enforced before I/O using the same configured
 * limits as strict recovery, preventing successful writes that cannot reopen.
 * A registered stream has at most one active consumer; duplicate consumers
 * fail closed instead of competing for protocol state. The consumer shard
 * must equal the persisted stream registration before append or replay.
 * The one-record manifest is record/byte capacity bearing and is never
 * migrated or repaired.
 *
 * @note The exact supported codec/domain matrix is
 *       `themis.2pc-participant/v1` → `PARTICIPANT_2PC` and
 *       `themis.metadata/v1` → `METADATA`,
 *       `themis.2pc-coordinator/v1` → `COORDINATOR_2PC`, and
 *       `themis.transaction/v1` → `TRANSACTION`,
 *       `themis.canonical/v1` → `CANONICAL`, and
 *       `themis.distributed-coordinator/v1` → `COORDINATOR_2PC`, and
 *       `themis.raft/v1` → `RAFT`.
 *       Participant and metadata payload fields are decoded with their
 *       canonical consumer codec before append acknowledgement and again
 *       during strict owner recovery. Participant streams additionally retain
 *       bounded per-transaction recovery state, and use the same physical-order
 *       transition rules as consumer replay. Candidate state is not published
 *       until the physical append succeeds; rejected pre-I/O records therefore
 *       leave the owner healthy. State storage is bounded by the configured
 *       recovery record and byte limits and adds no complete payload copy.
 *       Transaction streams validate lifecycle payload shape but do not
 *       enforce coordinator decision transitions; canonical 2PC decisions
 *       remain the responsibility of the coordinator stream.
 * @note Consumer recovery errors poison the entire physical owner, not only
 *       the failing stream: another consumer must not continue acknowledging
 *       work after a registered stream has invalid history.
 * @note Retention, checkpoints, truncation and automatic migration are
 *       intentionally unavailable. A local durability acknowledgement is not
 *       a quorum acknowledgement and does not mean that a database apply
 *       completed.
 * @throws std::invalid_argument from open() for an invalid registration set.
 * @note Physical recovery or ownership failures are returned as Result errors.
 */
class WALManagerSharedOwner {
public:
    /** @brief One payload recovered for an individual logical stream. */
    struct RecoveredRecord {
        uint64_t physical_sequence = 0;
        std::string payload;
    };

    /**
     * @brief Strictly recover and publish one physical owner.
     * @param config Durable WAL policy plus the complete stream registration.
     * @return Shared owner on complete strict recovery.
     * @note Existing dedicated/unmarked WAL records are rejected; shared mode
     *       performs no dual read, dual write, migration, or interpretation.
     */
    [[nodiscard]] static Result<std::shared_ptr<WALManagerSharedOwner>> open(
        const WALManagerSharedConfig& config);

    /** @brief Release the sole physical owner and all OS lock state. */
    ~WALManagerSharedOwner();

    WALManagerSharedOwner(const WALManagerSharedOwner&) = delete;
    WALManagerSharedOwner& operator=(const WALManagerSharedOwner&) = delete;

    /**
     * @brief Return the highest assigned physical sequence at the WAL tail.
     * @note This is a global cursor. A logical stream can legitimately observe
     *       gaps when another registered stream appended between its records.
     *       Durability of that sequence is governed by `sync_on_write` and the
     *       result of an explicit flush.
     */
    [[nodiscard]] uint64_t lastSequence() const;

    /**
     * @brief Return the number of physically retained segments.
     * @return Segment count owned by this object, or zero before storage opens.
     */
    [[nodiscard]] size_t segmentCount() const;

    /**
     * @brief Return a copy of the owner's completed recovery report.
     * @return WALStorage recovery report from the strict full physical scan.
     */
    [[nodiscard]] themis::WALStorage::RecoveryResult recoveryResult() const;

private:
    friend class WALManager;
    friend class WALCapacityReservation;

    explicit WALManagerSharedOwner(const WALManagerSharedConfig& config);

    [[nodiscard]] std::string codecForStream(const std::string& stream_id) const;
    [[nodiscard]] bool syncOnWrite() const;
    [[nodiscard]] bool healthy() const;
    void registerConsumer(const std::string& stream_id,
                          const std::string& shard_id);
    void releaseConsumer(const std::string& stream_id) noexcept;
    void failConsumerRecovery() noexcept;
    void failAppendPublication() noexcept;
    /**
     * @brief Capture one stream's complete physical sequence set and owner tail.
     * @param stream_id Registered logical stream.
     * @param[out] sequences Every retained physical sequence for the stream.
     * @param[out] tail Next global physical sequence.
     * @return false if the owner is unavailable or fail-closed.
     * @note Both values are captured under the owner mutex, so a concurrent
     *       append cannot produce a mismatched sequence/tail pair.
     */
    bool shippingStateForStream(const std::string& stream_id,
                                std::vector<uint64_t>& sequences,
                                uint64_t& tail) const;
    [[nodiscard]] std::vector<RecoveredRecord> recordsForStream(
        const std::string& stream_id) const;
    [[nodiscard]] Result<uint64_t> append(
        const std::string& stream_id, const std::string& shard_id,
        WALEntry& entry,
        uint64_t timestamp, size_t max_entry_bytes,
        const std::shared_ptr<detail::WALCapacityReservationState>&
            capacity_reservation);
    [[nodiscard]] Result<void> flush();
    [[nodiscard]] bool preflightAppend(
        size_t record_count, size_t payload_bytes, std::string& error) const;
    bool reserveCapacity(
        const std::string& stream_id,
        size_t record_count,
        size_t payload_bytes,
        std::shared_ptr<detail::WALCapacityReservationState> state,
        std::string& error);
    void releaseCapacity(
        const std::string& stream_id,
        const std::shared_ptr<detail::WALCapacityReservationState>& state)
        noexcept;
    bool bindCapacityReservation(
        const std::string& stream_id,
        const std::shared_ptr<detail::WALCapacityReservationState>& state,
        std::span<const uint64_t> operation_ids,
        std::string& error);
    [[nodiscard]] bool consumeCapacity(
        const std::string& stream_id,
        const std::shared_ptr<detail::WALCapacityReservationState>& state,
        uint64_t operation_id, size_t payload_bytes);

    WALManagerSharedConfig config_;
    mutable std::mutex mutex_;
    std::unique_ptr<themis::WALStorage> storage_;
    themis::WALStorage::RecoveryResult recovery_result_;
    std::unordered_map<std::string, uint32_t> stream_indices_;
    std::string manifest_payload_;
    std::unordered_set<std::string> active_stream_consumers_;
    std::vector<std::tuple<uint32_t, uint64_t, std::string>> records_;
    std::unique_ptr<detail::ParticipantWALSharedRecoveryState>
        participant_recovery_;
    std::unique_ptr<detail::CoordinatorWALSharedRecoveryState>
        coordinator_recovery_;
    std::vector<std::unordered_map<std::string, std::string>>
        distributed_recovery_;
    uint64_t physical_record_count_ = 0;
    uint64_t retained_payload_bytes_ = 0;
    uint64_t reserved_record_count_ = 0;
    uint64_t reserved_payload_bytes_ = 0;
    std::unordered_map<
        std::string,
        std::vector<std::shared_ptr<detail::WALCapacityReservationState>>>
        capacity_reservations_;
    bool append_blocked_ = false;
};

/**
 * @brief RAII lease for capacity that a caller will publish later.
 * @note Only an append explicitly bound to this lease may consume it. The
 *       destructor releases any unused remainder if publication is skipped.
 */
class WALCapacityReservation {
public:
    WALCapacityReservation() = default;
    WALCapacityReservation(WALCapacityReservation&& other) noexcept;
    WALCapacityReservation& operator=(
        WALCapacityReservation&& other) noexcept;
    WALCapacityReservation(const WALCapacityReservation&) = delete;
    WALCapacityReservation& operator=(
        const WALCapacityReservation&) = delete;
    ~WALCapacityReservation();

    [[nodiscard]] bool valid() const noexcept;
    /**
     * @brief Bind this lease once to the exact outbox operations it may fund.
     * @param operation_ids Positive, unique operation IDs. The count must
     *        equal the record capacity reserved by the caller.
     * @param[out] error Failure detail for inactive, duplicate, or mismatched
     *        reservation identity.
     * @return true only after the immutable operation set is installed.
     * @note Binding must happen after staging assigns operation IDs and before
     *       the primary transaction commits or synchronous publication starts.
     */
    [[nodiscard]] bool bindOperationIds(
        std::span<const uint64_t> operation_ids,
        std::string& error);
    /** @brief Report whether an exact operation set has been bound. */
    [[nodiscard]] bool hasOperationBindings() const noexcept;
    /**
     * @brief Report whether one operation may consume this lease.
     * @param operation_id Stable entity/graph outbox operation ID.
     * @return true when the ID is present in the bound immutable set.
     */
    [[nodiscard]] bool containsOperationId(
        uint64_t operation_id) const noexcept;

private:
    friend class WALManager;
    WALCapacityReservation(
        std::shared_ptr<WALManagerSharedOwner> owner,
        std::string stream_id,
        std::shared_ptr<detail::WALCapacityReservationState> state);

    void reset() noexcept;

    std::shared_ptr<WALManagerSharedOwner> owner_;
    std::string stream_id_;
    std::shared_ptr<detail::WALCapacityReservationState> state_;
};

/**
 * Write-Ahead Log (WAL) Manager
 * 
 * Manages write-ahead logs for replica synchronization.
 * Inspired by PostgreSQL's WAL architecture.
 * 
 * Features:
 * - Sequential log writing
 * - Log segment rotation
 * - Position tracking (LSN - Log Sequence Number)
 * - Atomic log entries
 * - Crash recovery support
 * - Canonical durability via storage::WALStorage backend (CRC + replay safety)
 */

/** @brief Log sequence position identifying one byte-offset in WAL history. */
struct LSN {
    uint64_t segment = 0;  // WAL segment number
    uint64_t offset;   // Offset within segment
    
    LSN() : segment(0), offset(0) {}
    LSN(uint64_t seg, uint64_t off) : segment(seg), offset(off) {}
    
    /** @brief Strict ordering by segment first, then offset. */
    bool operator<(const LSN& other) const {
        if (segment != other.segment) {
          return segment < other.segment;
        }
        return offset < other.offset;
    }
    
    /** @brief Equality across both segment and offset components. */
    bool operator==(const LSN& other) const {
        return segment == other.segment && offset == other.offset;
    }
    
    /** @brief Non-strict ordering helper. */
    bool operator<=(const LSN& other) const {
        return *this < other || *this == other;
    }

    /** @brief Strict greater-than ordering helper. */
    bool operator>(const LSN& other) const {
        return other < *this;
    }

    /** @brief Non-strict greater-than ordering helper. */
    bool operator>=(const LSN& other) const {
        return !(*this < other);
    }
    
    /** @brief Format LSN as "segment/offset". */
    std::string toString() const {
        return std::to_string(segment) + "/" + std::to_string(offset);
    }
    
    /** @brief Parse LSN from segment/offset text representation. */
    static LSN fromString(const std::string& str);
};

/** @brief Enumerates logical operation types persisted to WAL. */
enum class WALEntryType : uint8_t {
    INSERT = 1,
    UPDATE = 2,
    DELETE = 3,
    BEGIN_TX = 4,
    COMMIT_TX = 5,
    ABORT_TX = 6,
    CHECKPOINT = 7,
    PREPARE_TX = 8,  // 2PC PREPARE phase log entry (in-doubt recovery)
    COMMIT_INTENT = 9 // Participant's immutable pre-apply timestamp binding.
};

/**
 * @brief Explicit type namespace owned by one WAL manager instance.
 *
 * Canonical is the compatibility default and accepts only WALEntryType 1..8.
 * PARTICIPANT_2PC accepts the participant lifecycle subset, COMMIT_INTENT and
 * logical CHECKPOINT records. CHECKPOINT remains recovery-neutral.
 * The domain value fences new instances, but historical canonical records 5/6/7/8
 * are intentionally accepted by the participant domain for upgrade compatibility.
 * Other domains remain exclusive and reject canonical/foreign values.
 */
enum class WALTypeDomain : uint8_t {
    CANONICAL = 0,
    PAXOS = 1,
    METADATA = 2,
    TRANSACTION = 3,
    /** Participant-owned 2PC lifecycle; rejects other canonical record types. */
    PARTICIPANT_2PC = 4,
    /** Canonical coordinator lifecycle; excludes participant-only intent. */
    COORDINATOR_2PC = 5,
    /** Raft journal event records, including hard-state and checkpoint state. */
    RAFT = 6,
    /** Distributed HTTP coordinator protocol, including operation records. */
    DISTRIBUTED_COORDINATOR = 7
};

/** @brief One atomic WAL record including type, LSN, timestamp and payload. */
struct WALEntry {
    LSN lsn;                    // Log sequence number
    WALEntryType type;          // Entry type
    uint64_t timestamp;         // Timestamp (milliseconds since epoch)
    std::string transaction_id; // Transaction ID (optional)
    nlohmann::json data;        // Operation data (JSON for flexibility)
    
    /**
     * @brief Serialize WAL entry into binary wire/storage format.
     * @return Serialized binary representation containing type, LSN, timestamp and payload.
     */
    std::vector<uint8_t> serialize() const;
    
    /**
     * @brief Deserialize WAL entry from binary bytes.
     * @param bytes Binary payload produced by WALEntry::serialize().
     * @return Decoded WAL entry.
     */
    static WALEntry deserialize(const std::vector<uint8_t>& bytes);

    /**
     * @brief Deserialize while enforcing an explicit WAL type domain.
     * @param bytes Binary payload produced by WALEntry::serialize().
     * @param domain Exact type namespace accepted for this record.
     * @return Decoded WAL entry.
     * @throws std::runtime_error for malformed records or a type outside the
     *         selected domain.
     */
    static WALEntry deserialize(const std::vector<uint8_t>& bytes,
                                WALTypeDomain domain);
    
    /**
     * @brief Return serialized entry size in bytes.
     * @return Number of bytes required by serialize() output.
     */
    size_t size() const;
};

/** @brief Runtime WAL storage/retention and fsync policy configuration. */
struct WALManagerConfig {
    /** @brief Directory containing WAL segment files. */
    std::string wal_directory = "./wal";
    /** @brief Max bytes per segment before rotating to next segment file. */
    size_t segment_size = 16 * 1024 * 1024;  // 16 MB per segment
    /** @brief Reserved segment limit; WALStorage does not enforce it here. */
    size_t max_segments = 100;
    /** @brief Maximum number of entries kept in memory for read-range serving. */
    size_t max_in_memory_entries = 10'000;    // Entry-count bound, not a byte limit
    /** @brief Maximum serialized payload bytes retained by the serving cache. */
    size_t max_in_memory_bytes = 64 * 1024 * 1024;
    /** @brief Maximum serialized bytes accepted for one logical WAL entry. */
    size_t max_entry_bytes = 16 * 1024 * 1024;
    /** @brief Maximum physical records replayed during one startup. */
    uint64_t max_recovery_records = 100'000;
    /** @brief Maximum physical value bytes replayed during one startup. */
    uint64_t max_recovery_bytes = 256ULL * 1024 * 1024;
    /** @brief Flush stream on each append (durability over throughput). */
    bool sync_on_write = true;                // fsync after each write
    /** @brief Buffered-write threshold before forced flush. */
    size_t write_buffer_size = 64 * 1024;     // 64 KB buffer
    /**
     * @brief Optional callback for every valid WAL entry replayed from disk.
     * @note Runs in physical WAL order before the bounded in-memory serving
     *       cache is trimmed. Returning false aborts WAL initialization.
     *       The callback is released when startup replay completes.
     */
    std::function<bool(const WALEntry&)> recovery_callback;
    /** @brief Reject rather than discard an incomplete physical WAL tail. */
    bool reject_incomplete_tail = false;
    /**
     * @brief Explicit shared-mode owner. Null preserves dedicated-store mode.
     * @note The owner must outlive this manager. This manager does not create
     *       or own a second WALStorage for the configured directory.
     */
    std::shared_ptr<WALManagerSharedOwner> shared_owner;
    /**
     * @brief Stable stream registration used with shared_owner.
     * @note Required only in shared mode and is never inferred.
     */
    std::string shared_stream_id;
    /**
     * @brief Exact registered codec identity for shared-mode records.
     * @note It must exactly match the corresponding owner registration.
     *       The manager type domain must also match that codec.
     */
    std::string shared_codec_id;
    /** @brief Shard identity bound to shared_stream_id in the owner manifest. */
    std::string shared_shard_id;
};

/** @brief Fail-closed logical serving snapshot for WAL shipping. */
struct WALShippingWindow {
    /** @brief Cached logical records in half-open range `[start_lsn, tail_lsn)`. */
    std::vector<WALEntry> entries;
    /** @brief Next-append cursor captured with the entries. */
    LSN tail_lsn;
};

/** @brief Thread-safe write-ahead log manager with segment rotation and retention. */
class WALManager {
public:
    /** @brief Construct WAL manager with configured directory/segment policy. */
    explicit WALManager(const WALManagerConfig& config);

    /**
     * @brief Construct a WAL manager restricted to one explicit type domain.
     * @param config Directory, durability, and recovery policy.
     * @param domain Exact type namespace accepted on append and startup replay.
     * @throws std::invalid_argument for an unknown domain.
     * @throws std::runtime_error when startup replay contains a foreign type or
     *         another unrecoverable WAL failure.
     */
    WALManager(const WALManagerConfig& config, WALTypeDomain domain);

    /** @brief Destructor flushes buffered writes and closes the underlying WAL. */
    ~WALManager();
    
    /**
     * @brief Append one entry to WAL and assign its LSN/timestamp.
     * @param entry Entry payload to persist.
     * @return Assigned LSN for the appended record.
     * @throws std::runtime_error if the append fails or configured synchronous
     *         flushing cannot confirm durability.
     * @note Entries carrying the reserved entity-outbox transaction-ID prefix
     *       use `appendIdempotent()` semantics even through this compatibility
     *       entry point, preventing a retry from allocating a second LSN.
     */
    LSN append(
        const WALEntry& entry,
        const WALCapacityReservation* capacity_reservation = nullptr);

    /**
     * @brief Append one stable-ID operation or reuse its durable LSN.
     * @param entry Entity WAL outbox entry with a non-empty
     *        `entity-wal-outbox/v1/...` transaction identity.
     * @return The original LSN when the exact stable ID and semantic payload
     *         were already appended; otherwise the newly assigned LSN.
     * @throws std::invalid_argument for an identity outside the supported
     *         entity-outbox namespace.
     * @throws std::runtime_error for a conflicting reuse, registry bound
     *         exhaustion, storage failure or ambiguous publication.
     * @note Entry timestamps are assigned by the manager and do not participate
     *       in idempotency identity. Type, stable ID and JSON data do.
     */
    [[nodiscard]] LSN appendIdempotent(
        const WALEntry& entry,
        const WALCapacityReservation* capacity_reservation = nullptr);

    /**
     * @brief Verify recovered idempotent publication identity at an exact LSN.
     * @param entry Canonical entity-outbox WAL entry being checked.
     * @param expected_lsn Persisted LSN assigned to that stable operation ID.
     * @return true only when the recovered publication map contains the exact
     *         stable ID, semantic fingerprint and LSN.
     * @note Shared WAL and non-outbox entries are not accepted.
     */
    [[nodiscard]] bool verifyIdempotentPublication(
        const WALEntry& entry, const LSN& expected_lsn) const;
    
    /**
     * @brief Read one entry at exact LSN.
     * @param lsn Target LSN.
     * @return Cached entry when found, otherwise std::nullopt (including
     *         when it has been evicted from memory).
     * @throws std::runtime_error when a shared owner is unhealthy and requires
     *         strict reopen before cached history can be read.
     */
    std::optional<WALEntry> read(const LSN& lsn);
    
    /**
     * @brief Read entries in half-open LSN interval [start_lsn, end_lsn).
     * @param start_lsn Inclusive start LSN.
     * @param end_lsn Optional exclusive end LSN; nullopt reads to current tail.
     * @return Ordered cached entries in the requested range; older entries
     *         may have been evicted even when still present on disk.
     * @throws std::runtime_error when a shared owner is unhealthy and requires
     *         strict reopen before cached history can be read.
     */
    std::vector<WALEntry> readRange(const LSN& start_lsn, 
                                    const std::optional<LSN>& end_lsn = std::nullopt);

    /**
     * @brief Capture a complete logical serving window for shipping.
     * @param start_lsn Inclusive lower bound.
     * @param out Snapshot receiving records and one captured next-append cursor;
     *        on failure no records are returned and the cursor may be unset.
     * @return true only when the manager can prove that no logical source record
     *         has been lost from its serving history. Returns false when cache
     *         eviction, incomplete recovery, or an unhealthy shared owner makes
     *         the requested shipping view ambiguous.
     * @throws std::bad_alloc if the snapshot cannot be allocated.
     * @note Thread-safe; the snapshot is independent of later appends.
     *       Shared mode contains gaps in physical LSNs when other streams write.
     *       When older cache entries were evicted, the requested start must be
     *       strictly after the highest evicted LSN. The remaining requested
     *       suffix is compared with one atomically captured owner sequence set
     *       and tail, without assuming physical numeric contiguity.
     */
    [[nodiscard]] bool readShippingWindow(
        const LSN& start_lsn, WALShippingWindow& out) const;
    
    /**
     * @brief Return current LSN (position of next append).
     *
     * In dedicated mode an empty WAL returns `1/1`, matching the first
     * assigned LSN. Shared mode returns the next physical sequence, including
     * records belonging to other registered streams and owner metadata.
     */
    LSN getCurrentLSN() const;
    
    /** @brief Return the oldest cached LSN, not the oldest on-disk LSN. */
    LSN getOldestLSN() const;

    /**
     * @brief Return the configured directory that owns this manager's WAL.
     * @return Immutable WAL-directory path used for colocated internal state.
     * @note The caller must not remove or replace the directory while the
     *       manager is alive. In shared mode this is the configured physical
     *       owner's directory, not a derived per-stream path.
     */
    [[nodiscard]] const std::string& getWalDirectory() const noexcept;

    /**
     * @brief Report whether this manager consumes an explicitly shared physical WAL.
     * @return true when records are selected from a registered shared logical
     *         stream; false for an exclusively owned WAL.
     * @note Shared-mode records include physical sequence gaps and stream
     *       identity which are not represented by the legacy HTTP apply
     *       transport envelope. Network consumers must reject this mode.
     */
    [[nodiscard]] bool usesSharedWAL() const noexcept;

    /**
     * @brief Atomically snapshot the complete cached history from sequence 1.
     * @return Copy of cached entries, bounded by configured entry and byte counts.
     * @throws std::runtime_error if eviction, truncation, an incomplete or
     *         non-contiguous startup scan, or an ambiguous write prevents proof.
     * @note Bounded by max_in_memory_entries and max_in_memory_bytes, not a
     *       persistent disk scan.
     *       Requires exclusive WAL-directory ownership and intact storage.
     *       Strict tail rejection must be configured for every open; earlier
     *       permissive repair or external deletion cannot be detected here.
     *       Callers must serialize recovery with writes and truncation.
     */
    [[nodiscard]] std::vector<WALEntry> readCompleteHistory() const;
    /**
     * @brief Check live shared-WAL capacity without mutating I/O state.
     * @param record_count Number of records the caller will publish.
     * @param payload_bytes Upper-bound serialized payload bytes.
     * @param[out] error Capacity/health detail.
     * @return true only when the owner is healthy and the bounded capacity
     *         currently remains available.
     * @note This is an admission check, not a reservation. Callers that require
     *       all-or-nothing commit across concurrent admission must serialize
     *       that admission externally or migrate to retained/truncated WAL
     *       operation.
     */
    [[nodiscard]] bool preflightAppendCapacity(
        size_t record_count, size_t payload_bytes, std::string& error) const;
    [[nodiscard]] bool reserveAppendCapacity(
        size_t record_count,
        size_t payload_bytes,
        WALCapacityReservation& reservation,
        std::string& error) const;

    /**
     * @brief Report whether physical replay state is trustworthy for recovery.
     * @return True after a complete, contiguous startup scan and while no
     *         explicit truncation or ambiguous append has invalidated it.
     * @note This intentionally excludes bounded serving-cache eviction:
     *       recovery_callback consumers retain their independently rebuilt
     *       state even when readCompleteHistory() is no longer available.
     */
    [[nodiscard]] bool hasCompleteRecoveryReplay() const;
    
    /**
     * @brief Best-effort flush buffered WAL bytes to the active segment stream.
     * @note Failures are logged but not returned; use flushDurable() when a
     *       caller must gate protocol progress on confirmed persistence.
     */
    void flush();

    /**
     * @brief Flush WAL bytes and report whether the flush reached stable storage.
     * @return True when the underlying WAL flush succeeds; false when storage is
     *         unavailable or reports a write/flush failure.
    * @note This method is thread-safe. Use it when protocol progress depends on
    *       a durable record; `flush()` remains the best-effort compatibility API.
    *       If a synchronous append already confirmed the current tail durable,
    *       this call returns that confirmation without issuing another flush.
    */
    [[nodiscard]] bool flushDurable();
    
    /**
     * @brief Append checkpoint marker at current WAL tail.
     * @return LSN assigned to the checkpoint entry.
     */
    LSN checkpoint();
    
    /**
     * @brief Destructive WAL truncation boundary.
     * @param lsn Proposed recovery cutoff.
     * @throws std::runtime_error unconditionally because no verified durable
     *         snapshot-manifest protocol currently binds this LSN to an
     *         installed recovery image. No cache or file state is changed.
     * @warning Do not use a tail LSN alone as evidence that physical segment
     *          deletion is recoverable.
     */
    void truncate(const LSN& lsn);
    
    /** @brief Return WAL statistics snapshot. */
    struct Statistics;
    Statistics getStatistics() const;

    /**
     * @brief Return the canonical result of the WALStorage startup scan.
     * @return The RecoveryResult populated by WALStorage::open; a truncated
     *         tail is reported distinctly from a complete scan.
     * @note Corruption, timeout, I/O, or callback failures prevent construction
     *       and are reported by the constructor as std::runtime_error.
     */
    [[nodiscard]] themis::WALStorage::RecoveryResult getRecoveryResult() const;

    /**
     * @brief Initialize WAL manager storage state.
     * @return true on successful initialization.
     */
    bool initialize();

private:
    WALManagerConfig config_;
    const WALTypeDomain type_domain_;
    
    mutable std::mutex mutex_;
    std::unique_ptr<themis::WALStorage> durability_wal_;
    themis::WALStorage::RecoveryResult recovery_result_;
    std::vector<WALEntry> entries_;
    /** True after this manager acquired the owner's unique stream lease. */
    bool shared_consumer_registered_{false};
    /** @brief True only when the current WAL tail has been durably flushed. */
    bool durability_confirmed_{false};
    /** @brief True while the physical replay/append integrity is trustworthy. */
    bool recovery_replay_complete_{true};
    /** @brief True only while the complete history remains in the serving cache. */
    bool complete_history_{true};
    struct IdempotentPublication {
        LSN lsn;
        std::array<uint8_t, 32> fingerprint;
    };
    /** @brief Bounded restart index for stable entity-outbox transaction IDs. */
    std::unordered_map<std::string, IdempotentPublication>
        idempotent_publications_;
    /** @brief Highest logical LSN removed from the serving cache, if any. */
    LSN evicted_through_lsn_{0, 0};
    /** @brief Serialized bytes currently retained in the serving cache. */
    size_t cached_bytes_{0};
    
    // Current write position
    LSN current_lsn_;
    LSN oldest_lsn_;
    
    // Statistics
    std::atomic<uint64_t> total_entries_{0};
    std::atomic<uint64_t> total_bytes_{0};

    /** @brief Convert monotonic WAL sequence to LSN representation. */
    LSN sequenceToLsn(uint64_t sequence) const;

    [[nodiscard]] LSN appendUnlocked(
        const WALEntry& entry,
        const WALCapacityReservation* capacity_reservation);
    [[nodiscard]] LSN appendIdempotentUnlocked(
        const WALEntry& entry,
        const WALCapacityReservation* capacity_reservation);
    [[nodiscard]] bool rememberEntityWALPublication(
        const WALEntry& entry, std::string& error);

    /** @brief Keep the in-memory replay buffer bounded as WAL history grows. */
    void trimInMemoryEntries();

    /** @brief Flush while mutex_ is held; returns false on unavailable/failed WAL. */
    [[nodiscard]] bool flushUnlocked();
};

/** @brief Snapshot counters and cursor positions for WAL manager state. */
struct WALManager::Statistics {
    /** @brief Total number of appended WAL entries since process start. */
    uint64_t total_entries = 0;
    /** @brief Total number of payload bytes appended since process start. */
    uint64_t total_bytes = 0;
    /** @brief Number of on-disk segment files currently retained. */
    uint64_t segments = 0;
    /** @brief Current append cursor (position of next append). */
    LSN current_lsn;
    /** @brief Oldest cached LSN after eviction/truncation. */
    LSN oldest_lsn;
};

} // namespace themis::sharding

// Inline implementation of initialize() placed in header for tests.
inline bool themis::sharding::WALManager::initialize() {
    try {
        std::filesystem::create_directories(config_.wal_directory);
    } catch (...) {
        // Ignore filesystem errors in tests
    }
    /**
     * @brief Ensure in-memory replay buffer obeys configured entry limit during initialization.
     * @return None.
     */
    trimInMemoryEntries();
    return true;
}
