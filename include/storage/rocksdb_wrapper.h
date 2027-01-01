/**
 * @file rocksdb_wrapper.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include <functional>
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <condition_variable>
#include <string>
#include <unordered_map>
#include "utils/expected.h"
#include "storage/nvme_manager.h"

// RocksDB forward declarations
// Note: rocksdb/iterator.h is included for full Iterator definition needed by std::unique_ptr.
#if defined(THEMIS_ROCKSDB_AVAILABLE)
#define THEMIS_ROCKSDB_HEADERS_AVAILABLE 1
#elif defined(__has_include)
#if __has_include(<rocksdb/iterator.h>)
#define THEMIS_ROCKSDB_HEADERS_AVAILABLE 1
#else
#define THEMIS_ROCKSDB_HEADERS_AVAILABLE 0
#endif
#else
#define THEMIS_ROCKSDB_HEADERS_AVAILABLE 0
#endif

#if THEMIS_ROCKSDB_HEADERS_AVAILABLE
#include <rocksdb/iterator.h>
#endif

namespace rocksdb {
#if THEMIS_ROCKSDB_HEADERS_AVAILABLE
    class TransactionDB;
    class Transaction;
    class WriteBatch;
    class WriteBatchWithIndex;
    struct Options;
    struct ReadOptions;
    struct WriteOptions;
    struct TransactionDBOptions;
    struct TransactionOptions;
    class Snapshot;
    class DB;
    class Env;
    class ColumnFamilyHandle;
    class EventListener;
#else
    // Stub declarations when RocksDB is not available
    /** @brief Stub declarations when RocksDB is not available. */
    class TransactionDB {};
    /** @brief Transaction object. */
    class Transaction {};
    /** @brief Write batch. */
    class WriteBatch {};
    /** @brief Write batch with index structure. */
    class WriteBatchWithIndex {};
    struct Options {};
    struct ReadOptions {};
    struct WriteOptions {};
    struct TransactionDBOptions {};
    struct TransactionOptions {};
    /** @brief Snapshot. */
    class Snapshot {};
    /** @brief Db. */
    class DB {};
    /** @brief Environment. */
    class Env {};
    /** @brief Column family handle. */
    class ColumnFamilyHandle {};
    /** @brief Event event listener. */
    class EventListener {};
    // Iterator stub - needs to be a real class for unique_ptr to work
    /** @brief Iterator stub - needs to be a real class for unique_ptr to work. */
    class Iterator {};
#endif
}

namespace themis {

class BaseEntity;
class RocksDBDatabaseLock;
class SecondaryIndexMetadataCache;
class SecondaryIndexManager;
class MVCCStore;
class MVCCSnapshotPinRegistry;
class PITRManager;
namespace graph_migration {
struct StageOptions;
struct StageResult;
StageResult stage(const StageOptions& options);
}

/**
 * @brief High-level wrapper around RocksDB TransactionDB for MVCC support.
 *
 * Manages LSM-tree configuration, WAL, transactions, blob storage, and
 * iterator safety. The wrapper is read-safe and write-safe under its internal
 * locking discipline, but it must not be copied and should only be moved while
 * no concurrent operations are active.
 *
 * @warning Move construction and move assignment are only safe during
 *          initialization or teardown, not while other threads, MVCC stores,
 *          or pin registries are using the wrapper.
 */
class VectorIndexManager;

class RocksDBWrapper {
    class OperationGuard;
    class ScopedVectorWriteGuard;
    struct ScopedVectorWriteCapability;

public:
    /**
     * Checkpoint restore phases used for fail-closed diagnostics.
     *
     * On failure, `phase` identifies the operation that did not complete.
     * `Complete` is used only when the restored database has been reopened
     * successfully and the restore transaction is committed.
     */
    enum class CheckpointRestorePhase {
        Preflight,
        Staging,
        Validation,
        Lifecycle,
        Publication,
        Reopen,
        Rollback,
        Cleanup,
        Complete
    };

    struct CheckpointRestoreResult {
        bool ok = false;
        CheckpointRestorePhase phase = CheckpointRestorePhase::Preflight;
        std::string message;

        explicit operator bool() const noexcept { return ok; }
    };

    /**
     * Effective durability of a successful local write.
     *
     * AsyncWal only means that the process writes the RocksDB WAL; it does
     * not claim power-loss durability for an individual acknowledged commit.
     */
    enum class LocalWriteDurability {
        WalDisabled,
        AsyncWal,
        SynchronousWal
    };

    /**
     * Explicit completion classification for local commits.
     *
     * DurabilityUnconfirmed is deliberately distinct from a normal failed
     * conflict: after a synchronous write reports an I/O error, RocksDB may
     * have accepted the write without confirming the requested sync.
     */
    enum class CommitOutcome {
        Committed,
        Failed,
        RetryableConflict,
        DurabilityUnconfirmed,
        UnsupportedDurability
    };

    struct Config {
        std::string db_path = "./data/rocksdb";
        // Optional separates
        std::string wal_dir; // wenn leer -> Standard unter db_path
        struct DbPath { std::string path; uint64_t target_size_bytes; };
        std::vector<DbPath> db_paths; // für SSTables auf mehreren NVMe-Mounts

        /**
         * @brief Request read-only access (unsupported by this TransactionDB wrapper).
         * @details When true, open() logs an error and returns false before closing
         * an existing DB or accessing its paths. This flag is not a general
         * filesystem write guard; do not invoke mutating maintenance methods.
         * Optional NVMe detection during construction may create a temporary file.
         */
        bool read_only = false;

        // Write-Amplification Optimization (v1.5.0+):
        // Larger memtables reduce write-amplification by reducing flush frequency
        // 512MB memtable → ~50% fewer L0 files → ~30-40% less write-amp
        // Trade-off: Higher memory usage, longer recovery time
        size_t memtable_size_mb = 512;
        size_t block_cache_size_mb = 1024;
        int block_cache_shard_bits = -1;  // -1 = auto, 4 = 16 shards, 6 = 64 shards (better for 8+ threads)
        bool cache_index_and_filter_blocks = true;
        bool pin_l0_filter_and_index_blocks_in_cache = true;
        bool partition_filters = true;
        double high_pri_pool_ratio = 0.5; // Anteil für Index/Filter im Cache
        int bloom_bits_per_key = 10;
        // Canonical WAL switch for wrapper-managed writes.
        bool enable_wal = true;
        bool enable_blobdb = true;
        bool enable_statistics = true;          // allow disabling stats in microbenchmarks
        size_t blob_size_threshold = 4096;  // Files > 4KB go to BlobDB
        int max_background_jobs = 4;

        // Phase 2H: Granular background thread control for high parallelism
        int max_background_compactions = -1;  // -1 = use max_background_jobs (auto)
        int max_background_flushes = -1;      // -1 = use max_background_jobs (auto)
        int max_subcompactions = 1;           // Parallel sub-compactions per compaction
        int background_threads_high = 2;      // Flush thread pool size
        int background_threads_low = 2;       // Compaction thread pool size
        bool enable_high_parallel_tuning = false;  // Hybrid flag: apply Phase 2H presets automatically
        int high_parallel_thread_threshold = 16;   // Turn on tuning at/above this concurrency

        // Compaction
        bool use_universal_compaction = false;
        bool dynamic_level_bytes = true;
        uint64_t target_file_size_base_mb = 64;
        uint64_t max_bytes_for_level_base_mb = 256;

        // Write buffer tuning (Write-Amplification Optimization v1.5.0+)
        // More write buffers allow writes to continue while flushing
        // 6 buffers = optimal for high-throughput OLTP (PERFORMANCE_TIPS.md)
        int max_write_buffer_number = 6;
        int min_write_buffer_number_to_merge = 1;
        // Total write buffer across all CFs: 2GB default for write-heavy workloads
        // Limits total memory used by all memtables (prevents OOM on many CFs)
        size_t db_write_buffer_size_mb = 2048;  // 2GB total (was 0/unlimited)

        // Phase 2H: Level0 file control to prevent write stalls
        int level0_file_num_compaction_trigger = 4;  // Start L0->L1 compaction
        int level0_slowdown_writes_trigger = 20;     // Slow down writes
        int level0_stop_writes_trigger = 36;         // Stop writes completely

        bool allow_concurrent_memtable_write = true;   // v1.3.0: Allow parallel writes to different memtables
        bool enable_pipelined_write = false;           // v1.3.0: Disabled for TransactionDB - pipelined_writes incompatible with concurrent prepares
        bool allow_unordered_write = false;            // Allow unordered writes (better concurrency)
        bool disable_wal_for_benchmark = false;        // WriteOptions::disableWAL for benchmark mode (NO fsync on writes!)

