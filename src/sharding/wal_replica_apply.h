/**
 * @file wal_replica_apply.h
 * @brief Internal RocksDB apply path for the production WAL replica endpoint.
 */

#pragma once

#include "sharding/wal_applier.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace themis {

class RocksDBWrapper;
class SecondaryIndexManager;
class GraphIndexManager;

namespace sharding {

struct WALEntry;

/** @brief Parsed identity of one optional entity-v1 replication batch. */
struct EntityWALBatchIdentity {
    bool present = false;
    std::string batch_id;
    uint64_t batch_index = 0;
    uint64_t batch_size = 0;
};

/** @brief Parsed identity of one optional complete graph-v1 batch. */
struct GraphWALBatchIdentity {
    bool present = false;
    std::string batch_id;
    uint64_t batch_index = 0;
    uint64_t batch_size = 0;
};

/** @brief Reserved RocksDB namespace owned by the replica receiver. */
inline constexpr std::string_view kWalReplicaInternalPrefix =
    "__themis_internal/wal_replica/";
/** @brief Prefix for source-bound version-1 WAL apply identity records. */
inline constexpr std::string_view kWalReplicaMarkerPrefix =
    "__themis_internal/wal_replica/marker/v1/";
/** @brief Singleton cursor record containing the bound source and LSN. */
inline constexpr std::string_view kWalReplicaCursorKey =
    "__themis_internal/wal_replica/cursor/v1";
/** @brief Unsupported pre-source marker namespace; never migrated. */
inline constexpr std::string_view kWalReplicaLegacyMarkerPrefix =
    "replica_applied/";

/**
 * @brief Build the source-aware handler installed by the production receiver.
 * @param db RocksDB authority retained for the handler lifetime.
 * @param secondary_index Index manager bound to the same `db`.
 * @return Handler that applies supported entries directly to RocksDB.
 * @throws std::invalid_argument when either required dependency is absent.
 * @note The production handler deliberately has no `WALManager` dependency.
 *       Receiver durability is the exact RocksDB data/index/marker/cursor
 *       transaction; RocksDB's own WAL is the physical durability mechanism.
 */
/** @brief Build the production entity/raw/graph receiver. */
[[nodiscard]] SourceAwareApplyHandler makeProductionReplicaApplyHandler(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index);

/**
 * @brief Build the atomic receiver for complete entity-v1 transaction batches.
 * @param db RocksDB authority retained for the handler lifetime.
 * @param secondary_index Index manager bound to the same `db`.
 * @return Handler that applies all entries and receiver state in one durable
 *         RocksDB transaction.
 * @throws std::invalid_argument when either dependency is absent.
 * @note Malformed or incomplete batch identity returns false without mutation.
 */
/** @brief Build the atomic entity or graph-v1 batch receiver. */
[[nodiscard]] SourceAwareBatchApplyHandler
makeProductionReplicaBatchApplyHandler(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index);

/**
 * @brief Encode arbitrary source bytes into a prefix-safe lowercase hex key component.
 * @param source_id Non-empty exact source identity.
 * @return Lowercase hex encoding, or an empty string for an empty source.
 */
[[nodiscard]] std::string encodeWalReplicaSourceId(std::string_view source_id);

/**
 * @brief Build the version-1 marker key for one source LSN.
 * @param source_id Exact primary identity.
 * @param lsn Exact received WAL position.
 * @return Collision-free reserved marker key.
 */
[[nodiscard]] std::string walReplicaMarkerKey(
    std::string_view source_id,
    const LSN& lsn);

/** @brief Persisted receiver progress recovered from RocksDB. */
struct WALReplicaRecoveryState {
    std::string source_id;
    uint64_t source_epoch = 0;
    LSN current_lsn;
    bool has_progress = false;
};

/**
 * @brief Parse one canonical replica-ingress LSN.
 * @param text Exact `segment/offset` wire representation.
 * @param[out] lsn Parsed position.
 * @param[out] error Failure detail.
 * @return true only for canonical decimal components at or after `1/1`.
 */
[[nodiscard]] bool parseWalReplicaLSN(
    std::string_view text,
    LSN& lsn,
    std::string& error);

/**
 * @brief Validate that one WAL entry has a semantically supported apply form.
 * @param entry Candidate replica entry.
 * @param[out] error Exact validation failure.
 * @return true only for canonical supported LSN/type/data combinations.
 * @note Supported payloads are exact `raw-kv-v1`, `entity-v1` and `graph-v1` object
 *       shapes with INSERT, UPDATE or DELETE semantics. Every `entity-v1`
 *       payload requires an unsigned `entity_version`; PUT/UPDATE versions
 *       must be positive. No unversioned or inferred legacy representation is
 *       accepted.
 */
[[nodiscard]] bool validateWalReplicaApplyEntry(
    const WALEntry& entry,
    std::string& error);

/**
 * @brief Parse one optional entity-v1 batch identity.
 * @param entry Semantically valid replica entry.
 * @param[out] identity Parsed identity, or `present=false` for legacy
 *        entity/raw payloads without batch metadata.
 * @param[out] error Exact malformed identity detail.
 * @return true for an absent identity or a complete valid identity.
 * @note Raw-key entries never carry entity batch identity. Partial metadata
 *       is rejected rather than interpreted as an unbatched operation.
 */
[[nodiscard]] bool parseEntityWALBatchIdentity(
    const WALEntry& entry,
    EntityWALBatchIdentity& identity,
    std::string& error);

/**
 * @brief Validate that entries are exactly one complete entity-v1 batch.
 * @param entries Candidate request, in WAL order.
 * @param[out] identity Common batch identity.
 * @param[out] error Exact completeness, ordering or identity failure.
 * @return true when indexes are contiguous `0..batch_size-1` and the request
 *         contains exactly those entries with one shared batch ID.
 */
[[nodiscard]] bool validateEntityWALBatch(
    const std::vector<WALEntry>& entries,
    EntityWALBatchIdentity& identity,
    std::string& error);

/** @brief Parse an optional complete graph-v1 batch identity. */
[[nodiscard]] bool parseGraphWALBatchIdentity(
    const WALEntry& entry,
    GraphWALBatchIdentity& identity,
    std::string& error);

/** @brief Validate exactly one ordered, complete graph-v1 transaction batch. */
[[nodiscard]] bool validateGraphWALBatch(
    const std::vector<WALEntry>& entries,
    GraphWALBatchIdentity& identity,
    std::string& error);

/**
 * @brief Recover and fully validate the singleton receiver source/cursor.
 * @param db Open RocksDB storage to inspect.
 * @param[out] state Recovered state; set to `0/0` and empty when absent.
 * @param[out] error Corruption, ambiguity, scan, or legacy-format detail.
 * @return true only for an absent state or one complete, consistent state.
 * @note Unsupported legacy markers and entries fail recovery; they are never
 *       migrated or reinterpreted.
 */
[[nodiscard]] bool recoverWALReplicaStateFromRocksDB(
    RocksDBWrapper& db,
    WALReplicaRecoveryState& state,
    std::string& error);

/**
 * Apply one received WAL entry, exact identity marker, and source cursor atomically.
 *
 * An existing marker is accepted only for the exact source, LSN, entry type and
 * data identity. A new apply writes user data, versioned marker and versioned
 * singleton cursor in one synchronous-WAL RocksDB transaction. A second source
 * is rejected for the lifetime of the stored cursor. Corrupt state, storage
 * failure, conflicting identity, transaction mutation failure or commit failure
 * returns false. Both current and obsolete receiver namespaces are reserved
 * from user writes.
 *
 * @param db Open RocksDB storage used by the production replica endpoint.
 * @param entry Received WAL entry.
 * @param source_id Exact non-empty transport `primary_id`.
 * @param after_duplicate_check Optional callback invoked only for a new entry,
 *        before the RocksDB data/marker transaction is committed.
 * @return true when an exact marker already exists or the data/marker/cursor
 *         transaction commits.
 * @note The data object must use the exact `raw-kv-v1` representation.
 *       Callers must not place `source_id` inside `entry.data`.
 *       Production composition supplies no callback: durable side effects
 *       here are outside the RocksDB transaction and cannot be a receiver
 *       authority.
 * @throws Any exception from the callback or entry serialization.
 */
[[nodiscard]] bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    std::function<void()> after_duplicate_check = {});

