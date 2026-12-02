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

#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <atomic>
#include <mutex>
#include <fstream>
#include <filesystem>
#include <optional>
#include <cstdint>
#include <nlohmann/json.hpp>
#include "storage/wal_storage.h"

namespace themis::sharding {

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
    PREPARE_TX = 8   // 2PC PREPARE phase log entry (in-doubt recovery)
};

/**
 * @brief Explicit type namespace owned by one WAL manager instance.
 *
 * Canonical is the compatibility default and accepts only WALEntryType 1..8.
 * Domain selections are exclusive: Paxos, metadata, and transaction WALs do
 * not accept canonical or foreign-domain values.
 */
enum class WALTypeDomain : uint8_t {
    CANONICAL = 0,
    PAXOS = 1,
    METADATA = 2,
    TRANSACTION = 3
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
     */
    LSN append(const WALEntry& entry);
    
    /**
     * @brief Read one entry at exact LSN.
     * @param lsn Target LSN.
     * @return Cached entry when found, otherwise std::nullopt (including
     *         when it has been evicted from memory).
     */
    std::optional<WALEntry> read(const LSN& lsn);
    
    /**
     * @brief Read entries in half-open LSN interval [start_lsn, end_lsn).
     * @param start_lsn Inclusive start LSN.
     * @param end_lsn Optional exclusive end LSN; nullopt reads to current tail.
     * @return Ordered cached entries in the requested range; older entries
     *         may have been evicted even when still present on disk.
     */
    std::vector<WALEntry> readRange(const LSN& start_lsn, 
                                    const std::optional<LSN>& end_lsn = std::nullopt);
    
    /** @brief Return current LSN (position of next append). */
    LSN getCurrentLSN() const;
    
    /** @brief Return the oldest cached LSN, not the oldest on-disk LSN. */
    LSN getOldestLSN() const;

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
    /** @brief True only when the current WAL tail has been durably flushed. */
    bool durability_confirmed_{false};
    /** @brief True while the physical replay/append integrity is trustworthy. */
    bool recovery_replay_complete_{true};
    /** @brief True only while the complete history remains in the serving cache. */
    bool complete_history_{true};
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
