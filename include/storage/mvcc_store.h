/**
 * @file mvcc_store.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include "storage/hlc.h"
#include "storage/rocksdb_wrapper.h"
#include <cstdint>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <memory>

namespace themis {

/**
 * @brief MVCC Store – per-record multi-version concurrency control
 *
 * MVCCStore layers per-record versioning on top of RocksDBWrapper.  Each
 * write is stored under a versioned key that embeds an HLC timestamp, so
 * older versions are never overwritten in-place.  This enables:
 *
 *   • Snapshot reads  – read the most-recent version committed before a
 *     given timestamp without taking any lock.
 *   • Linearizable reads – read the absolutely latest committed version.
 *   • Version history – iterate all versions of a single key.
 *   • Garbage collection – remove versions older than a watermark.
 *
 * ## Key encoding
 *
 * Versioned keys are encoded as:
 *
 *     <base_key> '\x00' <8-byte-big-endian-HLC-timestamp>
 *
 * The null-byte separator `\x00` is followed by an 8-byte big-endian
 * timestamp. A prefix scan over `<base_key>\x00` also encounters longer
 * binary keys containing that prefix; only entries of exactly prefix length
 * plus 8 belong to the requested key. Those entries are ordered by timestamp.
 *
 * To find the latest version at-or-before timestamp T:
 *   1. Seek to `<base_key>\x00<T+1_be>` (exclusive upper bound).
 *   2. Step one entry backward with Prev().
 *   3. Step backward past longer keys until finding an exact-length version
 *      for the requested key, or leaving its prefix.
 *
 * ## Thread safety
 *
 * MVCCStore is thread-safe: the underlying RocksDBWrapper and HybridLogicalClock
 * are both internally synchronized.
 */
class MVCCSnapshotPinRegistry;

class MVCCStore {
public:
    /**
     * @brief Version entry returned by version-scan operations.
     */
    struct VersionEntry {
        HLCTimestamp  timestamp;
        std::vector<uint8_t> value;
    };

    /**
     * @brief Stable source identity for an explicitly timestamped version.
     * @note 2PC callers use the coordinator ID and transaction ID shared by
     *       every participant. Both fields are compared as exact byte strings.
     */
    struct VersionIdentity {
        std::string coordinator_id; ///< Non-empty coordinator identity, at most 256 bytes.
        std::string transaction_id; ///< Non-empty stable transaction identity, at most 256 bytes.
    };

    /** @brief Outcome of staging a version in the isolated identity-aware keyspace. */
    enum class VersionWriteOutcome {
        APPLIED, ///< New version and identity indexes were staged.
        ALREADY_PRESENT, ///< Exact identity, timestamp, and payload already exist.
        CONFLICT ///< Identity/timestamp or payload differs; no new version was staged.
    };

    /** @brief Logical mutation type in an immutable MVCC export. */
    enum class SnapshotRecordKind : uint8_t {
        Put = 1,
        Delete = 2
    };

    /**
     * @brief One latest logical record visible in an MVCC export snapshot.
     *
     * Existing MVCC storage encodes deletes as empty values, so empty stored
     * versions export as Delete and cannot be reinterpreted as empty Put values.
     */
    struct SnapshotRecord {
        SnapshotRecordKind kind;
        std::string key;
        HLCTimestamp timestamp;
        std::vector<uint8_t> value;
    };

    /** @brief Immutable materialized records and their exact source watermarks. */
    struct SnapshotExport {
        uint64_t rocksdb_sequence = 0;
        HLCTimestamp hlc_watermark;
        std::vector<SnapshotRecord> records;
    };

    /**
     * @brief Limits and selection callbacks for a bounded MVCC export.
     *
     * The key predicate must be deterministic and side-effect-free because it
     * may be called once for every stored version of a logical key.
     */
    struct SnapshotExportOptions {
        /** Maximum number of distinct logical keys; zero is invalid. */
        size_t max_records = 100000;
        /** Maximum counted record bytes, including key, value, and fixed metadata; too-small bounds fail. */
        size_t max_encoded_bytes = 64 * 1024 * 1024;
        /** Required deterministic key selector; exceptions fail the whole export. */
        std::function<bool(std::string_view)> include_key;
        /** Optional cancellation probe; true aborts without returning partial records. */
        std::function<bool()> is_cancelled;
    };

