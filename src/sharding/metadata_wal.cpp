/**
 * @file metadata_wal.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2026 ThemisDB
// Licensed under MIT License
// Phase 2.2: Metadata Shard Durability

#include "sharding/metadata_wal.h"
#include <spdlog/spdlog.h>
#include <filesystem>

namespace themisdb {
namespace sharding {

static_assert(static_cast<int>(MetadataWALEntryType::PUT) == 120);
static_assert(static_cast<int>(MetadataWALEntryType::DELETE_OP) == 121);
static_assert(static_cast<int>(MetadataWALEntryType::UPDATE) == 122);

MetadataWAL::MetadataWAL(const MetadataWALConfig& config)
    : config_(config) {
}

MetadataWAL::~MetadataWAL() {
}

/**
 * @brief Initialize.
 * @return True when the operation succeeds.
 * @details Replaces the active manager only after complete physical replay
 *          and durable-tail confirmation. Any failed reinitialization closes
 *          the previous manager and leaves writes unavailable.
 * @details Calls: std::filesystem::create_directories(), WALManager::flushDurable(),
 *          spdlog::info(), spdlog::error(), what().
 */
bool MetadataWAL::initialize(
    std::function<void(const MetadataWALEntry&)> on_replay) {
    std::lock_guard<std::mutex> lock(wal_mutex_);

    try {
        // Reinitialization is a replacement, not an additional open. Confirm
        // and close the old manager before a candidate touches the same WAL
        // directory. Once reinitialization starts, any failure leaves this
        // wrapper unusable; retaining the old manager would allow writes after
        // a failed recovery.
        if (wal_manager_ && !wal_manager_->flushDurable()) {
            wal_manager_.reset();
            spdlog::error(
                "MetadataWAL reinitialization failed before opening a "
                "replacement: the previous WAL tail could not be confirmed "
                "durable, wal_dir={}",
                config_.wal_directory);
            return false;
        }
        wal_manager_.reset();

        std::filesystem::create_directories(config_.wal_directory);
        std::filesystem::create_directories(config_.snapshot_directory);
        
        // Build and validate a candidate off to the side. Publishing ownership
        // occurs only after complete replay and a durable-tail confirmation.
        themis::sharding::WALManagerConfig wal_config;
        wal_config.wal_directory = config_.wal_directory;
        wal_config.segment_size = config_.segment_size;
        wal_config.sync_on_write = config_.sync_on_write;
        wal_config.write_buffer_size = config_.write_buffer_size;
        wal_config.reject_incomplete_tail = true;
        if (on_replay) {
            wal_config.recovery_callback =
                [callback = std::move(on_replay)](const WALEntry& entry) {
                    callback(MetadataWALEntry::fromWALEntry(entry));
                    return true;
                };
        }
        
        auto candidate = std::make_unique<themis::sharding::WALManager>(
            wal_config, themis::sharding::WALTypeDomain::METADATA);

        if (!candidate->hasCompleteRecoveryReplay()) {
            spdlog::error("MetadataWAL recovery replay is incomplete: wal_dir={}",
                          config_.wal_directory);
            return false;
        }

        if (!candidate->flushDurable()) {
            spdlog::error(
                "MetadataWAL could not confirm a durable recovered tail: wal_dir={}",
                config_.wal_directory);
            return false;
        }

        wal_manager_ = std::move(candidate);
        spdlog::info("MetadataWAL initialized: wal_dir={}, snapshot_dir={}",
                    config_.wal_directory, config_.snapshot_directory);
        
        return true;
    } catch (const std::exception& e) {
        wal_manager_.reset();
        spdlog::error("Exception initializing MetadataWAL: {}", e.what());
        return false;
    }
}

/**
 * @brief Log Put.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), writeEntry().
 */
LSN MetadataWAL::logPut(
    MetadataPartitionKey partition,
    const std::string& key,
    const nlohmann::json& value,
    uint64_t version
) {
    MetadataWALEntry entry;
    entry.type = MetadataWALEntryType::PUT;
    entry.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    entry.partition = partition;
    entry.key = key;
    entry.value = value;
    entry.version = version;
    
    return writeEntry(entry);
}

/**
 * @brief Log Delete.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), writeEntry().
 */
LSN MetadataWAL::logDelete(
    MetadataPartitionKey partition,
    const std::string& key,
    uint64_t version
) {
    MetadataWALEntry entry;
    entry.type = MetadataWALEntryType::DELETE_OP;
    entry.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    entry.partition = partition;
    entry.key = key;
    entry.value = nullptr;  // No value for delete
    entry.version = version;
    
    return writeEntry(entry);
}

