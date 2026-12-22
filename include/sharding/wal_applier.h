/**
 * @file wal_applier.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "sharding/wal_manager.h"
#include "utils/retry_policy.h"
#include <string>
#include <memory>
#include <functional>
#include <mutex>
#include <atomic>
#include <string_view>

namespace themis::sharding {

/**
 * WAL Applier
 * 
 * Applies WAL entries received from primary on replica shard.
 * Maintains replica's LSN and ensures consistency.
 * 
 * Features:
 * - Apply WAL entries to local storage
 * - LSN tracking and validation
 * - Conflict detection
 * - Catchup mechanism
 * - Transaction support
 */

/**
 * Apply Handler
 * Called for each WAL entry to be applied
 * Returns true if successfully applied, false otherwise
 */
using ApplyHandler = std::function<bool(const WALEntry&)>;

/**
 * @brief Source-aware WAL apply handler.
 *
 * The source identifier is supplied separately from the user WAL payload and
 * must identify the exact primary whose entries are being applied.
 *
 * @param entry WAL entry to persist.
 * @param source_id Non-empty primary source identity.
 * @return true only when the entry is durably applied or is an exact duplicate.
 */
using SourceAwareApplyHandler =
    std::function<bool(
        const WALEntry&, std::string_view source_id, uint64_t source_epoch)>;

/**
 * @brief Atomic source-aware handler for one complete logical WAL batch.
 * @param entries Complete WAL entries in source order.
 * @param source_id Exact non-empty primary identity.
 * @return true only if the complete vector is durably applied or is an exact
 *         duplicate; false rolls the request back without advancing WAL state.
 */
using SourceAwareBatchApplyHandler =
    std::function<bool(
        const std::vector<WALEntry>&,
        std::string_view source_id,
        uint64_t source_epoch)>;

/** @brief Runtime configuration for replica-side WAL apply behavior. */
struct WALApplierConfig {
    /** @brief Replica identifier used for diagnostics/metrics labeling. */
    std::string replica_id;
    /** @brief Locally configured source membership authority. Empty disables
     *         inbound source binding and rejects source-aware apply. */
    std::string expected_source_id;
    /** @brief Locally committed source epoch. Zero leaves ingress disabled. */
    uint64_t expected_source_epoch = 0;
    /**
     * @brief Enforce fail-closed LSN ordering.
     *
     * When enabled, each applied entry must be either:
     * - the immediate successor of the current replica LSN, or
     * - a bootstrap replay of `0/0` when the replica is still at its initial position.
     *
     * Duplicate, stale, and out-of-order entries are rejected.
     */
    bool strict_mode = true;
    /** @brief Enable conflict accounting hooks during apply. */
    bool enable_conflict_detection = true;
    /// Maximum number of times `applyEntry()` attempts the apply handler.
    size_t max_apply_retries = 3;
    /// Initial delay before the first retry in milliseconds.
    /// Each subsequent delay doubles (exponential backoff).
    uint32_t retry_initial_delay_ms = 100;
};

/** @brief Aggregated counters and current LSN state for apply pipeline. */
struct WALApplierStats {
    /** @brief Total WAL entries successfully applied. */
    uint64_t total_entries_applied = 0;
    /** @brief Total payload bytes successfully applied. */
    uint64_t total_bytes_applied = 0;
    /** @brief Number of conflict-detection events observed. */
    uint64_t conflicts_detected = 0;
    /** @brief Number of entries that failed all apply retries. */
    uint64_t apply_failures = 0;
    /** @brief Number of strict-sequencing LSN mismatches detected. */
    uint64_t lsn_mismatches = 0;
    /** @brief Latest replica LSN cursor after successful apply. */
    LSN current_replica_lsn;
};

/** @brief Result payload returned by one batch-apply invocation. */
struct ApplyResult {
    /** @brief True when all entries in the batch were applied successfully. */
    bool success = false;
    /** @brief Number of entries applied before failure/termination. */
    size_t entries_applied = 0;
    /** @brief Human-readable error list collected during processing. */
    std::vector<std::string> errors;
    /** @brief LSN of the last successfully applied entry in this batch. */
    LSN last_applied_lsn;
};

/**
 * WAL Applier
 * 
 * Applies WAL entries on replica
 */
class WALApplier {
public:
    /**
     * @brief Construct WAL applier with replica-side apply policy.
     * @param config WAL apply configuration.
     */
    explicit WALApplier(const WALApplierConfig& config);

    /** @brief Destructor for WAL applier instance. */
    ~WALApplier();
    
    /**
     * @brief Install entry apply handler used for storage mutation.
     * @param handler Callback invoked per WAL entry.
     */
    void setApplyHandler(ApplyHandler handler);