    /**
     * @brief Move-only reader bound to one RocksDB sequence and HLC watermark.
     * @note The reader retains the RocksDB snapshot and wrapper until destroyed.
     *       It is process-local and cannot resume after restart.
     */
    class SnapshotReader {
    public:
        SnapshotReader(SnapshotReader&&) noexcept = default;
        SnapshotReader& operator=(SnapshotReader&& other) noexcept {
            if (this != &other) {
                snapshot_ = std::move(other.snapshot_);
                db_ = std::move(other.db_);
                watermark_ = other.watermark_;
            }
            return *this;
        }
        SnapshotReader(const SnapshotReader&) = delete;
        SnapshotReader& operator=(const SnapshotReader&) = delete;

        /** @brief Return the exact source sequence captured by this reader. */
        [[nodiscard]] uint64_t sequenceNumber() const;

        /**
         * @brief Materialize selected latest logical records from this fixed snapshot.
         * @param options Required deterministic key predicate and resource/cancellation limits.
         * @return Bytewise-key-ordered unique records, including explicit tombstones.
         */
        [[nodiscard]] Result<SnapshotExport> exportRecords(
            const SnapshotExportOptions& options
        ) const;

        /**
         * @brief Select live MVCC records from one fixed RocksDB sequence.
         * @param prefix Logical-key prefix, which may be empty.
         * @param timestamp Maximum eligible HLC timestamp.
         * @param limit Maximum live records to return; must be nonzero.
         * @param max_key_scan_bytes Maximum accounted bytes for discovered
         *        keys, including one string object per collected key.
         * @param max_record_bytes Maximum accounted bytes for selected keys,
         *        values and record objects.
         * @param max_scanned_entries Maximum physical entries visited by key
         *        discovery and version scans, counting repeated visits.
         * @return First live records in bytewise key order, or an error on
         *         invalid input, exceeded bounds, iterator creation, or incomplete
         *         storage reads. No partial records are returned.
         * @note Tombstones and keys with no eligible version do not count
         *       toward the limit. Key-scan accounting covers the entire prefix,
         *       including keys after the selected limit. These bounds exclude
         *       allocator overhead and RocksDB's internal memory. The snapshot
         *       does not fence later commits. The entry limit does not impose
         *       a time limit on blocking storage I/O.
         */
        [[nodiscard]] Result<std::vector<SnapshotRecord>> selectVisiblePrefix(
            std::string_view prefix, HLCTimestamp timestamp, size_t limit,
            size_t max_key_scan_bytes = 64 * 1024 * 1024,
            size_t max_record_bytes = 64 * 1024 * 1024,
            size_t max_scanned_entries = 10 * 1000 * 1000
        ) const;

    private:
        friend class MVCCStore;
        SnapshotReader(std::shared_ptr<RocksDBWrapper> db,
                       RocksDBWrapper::SnapshotHandle snapshot,
                       HLCTimestamp watermark);

        std::shared_ptr<RocksDBWrapper> db_;
        RocksDBWrapper::SnapshotHandle snapshot_;
        HLCTimestamp watermark_;
    };

    /**
     * @brief Options for garbage collection.
     */
    struct GCOptions {
        /** Keep at least this many versions per key regardless of timestamp. */
        uint32_t min_versions_to_keep = 1;
    };

    /**
     * @brief Construct an MVCCStore backed by an existing RocksDBWrapper.
     *
     * @param db Shared ownership of the underlying RocksDB instance.
     *           Must already be open.
     * @param clock Shared ownership of the HLC clock.  If null, a new
     *              HybridLogicalClock is created internally.
     */
    explicit MVCCStore(
        std::shared_ptr<RocksDBWrapper> db,
        std::shared_ptr<HybridLogicalClock> clock = nullptr
    );

    // ─── Write ────────────────────────────────────────────────────────────────

