/**
 * @file metadata_wal.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2026 ThemisDB
// Licensed under MIT License
// Phase 2.2: Metadata Shard Durability

#pragma once

#include "sharding/wal_manager.h"
#include "sharding/metadata_shard.h"
#include <string>
#include <memory>
#include <optional>
#include <vector>
#include <mutex>
#include <functional>
#include <nlohmann/json.hpp>

namespace themisdb {
namespace sharding {

using LSN = themis::sharding::LSN;
using WALEntry = themis::sharding::WALEntry;
using WALEntryType = themis::sharding::WALEntryType;

/** @brief Metadata-specific WAL operation types persisted in shared WAL stream. */
enum class MetadataWALEntryType {
    PUT = 120,     // Put metadata entry
    DELETE_OP = 121,  // Delete metadata entry
    UPDATE = 122   // Update existing entry
};

/** @brief Metadata operation record stored/replayed via WAL manager. */
struct MetadataWALEntry {
    /** @brief LSN assigned by underlying WAL manager. */
    LSN lsn;
    /** @brief Metadata operation kind (PUT/DELETE/UPDATE). */
    MetadataWALEntryType type;
    /** @brief Operation timestamp in milliseconds since epoch. */
    uint64_t timestamp;
    /** @brief Metadata partition owning the key. */
    MetadataPartitionKey partition;
    /** @brief Metadata key affected by the operation. */
    std::string key;
    /** @brief JSON payload for PUT/UPDATE (null for delete). */
    nlohmann::json value;
    /** @brief Version carried for conflict-resolution/order checks. */
    uint64_t version;
    
    /** @brief Convert metadata entry into generic WALEntry for persistence. */
    WALEntry toWALEntry() const {
        WALEntry entry;
        entry.type = static_cast<WALEntryType>(type);
        entry.timestamp = timestamp;
        entry.data = {
            {"partition", static_cast<int>(partition)},
            {"key", key},
            {"value", value},
            {"version", version}
        };
        return entry;
    }
    
    /**
     * @brief Validate and reconstruct a metadata WAL payload.
     * @details Required producer fields must have recovery-compatible types and
     *          partition must be a defined MetadataPartitionKey. Unknown JSON
     *          fields remain tolerated for compatible dedicated histories.
     * @throws std::invalid_argument for a type, field or partition that cannot
     *         be reconstructed safely.
     */
    static MetadataWALEntry fromWALEntry(const WALEntry& entry) {
        const auto raw_type = static_cast<uint8_t>(entry.type);
        if (raw_type != 120 && raw_type != 121 && raw_type != 122) {
            throw std::invalid_argument("Not a metadata WAL entry");
        }
        if (!entry.data.is_object()) {
            throw std::invalid_argument("Metadata WAL payload must be an object");
        }
        if (!entry.data.contains("partition") ||
            !entry.data.contains("key") ||
            !entry.data.contains("value") ||
            !entry.data.contains("version")) {
            throw std::invalid_argument(
                "Metadata WAL payload is missing a required field");
        }

        const auto& partition_value = entry.data["partition"];
        if (!partition_value.is_number_integer() &&
            !partition_value.is_number_unsigned()) {
            throw std::invalid_argument(
                "Metadata WAL partition must be an integer");
        }
        uint64_t partition_number = 0;
        if (partition_value.is_number_unsigned()) {
            partition_number = partition_value.get<uint64_t>();
        } else {
            const auto signed_partition = partition_value.get<int64_t>();
            if (signed_partition < 0) {
                throw std::invalid_argument(
                    "Metadata WAL partition is outside the supported range");
            }
            partition_number = static_cast<uint64_t>(signed_partition);
        }
        if (partition_number >
            static_cast<uint64_t>(
                static_cast<int>(MetadataPartitionKey::CONFIGURATION))) {
            throw std::invalid_argument(
                "Metadata WAL partition is outside the supported range");
        }
        if (!entry.data["key"].is_string()) {
            throw std::invalid_argument("Metadata WAL key must be a string");
        }

        const auto& version_value = entry.data["version"];
        if (!version_value.is_number_integer() &&
            !version_value.is_number_unsigned()) {
            throw std::invalid_argument(
                "Metadata WAL version must be an integer");
        }
        uint64_t version = 0;
        if (version_value.is_number_unsigned()) {
            version = version_value.get<uint64_t>();
        } else {
            const auto signed_version = version_value.get<int64_t>();
            if (signed_version < 0) {
                throw std::invalid_argument(
                    "Metadata WAL version must be non-negative");
            }
            version = static_cast<uint64_t>(signed_version);
        }

        MetadataWALEntry metadata_entry;
        metadata_entry.lsn = entry.lsn;
        metadata_entry.type = static_cast<MetadataWALEntryType>(entry.type);
        metadata_entry.timestamp = entry.timestamp;
        metadata_entry.partition = static_cast<MetadataPartitionKey>(
            static_cast<int>(partition_number));
        metadata_entry.key = entry.data["key"].get<std::string>();
        metadata_entry.value = entry.data["value"];
        metadata_entry.version = version;
        return metadata_entry;
    }
};

