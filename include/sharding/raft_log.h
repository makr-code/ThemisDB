/**
 * @file raft_log.h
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

#include <cstdint>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include <functional>
#include <utility>

namespace themis::sharding {
class WALManager;
class WALManagerSharedOwner;
}

namespace themisdb {
namespace sharding {

class RaftState;

/**
 * @brief A single entry in the Raft log
 * 
 * Each log entry contains:
 * - term: The term when the entry was created by the leader
 * - index: The position of the entry in the log (1-indexed)
 * - command: The actual command/data to be replicated
 * - timestamp_ns: TrueTime timestamp in nanoseconds since epoch
 */
struct LogEntry {
    uint64_t term = 0;
    uint64_t index = {};
    std::string command;  // Serialized WAL entry or other command
    uint64_t timestamp_ns;  // TrueTime timestamp for ordering and snapshot isolation
    
    LogEntry() : term(0), index(0), timestamp_ns(0) {}
    LogEntry(uint64_t t, uint64_t i, const std::string& cmd, uint64_t ts = 0)
        : term(t), index(i), command(cmd), timestamp_ns(ts) {}
};

/**
 * @brief AppendEntries RPC request structure.
 *
 * Used for both heartbeats (empty entries) and log replication. Entries must
 * start immediately after `prev_log_index` and be contiguous.
 */
struct AppendEntriesRequest {
    uint64_t term = 0;              // Leader's term
    std::string leader_id;      // So follower can redirect clients
    uint64_t prev_log_index;    // Index of log entry immediately preceding new ones
    uint64_t prev_log_term;     // Term of prevLogIndex entry
    std::vector<LogEntry> entries;  // Log entries to store (empty for heartbeat)
    uint64_t leader_commit;     // Leader's commitIndex
    
    AppendEntriesRequest()
        : term(0), prev_log_index(0), prev_log_term(0), leader_commit(0) {}
};

/**
 * @brief Shared size limits for Raft AppendEntries requests and replication batches.
 */
struct RaftAppendEntriesLimits {
    static constexpr std::size_t max_entries_per_rpc = 256;  ///< Maximum entries per RPC.
    static constexpr std::size_t max_command_bytes = 1024 * 1024;  ///< Maximum command bytes.
    static constexpr std::size_t max_payload_bytes = 3 * 1024 * 1024;  ///< Aggregate command bytes.
};

/**
 * @brief AppendEntries RPC response structure.
 * @note `success` acknowledges the verified prefix through `match_index`.
 *       A transport callback may report success only after every requested log
 *       entry is durably appended on the follower.
 */
struct AppendEntriesResponse {
    uint64_t term = 0;          // Current term, for leader to update itself
    bool success;           // True if follower contained entry matching prevLogIndex and prevLogTerm
    uint64_t match_index;   // Highest log index known to match (for leader tracking)
    
    AppendEntriesResponse() : term(0), success(false), match_index(0) {}
    AppendEntriesResponse(uint64_t t, bool s, uint64_t mi)
        : term(t), success(s), match_index(mi) {}
};

/**
 * @brief Manages the replicated log for Raft consensus
 * 
 * The RaftLog maintains:
 * - An ordered sequence of log entries
 * - The commit index (highest index known to be committed)
 * - Thread-safe access to log operations
 * 
 * Properties enforced:
 * - Log Matching: If two logs contain an entry with the same index and term,
 *   then the logs are identical in all entries up through the given index
 * - Leader Completeness: If a log entry is committed in a given term,
 *   that entry will be present in the logs of the leaders for all higher-numbered terms
 */