        // I/O
        bool use_direct_reads = false;
        bool use_direct_io_for_flush_and_compaction = false;

        // v1.6.0 NVMe Optimizations
        // Enable NVMe-specific I/O features via NVMeManager.  When enabled,
        // RocksDBWrapper constructs an NVMeManager, calls initialize(), and
        // applies its recommended Direct I/O flags and background-thread counts.
        // All sub-features (io_uring, ZNS, multi-queue) are controlled via the
        // nvme_enable_* and nvme_* fields below.
        bool enable_nvme_optimizations = false;
        // Block-device path forwarded to NVMeManager for capability detection
        // (e.g. "/dev/nvme0n1").  Leave empty to skip sysfs probing.
        std::string nvme_device_path;
        // io_uring queue depth (entries per ring); ignored when enable_nvme_optimizations=false.
        uint32_t nvme_io_uring_queue_depth = 128;
        // Enable io_uring Linux async I/O (requires THEMIS_ENABLE_IO_URING and Linux ≥ 5.1).
        bool nvme_enable_io_uring = false;
        // Enable ZNS zone-namespace placement (requires a ZNS NVMe device).
        bool nvme_enable_zns = false;

        // v1.3.0 Phase 2: Async I/O with Prefetching (Enhanced v1.5.0)
        // Async I/O improves scan performance by 2-5x through prefetching
        // Enable for workloads with sequential scans, range queries
        bool enable_async_io = true;                     // Enable async I/O by default
        size_t async_io_readahead_size_mb = 128;        // Increased from 64MB for better throughput
        int async_io_multiget_batch_size = 100;         // MultiGet batch size
        int async_io_num_threads = 4;                   // Async I/O thread pool size

        // v1.4.1: CPU-level Prefetch Hints for Random Access Performance
        // Software prefetch hints to improve cache hit rates for random access patterns
        // Based on research: Chen, T-F., Baer, J-L. (1995) "Effective Hardware-Based Data Prefetching for
        // High-Performance Processors", IEEE Transactions on Computers, vol. 44, no. 5, pp. 609-623.
        // DOI: 10.1109/12.381947
        bool enable_cpu_prefetch = true;                // Enable CPU prefetch hints
        size_t prefetch_distance = 2;                   // Items to prefetch ahead (1-8, default: 2)
        size_t prefetch_min_batch_size = 4;             // Minimum batch size to enable prefetch

        // Compression (best-effort; depends on RocksDB build)
        // Values: "none", "lz4", "zstd", "snappy", "zlib", "bzip2", "lz4hc"
        std::string compression_default = "none";
        std::string compression_bottommost = "none";
        // Deprecated diagnostic input retained for source compatibility. This
        // does not override enable_wal or any effective RocksDB write option.
        bool wal_enabled = true;
        bool create_if_missing = true;   // respected in options configuration

        // v1.1.0: TTL (Time-To-Live) support
        bool enable_ttl = false;         // Enable TTL for automatic data expiration
        int32_t ttl_seconds = 0;         // TTL in seconds (0 = disabled)

        // TransactionDB write policy (performance tuning)
        enum class WritePolicy {
            WriteCommitted,
            WritePrepared,
            WriteUnprepared
        };
        WritePolicy write_policy = WritePolicy::WriteCommitted;  // Conservative default: commit/rollback behavior is verified under sync faults
        bool two_write_queues = true;           // Enable dual write queues (prepare/commit) - reduces lock contention
        uint64_t wp_commit_cache_bits = 23;     // 2^23 ~= 8M commit cache entries

        // Data Integrity & Robustness (v1.4.1+)
        // Based on research: Bairavasundaram et al. (2008), Bonwick et al. (2010)
        // See docs/DATABASE_FILE_ROBUSTNESS.md for details
        bool paranoid_checks = true;                // Verify all data on read (catches corruption early)
        bool verify_checksums_on_read = true;       // Verify block checksums on every read
        bool verify_checksums_in_compaction = true; // Background verification during compaction
        bool force_sync_on_write = false;           // Force fsync on every write (max durability, ~30% overhead)
        bool disable_mmap_reads = true;             // Prevent mmap from hiding I/O errors
        bool disable_mmap_writes = true;            // Prevent mmap write errors

        // WAL periodic background flush (v1.9+)
        // When > 0, RocksDB calls fdatasync on the WAL every wal_bytes_per_sync bytes
        // (in the background write thread), providing a durability window without the
        // per-write fsync overhead of force_sync_on_write.
        // Recommended value: 1 MiB (1048576) for balanced durability/throughput.
        // 0 = disabled (OS decides when to flush; default for backward compat).
        uint64_t wal_bytes_per_sync = 0;

        // Checksum algorithm (v1.4.1+)
        enum class ChecksumType {
            CRC32,      // Standard, compatible
            XXH3        // Fastest (3x faster than CRC32, recommended)
        };
        ChecksumType checksum_type = ChecksumType::XXH3;

        // Optional built-in RocksDB MergeOperator presets.
        // Use SequenceU64Increment for CDC Changefeed sequence persistence
        // when components call DB::Merge on an uint64 LE counter key.
        enum class MergeOperatorPreset {
            None,
            SequenceU64Increment
        };
        MergeOperatorPreset merge_operator_preset =
            MergeOperatorPreset::None;

        // v2.0.0: Streaming blob write path (PERF-D5)
        // Blobs >= blob_streaming_threshold_bytes are split into 128KB chunks and
        // written in parallel using a WriteBatch (bypasses per-write transaction
        // overhead) and a compact thread pool for encoding.  The manifest key +
        // all chunk keys are committed atomically in one WriteBatch.Write().
        // putBlob() / getBlob() expose the streaming API; putBlob() falls back to
        // put() for small values so callers need no size checks.
        bool enable_blob_streaming = true;
        // Minimum blob size that triggers the chunked streaming path (bytes).
        // Blobs smaller than this threshold are stored via the regular put() path.
        size_t blob_streaming_threshold_bytes = 65536;  // 64 KB
        // Size of each chunk when splitting a large blob (bytes).
        size_t blob_chunk_size_bytes = 131072;           // 128 KB
        // Number of threads used for parallel chunk encoding.
        // Each thread encodes (and optionally compresses) one chunk concurrently.
        int blob_streaming_threads = 4;

        /**
         * @brief Optional RocksDB environment for database file I/O.
         * @note This pointer is borrowed. When non-null, the environment must
         *       outlive this wrapper and every RocksDB handle it creates.
         *       Null uses RocksDB's default environment.
         */
        rocksdb::Env* env = nullptr;
        /// Optional synchronous callback invoked for each prefix-scan iteration.
        /// Intended for deterministic iterator/fault-injection tests and diagnostics.
        std::function<void(std::string_view)> scan_iteration_hook;
    };

    explicit RocksDBWrapper(const Config& config);
    ~RocksDBWrapper();

    // Disable copy, allow move
    RocksDBWrapper(const RocksDBWrapper&) = delete;
    RocksDBWrapper& operator=(const RocksDBWrapper&) = delete;
    RocksDBWrapper(RocksDBWrapper&&) noexcept;
    RocksDBWrapper& operator=(RocksDBWrapper&&) noexcept;

    using ScanCallback =
        std::function<bool(std::string_view key, std::string_view value)>;

    /// @brief Serialize and perform an open or reopen transition.
    /// @return true on success; false for unsupported read_only, an active
    ///         scoped-vector lease, or another open failure.
    /// @note Reopen closes the existing instance first and waits for guarded
    ///       operations and transactions to drain. A failed open leaves the
    ///       wrapper unavailable. Retry by calling open() again after fixing
    ///       the reported cause.
    bool open();

    /// @brief Close with a quiescence barrier.
    /// @return Success after the database is closed, or an error when a
    ///         scoped-vector lease prevents invalidation.
    /// @note open(), close(), and restore transitions are serialized. Closing
    ///       rejects new guarded operations and waits without a timeout for
    ///       admitted operations and transactions to finish. Close is refused
    ///       while a scoped-vector lease is active, preserving its ownership
    ///       of the namespace and database handle. A rejected close leaves
    ///       the database open; the caller may retry after releasing the lease.
    [[nodiscard]] Result<void> close();

    /// Check if database is open
    bool isOpen() const;

    /**
     * @brief Require production mutations to enter through the canonical entity WAL transaction boundary.
     * @param required When true, direct put/delete/blob/batch commits and
     *        capability batch writers fail closed. Existing manager, receiver
     *        and outbox transaction wrappers remain available.
     * @note This process-local admission policy is enabled only after startup
     *       proves durable WAL and replica readiness.
     */
    void requireCanonicalEntityWAL() noexcept {
        canonical_entity_wal_required_.store(
            true, std::memory_order_release);
    }