    /**
     * @brief Install the source-aware handler used by production replication paths.
     * @param handler Callback receiving the entry and its transport source identity.
     * @note Source-aware batches never fall back to the generic handler.
     */
    void setSourceAwareApplyHandler(SourceAwareApplyHandler handler);

    /**
     * @brief Install an optional atomic handler for complete entity/graph batches.
     * @param handler Handler invoked once for a validated complete typed batch.
     * @note Batches without complete entity/graph identity and mixed/raw requests
     *       retain the per-entry source-aware path.
     */
    void setSourceAwareBatchApplyHandler(
        SourceAwareBatchApplyHandler handler);
    
    /**
        * @brief Apply a batch of entries from a primary shard.
        * @param entries Entries to apply.
        * @return Apply result including failure diagnostics.
        * @note Generic in-process callers retain their existing logical WAL
        *       sequence contract. Production replica ingress uses the
        *       source-aware overload below.
     */
    ApplyResult applyBatch(const std::vector<WALEntry>& entries);

    /**
     * @brief Apply a batch bound to one exact primary source.
     * @param entries Entries to apply in order.
     * @param source_id Non-empty primary identity carried by the transport envelope.
     * @return Apply result; invalid or changed source identity fails closed.
     * @note One WALApplier instance may bind to only one source. Source-aware
     *       batches require LSNs at or after `1/1` and a semantic `raw-kv-v1`,
     *       `entity-v1` or `graph-v1` payload. Exact duplicate LSNs are delegated to the
     *       source-aware handler for identity validation.
     */
    /**
     * @brief Apply entries bound to an exact source membership epoch.
     * @param entries Canonical request entries.
     * @param source_id Exact configured primary identity.
     * @param source_epoch Positive committed source epoch.
     * @return Failure for missing/changed membership, stale/future epoch,
     *         sequencing, validation or storage errors.
     */
    ApplyResult applyBatch(
        const std::vector<WALEntry>& entries,
        std::string_view source_id,
        uint64_t source_epoch);
    
    /** @brief Return current replica LSN cursor. */
    LSN getCurrentLSN() const;
    
    /** @brief Set current replica LSN (e.g. bootstrap/recovery initialization). */
    void setCurrentLSN(const LSN& lsn);

    /**
     * @brief Initialize recovered source and cursor state before any apply.
     * @param source_id Empty only when no persisted progress exists.
     * @param lsn Recovered source cursor, or `0/0` for no progress.
     * @return false for contradictory initialization; otherwise true.
     * @note A recovered non-empty source owns this instance permanently.
     */
    /** @brief Initialize exact recovered source epoch/cursor membership state. */
    bool initializeState(
        std::string_view source_id, uint64_t source_epoch, const LSN& lsn);

    /**
     * @brief Return the bound source identity, or an empty string if unbound.
     */
    std::string getSourceId() const;
    /** @brief Return bound source epoch, or zero when unbound. */
    uint64_t getSourceEpoch() const;
    /** @brief Return configured source authority for readiness probes. */
    std::string getExpectedSourceId() const;
    /** @brief Return configured source epoch for readiness probes. */
    uint64_t getExpectedSourceEpoch() const;
    
    /** @brief Return WAL applier statistics snapshot. */
    WALApplierStats getStatistics() const;
    
    /** @brief Reset statistics counters while preserving current replica LSN. */
    void resetStatistics();

private:
    WALApplierConfig config_;
    
    mutable std::mutex mutex_;
    LSN current_lsn_;
    std::string source_id_;
    uint64_t source_epoch_ = 0;
    bool has_progress_ = false;
    
    ApplyHandler apply_handler_;
    SourceAwareApplyHandler source_aware_apply_handler_;
    SourceAwareBatchApplyHandler source_aware_batch_apply_handler_;
    
    mutable std::mutex stats_mutex_;
    WALApplierStats stats_;
    
    /** @brief Apply one WAL entry with retry policy. */
    bool applyEntry(
        const WALEntry& entry,
        bool source_aware,
        std::string_view source_id,
        uint64_t source_epoch);

    /** @brief Apply one validated batch with bounded retry policy. */
    bool applyEntryBatch(
        const std::vector<WALEntry>& entries,
        std::string_view source_id,
        uint64_t source_epoch);

    /** @brief Shared implementation for generic and source-aware batches. */
    ApplyResult applyBatchInternal(
        const std::vector<WALEntry>& entries,
        bool source_aware,
        std::string_view source_id,
        uint64_t source_epoch);
    
    /** @brief Validate expected-to-actual LSN sequence continuity. */
    bool validateLSN(const LSN& expected, const LSN& actual);
    
    /** @brief Handle conflict-detection accounting/decision for one entry. */
    bool handleConflict(const WALEntry& entry);
};

} // namespace themis::sharding