class RaftLog {
public:
    /**
     * @brief Construct an empty or recovered Raft log.
     * @param persistence_path Optional journal path; empty selects volatile mode.
     * @param genesis_binding Optional 64-character lowercase SHA-256 identity of
     *        a verified genesis manifest. When set, the first durable journal
     *        record must contain this identity.
     * @param allow_genesis_bootstrap Allow creation of the genesis record only
     *        when the journal path does not yet exist; this is not recovery or
     *        migration for an existing journal.
     * @throws std::invalid_argument If the binding is malformed, bootstrap is
     *         requested without a binding, or a binding is used without a durable path.
     * @throws std::runtime_error If the journal is corrupt, inaccessible, already
     *         owned, missing a required binding, or bound to a different identity.
     * @note The binding enforces configuration consistency, not journal
     *       authenticity, anti-rollback, or committed Raft membership.
     */
    explicit RaftLog(
        const std::string& persistence_path = {},
        std::optional<std::string> genesis_binding = std::nullopt,
        bool allow_genesis_bootstrap = false);
    RaftLog(
        std::string persistence_path,
        std::shared_ptr<themis::sharding::WALManagerSharedOwner> shared_owner,
        std::string stream_id,
        std::string shard_id,
        std::optional<std::string> genesis_binding = std::nullopt,
        bool allow_genesis_bootstrap = false);
    /**
     * @brief Strictly validate an ordered shared Raft stream independent of
     *        feature activation.
     * @param records Raw `raft-journal-v1` record strings in physical order.
     * @param[out] error Exact semantic/replay failure.
     * @return true only for a complete coherent Raft journal history.
     * @note Genesis identity is learned from the stream's first exact record;
     *       a missing configured external binding is still checked by RaftState.
     */
    static bool validateSharedJournalRecords(
        const std::vector<std::string>& records,
        std::string& error);
    /**
     * @brief Construct a Raft journal on an explicitly shared physical WAL.
     * @param shared_owner Sole physical owner; must register the exact stream.
     * @param stream_id Stable `themis.raft/v1` stream identity.
     * @param shard_id Exact registered Raft group/shard identity.
     * @param genesis_binding Optional 64-byte SHA-256 journal identity.
     * @param allow_genesis_bootstrap Permit first genesis record only in an
     *        empty registered stream.
     * @throws std::invalid_argument for incomplete or conflicting identities.
     * @throws std::runtime_error for owner, codec, recovery or genesis failures.
     * @note This mode never opens or rewrites a dedicated Raft journal file.
     *       Logical compaction appends a complete checkpoint record to the
     *       shared owner; physical truncation remains owner-governed.
     */
    RaftLog(
        std::shared_ptr<themis::sharding::WALManagerSharedOwner> shared_owner,
        std::string stream_id,
        std::string shard_id,
        std::optional<std::string> genesis_binding = std::nullopt,
        bool allow_genesis_bootstrap = false);
    ~RaftLog();
    
    // Prevent copying
    RaftLog(const RaftLog&) = delete;
    RaftLog& operator=(const RaftLog&) = delete;
    
    /**
     * @brief Append a new entry to the log
     * @param entry The log entry to append
     * @return The index at which the entry was appended
     */
    uint64_t append(const LogEntry& entry);
    
    /**
     * @brief Get a single log entry at the specified index
     * @param index The log index (1-indexed)
     * @return The log entry if it exists, std::nullopt otherwise
     */
    std::optional<LogEntry> getEntry(uint64_t index) const;
    
    /**
     * @brief Get a range of log entries
     * @param start_index Start index (inclusive, 1-indexed)
     * @param end_index End index (inclusive)
     * @return Vector of log entries in the range
     */
    std::vector<LogEntry> getEntries(uint64_t start_index, uint64_t end_index) const;
    
    /**
     * @brief Check if the log contains an entry at the given index with the given term
     * @param index The log index to check
     * @param term The expected term
     * @return True if log[index].term == term, false otherwise
     */
    bool hasEntry(uint64_t index, uint64_t term) const;
    
    /**
     * @brief Truncate the log from the given index onward
     * 
     * Used when a follower detects a conflict with the leader's log.
     * All entries from index onward are deleted.
     * 
     * @param index The index from which to truncate (inclusive)
     * @throws std::runtime_error In persistent mode for an invalid boundary, committed data, or journal sync failure.
     */
    void truncateFrom(uint64_t index);
    
