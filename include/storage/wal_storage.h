/**
 * @file wal_storage.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.46
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include "utils/expected.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace themis {

/**
 * @brief Write-Ahead Log (WAL) for storage durability and crash recovery.
 *
 * WALStorage provides a persistent, append-only log that records every
 * mutation before it is applied to the primary store.  On startup the log
 * is replayed to recover any writes that were not yet flushed.
 *
 * ## Log entry formats (binary, little-endian)
 *
 * New records use format v2:
 *
 *   [4 bytes] v2 magic marker  (0xDCAB1234)
 *   [8 bytes] sequence number (monotonically increasing)
 *   [1 byte]  entry type    (PUT=1, DELETE=2, CHECKPOINT=3)
 *   [4 bytes] key length
 *   [4 bytes] value length (0 for DELETE and CHECKPOINT)
 *   [4 bytes] header CRC32 over magic through value length
 *   [N bytes] key data
 *   [M bytes] value data
 *   [4 bytes] CRC32 over the v2 header and payload
 *   [4 bytes] commit marker (0xC04D17ED)
 *   [8 bytes] committed sequence number
 *   [8 bytes] total v2 frame size
 *   [4 bytes] CRC32 over the commit marker, sequence, and frame size
 *
 * Legacy v1 frames use magic 0xDBAB1234, followed by sequence, type, key and
 * value lengths, payload, and a CRC32 over the header and payload. The first
 * four bytes identify the format; the v2 marker replaces, rather than follows,
 * the v1 marker. Recovery checks the v2 header CRC before using either
 * declared length and requires a valid commit boundary before replay.
 * Existing v1 records remain readable and are not rewritten during upgrade.
 * New records appended after v1 records use v2 and can coexist in a segment.
 * A legacy v1 record whose full header declares bytes beyond EOF is ambiguous
 * between a damaged length and an interrupted append; recovery fails closed
 * and preserves that segment rather than truncating it. A v2 record with a
 * valid header and physically incomplete final body/boundary may be truncated.
 * Downgrading to a v1 binary after v2 records have been appended is unsupported;
 * rollback requires restoring the pre-upgrade WAL/data backup.
 *
 * @warning A v1 full-header tail whose declared lengths exceed the remaining
 *          segment now fails closed without truncation; operators must preserve
 *          the segment and follow the approved recovery/restore procedure.
 *
 * ## Directory ownership
 *
 * A `WALStorage` instance exclusively owns its configured directory for its
 * complete lifetime. `open()` atomically creates or opens a permanent
 * `.themis-wal.lock` file and takes a non-blocking OS lock before enumerating,
 * recovering, truncating, quarantining, or creating segment files. Another
 * open in the same process or another process fails closed until the owning
 * object is destroyed. The lock file is never truncated, renamed, or deleted.
 *
 * This is cooperative-writer fencing: it does not stop software that bypasses
 * `WALStorage` or intentionally modifies the lock/segments. It does not encode
 * a persistent logical stream identity, provide a generation/anchor for
 * migration, or make independent `WALStorage` directories one shared WAL.
 * Existing binaries that predate this lock contract do not participate in
 * ownership checks. A mixed old/new writer deployment therefore requires
 * external fencing or an offline cutover and must not be treated as a safe
 * rolling-upgrade path. While ownership is held, the lock file and containing
 * directory must not be deleted, renamed, or replaced.
 * A filesystem that does not implement the required POSIX advisory-lock or
 * Windows byte-range-lock semantics is not a supported ownership backend.
 * POSIX additionally requires `O_NOFOLLOW`; Windows rejects reparse-point
 * lock files rather than following a symlink.
 *
 * ## Log rotation
 *
 * When the active log file exceeds @c rotation_threshold_bytes, a new log
 * segment is created (e.g. wal_000001.log, wal_000002.log …).  After a
 * successful checkpoint the old segments may be deleted.
 *
 * ## Thread safety
 *
 * All public methods are thread-safe. Internally, all access to the file
 * descriptor (fd_), current segment ID, and segment state is protected by
 * mutex_. Exception safety is guaranteed:
 * - **open()**: Factory method; if openOrCreate() throws, the partial object is cleaned up.
 * - **append operations**: A failed frame write is rolled back to its starting
 *   byte offset before retry is allowed. If rollback itself fails, this instance
 *   rejects further appends until reopened and recovered.
 * - **Destructor (~WALStorage)**: Guarantees fd_ is closed even during exception unwinding.
 *   Uses RAII (ScopedFileDescriptor) for file descriptor lifecycle.
 * - **Segment open/close**: fd_ transitions are atomic; old segment is fsynced and closed
 *   before new segment is activated. fd_=-1 sentinel prevents fd leaks.
 *
 * ## Exception Safety: Strong Guarantee
 *
 * - **open()**: Storage failures return Result; callback exceptions propagate. Factory
 *   success means a valid WALStorage object was returned.
 * - **appendPut/appendDelete/appendBatch()**: Return Result. A failed partial
 *   frame write is truncated to its starting offset; failed truncation disables
 *   further appends on this instance.
 * - **checkpoint()**: Return Result. May write CHECKPOINT entry; fsync is "best-effort"
 *   in timeout cases.
 * - **Destructor**: No-throw; uses lock (may block but never throws).
 */