/**
 * @brief Apply a versioned entity operation, secondary indexes, marker and cursor atomically.
 * @param db Open RocksDB storage borrowed for this call.
 * @param entry Entry whose data has `representation=entity-v1`.
 * @param source_id Exact non-empty source identity.
 * @param secondary_index Index manager borrowing the same `db`.
 * @param after_duplicate_check Called only for a new, not-yet-marked entry.
 * @return false on malformed entity identity, missing/foreign index manager,
 *         mutation failure, or transaction failure.
 * @note The exact marker contract still covers source, LSN, type and full data.
 *       The canonical OCC marker is committed in the same transaction. A zero
 *       version on DELETE removes the marker; a positive version writes it.
 *       Production composition supplies no callback; this seam is for bounded
 *       failure-injection/observer tests only.
 */
[[nodiscard]] bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    SecondaryIndexManager& secondary_index,
    std::function<void()> after_duplicate_check = {});

/**
 * @brief Apply one complete entity-v1 transaction batch atomically.
 * @param db Open RocksDB receiver authority.
 * @param entries Exact complete source-ordered entity-v1 batch.
 * @param source_id Exact non-empty transport primary identity.
 * @param secondary_index Index manager bound to `db`.
 * @param after_duplicate_check Optional callback invoked once when at least
 *        one member is new, before the RocksDB transaction starts.
 * @return true for an exact all-member replay or one committed atomic apply.
 * @note Any malformed member, conflicting marker, mutation failure or commit
 *       failure returns false with no data/index/marker/cursor prefix exposed.
 */
[[nodiscard]] bool applyReplicaBatchToRocksDB(
    RocksDBWrapper& db,
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch,
    SecondaryIndexManager& secondary_index,
    std::function<void()> after_duplicate_check = {});

/**
 * @brief Apply one graph-v1 node/edge data, adjacency, CDC, marker and cursor update atomically.
 * @param db Receiver RocksDB authority.
 * @param entry Exact graph-v1 WAL entry.
 * @param source_id Exact primary identity.
 * @param source_epoch Positive bound source epoch.
 * @param graph_index Manager bound to `db`.
 * @param after_duplicate_check Optional test observer called before mutation.
 * @return true for one exact duplicate or one fully committed graph apply.
 */
[[nodiscard]] bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    GraphIndexManager& graph_index,
    std::function<void()> after_duplicate_check = {});

/** @brief Apply one complete graph-v1 transaction batch atomically. */
[[nodiscard]] bool applyReplicaBatchToRocksDB(
    RocksDBWrapper& db,
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch,
    GraphIndexManager& graph_index,
    std::function<void()> after_duplicate_check = {});

}  // namespace sharding
}  // namespace themis