    /**
     * @brief Set the commit index
     * 
     * The commit index is the highest log entry known to be committed.
     * Committed entries are safe to apply to the state machine.
     * 
     * @param index The new commit index
     * @throws std::runtime_error In persistent mode if the index is invalid, times out, or cannot be synced.
     */
    void setCommitIndex(uint64_t index);
    
    /**
     * @brief Get the current commit index
     * @return The commit index
     */
    uint64_t getCommitIndex() const;

    /**
     * @brief Read the current commit index without hiding lock timeouts.
     * @return The commit index, or `std::nullopt` when the log lock cannot be
     *         acquired before the configured consensus timeout.
     */
    [[nodiscard]] std::optional<uint64_t> getCommitIndexChecked() const;
    
    /**
     * @brief Get the index of the last log entry
     * @return The last log index, or 0 if log is empty
     */
    uint64_t getLastLogIndex() const;
    
    /**
     * @brief Get the term of the last log entry
     * @return The last log term, or 0 if log is empty
     */
    uint64_t getLastLogTerm() const;
    
    /**
     * @brief Get the total number of entries in the log
     * @return Number of log entries
     */
    size_t size() const;

    /**
     * @brief Estimate the current in-memory log size in bytes
     *
     * Approximates each entry's size as the command length plus fixed overhead.
     * Used by RaftSnapshotManager to decide when to compact.
     *
     * @return Estimated size in bytes
     */
    size_t estimatedSizeBytes() const;

    /**
     * @brief Report whether Raft log operations may continue.
     * @return True for volatile mode or a healthy journal; false after a persistence error.
     */
    [[nodiscard]] bool isPersistenceHealthy() const;

    /**
     * @brief Report whether the log is backed by a durable journal.
     * @return True when a persistence path is configured.
     */
    [[nodiscard]] bool hasDurableJournal() const noexcept {
        return !persistence_path_.empty() || shared_wal_ != nullptr;
    }

    /**
     * @brief Read the most recently persisted Raft term and vote.
     * @return Pair of current term and candidate voted for in that term.
     */
    [[nodiscard]] std::pair<uint64_t, std::string> getHardState() const;

    /**
     * @brief Persist a Raft term/vote update before exposing it to protocol callers.
     * @param term New current term.
     * @param voted_for Candidate ID, or empty when no vote has been cast.
     * @throws std::runtime_error If the configured journal cannot be durably updated.
     */
    void persistHardState(uint64_t term, const std::string& voted_for);

    /**
     * @brief Clear an in-memory log for tests.
     * @note Persistent journals reject this operation because clearing only memory would diverge from restart state.
     * @throws std::runtime_error When persistence is configured.
     */
    void clear();

    /**
     * @brief Compact (discard) committed entries up to and including snapshot_index
     *
     * Entries at or below snapshot_index are subsumed by the snapshot and can
     * be safely removed from the in-memory map to reclaim memory.  The snapshot
     * index and term recorded via setSnapshotMeta() serve as the virtual "entry
     * 0" anchor so that `hasEntry(snapshot_index, snapshot_term)` returns true.
     *
     * @param snapshot_index  Highest index covered by the snapshot
     * @param snapshot_term   Term of the entry at snapshot_index
     * @throws std::runtime_error In persistent mode if the boundary is invalid or cannot be synced.
     */
    void compactUpTo(uint64_t snapshot_index, uint64_t snapshot_term);

    /**
     * @brief Record the last snapshot's index and term
     *
     * Called after a snapshot has been persisted so that the log can answer
     * prevLogIndex/prevLogTerm queries even after entries have been discarded.
     *
     * @param index Snapshot index
     * @param term  Snapshot term
     * @throws std::runtime_error In persistent mode if the boundary does not match committed log data or cannot be synced.
     */
    void setSnapshotMeta(uint64_t index, uint64_t term);

    /**
     * @brief Get the last snapshot index
     * @return Snapshot index (0 if no snapshot has been taken)
     */
    uint64_t getSnapshotIndex() const;