/** @brief Configuration for metadata WAL persistence and snapshot cadence. */
struct MetadataWALConfig {
    /**
     * @brief Directory storing dedicated WAL segment files.
     * @note Must be empty in shared mode. It remains unchanged for dedicated
     *       metadata WALs and is never migrated into a shared owner.
     */
    std::string wal_directory;
    /** @brief Directory storing metadata snapshot files. */
    std::string snapshot_directory;
    /**
     * @brief Explicit opt-in physical owner for one registered metadata stream.
     * @note The caller owns the lifetime and no shared owner is created here.
     */
    std::shared_ptr<themis::sharding::WALManagerSharedOwner> shared_wal_owner;
    /** @brief Stable stream identity registered in shared_wal_owner. */
    std::string shared_wal_stream_id;
    /** @brief Metadata shard identity bound to the registered stream. */
    std::string shard_id;
    
    // WAL settings
    /** @brief Maximum bytes per WAL segment before rotation. */
    size_t segment_size = 16 * 1024 * 1024;  // 16 MB
    /** @brief Buffered write threshold before flush. */
    size_t write_buffer_size = 64 * 1024;    // 64 KB
    /** @brief Flush stream on each write for stronger durability. */
    bool sync_on_write = true;
    /**
     * @brief Decoded WAL-entry serving-cache limit.
     * @details Defaults to 10,000. This only bounds `readEntries()` serving;
     *          complete physical startup replay remains enabled. Evicted
     *          prefixes make `readEntries()` fail closed instead of returning a
     *          suffix. A value of zero retains no entries; it does not mean
     *          unlimited retention.
     */
    size_t max_in_memory_entries = 10'000;
    
    // Snapshot settings
    /** @brief Operation count threshold triggering snapshot recommendation. */
    uint64_t snapshot_interval = 10000;  // Snapshot every 10K operations
    /** @brief Maximum number of retained snapshot files. */
    size_t max_snapshots = 10;           // Keep last 10 snapshots
};

/**
 * @brief Metadata Write-Ahead Log
 * 
 * Provides durable logging for metadata operations to enable crash recovery.
 * Similar to PaxosWAL but optimized for metadata workloads.
 */
class MetadataWAL {
public:
    /** @brief Construct metadata WAL wrapper over shared WAL manager primitives. */
    explicit MetadataWAL(const MetadataWALConfig& config);
    /** @brief Destructor for metadata WAL wrapper. */
    ~MetadataWAL();
    