    /**
     * @brief Write a new version of @p key with an auto-generated HLC timestamp.
     *
     * @param key Logical key to version.
     * @param value Value bytes; empty represents a tombstone.
     * @return The HLC timestamp assigned to this version.
     * @throws std::runtime_error if the underlying write fails. The HLC may
     *         still advance; no success timestamp is returned.
     */
    HLCTimestamp put(std::string_view key, const std::vector<uint8_t>& value);

    /**
     * @brief Write a new version and preserve the exact storage failure.
     * @return Assigned timestamp only after persistence is confirmed.
     * @note The HLC advances before staging; a failure does not publish a
     *       success timestamp.
     */
    [[nodiscard]] Result<HLCTimestamp> putChecked(
        std::string_view key, const std::vector<uint8_t>& value);

    /**
     * @brief Write a versioned history entry for @p key within an existing transaction.
     *
     * Both the live-key write and this call share @p txn so they commit
     * atomically.  The HLC clock is advanced and the timestamp is returned.
     *
     * @param txn   Active RocksDB transaction.
     * @param key   The base (live) key whose value is being recorded.
     * @param value The value bytes to store in the history entry.
     * @return The HLC timestamp assigned to this history entry.
     * @throws std::runtime_error if staging fails, including an inactive
     *         transaction. The caller must roll back any earlier staged writes.
     */
    HLCTimestamp putInTxn(
        RocksDBWrapper::TransactionWrapper& txn,
        std::string_view key,
        const std::vector<uint8_t>& value
    );

    /**
     * @brief Write a tombstone history entry for @p key within an existing transaction.
     *
     * Records a deletion event in the history keyspace (op = "del").
     *
     * @param txn  Active RocksDB transaction.
     * @param key  The base (live) key that was deleted.
     * @return The HLC timestamp assigned to this tombstone entry.
     * @throws std::runtime_error if staging fails, including an inactive
     *         transaction. The caller must roll back any earlier staged writes.
     */
    HLCTimestamp delInTxn(
        RocksDBWrapper::TransactionWrapper& txn,
        std::string_view key
    );

    /**
     * @brief Stage an explicitly timestamped, identity-bearing version.
     *
     * Uses a reserved v2 namespace and does not reinterpret or read legacy
     * MVCC keys. A per-key/timestamp lock serializes contenders. A different
     * identity at the same logical key and timestamp, or a retry with a
     * different timestamp or value for an already-used logical key/identity
     * returns CONFLICT without staging this version. Empty values represent
     * tombstones, matching the existing MVCC convention.
     *
     * @param txn Active RocksDB transaction; caller controls commit/rollback.
     * @param key Non-empty logical key.
     * @param value Version payload; empty means tombstone.
     * @param timestamp Non-zero explicit HLC timestamp.
     * @param identity Non-empty coordinator and transaction IDs, each at most
     *        256 bytes; IDs are compared exactly and encoded unambiguously.
     * @return APPLIED when staged, ALREADY_PRESENT for an identical retry,
     *         or CONFLICT for an identity/payload collision.
     * @throws std::invalid_argument for empty keys, zero timestamps, or
     *         invalid identity fields.
     * @throws std::runtime_error for transaction, read, or staging failures.
     * @note The HLC clock advances before any storage staging and is not rolled
     *       back if the caller aborts. The version is visible only after the
     *       caller successfully commits @p txn.
     * @note On CONFLICT the transaction remains active and any earlier caller
     *       writes remain staged. The caller must roll back when the overall
     *       operation is rejected; exceptions during staging also require
     *       rollback before the transaction may be reused or committed.
     */
    [[nodiscard]] VersionWriteOutcome putVersionInTxn(
        RocksDBWrapper::TransactionWrapper& txn,
        std::string_view key,
        const std::vector<uint8_t>& value,
        HLCTimestamp timestamp,
        const VersionIdentity& identity
    );