    /**
     * @brief Get the last snapshot term
     * @return Snapshot term (0 if no snapshot has been taken)
     */
    uint64_t getSnapshotTerm() const;

private:
    friend class RaftState;

    /**
     * @brief Append a distinct proposal after the current log tail.
     * @param term Current leader term assigned to a new entry.
     * @param command Serialized command. Identical command bytes still represent
     *        distinct proposals and receive distinct log indices.
     * @return The appended entry and its preceding log term, or no value when
     *         a current-term append would violate term ordering.
     * @throws std::runtime_error If the log lock times out or durable append fails.
     * @note Earlier uncommitted entries are retained. The caller must replicate
     *       the full prefix and may advance commit only after a current-term
     *       entry has durable acknowledgements from a quorum.
     */
    [[nodiscard]] std::optional<std::pair<LogEntry, uint64_t>> appendProposal(
        uint64_t term, const std::string& command);

    void validateRecoveredTerms() const;
    void appendDurableRecord(const std::string& payload);
    void replayJournal();
    void applyJournalPayload(
        std::string_view payload,
        bool& first_record,
        bool& genesis_record_seen);
    void compactJournal();
    void installSnapshotLocked(
        uint64_t snapshot_index,
        uint64_t snapshot_term,
        uint64_t hard_state_term,
        const std::string& hard_state_vote,
        bool hard_state_present);
    void installSnapshotWithHardState(
        uint64_t snapshot_index,
        uint64_t snapshot_term,
        uint64_t hard_state_term,
        const std::string& hard_state_vote);
    void persistJournalState(
        const std::map<uint64_t, LogEntry>& log,
        uint64_t commit_index,
        uint64_t snapshot_index,
        uint64_t snapshot_term,
        bool hard_state_present,
        uint64_t hard_state_term,
        const std::string& hard_state_vote,
        bool authoritative_snapshot = false);
    void acquirePersistenceLock();
    void releasePersistenceLock() noexcept;

    mutable std::timed_mutex mutex_;
    std::map<uint64_t, LogEntry> log_;  // Index -> LogEntry
    uint64_t commit_index_;         ///< Highest committed log index.
    uint64_t snapshot_index_{0};    ///< Index of the last installed snapshot.
    uint64_t snapshot_term_{0};     ///< Term of the last installed snapshot.
    std::string persistence_path_;
    std::unique_ptr<themis::sharding::WALManager> shared_wal_;
    std::optional<std::string> genesis_binding_;
    bool persistence_healthy_{true};
    uint64_t persisted_term_{0};
    std::string persisted_vote_;
    bool persisted_hard_state_present_{false};
    int persistence_lock_fd_{-1};
    void* persistence_lock_handle_{nullptr};
};

// ============================================================================
// RaftSnapshotManager
// ============================================================================

/**
 * @brief A ZSTD-compressed Raft snapshot ready for storage or transfer
 *
 * Follows the Raft paper §7: the snapshot records the last included index
 * and term so that the log can be safely truncated up to that point.
 */
struct RaftSnapshot {
    uint64_t snapshot_index = 0;          ///< Last Raft log index covered by this snapshot
    uint64_t snapshot_term;           ///< Term of the entry at snapshot_index
    std::vector<uint8_t> data;        ///< ZSTD-compressed state-machine data
    std::string checksum;             ///< SHA-256 of the *uncompressed* state data
    uint64_t uncompressed_size;       ///< Size of the state data before compression
    uint64_t timestamp;               ///< Creation timestamp (ms since epoch)
    std::map<std::string, std::vector<uint8_t>> extensions; ///< Checksummed named state-machine extensions
};

using RaftSnapshotExtensions = std::map<std::string, std::vector<uint8_t>>;

/**
 * @brief A single chunk of a serialized snapshot file suitable for wire transfer
 *
 * Large snapshot files are split into fixed-size chunks. Each chunk carries a
 * SHA-256 checksum of its own bytes so the receiver can detect
 * corruption or a truncated transfer without waiting for the final chunk.
 */