/**
 * @brief Log Update.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), writeEntry().
 */
LSN MetadataWAL::logUpdate(
    MetadataPartitionKey partition,
    const std::string& key,
    const nlohmann::json& value,
    uint64_t version
) {
    MetadataWALEntry entry;
    entry.type = MetadataWALEntryType::UPDATE;
    entry.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    entry.partition = partition;
    entry.key = key;
    entry.value = value;
    entry.version = version;
    
    return writeEntry(entry);
}

/**
 * @brief Read Entries.
 * @param[in] start_lsn Input parameter.
 * @return Return value.
 * @details Calls: lock(), spdlog::warn(), readRange(), push_back(), MetadataWALEntry::fromWALEntry(), spdlog::debug(), size(), spdlog::error().
 */
std::vector<MetadataWALEntry> MetadataWAL::readEntries(const LSN& start_lsn) {
    std::lock_guard<std::mutex> lock(wal_mutex_);
    
    std::vector<MetadataWALEntry> entries;
    
    if (!wal_manager_) {
        throw std::runtime_error("metadata WAL manager is not initialized");
    }

    try {
        if (!wal_manager_->hasCompleteRecoveryReplay()) {
            throw std::runtime_error(
                "metadata WAL startup replay is not provably complete");
        }

        const auto oldest_lsn = wal_manager_->getOldestLSN();
        const auto current_lsn = wal_manager_->getCurrentLSN();
        if (start_lsn > current_lsn) {
            throw std::runtime_error("metadata WAL replay start is past the current tail");
        }

        // WALManager's serving cache is bounded. Recovery is complete only if
        // the first required record is retained. LSN (0, 0) means "replay
        // from sequence one" and is therefore not a special exemption.
        // A snapshot at N requires N+1; replay remains inclusive so the
        // already-snapshotted anchor may be applied idempotently when retained.
        const auto first_required_lsn =
            (start_lsn == LSN(0, 0))
                ? LSN(1, 1)
                : LSN(start_lsn.segment, start_lsn.offset + 1);
        if (oldest_lsn > first_required_lsn) {
            throw std::runtime_error(
                "metadata WAL replay start precedes the retained in-memory history");
        }

        auto wal_entries = wal_manager_->readRange(start_lsn, std::nullopt);
        
        // Convert to MetadataWALEntry
        for (const auto& wal_entry : wal_entries) {
            const int wal_type = static_cast<int>(wal_entry.type);
            if (wal_type != 120 && wal_type != 121 && wal_type != 122) {
                throw std::runtime_error("non-metadata entry in metadata WAL manager");
            }
            entries.push_back(MetadataWALEntry::fromWALEntry(wal_entry));
        }
        
        spdlog::debug("Read {} metadata entries from WAL starting at LSN ({}, {})",
                     entries.size(), start_lsn.segment, start_lsn.offset);
    } catch (const std::exception& e) {
        spdlog::error("Exception reading metadata WAL entries: {}", e.what());
        throw std::runtime_error(
            std::string("failed to read metadata WAL entries: ") + e.what());
    }
    
    return entries;
}

/**
 * @brief Flush.
 * @details Calls: lock().
 */
void MetadataWAL::flush() {
    std::lock_guard<std::mutex> lock(wal_mutex_);
    
    if (wal_manager_) {
        wal_manager_->flush();
    }
}

/**
 * @brief Write Entry.
 * @param[in] entry Input parameter.
 * @return Return value.
 * @details Calls: lock(), spdlog::error(), LSN(), toWALEntry(), append(), spdlog::debug(), what().
 */
LSN MetadataWAL::writeEntry(const MetadataWALEntry& entry) {
    std::lock_guard<std::mutex> lock(wal_mutex_);
    
    if (!wal_manager_) {
        spdlog::error("WAL manager not initialized");
        throw std::runtime_error("metadata WAL manager is not initialized");
    }
    
    try {
        // Convert to WALEntry and write
        WALEntry wal_entry = entry.toWALEntry();
        LSN lsn = wal_manager_->append(wal_entry);
        
        spdlog::debug("Logged metadata {} to WAL: partition={}, key={}, version={}, LSN=({}, {})",
                     entry.type == MetadataWALEntryType::PUT ? "PUT" :
                     entry.type == MetadataWALEntryType::DELETE_OP ? "DELETE" : "UPDATE",
                     static_cast<int>(entry.partition),
                     entry.key,
                     entry.version,
                     lsn.segment,
                     lsn.offset);
        
        return lsn;
    } catch (const std::exception& e) {
        spdlog::error("Exception writing metadata WAL entry: {}", e.what());
        throw;
    }
}

} // namespace sharding
} // namespace themisdb