    /**
     * @brief Read one identity-bearing v2 version through an active transaction.
     * @param txn Active RocksDB transaction providing the read boundary.
     * @param key Non-empty logical key.
     * @param timestamp Non-zero HLC timestamp.
     * @param identity Exact stable source identity used when writing the version.
     * @return Stored payload, including an empty tombstone, or std::nullopt if
     *         no version exists for this identity.
     * @throws std::invalid_argument for invalid key, timestamp, or identity.
     * @throws std::runtime_error if the transaction or storage read fails.
     * @note This reads only the reserved v2 namespace; it does not dual-read
     *       legacy MVCC keys and does not provide secondary-index snapshot parity.
     */
    [[nodiscard]] std::optional<std::vector<uint8_t>> getVersionInTxn(
        RocksDBWrapper::TransactionWrapper& txn,
        std::string_view key,
        HLCTimestamp timestamp,
        const VersionIdentity& identity
    ) const;

    /**
     * @brief Write a new version of @p key with an explicit timestamp.
     *
     * Useful when the caller already holds a commit timestamp, e.g. from
     * a DistributedTimeCoordinator.  The clock is updated to stay ≥ ts.
     *
     * @param key Logical key to version.
     * @param value Value bytes; empty represents a tombstone.
     * @param ts  Commit timestamp.  Must be strictly greater than any
     *            previously written version of the same key.
     * @throws std::runtime_error if the underlying write fails. The HLC may
     *         still advance.
     */
    void putWithTimestamp(
        std::string_view key,
        const std::vector<uint8_t>& value,
        HLCTimestamp ts
    );

    /**
     * @brief Persist an explicitly timestamped version with typed failure.
     * @return Success only after the RocksDB transaction commits.
     */
    [[nodiscard]] Result<void> putWithTimestampChecked(
        std::string_view key,
        const std::vector<uint8_t>& value,
        HLCTimestamp ts
    );

    // ─── Read ─────────────────────────────────────────────────────────────────

    /**
     * @brief Read the latest committed version of @p key.
     *
     * @param key Logical record key.
     * @return The live value, a successful empty optional for a missing key or
     *         tombstone, or the underlying typed storage error.
     * @note Reads from all stores sharing the database, including committed
     *       transaction writes. This is a live read, not a fenced snapshot.
     */
    [[nodiscard]] Result<std::optional<std::vector<uint8_t>>> getLatest(
        std::string_view key);

    /**
     * @brief Read the most-recent version of @p key committed at or before @p ts.
     *
     * This is a timestamp-filtered live read, not a multi-key storage snapshot.
     * A later commit with a timestamp at or before @p ts can change the result.
     *
     * @param key  The logical record key.
     * @param ts   The read timestamp (snapshot point).
     * @return Stored bytes (including an empty stored tombstone value), a
     *         successful empty optional if no version exists, or a typed
     *         storage error. Backend failures never become absence.
     */
    [[nodiscard]] Result<std::optional<std::vector<uint8_t>>> getAtTimestamp(
        std::string_view key,
        HLCTimestamp ts
    );

    /**
     * @brief Return the version of @p key visible at @p ts together with its
     *        commit timestamp.
     *
     * Unlike getAtTimestamp() this also reports the exact version timestamp,
     * which snapshot fingerprints (training-data provenance) bind to.  A
     * tombstone is returned as an entry with an empty value.
     *
     * @return The newest version with `timestamp <= ts`, std::nullopt if
     *         none exists, or a storage error if the scan fails.
     */
    [[nodiscard]] Result<std::optional<VersionEntry>> getVersionAtTimestamp(
        std::string_view key,
        HLCTimestamp ts
    );

    // ─── Version history ──────────────────────────────────────────────────────

    /**
     * @brief Enumerate all stored versions of @p key, oldest first.
     *
     * @param key      The logical record key.
     * @param callback Called once per version in ascending timestamp order.
     *                 Return @c false to stop iteration early.
     * @throws StorageReadException carrying the typed storage error if the
     *         storage scan fails. Callback effects from versions already
     *         delivered are not rolled back.
     */
    void scanVersions(
        std::string_view key,
        std::function<bool(const VersionEntry&)> callback
    );

    // ─── Garbage collection ───────────────────────────────────────────────────