struct RaftSnapshotChunk {
    uint64_t snapshot_index = 0;   ///< Identifies which snapshot this chunk belongs to
    uint64_t chunk_index;      ///< 0-based index of this chunk
    uint64_t total_chunks;     ///< Total number of chunks in the snapshot
    std::vector<uint8_t> data; ///< Slice of the complete serialized snapshot file
    std::string checksum;      ///< SHA-256 of this chunk's data
    bool last_chunk;           ///< True if this is the final chunk
};

/**
 * @brief Manages Raft snapshot lifecycle: creation, persistence, compaction,
 *        and chunked transfer to lagging replicas.
 *
 * Design notes
 * - Snapshots are compressed with ZSTD level 3 (>3× ratio for typical JSON
 *   metadata payloads).
 * - Compaction is triggered automatically when the estimated in-memory log
 *   size exceeds `compaction_threshold_bytes` (default 512 MB).
 * - Snapshot files are named `raft_snapshot_<snapshot_index>.bin`.
 * - After local compaction, retention preserves the installed snapshot and
 *   newer transferred files; pending transfers or deletion errors can exceed
 *   the configured retention target.
 * - The chunked-transfer API (`getChunk`) exposes fixed-size pieces of the
 *   serialized on-disk snapshot together with per-chunk SHA-256 checksums so that
 *   the receiver can verify each piece independently (tolerating network
 *   interruptions during lagging-replica catch-up).
 */
class RaftSnapshotManager {
public:
    /// Default chunk size for snapshot transfer (4 MB).
    static constexpr size_t kDefaultChunkSizeBytes = 4 * 1024 * 1024;

    struct Config {
        std::string snapshot_directory = "./snapshots/raft";
        /// Compact the log once its estimated size exceeds this threshold
        size_t compaction_threshold_bytes = 512ULL * 1024 * 1024;  // 512 MB
        int compression_level = 3;      ///< ZSTD compression level
        size_t max_snapshots = 5;       ///< Positive retention target, including the installed snapshot.
        size_t chunk_size_bytes = kDefaultChunkSizeBytes;  ///< Per-chunk transfer size
        size_t max_transfer_bytes = 512ULL * 1024 * 1024;  ///< Maximum received snapshot file size
        size_t max_uncompressed_snapshot_bytes = 512ULL * 1024 * 1024;  ///< Maximum decoded snapshot payload size accepted during load/transfer verification.
    };

    /**
     * @brief Construct a manager and prepare its snapshot directory.
     * @param config Snapshot settings; max_snapshots must be positive.
     * @throws std::invalid_argument if max_snapshots is zero.
     * @throws std::runtime_error if the directory cannot be created durably.
     */
    explicit RaftSnapshotManager(const Config& config);
    ~RaftSnapshotManager() = default;

    // Prevent copying
    RaftSnapshotManager(const RaftSnapshotManager&) = delete;
    RaftSnapshotManager& operator=(const RaftSnapshotManager&) = delete;

    /**
     * @brief Create and persist a snapshot then compact the Raft log
     *
     * @param log           The Raft log to compact
     * @param snapshot_index The last log index to include in the snapshot
     * @param snapshot_term  The term of the entry at snapshot_index
     * @param state_data     Raw (uncompressed) state-machine data to snapshot
     * @return True after durable publication and compaction, including a retry
     *         with matching existing content. False for conflicts, validation,
     *         I/O or compaction failures.
     * @note A false result can leave a newly published file without advancing
     *       the log. Recovery must select the journal's installed boundary,
     *       not assume the newest file is active. Callers must coordinate
     *       snapshot-directory ownership and retention across managers.
     */
    bool createAndInstall(RaftLog& log,
                          uint64_t snapshot_index,
                          uint64_t snapshot_term,
                          const std::vector<uint8_t>& state_data);