class WALStorage {
public:
    /** Logical type of a WAL entry. */
    enum class EntryType : uint8_t {
        PUT        = 1,   ///< Key-value write
        DEL        = 2,   ///< Key deletion
        CHECKPOINT = 3,   ///< Flush-point marker
    };

    /** A single recovered WAL entry. */
    struct Entry {
        uint64_t    sequence = 0;
        EntryType   type;
        std::string key;
        std::string value;   // empty for DEL / CHECKPOINT
    };

    /** Recovery status reported by open(). */
    enum class RecoveryStatus {
        Complete,
        TruncatedTail,
        Corrupted,
        TimedOut,
        Failed,
        InProgress,
    };

    /**
     * @brief Structured outcome and progress of scanning the WAL during open().
     *
     * @note In skip-corrupted mode, Corrupted can accompany a successful open;
     *       the affected segment is quarantined and its size contributes to
     *       skipped_bytes. skipped_bytes also includes bytes removed from a
     *       truncated tail. segment is the current or affected segment path.
     * @note Adding fields changes this public structure's layout; binary
     *       consumers must be rebuilt when upgrading.
     */
    struct RecoveryResult {
        RecoveryStatus status = RecoveryStatus::Complete;
        uint64_t last_valid_lsn = 0;
        uint64_t skipped_bytes = 0;
        std::string segment;
        uint64_t recovered_entries = 0;
        uint64_t bytes_processed = 0;
        uint64_t total_bytes = 0;
        uint64_t segment_id = 0;
        uint64_t total_segments = 0;
        uint64_t elapsed_ms = 0;
        std::string error_message;
    };

    /** Policy for handling corrupt WAL segments. */
    enum class RecoveryMode {
        Strict,
        SkipCorrupted,
    };

    /** Configuration options. */
    struct Config {
        std::string dir;                              ///< Directory for WAL segment files
        uint64_t    rotation_threshold_bytes = 64 * 1024 * 1024; ///< Rotate at 64 MiB
        bool        fsync_on_write = true;            ///< fsync every individual entry (max durability)
        RecoveryMode recovery_mode = RecoveryMode::Strict; ///< Strictly reject corruption unless explicitly overridden
        std::chrono::milliseconds recovery_timeout{0}; ///< Zero means no recovery timeout
        /** Reject an incomplete tail without modifying or quarantining it,
         *  including on subsequent opens and in SkipCorrupted mode. */
        bool reject_incomplete_tail = false;
        /** Reject oversized keys before allocating replay memory. */
        uint32_t max_key_bytes = 0xFFFFFFFFu;
        /** Reject oversized values before allocating replay memory. */
        uint32_t max_value_bytes = 0xFFFFFFFFu;
    };

