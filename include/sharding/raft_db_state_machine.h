/**
 * @file raft_db_state_machine.h
 * @brief Durable entity apply contract for a shard's committed Raft log.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "storage/rocksdb_wrapper.h"

namespace themis {
class RocksDBWrapper;
class SecondaryIndexManager;
class HybridLogicalClock;
}

namespace themisdb::sharding {

struct LogEntry;
class RaftLog;
class RaftShardManager;

/**
 * @brief Applies recognized committed commands and records a durable DB watermark.
 *
 * This component is deliberately separate from Raft dispatch. The caller must
 * supply only committed entries, in log order, and must replay from the returned
 * watermark after restart. Genesis initialization is restricted to an empty DB;
 * existing state must be installed from a coordinated application snapshot.
 * Versioned entity, owner, and idempotent 2PC batch commands mutate DB state;
 * validated 2PC decision and DomainKey-bound owner read-barrier commands are
 * DB no-ops that advance the watermark. One shard group must own the database.
 * A 2PC batch also stages identity-bearing primary MVCC versions atomically
 * with its current entity/index projection, receipt, and watermark. Secondary
 * index history and timestamp-bounded index reads are not provided.
 * Calls on one instance are serialized; other database writers are not.
 */
class RaftDbStateMachine {
public:
    struct Config {
        /** @brief Stable logical shard/group identifier; must be non-empty. */
        std::string shard_id;
        /** @brief Group-wide database generation, identical on all replicas. */
        std::string database_generation;
    };

    /** @brief Persisted position of the last database mutation. */
    struct AppliedWatermark {
        /** @brief Shared generation identity for this shard's database. */
        std::string database_generation;
        /** @brief Last applied Raft index; zero denotes genesis. */
        uint64_t index = 0;
        /** @brief Term at the applied index; zero denotes genesis. */
        uint64_t term = 0;
    };

    /** @brief Outcome category for initialization, apply, and watermark reads. */
    enum class Status {
        READY,
        APPLIED,
        ALREADY_APPLIED,
        REJECTED,
        STORAGE_ERROR
    };

    /** @brief One ordered mutation in an atomic committed 2PC batch. */
    struct TwoPhaseCommitBatchOperation {
        enum class Type { PUT, ERASE }; ///< Supported entity mutation.

        Type type = Type::PUT;
        std::string table; ///< Non-empty table, at most 256 bytes; excludes ':'.
        std::string primary_key; ///< Non-empty key, at most 256 bytes; excludes ':'.
        std::string entity_json; ///< JSON object for PUT; must be empty for DELETE.
    };

    /**
     * @brief Hard operation cap for one synchronously committed Raft command.
     *
     * The Raft command byte limit remains independently enforced. The batch cap
     * bounds RocksDB transaction staging and index work by operation count.
     */
    static constexpr std::size_t kMaxTwoPhaseCommitBatchOperations = 1024;

    /** @brief Explicit outcome; failures carry a diagnostic and never look successful. */
    struct Result {
        /** @brief Result category. */
        Status status = Status::REJECTED;
        /** @brief Available watermark for successful or state-related results. */
        std::optional<AppliedWatermark> watermark;
        /** @brief Diagnostic for a rejection or storage failure. */
        std::string error;

        /**
         * @brief Check whether the operation completed or was already complete.
         * @return True for READY, APPLIED, or ALREADY_APPLIED; false for failures.
         */
        [[nodiscard]] bool successful() const noexcept;
    };

    /** @brief Persisted 2PC batch apply receipt. */
    struct TwoPhaseCommitReceipt {
        std::string coordinator_id;
        std::string transaction_id;
        int64_t commit_timestamp_ns = 0;
        std::string payload_sha256;
        uint64_t first_index = 0;
        uint64_t first_term = 0;
    };

    /** @brief Receipt read result from the same database snapshot as the watermark. */
    struct TwoPhaseCommitReceiptReadResult {
        Status status = Status::REJECTED;
        std::optional<TwoPhaseCommitReceipt> receipt;
        std::optional<AppliedWatermark> watermark;
        std::string error;
    };

    /** @brief Mandatory scope for a local owner projection. */
    struct OwnerKey {
        std::string tenant_id; ///< Nonempty UTF-8 identity, at most 256 bytes.
        std::string domain; ///< Nonempty UTF-8 identity, at most 256 bytes.
        std::string base_model_digest; ///< Lowercase hexadecimal SHA-256.
    };

    /** @brief Deterministic outcome of the last owner command for this key. */
    enum class OwnerOutcome { TRANSITIONED, DUPLICATE, STALE };