    /**
     * @brief Persist application state and named extension state before log compaction.
     * @param log Raft log whose committed prefix is compacted.
     * @param snapshot_index Last committed entry represented by the snapshot.
     * @param snapshot_term Term of the entry at @p snapshot_index.
     * @param state_data Raw application state; it remains independently compressed
     *        and checksummed.
     * @param extensions At most 64 named opaque state-machine extensions; names
     *        must be non-empty, unique, and at most 128 bytes.
     * @return True only when the complete snapshot is durably installed and the
     *         log is compacted; false on conflicting existing content, validation,
     *         I/O, or compaction failure.
     * @note Each extension has an independent SHA-256 checksum. Older snapshot
     *       files remain readable and contain no extensions. A validated existing
     *       file with matching boundary, payload and extensions can be reused.
     *       A failed operation may leave a published but unactivated file;
     *       recovery must use the journal boundary. Callers must coordinate
     *       snapshot-directory ownership and retention across managers.
     */
    bool createAndInstall(RaftLog& log,
                          uint64_t snapshot_index,
                          uint64_t snapshot_term,
                          const std::vector<uint8_t>& state_data,
                          const RaftSnapshotExtensions& extensions);

    /**
     * @brief Persist a snapshot and compact the Raft state and log together.
     * @param state Raft state whose snapshot metadata must match the compacted log.
     * @param snapshot_index Last committed entry represented by the snapshot.
     * @param snapshot_term Term of the entry at @p snapshot_index.
     * @param state_data Complete opaque state-machine snapshot payload.
     * @return True only when the snapshot is durably installed and the Raft log
     *         and in-memory snapshot metadata are advanced to the same anchor.
     *         False on persistence, validation, or compaction failure; the prior
     *         log boundary remains unchanged.
     * @note This overload does not apply or restore @p state_data in an
     *       application state machine. Callers must provide a complete payload
     *       and arrange its restoration separately. Existing conflicting files
     *       are never replaced; identical valid content can be reused. False may
     *       leave a published but unactivated file. Recovery must use the journal
     *       boundary, and callers must coordinate directory ownership and retention.
     */
    bool createAndInstall(RaftState& state,
                          uint64_t snapshot_index,
                          uint64_t snapshot_term,
                          const std::vector<uint8_t>& state_data);

    /**
     * @brief Persist application and extension state, then compact Raft state.
     * @param state Raft state whose snapshot metadata must match the compacted log.
     * @param snapshot_index Last committed entry represented by the snapshot.
     * @param snapshot_term Term of the entry at @p snapshot_index.
     * @param state_data Raw application state.
     * @param extensions At most 64 named opaque state-machine extensions.
     * @return True only after durable installation and synchronized Raft compaction.
     * @note Extension validation and persistence follow the RaftLog overload.
     *       This method does not apply or restore application state; failure can
     *       leave a published but unactivated file. Recovery must use the journal
     *       boundary. Callers must coordinate directory ownership and retention.
     */
    bool createAndInstall(RaftState& state,
                          uint64_t snapshot_index,
                          uint64_t snapshot_term,
                          const std::vector<uint8_t>& state_data,
                          const RaftSnapshotExtensions& extensions);

    /**
     * @brief Load the most recently persisted snapshot from disk
     * @return The snapshot, or std::nullopt if none exists
     */
    std::optional<RaftSnapshot> loadLatestSnapshot() const;

    /**
     * @brief Load a specific snapshot by its index
     * @param snapshot_index The snapshot index to load
     * @return The snapshot, or std::nullopt if not found
     */
    std::optional<RaftSnapshot> loadSnapshot(uint64_t snapshot_index) const;

    /**
     * @brief Decide whether the log is large enough to warrant compaction
     * @param log  The Raft log to evaluate
     * @return true if compaction should be triggered
     */
    bool shouldCompact(const RaftLog& log) const;

    /**
     * @brief Return the total number of transfer chunks for a snapshot
     * @param snapshot_index Snapshot to query
     * @return Chunk count, or 0 if the snapshot does not exist
     */
    size_t getChunkCount(uint64_t snapshot_index) const;