    [[nodiscard]] bool canonicalEntityWALRequired() const noexcept {
        return canonical_entity_wal_required_.load(
            std::memory_order_acquire);
    }

    /// @brief Register a RocksDB event listener.
    /// @param listener Listener that will receive compaction/flush/deletion events.
    void addEventListener(std::shared_ptr<rocksdb::EventListener> listener);

    // ===== CRUD Operations =====

    /** A successful optional read: engaged for Found, disengaged for NotFound. */
    using ReadValue = std::optional<std::vector<uint8_t>>;
    /** Checked single-key read outcome. */
    using ReadResult = Result<ReadValue>;
    /** One checked result per MultiGet input position. */
    using MultiReadValues = std::vector<ReadResult>;
    /** Checked MultiGet outcome; outer errors prevent any per-key reads. */
    using MultiReadResult = Result<MultiReadValues>;

    /**
     * @brief Read one committed value without conflating absence and failure.
     * @param key Exact binary-safe lookup key; empty keys are passed to RocksDB.
     * @return Success with an engaged optional containing the bytes (Found),
     *         success with an empty optional (NotFound), or a typed error for
     *         closed/closing storage, timeout/cancellation, I/O, corruption,
     *         invalid state, or another backend failure.
     * @note Close waits for a read admitted before it begins. The wait has no
     *       caller timeout. The wrapper must outlive the call. This is one
     *       point read and does not establish a snapshot across other calls.
     */
    [[nodiscard]] ReadResult get(std::string_view key);

    /**
     * @brief Read one committed value as a string.
     * @param key Exact binary-safe lookup key.
     * @return Engaged string for Found, empty optional for NotFound, or the
     *         same typed failures as get().
     */
    [[nodiscard]] Result<std::optional<std::string>> getString(std::string_view key);

    /// @brief Store a key-value pair.
    /// @param key Lookup key.
    /// @param value Value bytes.
    /// @return true on success.
    bool put(std::string_view key, const std::vector<uint8_t>& value);
    /**
     * @brief Store bytes and return the exact typed failure.
     * @return Success only after the transaction commits; otherwise the
     *         lifecycle, staging, backend, or durability error.
     */
    [[nodiscard]] Result<void> putChecked(
        std::string_view key, const std::vector<uint8_t>& value);
    /// @brief Store bytes and expose the confirmed local completion outcome.
    [[nodiscard]] CommitOutcome putWithOutcome(
        std::string_view key, const std::vector<uint8_t>& value);

    /// @brief Store a string value.
    /// @param key Lookup key.
    /// @param value String value.
    /// @return true on success.
    bool put(std::string_view key, std::string_view value);
    /** @copydoc putChecked(std::string_view,const std::vector<uint8_t>&) */
    [[nodiscard]] Result<void> putChecked(
        std::string_view key, std::string_view value);
    /// @brief Store a string and expose the confirmed local completion outcome.
    [[nodiscard]] CommitOutcome putWithOutcome(
        std::string_view key, std::string_view value);

    /// @brief Delete a key.
    /// @param key Lookup key.
    /// @return true if at least one entry was removed.
    bool del(std::string_view key);
    /**
     * @brief Delete a key and return the exact typed failure.
     * @return Success only after the delete transaction commits.
     */
    [[nodiscard]] Result<void> delChecked(std::string_view key);
    /// @brief Delete a key and expose the confirmed local completion outcome.
    [[nodiscard]] CommitOutcome delWithOutcome(std::string_view key);

    /// @brief Struct for a key-value pair used in batch writes.
    struct KeyValuePair {
        std::string key = {};
        std::vector<uint8_t> value;
    };

    /// @brief Write multiple key-value pairs atomically.
    /// @param pairs Key-value pairs to write.
    /// @return true if all writes were committed successfully.
    bool putBatch(const std::vector<KeyValuePair>& pairs);
    /// @brief Atomically store pairs with an explicit local completion outcome.
    [[nodiscard]] CommitOutcome putBatchWithOutcome(
        const std::vector<KeyValuePair>& pairs);

    /**
     * @brief Effective durability used by ordinary wrapper-managed writes.
     * @note This reports runtime write options, not merely configured intent.
     */
    [[nodiscard]] LocalWriteDurability localWriteDurability() const noexcept;

    // ===== Streaming Blob API (v2.0.0, PERF-D5) =====

    /// @brief Store a blob using the streaming write path.
    /// @param key Logical blob key.
    /// @param data Blob bytes.
    /// @return true on success.
    bool putBlob(std::string_view key, const std::vector<uint8_t>& data);

    /// @brief Read a blob previously stored by putBlob() or put().
    /// @param key Logical blob key.
    /// @return Blob bytes for Found, successful empty optional for NotFound, or
    ///         a typed storage/corruption error. Missing or malformed chunks
    ///         referenced by a valid manifest are corruption, not absence.
    /// @note Reads the manifest, chunks and regular-key fallback from one
    ///       transaction-aware snapshot under a close guard. This does not
    ///       validate or repair inconsistent blob layouts already in storage.
    [[nodiscard]] ReadResult getBlob(std::string_view key);

    /// @brief Delete a blob stored by putBlob() or put().
    /// @param key Logical blob key.
    /// @return true if at least one key was deleted.
    bool delBlob(std::string_view key);

    /**
     * @brief Read multiple transaction-aware keys with independent outcomes.
     * @param keys Input keys in caller order; duplicates are retained.
     * @return On success, exactly one Result per input position, including
     *         Found, NotFound, and per-key backend errors. An outer error is
     *         returned when the database is closed/closing or the batch cannot
     *         start. Empty input is a successful empty vector.
     * @note Close waits for an admitted MultiGet. No partial results are
     *       discarded: callers must inspect every element.
     */
    [[nodiscard]] MultiReadResult multiGet(
        const std::vector<std::string>& keys
    );

    // ===== Atomic Batch Operations =====

    /**
     * @brief Wrapper for atomic multi-key write batches.
     */
    class WriteBatchWrapper {
    public:
        explicit WriteBatchWrapper(RocksDBWrapper* db);
        ~WriteBatchWrapper();

        /// @brief Add a key-value pair to the batch.
        /// @param key Lookup key.
        /// @param value Value bytes.
        void put(std::string_view key, const std::vector<uint8_t>& value);
        /// @brief Stage a put and report admission or pre-commit failure.
        [[nodiscard]] bool putChecked(
            std::string_view key, const std::vector<uint8_t>& value);
        /// @brief Delete a key from the batch.
        /// @param key Lookup key.
        void del(std::string_view key);
        /// @brief Stage a delete and report admission or pre-commit failure.
        [[nodiscard]] bool delChecked(std::string_view key);

        /// @brief Commit the batch atomically.
        /// @return true on success.
        bool commit();
        /// @brief Commit and expose the explicit local completion outcome.
        [[nodiscard]] CommitOutcome commitWithOutcome();
        /// @brief Outcome of the most recent explicit or bool commit.
        [[nodiscard]] CommitOutcome getLastCommitOutcome() const noexcept {
            return last_commit_outcome_;
        }

        /// @brief Roll back the batch.
        void rollback();

    private:
        /// Commits while retaining a held secondary-index writer gate for
        /// post-commit metadata publication.
        [[nodiscard]] bool commitSecondaryIndexPublication();
        [[nodiscard]] CommitOutcome commitWithOutcomeInternal(
            bool release_secondary_index_write_lock);
        bool acquireSecondaryIndexWriteLock();
        void releaseSecondaryIndexWriteLock() noexcept;
        void rejectSecondaryIndexWrite() noexcept;

        WriteBatchWrapper(RocksDBWrapper* db, bool graph_writer);
        WriteBatchWrapper(RocksDBWrapper* db, const ScopedVectorWriteGuard& vector_writer);
        void putGraph(std::string_view key, const std::vector<uint8_t>& value);
        void delGraph(std::string_view key);

        RocksDBWrapper* db_;
        std::unique_ptr<rocksdb::WriteBatch> batch_;
        const ScopedVectorWriteGuard* scoped_vector_writer_ = nullptr;
        std::vector<std::string> mutation_keys_;
        // Last staged state for secondary-index read-your-writes checks.
        // nullopt means deleted; an engaged vector means the staged value.
        std::unordered_map<std::string, std::optional<std::vector<uint8_t>>> staged_values_;
        bool secondary_index_write_locked_ = false;
        bool graph_writer_ = false;
        bool rejected_secondary_index_write_ = false;
        bool rejected_graph_write_ = false;
        bool rejected_scoped_vector_write_ = false;
        bool rejected_staging_write_ = false;
        CommitOutcome last_commit_outcome_ = CommitOutcome::Failed;
        friend class RocksDBWrapper;
        friend class SecondaryIndexManager;
        friend class GraphIndexManager;
        friend class PropertyGraphManager;
        friend graph_migration::StageResult graph_migration::stage(
            const graph_migration::StageOptions& options);
    };