    /**
     * @brief Remove all versions of @p key that are strictly older than @p min_ts.
     *
     * Versions at or after @p min_ts are kept.  The most-recent version is
     * always retained regardless of @p opts.min_versions_to_keep.  If a
     * snapshot pin registry is attached, versions visible at a pinned
     * timestamp are retained as well (see selectGcVictims()).
     *
     * @param key     The logical record key.
     * @param min_ts  All versions with timestamp < min_ts may be deleted.
     * @param opts    GC tuning options (e.g., always keep N recent versions).
     * @return Number of version entries deleted.
     * @throws std::runtime_error on a scan or delete error. No deletion occurs
     *         after an incomplete scan; earlier successful deletes can remain
     *         if a later delete fails.
     */
    uint64_t gcVersionsBefore(
        std::string_view key,
        HLCTimestamp min_ts,
        GCOptions opts
    );

    /** @overload Uses default GCOptions (min_versions_to_keep = 1). */
    uint64_t gcVersionsBefore(std::string_view key, HLCTimestamp min_ts) {
        return gcVersionsBefore(key, min_ts, GCOptions{});
    }

    /**
     * @brief Run GC across all keys in the store.
     *
     * Iterates the entire keyspace and applies @p min_ts + @p opts to every
     * versioned key.  This is an O(N) scan – prefer per-key GC in hot paths.
     *
     * @return Total number of version entries deleted.
     * @throws std::runtime_error on a scan or delete error. Deletions already
     *         completed for earlier keys are not rolled back.
     */
    uint64_t gcAllBefore(HLCTimestamp min_ts, GCOptions opts);

    /** @overload Uses default GCOptions. */
    uint64_t gcAllBefore(HLCTimestamp min_ts) {
        return gcAllBefore(min_ts, GCOptions{});
    }

    /**
     * @brief Enumerate every distinct base key that has at least one versioned
     *        entry in the store.
     *
     * Performs a single O(N) full scan.  The callback receives each unique
     * base key exactly once.  Return @c false from the callback to stop
     * iteration early.
     *
     * Intended for use by MVCCChainPruner::pruneAll() so that the pruner can
     * migrate-then-delete per-key without duplicating the key-discovery logic.
     * @param callback Called once per discovered key after a complete scan.
     * @throws std::runtime_error on storage error; no keys are delivered.
     */
    void scanBaseKeys(std::function<bool(std::string_view base_key)> callback);

    /**
     * @brief Enumerate every distinct base key starting with @p prefix that has
     *        at least one versioned entry, in ascending bytewise order.
     *
     * Uses a RocksDB prefix scan instead of a full keyspace scan. Callbacks
     * run only after successful enumeration. Return @c false to stop delivery.
     * @return Success, or the storage error without delivering partial keys.
     * @throws Callback and allocation exceptions propagate.
     */
    [[nodiscard]] Result<void> scanBaseKeysWithPrefix(
        std::string_view prefix, std::function<bool(std::string_view base_key)> callback);

    /**
     * @brief Materialize a bounded, point-in-time logical MVCC export.
     * @param options Required key predicate plus record, byte and cancellation limits.
     * @return Ordered unique PUT/DELETE records bound to one RocksDB sequence and HLC watermark.
     * @note All enumeration and version selection use one RocksDB snapshot.
     *       The returned memory object is not restart-durable; after source
     *       restart a caller must create a fresh migration assignment.
     * @note This API does not fence writers or authorize ownership cutover.
     */
    [[nodiscard]] Result<SnapshotExport> exportSnapshot(
        const SnapshotExportOptions& options
    );

    /**
     * @brief Capture a reusable process-local RocksDB/HLC snapshot reader.
     * @return Reader, or an error if the database snapshot cannot be acquired.
     * @note Commits after this call remain invisible even if their HLC was
     *       allocated before the captured watermark.
     */
    [[nodiscard]] Result<SnapshotReader> beginSnapshot() const;

    // ─── Snapshot pins (GC retention) ────────────────────────────────────────

    /**
     * @brief Bind the registry consulted by this store's GC paths.
     * @param pins Shared registry, or nullptr to explicitly bind no registry.
     * @throws std::logic_error if @p pins differs from the registry fixed by
     *         the first binding or observation.
     * @note Bind before exposing any store on this RocksDB wrapper to readers
     *       or GC. The first binding or observation fixes the registry for
     *       the wrapper's lifetime; rebinding the same pointer is harmless.
     *       All such stores share the binding. Thread-safe.
     */
    void setSnapshotPinRegistry(std::shared_ptr<MVCCSnapshotPinRegistry> pins);