    /**
     * @brief Retrieve a single transfer chunk of a snapshot
     *
     * The chunk contains a slice of the serialized snapshot file plus a
     * SHA-256 checksum of that slice. The receiver must verify the checksum
     * before accumulating data; if any chunk fails verification the transfer
     * should be restarted from that chunk index.
     *
     * @param snapshot_index Snapshot to read from
     * @param chunk_index    0-based chunk index
     * @return The chunk, or std::nullopt if the snapshot or chunk is not found
     */
    std::optional<RaftSnapshotChunk> getChunk(uint64_t snapshot_index,
                                               uint64_t chunk_index) const;

    /**
     * @brief Validate and durably install a complete snapshot file received in chunks.
     * @param expected_index Snapshot boundary asserted by the authenticated sender.
     * @param expected_term Term at @p expected_index asserted by the sender.
     * @param snapshot_file Complete serialized snapshot file, bounded by
     *        `Config::max_transfer_bytes` with decoded payload bounded by
     *        `Config::max_uncompressed_snapshot_bytes`.
     * @return True after the snapshot is validated and atomically installed, or when
     *         an identical snapshot already exists. False on invalid metadata,
     *         checksum/format errors, size-limit violations, an installation race,
     *         or I/O failures.
     * @note This installs payload bytes only; the caller must assemble and verify
     *       transfer chunks, then coordinate Raft journal installation and
     *       application-state restoration before acknowledging catch-up. Callers
     *       must coordinate snapshot-directory ownership and retention across managers.
     */
    [[nodiscard]] bool installTransferredSnapshot(
        uint64_t expected_index,
        uint64_t expected_term,
        const std::vector<uint8_t>& snapshot_file);

    /**
     * @brief Verify and install a complete snapshot assembled from transfer chunks.
     * @param chunks All chunks for one snapshot in increasing zero-based order.
     *        Every chunk must agree on snapshot index and total count; the final
     *        chunk alone must have @p last_chunk set.
     * @return True after the complete file passes per-chunk and snapshot
     *         validation and is durably installed, or when the identical file
     *         already exists. False on missing, reordered, inconsistent,
     *         corrupt, oversized, or incomplete input; no snapshot is installed.
     * @throws std::bad_alloc if memory for the bounded assembled file cannot be
     *         allocated. Durable storage failures are reported as false.
     * @note The total assembled file is bounded by `Config::max_transfer_bytes`
     *       and decoded payload validation is bounded by
     *       `Config::max_uncompressed_snapshot_bytes`.
     */
    [[nodiscard]] bool installTransferredSnapshot(
        uint64_t expected_index,
        uint64_t expected_term,
        const std::vector<RaftSnapshotChunk>& chunks);

    /**
     * @brief List all persisted snapshot indices (newest first)
      * @return Snapshot indices sorted descending by index.
     */
    std::vector<uint64_t> listSnapshots() const;

    /**
     * @brief Get the snapshot directory path
      * @return Filesystem path used for snapshot storage.
     */
    const std::string& getSnapshotDirectory() const { return config_.snapshot_directory; }

private:
    Config config_;
    mutable std::mutex mutex_;

    bool createAndInstallImpl(const RaftLog& log,
                              uint64_t snapshot_index,
                              uint64_t snapshot_term,
                              const std::vector<uint8_t>& state_data,
                              const RaftSnapshotExtensions& extensions,
                              const std::function<void()>& compact_log);

    std::optional<RaftSnapshot> loadSnapshotLocked(uint64_t snapshot_index) const;

    /** @brief Build file path for a snapshot index. */
    std::string snapshotPath(uint64_t snapshot_index) const;

    /** @brief Remove old snapshots while preserving the anchor and newer transfers. */
    void cleanupOldSnapshots(uint64_t installed_index);

    /** @brief Compute lowercase SHA-256 checksum for input bytes. */
    static std::string computeChecksum(const uint8_t* data, size_t size);
};

}  // namespace sharding
}  // namespace themisdb