    /// @brief Create a new write batch wrapper.
    /// @return Batch wrapper instance.
    std::unique_ptr<WriteBatchWrapper> createWriteBatch();

    /**
     * @brief Wrapper for write batches that support indexed reads.
     */
    class WriteBatchWithIndexWrapper {
    public:
        explicit WriteBatchWithIndexWrapper(RocksDBWrapper* db, bool overwrite_key = true);
        ~WriteBatchWithIndexWrapper();

        /// @brief Add a key-value pair to the batch.
        /// @param key Lookup key.
        /// @param value Value bytes.
        void put(std::string_view key, const std::vector<uint8_t>& value);
        /// @brief Stage a put and report admission or pre-commit failure.
        [[nodiscard]] bool putChecked(
            std::string_view key, const std::vector<uint8_t>& value);
        /// @brief Delete a key from the batch.
        /// @param key Lookup key.
        void del(std::string_view key);
        /// @brief Stage a delete and report admission or pre-commit failure.
        [[nodiscard]] bool delChecked(std::string_view key);

        /// @brief Get from batch only.
        std::optional<std::vector<uint8_t>> getFromBatch(std::string_view key) const;

        /**
         * @brief Get from batch first, then database.
         * @param key Lookup key.
         * @return Engaged value for Found, empty optional for NotFound, or a
         *         typed storage error for unavailable backend or RocksDB failure.
         */
        [[nodiscard]] ReadResult getFromBatchAndDB(std::string_view key) const;

        /// @brief Commit the batch atomically.
        /// @return true on success.
        bool commit();
        /// @brief Commit and expose the explicit local completion outcome.
        [[nodiscard]] CommitOutcome commitWithOutcome();
        /// @brief Outcome of the most recent explicit or bool commit.
        [[nodiscard]] CommitOutcome getLastCommitOutcome() const noexcept {
            return last_commit_outcome_;
        }

        /// @brief Roll back the batch.
        void rollback();

    private:
        RocksDBWrapper* db_;
        std::unique_ptr<rocksdb::WriteBatchWithIndex> batch_;
        std::vector<std::string> mutation_keys_;
        bool rejected_graph_write_ = false;
        bool rejected_scoped_vector_write_ = false;
        bool rejected_staging_write_ = false;
        CommitOutcome last_commit_outcome_ = CommitOutcome::Failed;
        friend class RocksDBWrapper;
    };

    /// @brief Create a write batch with index.
    /// @param overwrite_key Allow overwriting existing keys.
    /// @return Batch-with-index wrapper instance.
    std::unique_ptr<WriteBatchWithIndexWrapper> createWriteBatchWithIndex(bool overwrite_key = true);

    // ===== MVCC Transaction Operations =====

    /// Isolation level for transactions (matches themis::IsolationLevel)
    enum class TransactionIsolationLevel {
        ReadCommitted,  // Read latest committed data (no snapshot overhead)
        Snapshot        // Snapshot isolation (repeatable reads, point-in-time consistency)
    };

    /**
     * @brief Wrapper for an MVCC transaction with configurable isolation level.
     */
    class TransactionWrapper {
    public:
        /// @brief Scan keys visible under this transaction's isolation model.
        [[nodiscard]] Result<void> scanPrefix(
            std::string_view prefix, ScanCallback callback);

        /// Transaction state enum for better lifecycle management
        enum class State {
            NotStarted,      // Never attempted to start (db_ was null)
            CreationFailed,  // BeginTransaction() failed or operation failed
            Active,          // Transaction is alive and can be used
            Rolledback,      // Transaction rolled back
            Committed,       // Transaction committed
            RollbackPending  // Rollback was not confirmed; only rollback retry is allowed
        };

        explicit TransactionWrapper(RocksDBWrapper* db, TransactionIsolationLevel isolation = TransactionIsolationLevel::ReadCommitted);
        /**
         * @brief Begin a transaction with an explicit synchronous WAL policy.
         * @param db Borrowed open database; it must outlive the transaction.
         * @param isolation Transaction isolation level.
         * @param synchronous_wal When true, enable the WAL and sync its commit
         *        independently of the database's default write options.
         * @note A failed transaction creation leaves the wrapper inactive.
         */
        TransactionWrapper(RocksDBWrapper* db, TransactionIsolationLevel isolation,
                           bool synchronous_wal);
        ~TransactionWrapper();

        /**
         * @brief Read with isolation-dependent visibility and checked status.
         * @param key Lookup key.
         * @return Engaged optional for Found, empty optional for NotFound, or a
         *         typed error for inactive/invalid transaction or backend read
         *         failure.
         * @note An active transaction retains a close guard until terminal.
         */
        [[nodiscard]] ReadResult get(std::string_view key);

        /**
         * @brief Read a transaction value with a hard materialization bound.
         * @param key Non-empty lookup key.
         * @param max_value_bytes Maximum bytes copied into the result; zero is invalid.
         * @return The value, an empty optional if absent, a resource-exhausted
         *         error if the stored or pending value is larger, or a storage
         *         error if the transaction is inactive or RocksDB cannot read.
         * @note RocksDB may access the backing value to determine its size, but
         *       this method does not copy an oversized value into an allocation
         *       owned by the result.
         */
        [[nodiscard]] Result<std::optional<std::vector<uint8_t>>> getChecked(
            std::string_view key, std::size_t max_value_bytes);

        /**
         * @brief Read multiple transaction values in one RocksDB MultiGet.
         * @param keys Keys in caller order.
         * @return One optional value per key. Any storage/read failure returns
         *         an error instead of a partial result.
         * @note Snapshot-isolated transactions use their established snapshot;
         *       read-committed transactions observe the latest committed values
         *       plus writes staged by this transaction.
         */
        [[nodiscard]] Result<
            std::vector<std::optional<std::vector<uint8_t>>>>
        multiGetChecked(const std::vector<std::string>& keys);

        /// @brief Acquire an exclusive write lock on a key.
        /// @param key Lookup key.
        /// @return true if the lock was acquired.
        bool getForUpdate(std::string_view key);

        /**
         * @brief Acquire an exclusive lock and return the current value atomically.
         * @param key Lookup key.
         * @return The locked value, an empty optional when absent, or an error
         *         when the transaction is inactive or lock acquisition fails.
         */
        [[nodiscard]] Result<std::optional<std::vector<uint8_t>>>
        getForUpdateChecked(std::string_view key);

        /// @brief Put a key-value pair.
        /// @param key Lookup key.
        /// @param value Value bytes.
        /// @return true on success.
        bool put(std::string_view key, const std::vector<uint8_t>& value);
        /**
         * @brief Stage a key-value pair with typed failure identity.
         * @return Success when RocksDB accepted the staged mutation, or the
         *         exact transaction/lifecycle/backend error.
         */
        [[nodiscard]] Result<void> putChecked(
            std::string_view key, const std::vector<uint8_t>& value);

        /// @brief Delete a key.
        /// @param key Lookup key.
        /// @return true on success.
        bool del(std::string_view key);
        /**
         * @brief Stage a deletion with typed failure identity.
         * @return Success when RocksDB accepted the staged deletion.
         */
        [[nodiscard]] Result<void> delChecked(std::string_view key);

        /// @brief Commit the transaction.
        /// @return true on success.
        bool commit();

        /// @brief Commit and expose the explicit local completion outcome.
        [[nodiscard]] CommitOutcome commitWithOutcome();
        /**
         * @brief Commit and return the exact typed failure.
         * @return Success only when RocksDB confirms commit. A synchronous WAL
         *         error remains an I/O failure and durability uncertainty.
         */
        [[nodiscard]] Result<void> commitChecked();

        /// @brief Return the outcome of the most recent explicit or bool commit.
        [[nodiscard]] CommitOutcome getLastCommitOutcome() const noexcept {
            return last_commit_outcome_;
        }

        /// @brief Effective durability requested by this transaction's write options.
        [[nodiscard]] LocalWriteDurability durability() const noexcept {
            return durability_;
        }

        /// @brief Roll back the transaction.
        void rollback();

        /// @brief Roll back and expose the confirmed storage outcome.
        /// @return true only when RocksDB confirmed Rollback() successfully;
        ///         false when inactive or when RocksDB reports a failure.
        /// @note After a non-OK RocksDB status, only rollback retries are
        ///       permitted. A retry resumes database writes before retrying
        ///       rollback; recovery or rollback failure remains unresolved.
        ///       Resolve the transaction before closing the database.
        bool rollbackWithStatus();