    /**
     * @brief A batch entry passed to appendBatch().
     *
     * Using a dedicated BatchEntry (rather than Entry) avoids confusion with
     * the sequence-bearing Entry returned during recovery replay.
     */
    struct BatchEntry {
        EntryType        type;
        std::string_view key;
        std::string_view value;   ///< empty for DEL
    };

    /**
     * @brief Callback type for recovery replay.
     *
     * Called once per WAL entry during open().  Return @c false to abort
     * replay early (e.g. on an unrecoverable application error); in this case
     * open() fails and does not return a usable WALStorage instance.
     */
    using RecoveryCallback = std::function<bool(const Entry&)>;

    /**
     * @brief Observer for structured recovery progress and terminal status.
     * @note Called synchronously during recovery, including after each
     *       successfully applied record. Implementations should be fast and
     *       must not throw; retain a copy if the report must outlive the call.
     */
    using RecoveryProgressCallback = std::function<void(const RecoveryResult&)>;

    /**
     * @brief Open (or create) the WAL in the given directory.
     *
     * On first open, an empty WAL is created.
     * On subsequent opens, existing segments are replayed via @p on_recover.
     *
     * @param config  WAL configuration (directory, rotation, fsync, recovery policy).
     * @param on_recover  Callback invoked for each recovered entry; may be null.
     * @param recovery_result Optional structured recovery status and diagnostics,
     *                        populated on success and returned failures.
     * @return Result<std::unique_ptr<WALStorage>> on success, Error on failure.
     *         Corrupt records, recovery timeouts, I/O errors, or a callback
     *         that aborts replay are reported as errors. Directory ownership
     *         conflicts (including another open in the same process) also
     *         report an error. A physically
     *         incomplete final v2 header is truncated only when its available
     *         bytes match the v2 magic prefix; an incomplete v2 body/boundary
     *         is truncatable only after its full header checksum validates.
     *         An ambiguous full-header v1 tail fails closed and remains
     *         unchanged. Corruption is skipped only in SkipCorrupted mode,
     *         after the affected segment is quarantined.
     * @note Segment activation flushes directory metadata through the
     *       directory ancestry and fails on sync errors: POSIX uses `fsync()`,
     *       while Windows uses `FlushFileBuffers()` on directory handles.
     *       This establishes the operating-system durability barrier but does
     *       not claim behavior of storage hardware or controller caches beyond
     *       that platform primitive.
     */
    static Result<std::unique_ptr<WALStorage>> open(
        const Config& config,
        RecoveryCallback on_recover = nullptr,
        RecoveryResult* recovery_result = nullptr
    );

    /**
     * @brief Open a WAL and observe recovery progress without retaining a report.
     * @param config WAL configuration.
     * @param on_recover Callback invoked for each recovered entry; may be null.
     * @param on_progress Synchronous observer called after each successfully
     *                    replayed record and at terminal status. It should be
     *                    fast and must not throw.
     * @return WAL instance on success, or an error for recovery/storage failure.
     * @throws Any exception thrown by either callback; completed recovery
     *         callback side effects are not rolled back.
     */
    static Result<std::unique_ptr<WALStorage>> open(
        const Config& config,
        RecoveryCallback on_recover,
        RecoveryProgressCallback on_progress
    );