    /** @brief Persisted owner state and its latest command outcome. */
    struct OwnerState {
        uint64_t epoch = 0;
        std::string owner; ///< Empty only at epoch zero.
        OwnerOutcome outcome = OwnerOutcome::STALE;
        uint64_t command_index = 0;
        uint64_t command_term = 0;
    };

    /** @brief Owner projection read with a consistent database watermark. */
    struct OwnerReadResult {
        Status status = Status::REJECTED; ///< READY or an explicit failure.
        std::optional<OwnerState> owner; ///< Empty if no owner command was applied.
        std::optional<AppliedWatermark> watermark; ///< Read from the same DB snapshot.
        std::string error; ///< Diagnostic for failed reads.
        /** @brief Evidence level attached by the read operation. */
        enum class Consistency {
            LOCAL_SNAPSHOT, ///< No consensus barrier was performed.
            QUORUM_COMMITTED ///< A managed-group barrier committed at a quorum.
        };
        Consistency consistency = Consistency::LOCAL_SNAPSHOT; ///< Read evidence level.
        uint64_t quorum_barrier_index = 0; ///< Non-zero only for a quorum-confirmed manager read.
    };

    /**
     * @brief Construct an apply component for one shard's local DB.
     * @param storage Openable RocksDB wrapper retained for this object's lifetime.
     * @param secondary_index Index manager bound to the same storage instance.
     * @param config Shard and shared database-generation identity.
     * @throws std::invalid_argument if dependencies or identities are invalid,
     *         or the index manager is bound to a different storage wrapper.
     * @note The wrapper identity is checked before any DB operation. Both
     *       dependencies are retained for the state machine's lifetime; the
     *       wrapper must not be moved while the manager uses it.
     */
    RaftDbStateMachine(
        std::shared_ptr<themis::RocksDBWrapper> storage,
        std::shared_ptr<themis::SecondaryIndexManager> secondary_index,
        Config config);

    /**
     * @brief Read the logical Raft group configured for this state machine.
     * @return The configured shard/group ID; the reference remains valid while
     *         this state machine remains alive.
     * @note This identifies the Raft group only; it does not validate database
     *       ownership or provide a database-generation mapping.
     */
    [[nodiscard]] const std::string& getShardId() const noexcept {
        return config_.shard_id;
    }

    /**
     * @brief Read the database generation configured for this Raft group.
     * @return Stable generation identity persisted with the DB watermark.
     * @note The generation identifies this database generation; it does not
     *       by itself prove a cluster-unique ownership grant.
     */
    [[nodiscard]] const std::string& getDatabaseGeneration() const noexcept {
        return config_.database_generation;
    }

    /**
     * @brief Read the configured local RocksDB data-root path.
     * @return The wrapper's configured primary DB path.
     * @note This is an ownership precondition for manager composition, not a
     *       substitute for process-/host-wide reservation or cross-process fencing.
     */
    [[nodiscard]] const std::string& getDatabasePath() const noexcept {
        return storage_->getConfig().db_path;
    }

    /**
     * @brief Persist genesis metadata only when the database contains no keys.
     * @return READY if initialized or already at the same genesis with no other
     *         keys; otherwise a rejection/storage error without changing data.
     * @note Call during exclusive startup before ordinary database writes begin;
     *       other writers must remain excluded throughout the scan and commit.
     */
    [[nodiscard]] Result initializeEmptyDatabase();

    /**
     * @brief Apply one recognized, already-committed command with its Raft position.
     * @param entry Committed entity/owner/2PC batch command, DomainKey-bound
     *        owner read barrier, or same-group 2PC decision; index and term must
     *        be non-zero.
     * @return APPLIED on durable success, ALREADY_APPLIED for the exact latest
     *         replay, or a rejection/storage error. The mutation, index updates,
     *         identity-bearing 2PC primary version, receipt, and watermark are
     *         committed in one synchronous-WAL transaction.
     *         Invalid, foreign-group, and unsupported commands are rejected.
     *         Duplicate JSON fields, unexpected 2PC decision fields, and
     *         oversized 2PC commands fail the shared decision-store validation
     *         before DB apply.
     * @note Calls are serialized per instance. The caller must ensure no other
     *       component mutates this database outside the same committed log.
     */
    [[nodiscard]] Result applyCommittedEntry(const LogEntry& entry);