        /// @brief Prepare the transaction.
        /// @return true on success.
        bool prepare();

        // ── Savepoint API ────────────────────────────────────────────────────

        /**
         * @brief Record a savepoint at the current write position.
         *
         * Multiple savepoints may be set; they form a stack (LIFO).
         * Corresponds to RocksDB Transaction::SetSavePoint().
         */
        void setSavePoint();

        /**
         * @brief Rollback all writes made after the most recent setSavePoint().
         *
         * Pops the most recent savepoint from the stack.  Returns true on
         * success; returns false if there is no outstanding savepoint.
         *
         * @return true if the savepoint rollback succeeded; false if no
         * savepoint is currently active.
         */
        bool rollbackToSavePoint();

        /**
         * @brief Discard (commit) the most recent savepoint without rolling back.
         *
         * The writes since the savepoint become permanent within the transaction.
         * Returns true on success; false if there is no outstanding savepoint.
         *
         * @return true if the savepoint was discarded; false if no savepoint is
         * currently active.
         */
        bool popSavePoint();

        // ── Accessors ────────────────────────────────────────────────────────

        /// @brief Check if the transaction is still active.
        /// @note A transaction created directly returns inactive when storage
        ///       is unavailable or closing.
        bool isActive() const { return state_ == State::Active; }

        /// @brief Get the snapshot.
        Result<const rocksdb::Snapshot*> getSnapshot() const;

        /// @brief Reason why the most recent commit() call returned false.
        enum class CommitFailureType {
            None,        ///< No failure (commit succeeded or not yet attempted)
            Busy,        ///< RocksDB IsBusy() – write-write conflict / lock contention
            TimedOut,    ///< RocksDB IsTimedOut() – lock wait timeout
            TryAgain,    ///< RocksDB IsTryAgain() – transient, caller should retry
            CommitError, ///< Other commit error
        };

        /// @brief Return the failure classification of the last commit() call.
        CommitFailureType getLastCommitFailureType() const { return last_commit_failure_type_; }

    private:
        using CommitPublicationCallback = std::function<void()>;

        bool acquireSecondaryIndexWriteLock();
        void releaseSecondaryIndexWriteLock() noexcept;
        void rejectSecondaryIndexWrite() noexcept;
        /**
         * @brief Acquire the manager-owned graph writer capability for this transaction.
         * @return true when the capability is held through terminal transaction cleanup.
         * @note Only `GraphIndexManager` may call this operation. The returned
         *       capability is not a public raw-write bypass and is retained for
         *       the complete transaction lifetime.
         */
        bool acquireGraphWriteCapability();
        /** @brief Stage a graph key through the acquired graph capability. */
        bool putGraph(std::string_view key, const std::vector<uint8_t>& value);
        /** @brief Stage a graph-key deletion through the acquired capability. */
        bool delGraph(std::string_view key);
        void releaseGraphWriteCapability() noexcept;
        bool acquireScopedVectorWriteCapability(
            const ScopedVectorWriteGuard& guard);
        void registerCommitPublication(
            CommitPublicationCallback commit_callback,
            CommitPublicationCallback abort_callback);
        void runCommitPublications() noexcept;
        void runAbortPublications(std::size_t begin = 0) noexcept;

        RocksDBWrapper* db_;
        std::unique_ptr<OperationGuard> operation_guard_;
        std::unique_ptr<rocksdb::Transaction> txn_;
        TransactionIsolationLevel isolation_;
        State state_ = State::NotStarted;
        bool prepared_ = false;
        bool rejected_graph_write_ = false;
        bool rejected_secondary_index_write_ = false;
        bool rejected_scoped_vector_write_ = false;
        bool graph_writer_ = false;
        std::unique_ptr<std::unique_lock<std::mutex>> graph_write_lock_;
        std::shared_ptr<ScopedVectorWriteCapability> scoped_vector_capability_;
        std::vector<std::string> mutation_keys_;
        // Last staged state for secondary-index visibility and conflict checks.
        std::unordered_map<std::string, std::optional<std::vector<uint8_t>>> staged_values_;
        std::vector<
            std::unordered_map<
                std::string, std::optional<std::vector<uint8_t>>>>
            staged_values_savepoints_;
        std::vector<CommitPublicationCallback> commit_publications_;
        std::vector<CommitPublicationCallback> abort_publications_;
        std::vector<std::size_t> commit_publication_savepoints_;
        bool secondary_index_write_locked_ = false;
        CommitFailureType last_commit_failure_type_ = CommitFailureType::None;
        LocalWriteDurability durability_ = LocalWriteDurability::AsyncWal;
        CommitOutcome last_commit_outcome_ = CommitOutcome::Failed;
        std::optional<Error> last_commit_error_;
        friend class RocksDBWrapper;
        friend class SecondaryIndexManager;
        friend class GraphIndexManager;
        friend class PropertyGraphManager;
        friend class VectorIndexManager;
    };

    /**
     * @brief Begin a close-guarded transaction.
     * @return An active transaction, or nullptr when storage is closed,
     *         closing, or RocksDB cannot create the transaction.
     * @note Once admitted, the wrapper's close transition waits until the
     *       transaction commits, rolls back, or is destroyed. Destruction of
     *       an active handle attempts rollback before releasing the guard.
     */
    std::unique_ptr<TransactionWrapper> beginTransaction(
        TransactionIsolationLevel isolation =
            TransactionIsolationLevel::ReadCommitted);

    /**
     * @brief Create a transaction whose writes use a synchronous RocksDB WAL.
     * @param isolation Transaction isolation level.
     * @return An active transaction, or nullptr when storage is unavailable.
     * @note Only this transaction's write options are changed. The database
     *       must remain alive as the borrowed owner; close() waits for this
     *       admitted transaction to reach a terminal state.
     */
    [[nodiscard]] std::unique_ptr<TransactionWrapper> beginDurableTransaction(
        TransactionIsolationLevel isolation = TransactionIsolationLevel::ReadCommitted);

    /**
     * @brief Report whether this open wrapper is exclusively owned by FreshV2 graph storage.
     * @return True after a successful FreshV2 activation in this process.
     * @note This process-local fence complements the persisted ownership marker;
     *       it invalidates graph managers constructed before FreshV2 activation.
     */
    [[nodiscard]] bool graphStorageOwnedByFreshV2() const noexcept;

    // ===== Iteration / Scanning =====

private:
public:
    /**
     * @brief RAII ownership of one RocksDB point-in-time snapshot.
     *
     * The handle retains a database operation guard, so RocksDBWrapper::close()
     * cannot invalidate the native snapshot while this object is alive.
     */
    class SnapshotHandle {
    public:
        SnapshotHandle(SnapshotHandle&& other) noexcept;
        SnapshotHandle& operator=(SnapshotHandle&& other) noexcept;
        SnapshotHandle(const SnapshotHandle&) = delete;
        SnapshotHandle& operator=(const SnapshotHandle&) = delete;
        ~SnapshotHandle();

        /** @brief Return the exact RocksDB sequence captured by this snapshot. */
        [[nodiscard]] uint64_t sequenceNumber() const;

    private:
        friend class RocksDBWrapper;
        SnapshotHandle(rocksdb::TransactionDB* db,
                       const rocksdb::Snapshot* snapshot,
                       std::unique_ptr<OperationGuard> guard);
        void release() noexcept;

        rocksdb::TransactionDB* db_ = nullptr;
        const rocksdb::Snapshot* snapshot_ = nullptr;
        std::unique_ptr<OperationGuard> guard_;
    };

    /**
     * @brief RAII wrapper for safe iterator usage.
     *
     * Holds an OperationGuard so the database cannot be closed while the
     * iterator is in use.
     */
    class SafeIterator {
    public:
        SafeIterator(SafeIterator&& other) noexcept = default;
        SafeIterator& operator=(SafeIterator&& other) noexcept {
            if (this != &other) {
                iterator_.reset();
                guard_ = std::move(other.guard_);
                iterator_ = std::move(other.iterator_);
            }
            return *this;
        }

        // No copying - enforce move semantics for safety
        SafeIterator(const SafeIterator&) = delete;
        SafeIterator& operator=(const SafeIterator&) = delete;

        ~SafeIterator() = default;