    /**
     * @brief Open a WAL and provide structured recovery diagnostics.
     *
     * On first open, an empty WAL is created. Existing segments are replayed
     * before the active segment is reopened for appends.
     *
     * @param config WAL configuration (directory, rotation threshold, fsync,
     *               and total recovery timeout in milliseconds; zero disables
     *               the timeout).
     * @param on_recover Callback invoked for each recovered entry; may be null.
     * @param on_progress Optional synchronous observer called after each
     *                    successfully replayed record and at terminal status.
     *                    It should be fast and must not throw.
     * @param recovery_result Optional output populated on success and returned
     *                        failures, including the valid replay prefix,
     *                        byte/segment counters, elapsed time, and error.
     * @return WAL instance on success, or an error for corruption, timeout,
     *         I/O failure, or callback abort. A partial v2 header is truncated
     *         only when the available bytes match its magic prefix. A v2 tail
     *         with a valid header checksum and incomplete body/commit boundary
     *         is truncated only in the latest segment, after checking for a
     *         later complete record. A full-header v1 tail whose declared
     *         lengths exceed EOF fails closed without changing the segment
     *         because corruption cannot be distinguished from an interrupted v1 append.
     *         Incomplete data in an earlier segment is corruption.
     *         Non-complete outcomes are emitted to the storage audit channel.
     * @note The deadline spans all replayed segments. Blocking file I/O and
     *       callbacks cannot be interrupted; overrun is reported at the next
     *       check after the operation returns.
     * @throws Any exception thrown by either callback; completed recovery
     *         callback side effects are not rolled back.
     */
    static Result<std::unique_ptr<WALStorage>> open(
        const Config& config,
        RecoveryCallback on_recover,
        RecoveryProgressCallback on_progress,
        RecoveryResult* recovery_result
    );

    ~WALStorage();

    // Not copyable or movable after construction.
    WALStorage(const WALStorage&) = delete;
    WALStorage& operator=(const WALStorage&) = delete;

    // ── Write operations ──────────────────────────────────────────────────

    /**
     * @brief Append a PUT entry to the active WAL segment.
     *
     * Stores the key/value pair durably according to the current fsync policy,
     * then assigns the next monotonically increasing sequence number.
     *
     * @param key Logical key to persist. Empty keys are rejected by the WAL layer
     *            and reported as an error in the returned Result.
     * @param value Value payload to store. Empty values are permitted and are
     *              serialized as a valid zero-length payload.
     * @return The assigned sequence number on success, or an error describing
     *         why the append could not be completed.
     * @note This API does not throw; failures are surfaced through Result.
     */
    Result<uint64_t> appendPut(std::string_view key, std::string_view value);

    /**
     * @brief Append a DELETE entry to the active WAL segment.
     *
     * The delete is treated as a durable tombstone and will be replayed during
     * recovery to remove any prior value for @p key.
     *
     * @param key Logical key to remove. Empty keys are rejected and reported as
     *            an error in the returned Result.
     * @return The assigned sequence number on success, or an error describing
     *         why the delete could not be serialized.
     * @note This API does not throw; failures are surfaced through Result.
     */
    Result<uint64_t> appendDelete(std::string_view key);

    /**
     * @brief Group-commit: write multiple entries with a single fsync.
     *
     * All entries in @p entries are serialised and written in sequence, then
     * the WAL file is fsynced exactly once (when Config::fsync_on_write is true).
     * This amortises fsync overhead across many writes, allowing sustained
     * throughput in the 100k+ ops/s range while retaining ACID durability.
     *
     * If the batch spans a segment boundary, a rotation is performed between
     * segments and each segment is individually fsynced before rotation.
     *
     * @param entries  Non-empty span of entries to write atomically.
     * @return The sequence number of the *last* entry in the batch, or an error.
     */
    Result<uint64_t> appendBatch(std::vector<BatchEntry> entries);

    /**
     * @brief Read a bounded, checksum-verified physical suffix.
     * @param start_sequence First physical WAL sequence to include.
     * @param max_records Maximum records returned; zero rejects the read.
     * @param max_bytes Maximum serialized value bytes returned; zero rejects.
     * @return Ordered contiguous entries, possibly truncated at the configured
     *         record/byte bound. A missing requested sequence, corruption, I/O
     *         failure or incomplete physical tail returns an error.
     * @note The current open segment is read while holding the WAL mutex, so
     *       concurrent append mutation cannot change the sampled range.
     *       No recovery-time tail truncation is permitted by this API.
     */
    [[nodiscard]] Result<std::vector<Entry>> readRange(
        uint64_t start_sequence,
        size_t max_records,
        size_t max_bytes);

    /**
     * @brief Write a CHECKPOINT entry and optionally delete old segments.
     *
     * After a successful checkpoint the primary store is guaranteed to
     * contain all mutations up to the returned sequence number.
     * Old WAL segments whose highest sequence number is ≤ the checkpoint
     * sequence may be safely removed.
     *
     * @param delete_old_segments  If true, remove fully-checkpointed segments.
     * @return The sequence number of the checkpoint entry.
     */
    Result<uint64_t> checkpoint(bool delete_old_segments = true);