    /**
     * @brief Apply the committed Raft prefix not yet reflected in the database.
     * @param raft_log Raft log containing the durable commit index and entries.
     * @return READY when already caught up, APPLIED after advancing the watermark,
     *         or the first rejection/storage error. Entries above the commit index
     *         are never applied; missing committed entries fail closed.
     *         Unsupported or invalid command types stop the drain without
     *         advancing the watermark past that entry. Only the coordinating
     *         RaftShardManager can enable DB-watermark-only advancement for
     *         prefixes assigned to registered consumers; direct callers of
     *         this method cannot delegate unsupported commands. A non-genesis watermark
     *         must match the retained entry's term and command digest. A missing
     *         or inaccessible boundary fails closed. The manager-only startup
     *         path may trust a watermark exactly at a checksum-verified
     *         installed snapshot anchor after validating its index and term;
     *         direct callers cannot supply that proof.
     *         A volatile or unhealthy Raft journal is rejected before replay,
     *         including when the database is at genesis or already caught up.
     * @note Each entry is committed atomically with its database mutation and
     *       watermark. If a later entry fails, earlier entries remain applied and
     *       the next call resumes from the persisted watermark. A commit-index
     *       advance after this call samples the index is handled by the next call.
     *       The caller must coordinate snapshot installation and log compaction
     *       with replay; a snapshot boundary alone does not prove DB consistency.
     *       Delegated consumers have independent durable cursors. The shard
     *       manager restores their named extensions before startup replay and
     *       starts delegated validation after the verified snapshot anchor.
     *       This does not make remote snapshot installation atomic.
     *       Journal health is sampled, not held locked across database I/O;
     *       external journal mutation and loss remain the caller's responsibility.
     */
    [[nodiscard]] Result applyCommittedEntries(
        const RaftLog& raft_log);

    /**
     * @brief Capture a DB checkpoint at one committed Raft boundary.
     * @param raft_log Durable, healthy journal for this state machine's group.
     * @param snapshot_index Positive committed index equal to the current DB watermark.
     * @param snapshot_term Non-zero term matching the retained entry or installed anchor.
     * @param checkpoint_dir New staging directory outside and non-overlapping with
     *        the live database path; it must not already exist.
     * @return READY with the verified DB watermark used for capture;
     *         REJECTED for an invalid, uncommitted, mismatched, or unsafe boundary/path;
     *         STORAGE_ERROR for journal, filesystem, or RocksDB failures.
     * @note This captures only the RocksDB state. It does not create/install a Raft
     *       snapshot, capture 2PC decision or participant state, compact the log,
     *       or provide an activation decision. Callers must externally serialize
     *       Raft compaction, out-of-band DB writers, RocksDB close/move, and
     *       reservation of the destination path, and must supply a verified
     *       installed anchor. This method cannot establish group ownership or
     *       complete DB/history consistency. A failed RocksDB checkpoint may
     *       leave an incomplete staging directory; never activate it.
     */
    [[nodiscard]] Result createCheckpointAtRaftBoundary(
        const RaftLog& raft_log,
        uint64_t snapshot_index,
        uint64_t snapshot_term,
        const std::string& checkpoint_dir);

    /**
     * @brief Read the persisted database applied watermark.
     * @return READY with the watermark, REJECTED if genesis is absent or the
     *         configured generation differs, or STORAGE_ERROR for corrupt or
     *         unreadable persisted state.
     */
    [[nodiscard]] Result getAppliedWatermark() const;

    /**
     * @brief Read the persisted receipt for one 2PC batch.
     * @param coordinator_id Stable coordinator identity used at first apply.
     * @param transaction_id Stable transaction identity.
     * @return Receipt and watermark from one durable database snapshot.
     * @throws std::invalid_argument if either identity is invalid.
     * @note Absence is returned as REJECTED. No local/current-state fallback is used.
     */
    [[nodiscard]] TwoPhaseCommitReceiptReadResult
    getTwoPhaseCommitReceipt(std::string_view coordinator_id,
                             std::string_view transaction_id) const;

    /**
     * @brief Read a local owner projection and DB watermark from one snapshot.
     * @param key Mandatory tenant, domain and lowercase base-model SHA-256.
     * @return READY with an optional owner and watermark, or an explicit error.
     * @note Absence means no command has been applied for the key. This read is
     *       not a quorum read, lease, authorization, or proof of global owner
     *       uniqueness. Training and publication do not enforce it.
     */
    [[nodiscard]] OwnerReadResult getOwnerState(const OwnerKey& key) const;