        /// @brief Seek to a target key.
        /// @param target Key to seek to.
        void Seek(const std::string& target);
        /// @brief Seek to the first key.
        void SeekToFirst();
        /// @brief Seek to the last key.
        void SeekToLast();
        /// @brief Advance to the next key.
        void Next();
        /// @brief Move to the previous key.
        void Prev();
        /// @brief Check whether the iterator is positioned at a valid entry.
        /// @return true when the iterator references a valid key-value pair.
        bool Valid() const;
        /// @brief Get the current key.
        /// @return View of the current key.
        std::string_view key() const;
        /// @brief Get the current value.
        /// @return View of the current value.
        std::string_view value() const;
        /// @brief Return the current RocksDB iterator error, if any.
        /// @return Empty string when the iterator is healthy; otherwise its status.
        /// @note A default-constructed or moved-from iterator reports an explicit error.
        [[nodiscard]] std::string statusMessage() const;
        /**
         * @brief Return a typed iterator-health result.
         * @return Success for a healthy iterator, or the classified RocksDB
         *         lifecycle/I/O/corruption/invalid-state/backend error.
         */
        [[nodiscard]] Result<void> status() const;

        // Check if iterator is usable
        explicit operator bool() const { return iterator_ != nullptr; }
        /// @brief Access the guarded native iterator for RocksDB iteration calls.
        /// @return Borrowed native iterator; valid while this SafeIterator lives.
        /// @note The pointer does not transfer ownership or extend this guard's
        ///       lifetime beyond the SafeIterator object.
        rocksdb::Iterator* operator->() noexcept { return iterator_.get(); }
        const rocksdb::Iterator* operator->() const noexcept { return iterator_.get(); }

    private:
        friend class RocksDBWrapper;

        SafeIterator(std::unique_ptr<rocksdb::Iterator> iter,
                     std::unique_ptr<OperationGuard> guard)
            : guard_(std::move(guard))
            , iterator_(std::move(iter)) {}

        std::unique_ptr<OperationGuard> guard_;  // Keeps database alive
        std::unique_ptr<rocksdb::Iterator> iterator_;
    };

    /// @brief Create a transaction-aware iterator with automatic lifecycle management.
    /// @param read_options Optional RocksDB read options; any supplied snapshot must
    ///        remain alive until the iterator is destroyed.
    /// @return Safe iterator wrapper or an error if the database is unavailable.
    /// @note The wrapper must outlive the iterator. Closing waits for its destruction.
    Result<SafeIterator> newSafeIterator(const rocksdb::ReadOptions* read_options = nullptr);

    /**
     * @brief Capture a standalone RocksDB snapshot with lifecycle protection.
     * @return Move-only snapshot owner, or an error if the database is unavailable.
     * @note The snapshot's sequence number is the authoritative commit-visibility
     *       boundary; a separately sampled latest sequence is not equivalent.
     */
    [[nodiscard]] Result<SnapshotHandle> createSnapshot() const;

    /// @brief Checked point read at the exact committed snapshot.
    [[nodiscard]] Result<std::optional<std::vector<uint8_t>>> getChecked(
        const SnapshotHandle& snapshot, std::string_view key,
        std::size_t max_value_bytes) const;

    /**
     * @brief Create an iterator bound to a snapshot owned by this wrapper.
     * @param snapshot Live snapshot handle returned by createSnapshot(); it must
     *        remain alive until the iterator is destroyed.
     * @return Safe iterator or an error if the handle is invalid or belongs to another database.
     */
    [[nodiscard]] Result<SafeIterator> newSafeIterator(
        const SnapshotHandle& snapshot
    );

    /// @brief Scan entries that share a prefix.
    /// @param prefix Prefix to match.
    /// @param callback Invoked synchronously for each matching entry; return
    ///        false to stop normally.
    /// @return Success on exhaustion or callback stop, otherwise a typed
    ///         lifecycle/backend iterator error.
    /// @note Callback side effects before an error are not rolled back.
    /// @throws Exceptions from the callback and allocation failures propagate.
    [[nodiscard]] Result<void> scanPrefix(std::string_view prefix, ScanCallback callback);

    /// @brief Create a prefix iterator for enumeration.
    /// @param prefix Prefix to search for.
    /// @return Iterator positioned at the first matching key, or an error.
    Result<SafeIterator> prefixIterator(std::string_view prefix);

    /// @brief Scan range [start_key, end_key).
    /// @param start_key Range start.
    /// @param end_key Range end.
    /// @param callback Callback invoked for each entry.
    /// @return Success on exhaustion or callback stop, otherwise a typed
    ///         lifecycle/backend iterator error.
    [[nodiscard]] Result<void> scanRange(
        std::string_view start_key, std::string_view end_key,
        ScanCallback callback);

    /// @brief Iterate over a key range using a RocksDB iterator.
    /// @param start_key Range start.
    /// @param end_key Range end.
    /// @param callback Callback invoked for each entry.
    /// @return Success on exhaustion or callback stop, otherwise a typed
    ///         lifecycle/backend iterator error.
    [[nodiscard]] Result<void> iterateRange(
        std::string_view start_key, std::string_view end_key,
        ScanCallback callback);

    /// @brief Scan the whole database.
    /// @param callback Callback invoked for each entry.
    /// @return Success on exhaustion or callback stop, otherwise a typed
    ///         lifecycle/backend iterator error.
    [[nodiscard]] Result<void> scanAll(ScanCallback callback);

    // v1.3.0 Phase 2: Async I/O Scan Operations

    /// @brief Scan with async I/O and prefetching.
    /// @param prefix Prefix to match.
    /// @param limit Maximum number of rows.
    /// @return All collected entries on success, otherwise a typed iterator
    ///         creation or terminal-status error.
    [[nodiscard]] Result<std::vector<
        std::pair<std::string, std::vector<uint8_t>>>> scanWithAsyncIO(
            std::string_view prefix, int limit = 1000);

    /// @brief Range query with async I/O.
    /// @param start_key Range start.
    /// @param end_key Range end.
    /// @return Key/value pairs in range order.
    /// @note A terminal iterator error discards all partially collected rows.
    [[nodiscard]] Result<std::vector<
        std::pair<std::string, std::vector<uint8_t>>>> rangeQueryWithAsyncIO(
            std::string_view start_key, std::string_view end_key);

    /// @brief Reverse scan with async I/O.
    /// @param start_key Range start.
    /// @param limit Maximum number of rows.
    /// @note A terminal iterator error discards all partially collected rows.
    [[nodiscard]] Result<std::vector<
        std::pair<std::string, std::vector<uint8_t>>>> reverseScanWithAsyncIO(
            std::string_view start_key, int limit = 1000);

    /// @brief Transaction-aware MultiGet with async I/O optimization.
    /// @param keys Input keys in caller order; duplicates are retained.
    /// @return Exactly one checked per-key Result on batch success, or an outer
    ///         typed error when the database is closed/closing.
    /// @note Found is an engaged optional, NotFound is a successful empty
    ///       optional, and each backend error remains attached to its input
    ///       position. Async I/O is an optimization, not a weaker error contract.
    [[nodiscard]] MultiReadResult multiGetWithAsyncIO(
        const std::vector<std::string>& keys);

    /// @brief Create a transaction-aware async iterator with prefetching.
    /// @return Lifecycle-guarded iterator or an error if unavailable.
    /// @note Close waits until the returned SafeIterator is destroyed.
    [[nodiscard]] Result<SafeIterator> newAsyncIterator();

    /// @brief Create a transaction-aware iterator with lifecycle protection.
    /// @return Lifecycle-guarded iterator or an error if unavailable.
    /// @note Close waits until the returned SafeIterator is destroyed.
    [[nodiscard]] Result<SafeIterator> newIterator();

    /// @brief Check if async I/O is enabled.
    bool isAsyncIOEnabled() const { return config_.enable_async_io; }

    // ===== Statistics & Maintenance =====

    /// @brief Get database statistics.
    /// @return Human-readable statistics string.
    std::string getStats() const;

    /// @brief Get the active compression type.
    /// @return Compression type string.
    std::string getCompressionType() const;

    /// @brief Trigger manual compaction.
    /// @param start_key Range start; empty with @p end_key compacts the full keyspace.
    /// @param end_key Range end; empty with @p start_key compacts the full keyspace.
    /// @return Success, or a storage error when the database is unavailable or
    ///         RocksDB cannot complete compaction.
    [[nodiscard]] Result<void> compactRange(std::string_view start_key,
                                            std::string_view end_key);

    /// @brief Flush memtable to disk.
    void flush();

    /// @brief Get the approximate database size in bytes.
    /// @return Approximate size in bytes.
    uint64_t getApproximateSize() const;

    /// @brief Get the current configuration.
    const Config& getConfig() const { return config_; }