    // ── Accessors ─────────────────────────────────────────────────────────

    /**
      * @brief Return the highest sequence number assigned to any WAL entry.
      *
      * This value reflects the latest successfully appended record and is used to
      * determine how far the log has advanced.
      *
      * @return The most recent sequence number, or 0 when the WAL is empty.
      */
    uint64_t lastSequence() const;

    /**
      * @brief Return the number of WAL segment files currently present on disk.
      *
      * This count includes the active segment and any retained historical segments
      * that have not yet been cleaned up by checkpoint rotation.
      *
      * @return Number of WAL segment files currently present for this instance.
      */
    size_t segmentCount() const;

    /**
      * @brief Flush buffered writes to the OS file layer.
      *
      * The call guarantees that all pending writes are handed off to the OS, but
      * it does not guarantee the underlying storage device has physically
      * committed the data to stable media unless the fsync policy is enabled.
      *
      * @return Empty success result, or an error if the flush could not complete.
      */
    Result<void> flush();

    // ── Key encoding helpers (public for testing) ─────────────────────────

    /**
      * @brief Build the canonical on-disk file name for a WAL segment.
      *
      * Segment IDs are zero-padded to six digits to provide stable ordering in
      * filesystem listings.
      *
      * @param segment_id Monotonic segment identifier to encode into the filename.
      * @return Canonical segment filename in the form `wal_000001.log`.
      */
    static std::string segmentName(uint64_t segment_id);

    /**
      * @brief Parse the segment identifier from a WAL filename.
      *
      * The helper accepts the canonical naming scheme emitted by
      * segmentName() and returns the numeric segment ID. Invalid or unexpected
      * names return 0.
      *
      * @param filename Candidate WAL filename to parse.
      * @return Parsed segment ID, or 0 when the filename is malformed.
      */
    static uint64_t parseSegmentId(const std::string& filename);

private:
    class DirectoryLock;

    explicit WALStorage(const Config& cfg);

    Result<void> openOrCreate(RecoveryCallback& on_recover,
                              const RecoveryProgressCallback& on_progress,
                              RecoveryResult& recovery_result,
                              std::chrono::steady_clock::time_point recovery_started_at);
    Result<void> replaySegment(const std::string& path,
                               RecoveryCallback& cb,
                               RecoveryResult& recovery_result,
                               std::chrono::steady_clock::time_point recovery_started_at,
                               const RecoveryProgressCallback& on_progress,
                               bool allow_incomplete_tail,
                               uint64_t segment_id);
    Result<void> rotateIfNeeded();
    Result<void> openNewSegment(uint64_t segment_id);
    Result<uint64_t> appendEntry(EntryType type,
                                  std::string_view key,
                                  std::string_view value);
    // Write one entry to fd_ without taking the mutex or calling syncIfRequired().
    // Caller must hold mutex_ and handle rotation/fsync externally.
    Result<uint64_t> appendEntryLocked(EntryType type,
                                        std::string_view key,
                                        std::string_view value);
    Result<void> syncIfRequired();

    Config                config_;
    mutable std::mutex    mutex_;
    int                   fd_{-1};            // current segment file descriptor
    uint64_t              current_segment_{0};// index of current segment file
    uint64_t              segment_bytes_{0};  // bytes written to current segment
    uint64_t              next_seq_{1};       // next sequence number to assign
    bool                  append_blocked_{false}; // rollback failed after a partial write

    // Track segment IDs present on disk for cleanup
    /** @brief Existing directory anchor through which first-open namespace
     *         metadata must be flushed. */
    std::string directory_sync_floor_;
    std::vector<uint64_t> segments_;

    // Held from successful directory acquisition until the storage object is
    // destroyed, including during recovery, segment close, and unwind.
    std::unique_ptr<DirectoryLock> ownership_lock_;
};

} // namespace themis