    /**
     * @brief Encode a compare-and-swap owner transition for the target group.
     * @param group_id Logical Raft group whose DB applies the command.
     * @param key Mandatory tenant/domain/base-model identity.
     * @param expected_epoch Current epoch; zero denotes unowned genesis.
     * @param expected_owner Empty at genesis, otherwise the current owner.
     * @param new_owner Non-empty new owner; may equal the previous owner.
     * @return Versioned command bytes. A match advances epoch by one; a stale
     *         command is recorded without changing the owner or epoch. An exact
     *         byte retry of the latest successful transition is a duplicate.
     * @throws std::invalid_argument for invalid identities or exhausted epoch.
     * @note This codec does not propose a command, authenticate a principal,
     *       establish an authority group, or fence training/publication. The
     *       last outcome is not a request-ID history. Identities compare as
     *       exact UTF-8 bytes and must not contain ASCII control characters.
     */
    [[nodiscard]] static std::string encodeOwnerTransitionCommand(
        std::string_view group_id, const OwnerKey& key, uint64_t expected_epoch,
        std::string_view expected_owner, std::string_view new_owner);

    /**
     * @brief Encode a DomainKey-bound no-op committed read barrier.
     * @param group_id Logical Raft group whose committed owner state is read.
     * @param key Mandatory tenant, domain and lowercase base-model SHA-256.
     * @return Versioned command bytes that advance the DB watermark without
     *         changing owner state. The key is included for command-level
     *         auditability and is validated by every applying replica.
     * @throws std::invalid_argument if the group ID or key is invalid, or the
     *         command exceeds the Raft per-command size limit.
     * @note Only RaftShardManager's quorum-read operation turns this command
     *       into a quorum-confirmed read; applying it locally proves no quorum.
     */
    [[nodiscard]] static std::string encodeOwnerReadBarrierCommand(
        std::string_view group_id, const OwnerKey& key);

    /**
     * @brief Encode one entity PUT command for Raft replication.
     * @param table Non-empty relational table name.
     * @param primary_key Non-empty entity primary key.
     * @param entity_json JSON object representing the entity fields.
     * @return Versioned command bytes.
     * @throws std::invalid_argument for empty identifiers, invalid JSON, or a
     *         command larger than the Raft per-command limit.
     */
    [[nodiscard]] static std::string encodeEntityPutCommand(
        std::string_view table,
        std::string_view primary_key,
        std::string_view entity_json);

    /**
     * @brief Encode one entity DELETE command for Raft replication.
     * @param table Non-empty relational table name.
     * @param primary_key Non-empty entity primary key.
     * @return Versioned command bytes.
     * @throws std::invalid_argument for empty identifiers or a command larger
     *         than the Raft per-command limit.
     */
    [[nodiscard]] static std::string encodeEntityDeleteCommand(
        std::string_view table,
        std::string_view primary_key);

    /**
     * @brief Encode all entity mutations of one committed 2PC transaction.
     *
     * @param coordinator_id Non-empty bounded coordinator identity.
     * @param transaction_id Non-empty bounded transaction identity.
     * @param commit_timestamp_ns Positive authoritative COMMIT timestamp.
     * @param operations Ordered, non-empty batch with distinct table/key targets;
     *        table and key components must not contain ':'.
     * @return Canonical versioned command bytes. The full coordinator,
     *         transaction, timestamp, and operation payload is the idempotency
     *         identity recorded durably on first application.
     * @throws std::invalid_argument for invalid identities, timestamp,
     *         operations, more than kMaxTwoPhaseCommitBatchOperations operations,
     *         malformed PUT JSON, invalid key components, duplicate mutation
     *         targets, or an oversized Raft command.
     * @note Identical canonical payloads at a later committed Raft index skip
     *       entity/index mutation but still advance the Raft DB watermark. A
     *       conflicting timestamp or payload for the same coordinator/transaction
     *       key is rejected. This API neither proposes a Raft entry nor promises
     *       that the retry layer cannot create another committed Raft index.
     */
    [[nodiscard]] static std::string encodeTwoPhaseCommitBatchCommand(
        std::string_view coordinator_id,
        std::string_view transaction_id,
        int64_t commit_timestamp_ns,
        const std::vector<TwoPhaseCommitBatchOperation>& operations);

private:
    friend class RaftShardManager;

    [[nodiscard]] std::string watermarkKey() const;
    [[nodiscard]] Result initializeEmptyDatabaseLocked();
    [[nodiscard]] Result applyCommittedEntriesWithDelegatedPrefixes(
        const RaftLog& raft_log,
        const std::vector<std::string>& delegated_command_prefixes,
        std::optional<std::pair<uint64_t, uint64_t>>
            verified_snapshot_boundary = std::nullopt);
    [[nodiscard]] Result applyCommittedEntryLocked(
        const LogEntry& entry,
        const std::vector<std::string>& delegated_command_prefixes = {});
    [[nodiscard]] Result getAppliedWatermarkLocked(std::string* command_digest = nullptr) const;

    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::HybridLogicalClock> mvcc_clock_;
    Config config_;
    mutable std::mutex mutex_;
};

} // namespace themisdb::sharding