    /// @brief Access the secondary-index metadata cache for this DB instance.
    /// @return Borrowed cache shared by managers of this wrapper; invalid after
    ///         moving, assigning, or destroying the wrapper. Closing clears it.
    /// @throws std::logic_error if called on a moved-from wrapper.
    /// @note Close, move and destruction must be externally serialized with
    ///       users of this reference and with index operations.
    [[nodiscard]] SecondaryIndexMetadataCache& secondaryIndexMetadataCache();

    /// @brief Get the latest RocksDB sequence number.
    /// @return Sequence number, or 0 if the database is not open.
    uint64_t getLatestSequenceNumber() const;

    // ===== Backup & Recovery (Checkpoints) =====
    /// @brief Create a RocksDB checkpoint under serialized lifecycle ownership.
    /// @param checkpoint_dir Destination directory.
    /// @return true on success; false if storage is unavailable or a
    ///         scoped-vector lease is active.
    bool createCheckpoint(const std::string& checkpoint_dir);

    /// @brief Restore and reopen from a checkpoint as one serialized transition.
    /// @param checkpoint_dir Checkpoint directory.
    /// @return true only after restore and reopen succeed; false when input is
    ///         invalid, a scoped-vector lease is active, or close/restore/open
    ///         fails.
    /// @note Existing guarded operations are drained before files are changed.
    ///       A restored database is reopened with RocksDB's default local WAL
    ///       and SST paths. Staged validation never consults the pre-restore
    ///       wal_dir or db_paths; on failure those settings and the original
    ///       database remain in force.
    bool restoreFromCheckpoint(const std::string& checkpoint_dir);

    /// @brief Restore from a checkpoint with an explicit completion/failure phase.
    /// @return Detailed status. A failure always means no partial restored state
    ///         was published; the pre-restore store is retained or reopened.
    CheckpointRestoreResult restoreFromCheckpointDetailed(
        const std::string& checkpoint_dir);

    // ===== v1.1.0: Advanced RocksDB Features =====

    /// @brief Create an incremental backup (only delta since last backup).
    /// @param backup_dir Directory to store backups.
    /// @param flush_before_backup Flush memtables before backup.
    /// @return true on success; false for unsupported backup support, backend
    ///         failure, or an active scoped-vector lease.
    bool createIncrementalBackup(const std::string& backup_dir, bool flush_before_backup = true);

    /// @brief Restore from the latest backup.
    /// @param backup_dir Directory containing backups.
    /// @return true only after a staged restore validates and is atomically
    ///         published; on failure the original path is preserved/reopened.
    /// @note The live database remains open until staging and validation
    ///       complete, and scoped-vector lease constraints still apply. Both
    ///       staged and final opens use local WAL/SST paths, never the
    ///       pre-restore wal_dir or db_paths.
    bool restoreFromBackup(const std::string& backup_dir);

    /// @brief Get number of backups available.
    /// @param backup_dir Directory containing backups.
    /// @return Number of backups.
    uint32_t getBackupCount(const std::string& backup_dir) const;

    /// @brief Export RocksDB statistics as JSON.
    /// @return JSON object with statistics.
    std::string exportStatisticsJSON() const;

    /// @brief Get a specific statistic value by ticker name.
    /// @param ticker_name Name of the ticker.
    /// @return Ticker value.
    uint64_t getStatistic(const std::string& ticker_name) const;

    // ===== Column Family Management =====

    /// @brief Create or open a column family.
    /// @param cf_name Column family name.
    /// @return Handle or an error.
    Result<rocksdb::ColumnFamilyHandle*> getOrCreateColumnFamily(const std::string& cf_name);

    /// Lightweight metadata snapshot for one column family
    struct CFInfo {
        std::string name;             ///< Column family name
        uint64_t estimated_keys = 0;  ///< rocksdb.estimate-num-keys
        uint64_t approx_size_bytes = 0; ///< rocksdb.total-sst-files-size
    };

    /// @brief Enumerate all open column families with lightweight statistics.
    /// @return Vector of CFInfo entries, or empty if the DB is not open.
    std::vector<CFInfo> listColumnFamilies() const;

    /// @brief Get a borrowed raw RocksDB pointer for diagnostics only.
    /// @note The pointer is valid only while this wrapper remains open and
    ///       must never be retained across close(), open(), or wrapper
    ///       destruction. Callers that need a stable lifetime must retain the
    ///       owning RocksDBWrapper object and use its guarded operations.
    rocksdb::TransactionDB* getRawDB() { return db_.get(); }
    /// @brief Get a borrowed const raw RocksDB pointer.
    /// @copydetails getRawDB()
    const rocksdb::TransactionDB* getRawDB() const { return db_.get(); }
    /// @brief Backward-compatible alias for getRawDB().
    rocksdb::TransactionDB* getDB() { return getRawDB(); }
    /// @brief Backward-compatible alias for getRawDB().
    const rocksdb::TransactionDB* getDB() const { return getRawDB(); }

private:
    /**
     * @brief RAII helper that tracks active operations and blocks close() while in use.
     */
    class OperationGuard {
    public:
        explicit OperationGuard(const RocksDBWrapper* wrapper)
            : wrapper_(wrapper), db_(nullptr) {
            if (wrapper_) {
                if (wrapper_->pitr_restore_owner_ != wrapper_) {
                    pitr_read_lock_ =
                        std::shared_lock<std::shared_mutex>(
                            wrapper_->pitr_restore_mutex_);
                }
                std::lock_guard<std::mutex> lock(wrapper_->db_lifecycle_mutex_);
                // Refuse to start a new operation once close() has begun (R-1 fix):
                // Check closing_ first: close() resets db_ after setting it, outside
                // this mutex, so a closing guard must not inspect db_.
                if (!wrapper_->closing_.load(std::memory_order_relaxed) && wrapper_->db_) {
                    wrapper_->active_operations_.fetch_add(1, std::memory_order_acquire);
                    db_ = wrapper_->db_.get();
                }
            }
        }

        ~OperationGuard() {
            if (wrapper_ && db_) {
                std::lock_guard<std::mutex> lock(
                    wrapper_->db_lifecycle_mutex_);
                wrapper_->active_operations_.fetch_sub(
                    1, std::memory_order_release);
                wrapper_->operation_drained_cv_.notify_one();
            }
        }

        OperationGuard(const OperationGuard&) = delete;
        OperationGuard& operator=(const OperationGuard&) = delete;

        /// @brief Get the guarded database pointer.
        /// @return Raw pointer to the guarded transaction database, or nullptr
        /// when no database is currently guarded.
        rocksdb::TransactionDB* get() const { return db_; }
        explicit operator bool() const { return db_ != nullptr; }

    private:
        const RocksDBWrapper* wrapper_;
        rocksdb::TransactionDB* db_;
        std::shared_lock<std::shared_mutex> pitr_read_lock_;
    };

private:
    class PITRRestoreGuard {
    public:
        PITRRestoreGuard(PITRRestoreGuard&& other) noexcept
            : db_(std::exchange(other.db_, nullptr)),
              lock_(std::move(other.lock_)) {}
        PITRRestoreGuard& operator=(PITRRestoreGuard&&) noexcept = delete;
        PITRRestoreGuard(const PITRRestoreGuard&) = delete;
        PITRRestoreGuard& operator=(const PITRRestoreGuard&) = delete;

        ~PITRRestoreGuard() {
            if (db_) {
                pitr_restore_owner_ = nullptr;
            }
        }

    private:
        explicit PITRRestoreGuard(RocksDBWrapper& db)
            : db_(&db), lock_(db.pitr_restore_mutex_) {
            pitr_restore_owner_ = db_;
        }

        RocksDBWrapper* db_ = nullptr;
        std::unique_lock<std::shared_mutex> lock_;
        friend class RocksDBWrapper;
    };

    [[nodiscard]] PITRRestoreGuard acquirePITRRestoreGuard() {
        return PITRRestoreGuard(*this);
    }

    inline static thread_local const RocksDBWrapper* pitr_restore_owner_ =
        nullptr;
    /**
     * @brief Internal capability for writes owned by one scoped vector manager.
     *
     * Generic storage mutation APIs are rejected for a leased scoped namespace.
     * The capability is acquired only by VectorIndexManager and is valid only
     * for the exact vector prefix, descriptor key and generation key captured
     * at initialization.
     */
    struct ScopedVectorWriteCapability {
        RocksDBWrapper* db = nullptr;
        std::string vector_prefix;
        std::string manifest_key;
        std::string generation_key;
        std::atomic<bool> alive{true};
    };

    class ScopedVectorWriteGuard {
    public:
        ~ScopedVectorWriteGuard();
        ScopedVectorWriteGuard(const ScopedVectorWriteGuard&) = delete;
        ScopedVectorWriteGuard& operator=(const ScopedVectorWriteGuard&) = delete;