    /**
     * @brief Initialize the WAL and synchronously replay its physical history.
     * @param on_replay Optional callback for decoded records in WAL order;
     *                  invoked only during this call, before cache eviction.
     * @return False on initialization, decoding, or callback failure.
     * @post On success, the only active WAL manager has complete physical
     *       replay state and a confirmed durable tail.
     * @note Reinitialization first closes the previous manager, so this
     *       instance never overlaps two owned writers. After a
     *       false return, including a callback exception, this instance remains
     *       closed and append/read operations fail until a later successful
     *       initialization.
     * @note Callback side effects are not rolled back; callers should stage
     *       state until initialization succeeds.
     * @note In shared mode a callback exception or rejection globally poisons
     *       the physical owner. Strict reopen recovery is required before any
     *       registered stream can append again.
     * @note The metadata payload decoder always runs, including when on_replay
     *       is empty, so malformed records cannot publish as recovered state.
     * @warning The replay callback is invoked while wal_mutex_ is held and is
     *          not reentrant. It must not call any method of this MetadataWAL
     *          instance and must not acquire locks through a callback path
     *          that can synchronously re-enter this instance.
     * @thread_safety Serialized with read, append and flush operations.
     */
    [[nodiscard]] bool initialize(
        std::function<void(const MetadataWALEntry&)> on_replay = {});
    
    /**
     * @brief Log a PUT operation
     * @param partition Metadata partition
     * @param key Metadata key
     * @param value Metadata value
     * @param version Version number
     * @return LSN of the log entry
     * @throws std::invalid_argument when the metadata record cannot be
     *         decoded by the canonical recovery codec; validation occurs
     *         before physical I/O.
     */
    LSN logPut(
        MetadataPartitionKey partition,
        const std::string& key,
        const nlohmann::json& value,
        uint64_t version
    );
    
    /**
     * @brief Log a DELETE operation
     * @param partition Metadata partition
     * @param key Metadata key
     * @param version Version number
     * @return LSN of the log entry
     * @throws std::invalid_argument when the metadata record cannot be
     *         decoded by the canonical recovery codec; validation occurs
     *         before physical I/O.
     */
    LSN logDelete(
        MetadataPartitionKey partition,
        const std::string& key,
        uint64_t version
    );
    
    /**
     * @brief Log an UPDATE operation
     * @param partition Metadata partition
     * @param key Metadata key
     * @param value New metadata value
     * @param version Version number
     * @return LSN of the log entry
     * @throws std::invalid_argument when the metadata record cannot be
     *         decoded by the canonical recovery codec; validation occurs
     *         before physical I/O.
     */
    LSN logUpdate(
        MetadataPartitionKey partition,
        const std::string& key,
        const nlohmann::json& value,
        uint64_t version
    );
    
    /**
     * @brief Read WAL entries starting from a given LSN
     * @param start_lsn Starting LSN (inclusive)
     * @return Vector of metadata WAL entries.
     * @note Shared mode proves the complete retained stream serving history;
     *       physical LSN gaps assigned to other registered streams are valid.
     *       Cache eviction makes this API fail closed even though startup
     *       callback recovery may already have completed.
     * @throws std::runtime_error if the WAL is unavailable or cannot be
     *         decoded as a complete metadata-domain replay from start_lsn.
     *         An evicted prefix is an error, including start_lsn (0, 0).
     */
    std::vector<MetadataWALEntry> readEntries(const LSN& start_lsn);
    
    /** @brief Flush pending WAL bytes to underlying manager stream. */
    void flush();
    
    /**
     * @brief Check if snapshot should be created
     * @param operations_count Number of operations since last snapshot
     * @return true if snapshot should be created
     */
    bool shouldCreateSnapshot(uint64_t operations_count) const {
        return operations_count >= config_.snapshot_interval;
    }
    
    /** @brief Return effective metadata WAL configuration. */
    const MetadataWALConfig& getConfig() const { return config_; }
    
private:
    /** @brief Internal helper to append one metadata WAL entry. */
    LSN writeEntry(const MetadataWALEntry& entry);
    
    MetadataWALConfig config_;
    std::unique_ptr<themis::sharding::WALManager> wal_manager_;
    std::mutex wal_mutex_;
};

} // namespace sharding
} // namespace themisdb