    /**
     * @brief Observe and permanently fix this store's pin registry.
     * @return Shared registry, or nullptr if none was bound.
     * @throws std::logic_error if the previously bound registry expired.
     * @note Thread-safe. Stores using the same wrapper share this binding.
     *       GC paths that bypass these stores must use the same registry.
     */
    std::shared_ptr<MVCCSnapshotPinRegistry> snapshotPinRegistry() const;

    /**
     * @brief Pure GC victim selection shared by all GC paths.
     *
     * Given the version timestamps of one key in ascending order, returns the
     * ascending indices of versions that may be deleted: index
     * `i < size - min_keep`, `ts[i] < min_ts`, and `ts[i]` is not the version
     * visible at any timestamp in @p pinned (the newest `ts[j] <= P`).
     * Without pins the result equals the historical behaviour (the oldest
     * versions below the watermark, bounded by @p min_keep).
     *
     * @param ascending_ts Version timestamps, strictly ascending.
     * @param min_ts       GC watermark (exclusive).
     * @param min_keep     Minimum number of newest versions to retain (≥1 enforced).
     * @param pinned       Pinned snapshot timestamps (any order).
     */
    static std::vector<size_t> selectGcVictims(
        const std::vector<HLCTimestamp>& ascending_ts,
        HLCTimestamp min_ts,
        uint32_t min_keep,
        const std::vector<HLCTimestamp>& pinned);

    /**
     * @brief Delete specific versions of @p key, re-checking snapshot pins.
     *
     * Acquires the registry's GC guard before checking pins and holds it until
     * deletion completes. Do not call while already holding that guard.
     * Versions protected by a pin and the newest version are skipped.
     * @param key Logical base key.
     * @param timestamps Candidate version timestamps; empty is a no-op.
     * @return Number of versions actually deleted.
     * @throws std::runtime_error on a scan or delete error. A failed scan
     *         deletes nothing; earlier successful deletes may remain on error.
     * @note Callers performing a multi-step selection or archive need their
     *       own coordinated operation; this method protects deletion only.
     */
    uint64_t deleteVersions(std::string_view key,
                            const std::vector<HLCTimestamp>& timestamps);

    // ─── Clock access ─────────────────────────────────────────────────────────

    /** Return the current HLC timestamp without advancing it. */
    HLCTimestamp currentTimestamp() const;

    /** Advance the HLC after receiving a remote timestamp. */
    HLCTimestamp updateClock(HLCTimestamp received);

    // ─── Key encoding helpers (public for testing) ────────────────────────────

    /**
     * @brief Build the versioned storage key for @p base_key at @p ts.
     *
     * Format: `<base_key>'\\0'<8-byte-big-endian-ts>`
     */
    static std::string encodeVersionedKey(std::string_view base_key, HLCTimestamp ts);

    /**
     * @brief Build the prefix used to scan all versions of @p base_key.
     *
     * Format: `<base_key>'\\0'`
     */
    static std::string encodeVersionPrefix(std::string_view base_key);

    /**
     * @brief Extract the timestamp from a versioned key produced by encodeVersionedKey().
     *
     * The timestamp occupies the last 8 bytes of a versioned key.  This function
     * uses a fixed-width offset from the end of the key rather than searching for
     * the '\\0' separator, because the 8-byte big-endian timestamp can itself
     * contain '\\0' bytes.
     *
     * @return The decoded HLCTimestamp, or a zero-valued timestamp if @p key
     *         is shorter than 9 bytes (and therefore cannot be a valid versioned key).
     */
    static HLCTimestamp decodeTimestamp(std::string_view versioned_key);

private:
    friend class MVCCChainPruner;
    // The pruner holds the registry's GC guard throughout its full operation.
    uint64_t deleteVersionsGuarded(std::string_view key,
                                   const std::vector<HLCTimestamp>& timestamps);

    std::shared_ptr<RocksDBWrapper>     db_;
    std::shared_ptr<HybridLogicalClock> clock_;

    mutable std::shared_ptr<MVCCSnapshotPinRegistry> pins_;
};

} // namespace themis