    private:
        ScopedVectorWriteGuard(RocksDBWrapper& db, std::string vector_prefix,
                               std::string manifest_key, std::string generation_key);
        [[nodiscard]] bool ownsKey(std::string_view key) const noexcept;
        [[nodiscard]] std::shared_ptr<ScopedVectorWriteCapability>
        capability() const noexcept;

        RocksDBWrapper* db_;
        std::string vector_prefix_;
        std::string manifest_key_;
        std::string generation_key_;
        std::shared_ptr<ScopedVectorWriteCapability> capability_;
        friend class RocksDBWrapper;
        friend class WriteBatchWrapper;
        friend class VectorIndexManager;
    };

    [[nodiscard]] std::unique_ptr<ScopedVectorWriteGuard>
    acquireScopedVectorWriteGuard(std::string vector_prefix,
                                  std::string manifest_key,
                                  std::string generation_key);
    [[nodiscard]] std::unique_ptr<WriteBatchWrapper>
    createScopedVectorWriteBatch(const ScopedVectorWriteGuard& guard);
    [[nodiscard]] bool putScopedVector(
        const ScopedVectorWriteGuard& guard, std::string_view key,
        const std::vector<uint8_t>& value, std::string_view generation_key,
        const std::vector<uint8_t>& generation_value,
        std::string_view manifest_key,
        const std::vector<uint8_t>& manifest_value);
    [[nodiscard]] bool delScopedVector(
        const ScopedVectorWriteGuard& guard, std::string_view key,
        std::string_view generation_key,
        const std::vector<uint8_t>& generation_value,
        std::string_view manifest_key,
        const std::vector<uint8_t>& manifest_value);
    [[nodiscard]] bool isScopedVectorWriteAllowedLocked(
        std::string_view key, const ScopedVectorWriteGuard* guard) const;
    [[nodiscard]] bool isScopedVectorWriteAllowedLocked(
        std::string_view key,
        const std::shared_ptr<ScopedVectorWriteCapability>& capability) const;
    void releaseScopedVectorWriteGuard(const std::string& manifest_key) noexcept;
    static bool isScopedVectorStorageKey(std::string_view key) noexcept;

    /**
     * @brief Exclusive capability for graph preflight/write/commit.
     *
     * The lock is intentionally not exposed to callers. Graph managers acquire
     * it before any consistency preflight and retain it through the batch
     * commit. The offline staging operation also holds it for its isolated
     * destination. Generic caller-owned batches and public transaction writes
     * cannot write graph keyspaces; `TransactionWrapper` grants a private
     * capability only to `GraphIndexManager` transaction overloads, retaining
     * the mutex through terminal cleanup.
     */
    class GraphWriteGuard {
    public:
        GraphWriteGuard(GraphWriteGuard&&) noexcept = default;
        GraphWriteGuard& operator=(GraphWriteGuard&&) noexcept = default;
        GraphWriteGuard(const GraphWriteGuard&) = delete;
        GraphWriteGuard& operator=(const GraphWriteGuard&) = delete;

    private:
        explicit GraphWriteGuard(RocksDBWrapper& db)
            : db_(&db), lock_(db.graph_write_mutex_) {}

        RocksDBWrapper* db_;
        std::unique_lock<std::mutex> lock_;
        friend class RocksDBWrapper;
    };

    GraphWriteGuard acquireGraphWriteGuard();
    std::unique_ptr<WriteBatchWrapper> createGraphWriteBatch(const GraphWriteGuard& guard);
    static bool isGraphStorageKey(std::string_view key) noexcept;

    friend class GraphIndexManager;
    friend class PropertyGraphManager;
    friend class MVCCStore;
    friend class MVCCSnapshotPinRegistry;
    friend graph_migration::StageResult graph_migration::stage(
        const graph_migration::StageOptions& options);

    Config config_;
    std::unique_ptr<RocksDBDatabaseLock> ownership_lock_;
    // Stable sibling lock retained across close/reopen publication transitions.
    // Unlike the lock file inside db_path, this remains addressable while the
    // database directory is renamed.
    std::unique_ptr<RocksDBDatabaseLock> restore_ownership_lock_;
    std::unique_ptr<rocksdb::TransactionDB> db_;
    std::unique_ptr<rocksdb::Options> options_;
    std::unique_ptr<rocksdb::TransactionDBOptions> txn_db_options_;
    std::unique_ptr<rocksdb::TransactionOptions> txn_options_;
    std::unique_ptr<rocksdb::ReadOptions> read_options_;
    std::unique_ptr<rocksdb::WriteOptions> write_options_;
    mutable std::mutex options_mutex_;
    // Track created column family handles so they can be destroyed before DB close
    std::vector<rocksdb::ColumnFamilyHandle*> cf_handles_;
    // Mutex to protect cf_handles_ from concurrent access (race condition fix #1)
    mutable std::mutex cf_handles_mutex_;
    // Mutex to protect db_ lifecycle (race condition fix #3)
    mutable std::mutex db_lifecycle_mutex_;
    // Active operations counter for safe close. Increment/decrement and the
    // close wait predicate are all synchronized by db_lifecycle_mutex_.
    mutable std::atomic<int> active_operations_{0};
    mutable std::condition_variable operation_drained_cv_;
    // Serializes open/close/restore transitions. Operations use the narrower
    // db_lifecycle_mutex_ to admit or reject work without extending the
    // transition critical section through normal reads/writes.
    mutable std::mutex lifecycle_transition_mutex_;
    // PITR obtains the unique side to drain and fence every wrapper operation.
    // The owner thread may enter wrapper APIs needed by its restore transaction
    // and is exempted by pitr_restore_owner_ from deadlocking on the shared side.
    mutable std::shared_mutex pitr_restore_mutex_;
    // Set to true inside db_lifecycle_mutex_ when close() starts so that new
    // OperationGuards see it under the same lock and refuse to start (R-1 fix).
    mutable std::atomic<bool> closing_{false};
    std::atomic<bool> canonical_entity_wal_required_{false};
    // Shared by both graph managers on this wrapper. RocksDB's database lock
    // prevents another process from opening the same path; this mutex orders
    // in-process graph preflight through commit.
    mutable std::mutex graph_write_mutex_;
    enum class GraphStorageOwnership : std::uint8_t {
        Unclaimed,
        FreshV2
    };
    // Process-local ownership fence complements the persisted marker. It
    // prevents already-constructed legacy graph managers from continuing after
    // a fresh-v2 activation even if the marker is later tampered with.
    std::atomic<GraphStorageOwnership> graph_storage_ownership_{
        GraphStorageOwnership::Unclaimed};
    mutable std::mutex scoped_vector_write_mutex_;
    // Held from the first secondary-index mutation through terminal batch/txn
    // handling so committed and staged unique checks cannot interleave.
    mutable std::mutex secondary_index_write_mutex_;
    mutable std::condition_variable secondary_index_write_cv_;
    mutable bool secondary_index_write_busy_ = false;
    std::unordered_map<std::string, std::string> active_scoped_vector_leases_;
    // NVMe optimizations manager (null when enable_nvme_optimizations=false)
    std::unique_ptr<storage::NVMeManager> nvme_manager_;
    std::unique_ptr<SecondaryIndexMetadataCache> secondary_index_metadata_cache_;
    mutable std::mutex mvcc_pin_mutex_;
    std::weak_ptr<MVCCSnapshotPinRegistry> mvcc_pin_registry_;
    bool mvcc_pin_configured_ = false;
    bool mvcc_pin_is_null_ = false;
    // Registry destruction must not acquire the store binding mutex.
    mutable std::mutex mvcc_pin_registry_lifecycle_mutex_;
    bool mvcc_pin_registry_live_ = false;

    #ifdef THEMIS_DEBUG_THREADING
    // Track if object is being moved (debug only)
    // Used to detect concurrent move operations during development
    mutable std::atomic<bool> is_being_moved_{false};
    #endif

    void configureOptions();
    bool openLocked(bool recover_restore_transaction = true);
    [[nodiscard]] Result<void> closeLocked(
        bool retain_restore_ownership = false);
    bool commitBatch(rocksdb::WriteBatch* batch);
    bool commitBatch(
        rocksdb::WriteBatch* batch, rocksdb::TransactionDB* guarded_db);
    [[nodiscard]] CommitOutcome commitBatchWithOutcome(
        rocksdb::WriteBatch* batch);
    [[nodiscard]] CommitOutcome commitBatchWithOutcome(
        rocksdb::WriteBatch* batch, rocksdb::TransactionDB* guarded_db);

    friend class VectorIndexManager;
    friend class PITRManager;
};

} // namespace themis
