/**
 * @file metadata_shard.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/metadata_shard.h"
#include "sharding/metadata_wal.h"
#include "sharding/metadata_snapshot.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <limits>

namespace themisdb {
namespace sharding {

/**
 * @brief Make Cache Key.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Calls: std::to_string().
 */
static std::string makeCacheKey(MetadataPartitionKey partition, const std::string& key) {
    return std::to_string(static_cast<int>(partition)) + ":" + key;
}

namespace {

using MetadataStorage =
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>>;

struct MetadataRecoveryState {
    MetadataStorage storage;
    LSN last_lsn{0, 0};
};

void applyRecoveredMetadata(MetadataRecoveryState& state,
                            const MetadataWALEntry& entry) {
    if (entry.type == MetadataWALEntryType::PUT ||
        entry.type == MetadataWALEntryType::UPDATE) {
        MetadataEntry metadata_entry;
        metadata_entry.key = entry.key;
        metadata_entry.value = entry.value;
        metadata_entry.partition = entry.partition;
        metadata_entry.version = entry.version;
        metadata_entry.created_at = std::chrono::system_clock::now();
        metadata_entry.updated_at = metadata_entry.created_at;
        state.storage[entry.partition][entry.key] = std::move(metadata_entry);
    } else if (entry.type == MetadataWALEntryType::DELETE_OP) {
        const auto partition = state.storage.find(entry.partition);
        if (partition != state.storage.end()) {
            partition->second.erase(entry.key);
        }
    } else {
        throw std::runtime_error("invalid metadata WAL operation");
    }
    state.last_lsn = entry.lsn;
}

} // namespace

MetadataShard::MetadataShard(
    const MetadataShardConfig& config,
    std::shared_ptr<ConsensusModule> consensus
)
    : config_(config)
    , consensus_(consensus)
    , running_(false)
    , initialized_(false)
    , total_reads_(0)
    , total_writes_(0)
    , cache_hits_(0)
    , cache_misses_(0)
    , operations_since_snapshot_(0)
    , last_applied_lsn_(LSN(0, 0)) {
    
    // Initialize bounded cache
    if (config_.enable_cache) {
        themis::cache::BoundedLRUCache::Config cache_config;
        cache_config.max_entries = config_.cache_size;
        cache_config.ttl = config_.cache_ttl;
        cache_config.enable_statistics = true;
        
        cache_ = std::make_unique<themis::cache::BoundedLRUCache>(cache_config);
        
        spdlog::info("MetadataShard {} initialized with bounded cache (max: {} entries, ttl: {}s)",
                    config_.shard_id, cache_config.max_entries, cache_config.ttl.count());
    }
    
    // Persistence is explicitly opt-in. An enabled but invalid configuration
    // is an initialization error, never an implicit conversion to volatile
    // mode.
    const bool requested_shared_mode =
        static_cast<bool>(config_.shared_wal_owner) ||
        !config_.shared_wal_stream_id.empty();
    if (!config_.enable_persistence && requested_shared_mode) {
        initialization_error_ =
            "metadata shared WAL configuration requires persistence";
        spdlog::error("Failed to configure MetadataShard persistence: {}",
                      initialization_error_);
    } else if (config_.enable_persistence && config_.data_dir.empty()) {
        initialization_error_ = "persistence enabled without a data_dir";
        spdlog::error("Failed to configure MetadataShard persistence: {}",
                      initialization_error_);
    } else if (config_.enable_persistence) {
        try {
            const bool shared_mode = static_cast<bool>(config_.shared_wal_owner);
            const bool has_shared_stream =
                !config_.shared_wal_stream_id.empty();
            if (shared_mode != has_shared_stream) {
                throw std::invalid_argument(
                    "metadata persistence shared owner and stream identity "
                    "must be configured together");
            }
            if (shared_mode && config_.shard_id.empty()) {
                throw std::invalid_argument(
                    "metadata shared WAL mode requires a shard identity");
            }

            // Initialize WAL
            MetadataWALConfig wal_config;
            wal_config.snapshot_directory = config_.data_dir + "/snapshots";
            if (shared_mode) {
                wal_config.shared_wal_owner = config_.shared_wal_owner;
                wal_config.shared_wal_stream_id =
                    config_.shared_wal_stream_id;
                wal_config.shard_id = config_.shard_id;
                wal_config.sync_on_write = true;
            } else {
                wal_config.wal_directory = config_.data_dir + "/wal";
            }
            wal_config.max_in_memory_entries =
                config_.max_wal_in_memory_entries;
            wal_config.snapshot_interval = config_.snapshot_interval;
            wal_config.max_snapshots = config_.max_snapshots;
            
            wal_ = std::make_unique<MetadataWAL>(wal_config);
            
            // Initialize snapshot manager
            snapshot_manager_ = std::make_unique<MetadataSnapshotManager>(
                wal_config.snapshot_directory,
                config_.max_snapshots
            );
            
            spdlog::info("MetadataShard {} initialized with persistence: wal_mode={}, snapshot_dir={}",
                        config_.shard_id,
                        shared_mode
                            ? "shared stream " + config_.shared_wal_stream_id
                            : "dedicated " + wal_config.wal_directory,
                        wal_config.snapshot_directory);
        } catch (const std::exception& e) {
            initialization_error_ = e.what();
            spdlog::error("Failed to configure MetadataShard persistence: {}", e.what());
            wal_.reset();
            snapshot_manager_.reset();
        }
    }
}

MetadataShard::~MetadataShard() {
    stop();
}

/**
 * @brief Initialize.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::info(), spdlog::warn(), reset(), recoverFromWAL().
 */
bool MetadataShard::initialize() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    initialized_.store(false);
    spdlog::info("Initializing MetadataShard {}", config_.shard_id);

    if (!config_.enable_persistence && !initialization_error_.empty()) {
        spdlog::error("MetadataShard persistence configuration is invalid: {}",
                      initialization_error_);
        return false;
    }

    if (config_.enable_persistence &&
        (!wal_ || !snapshot_manager_ || !initialization_error_.empty())) {
        spdlog::error("MetadataShard persistence configuration is unavailable: {}",
                      initialization_error_.empty()
                          ? "WAL or snapshot manager was not constructed"
                          : initialization_error_);
        return false;
    }

    if (config_.enable_persistence && config_.enforce_strong_consistency) {
        initialization_error_ =
            "persistent strong-consistency metadata lacks a durable consensus/replay contract";
        spdlog::error("MetadataShard {} cannot initialize: {}",
                      config_.shard_id, initialization_error_);
        return false;
    }

    if (wal_) {
        try {
            if (!snapshot_manager_->listSnapshots().empty()) {
                throw std::runtime_error(
                    "metadata snapshot has no verified durable WAL anchor");
            }
        } catch (const std::exception& e) {
            initialization_error_ = e.what();
            spdlog::error("MetadataShard snapshot check failed: {}", e.what());
            return false;
        }

        auto recovered = std::make_shared<MetadataRecoveryState>();
        for (auto partition : config_.partitions) {
            recovered->storage.try_emplace(partition);
        }
        if (!wal_->initialize([recovered](const MetadataWALEntry& entry) {
                applyRecoveredMetadata(*recovered, entry);
            })) {
            initialization_error_ = "MetadataWAL initialization or startup replay failed";
            spdlog::error("Failed to initialize MetadataShard WAL; shard will not start");
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(storage_mutex_);
            storage_ = std::move(recovered->storage);
            last_applied_lsn_ = recovered->last_lsn;
        }
        if (cache_) {
            cache_->clear();
        }
    } else {
        for (auto partition : config_.partitions) {
            storage_.try_emplace(partition, std::map<std::string, MetadataEntry>{});
        }
    }

    initialization_error_.clear();
    initialized_.store(true);
    return true;
}

/**
 * @brief Start.
 * @return True when the operation succeeds.
 * @details Calls: load(), spdlog::warn(), spdlog::info(), store().
 */
bool MetadataShard::start() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        spdlog::error("Cannot start MetadataShard {}: initialization did not complete",
                      config_.shard_id);
        return false;
    }

    if (running_.load()) {
        spdlog::warn("MetadataShard {} already running", config_.shard_id);
        return false;
    }
    
    spdlog::info("Starting MetadataShard {}", config_.shard_id);
    running_.store(true);
    
    return true;
}

/**
 * @brief Stop.
 * @details Calls: load(), spdlog::info(), store(), clear().
 */
void MetadataShard::stop() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!running_.load()) {
        return;
    }
    
    spdlog::info("Stopping MetadataShard {}", config_.shard_id);
    running_.store(false);
    
    // Clear cache
    if (cache_) {
        cache_->clear();
    }
}

std::optional<MetadataEntry> MetadataShard::get(
    MetadataPartitionKey partition,
    const std::string& key
) const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        throw std::runtime_error(
            "metadata shard is unavailable: " +
            (initialization_error_.empty()
                 ? std::string("initialization not complete")
                 : initialization_error_));
    }

    total_reads_.fetch_add(1, std::memory_order_relaxed);
    
    // Try cache first
    if (cache_) {
        std::string cache_key = makeCacheKey(partition, key);
        auto cached = cache_->get(cache_key);
        if (cached.has_value()) {
            cache_hits_.fetch_add(1, std::memory_order_relaxed);
            return MetadataEntry::fromJson(*cached);
        }
        cache_misses_.fetch_add(1, std::memory_order_relaxed);
    }
    
    // Check storage
    /**
     * @brief Lock.
     * @param[in] storage_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(storage_mutex_);
    
    auto partition_it = storage_.find(partition);
    if (partition_it == storage_.end()) {
        return std::nullopt;
    }
    
    auto entry_it = partition_it->second.find(key);
    if (entry_it == partition_it->second.end()) {
        return std::nullopt;
    }
    
    // Cache the entry
    if (cache_) {
        std::string cache_key = makeCacheKey(partition, key);
        cache_->put(cache_key, entry_it->second.toJson());
    }
    
    return entry_it->second;
}

/**
 * @brief Put.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Writes the WAL before consensus and local application.
 */
bool MetadataShard::put(
    MetadataPartitionKey partition,
    const std::string& key,
    const nlohmann::json& value
) {
    std::unique_lock<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        spdlog::error("Rejecting metadata PUT: shard {} is not initialized",
                      config_.shard_id);
        return false;
    }

    total_writes_.fetch_add(1, std::memory_order_relaxed);
    
    // Create metadata entry
    MetadataEntry entry;
    entry.key = key;
    entry.value = value;
    entry.partition = partition;
    entry.version = 1;
    entry.created_at = std::chrono::system_clock::now();
    entry.updated_at = entry.created_at;

    {
        std::lock_guard<std::mutex> lock(storage_mutex_);
        const auto partition_it = storage_.find(partition);
        if (partition_it != storage_.end()) {
            const auto it = partition_it->second.find(key);
            if (it != partition_it->second.end()) {
                if (it->second.version == std::numeric_limits<uint64_t>::max()) {
                    spdlog::error("Rejecting metadata PUT: version exhausted for key {}", key);
                    return false;
                }
                entry.version = it->second.version + 1;
                entry.created_at = it->second.created_at;
            }
        }
    }

    // Phase 2.2: Log to WAL if persistence enabled
    if (wal_) {
        try {
            wal_->logPut(partition, key, value, entry.version);
            uint64_t ops = ++operations_since_snapshot_;
            
            if (config_.snapshot_interval != 0 &&
                ops == config_.snapshot_interval) {
                spdlog::warn("Metadata snapshot interval reached; snapshot creation "
                             "is disabled until a durable WAL anchor is available");
            }
        } catch (const std::exception& e) {
            spdlog::error("Failed to log metadata PUT to WAL: {}", e.what());
            initialization_error_ =
                std::string("metadata WAL write failed: ") + e.what();
            initialized_.store(false);
            running_.store(false);
            return false;
        }
    }
    
    // Apply via consensus if available
    if (consensus_ && config_.enforce_strong_consistency) {
        if (!applyChange("PUT", partition, key, value)) {
            return false;
        }
    }
    
    {
        std::lock_guard<std::mutex> lock(storage_mutex_);
        storage_[partition][key] = entry;
    }
    
    // Update cache
    if (cache_) {
        std::string cache_key = makeCacheKey(partition, key);
        cache_->put(cache_key, entry.toJson());
    }
    
    // Copy callbacks while locked, then invoke them without holding
    // operation_mutex_, storage_mutex_ or subscriptions_mutex_. Subscribers
    // may safely perform reentrant reads, writes, stop(), or subscribe().
    std::vector<std::function<void(const MetadataEntry&)>> callbacks;
    {
        std::lock_guard<std::mutex> lock(subscriptions_mutex_);
        auto sub_it = subscriptions_.find(partition);
        if (sub_it != subscriptions_.end()) {
            callbacks = sub_it->second;
        }
    }

    operation_lock.unlock();
    for (const auto& callback : callbacks) {
        callback(entry);
    }
    
    return true;
}

/**
 * @brief Remove.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), logDelete(), spdlog::warn(), what(), applyChange(), erase().
 */
bool MetadataShard::remove(
    MetadataPartitionKey partition,
    const std::string& key
) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        spdlog::error("Rejecting metadata DELETE: shard {} is not initialized",
                      config_.shard_id);
        return false;
    }

    // Get version before deletion (for WAL)
    uint64_t version = 0;
    {
        std::lock_guard<std::mutex> lock(storage_mutex_);
        auto partition_it = storage_.find(partition);
        if (partition_it != storage_.end()) {
            auto entry_it = partition_it->second.find(key);
            if (entry_it != partition_it->second.end()) {
                version = entry_it->second.version;
            }
        }
    }
    
    // Phase 2.2: Log to WAL if persistence enabled
    if (wal_ && version > 0) {
        try {
            wal_->logDelete(partition, key, version);
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::error("Failed to log metadata DELETE to WAL: {}", e.what());
            initialization_error_ =
                std::string("metadata WAL write failed: ") + e.what();
            initialized_.store(false);
            running_.store(false);
            return false;
        }
    }
    
    // Apply via consensus if available
    if (consensus_ && config_.enforce_strong_consistency) {
        if (!applyChange("DELETE", partition, key, nullptr)) {
            return false;
        }
    }
    
    // Remove from storage
    {
        std::lock_guard<std::mutex> lock(storage_mutex_);
        
        auto partition_it = storage_.find(partition);
        if (partition_it != storage_.end()) {
            partition_it->second.erase(key);
        }
    }
    
    // Invalidate cache
    if (cache_) {
        invalidateCache(partition, key);
    }
    
    return true;
}

std::vector<std::string> MetadataShard::listKeys(MetadataPartitionKey partition) const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        throw std::runtime_error(
            "metadata shard is unavailable; cannot list keys");
    }

    /**
     * @brief Lock.
     * @param[in] storage_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(storage_mutex_);
    
    std::vector<std::string> keys;
    
    auto partition_it = storage_.find(partition);
    if (partition_it != storage_.end()) {
        for (const auto& pair : partition_it->second) {
            keys.push_back(pair.first);
        }
    }
    
    return keys;
}

nlohmann::json MetadataShard::getPartitionStats(MetadataPartitionKey partition) const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        throw std::runtime_error(
            "metadata shard is unavailable; cannot report partition statistics");
    }

    /**
     * @brief Lock.
     * @param[in] storage_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(storage_mutex_);
    
    auto partition_it = storage_.find(partition);
    if (partition_it == storage_.end()) {
        return {
            {"partition", static_cast<int>(partition)},
            {"entry_count", 0}
        };
    }
    
    return {
        {"partition", static_cast<int>(partition)},
        {"entry_count", partition_it->second.size()}
    };
}

nlohmann::json MetadataShard::getStatistics() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!initialized_.load()) {
        throw std::runtime_error(
            "metadata shard is unavailable; cannot report statistics");
    }

    nlohmann::json stats = {
        {"shard_id", config_.shard_id},
        {"total_reads", total_reads_.load()},
        {"total_writes", total_writes_.load()},
        {"cache_hits", cache_hits_.load()},
        {"cache_misses", cache_misses_.load()}
    };
    
    // Add cache statistics if cache is enabled
    if (cache_) {
        auto cache_stats = cache_->getStatistics();
        stats["cache_size"] = cache_stats.current_size;
        stats["cache_hit_ratio"] = cache_stats.hit_ratio();
    }
    
    // Add partition statistics
    nlohmann::json partition_stats = nlohmann::json::array();
    for (auto partition : config_.partitions) {
        partition_stats.push_back(getPartitionStats(partition));
    }
    stats["partitions"] = partition_stats;
    
    return stats;
}

void MetadataShard::subscribe(
    MetadataPartitionKey partition,
    std::function<void(const MetadataEntry&)> callback
) {
    /**
     * @brief Lock.
     * @param[in] subscriptions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(subscriptions_mutex_);
    subscriptions_[partition].push_back(callback);
}

std::string MetadataShard::determineShardOwner(
    MetadataPartitionKey partition,
    const std::string& key
) const {
    // Simple hash-based sharding
    size_t hash = std::hash<std::string>{}(key);
    size_t shard_index = hash % config_.num_metadata_shards;
    return "shard_" + std::to_string(shard_index);
}

/**
 * @brief Cache Entry.
 * @param[in] entry Input parameter.
 * @details Calls: makeCacheKey(), put(), toJson().
 */
void MetadataShard::cacheEntry(const MetadataEntry& entry) {
    if (cache_) {
        std::string cache_key = makeCacheKey(entry.partition, entry.key);
        cache_->put(cache_key, entry.toJson());
    }
}

std::optional<MetadataEntry> MetadataShard::getCachedEntry(
    MetadataPartitionKey partition,
    const std::string& key
) const {
    if (!cache_) {
        return std::nullopt;
    }
    
    std::string cache_key = makeCacheKey(partition, key);
    auto cached = cache_->get(cache_key);
    if (cached.has_value()) {
        return MetadataEntry::fromJson(*cached);
    }
    
    return std::nullopt;
}

/**
 * @brief Invalidate Cache.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @details Calls: makeCacheKey(), remove().
 */
void MetadataShard::invalidateCache(MetadataPartitionKey partition, const std::string& key) {
    if (cache_) {
        std::string cache_key = makeCacheKey(partition, key);
        cache_->remove(cache_key);
    }
}

/**
 * @brief Apply Change.
 * @param[in] operation Input parameter.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: propose(), has_value(), spdlog::warn(), waitForCommit().
 */
bool MetadataShard::applyChange(
    const std::string& operation,
    MetadataPartitionKey partition,
    const std::string& key,
    const nlohmann::json& value
) {
    if (!consensus_) {
        return true;  // No consensus module, proceed without replication
    }
    
    // Create log entry for consensus
    nlohmann::json log_data = {
        {"operation", operation},
        {"partition", static_cast<int>(partition)},
        {"key", key},
        {"value", value}
    };
    
    // Propose the entry to the consensus module and wait for quorum commit.
    auto log_index = consensus_->propose(operation, log_data);
    if (!log_index.has_value()) {
        spdlog::warn("MetadataShard::applyChange: consensus propose failed "
                     "(op={}, partition={}, key={})",
                     operation, static_cast<int>(partition), key);
        return false;
    }

    constexpr auto kCommitTimeout = std::chrono::milliseconds{5000};
    if (!consensus_->waitForCommit(*log_index, kCommitTimeout)) {
        spdlog::warn("MetadataShard::applyChange: consensus commit timeout "
                     "(op={}, partition={}, key={}, log_index={})",
                     operation, static_cast<int>(partition), key, *log_index);
        return false;
    }

    return true;
}

// MetadataShardRouter implementation

MetadataShardRouter::MetadataShardRouter(size_t num_shards)
    : num_shards_(num_shards)
    , total_operations_(0)
    , routing_errors_(0) {
}

/**
 * @brief Add Shard.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] shard Input parameter.
 * @details Calls: lock().
 */
void MetadataShardRouter::addShard(const std::string& shard_id, std::shared_ptr<MetadataShard> shard) {
    std::lock_guard<std::mutex> lock(shards_mutex_);
    shards_[shard_id] = shard;
}

/**
 * @brief Remove Shard.
 * @param[in] shard_id Identifier of the shard.
 * @details Calls: lock(), erase().
 */
void MetadataShardRouter::removeShard(const std::string& shard_id) {
    std::lock_guard<std::mutex> lock(shards_mutex_);
    shards_.erase(shard_id);
}

std::optional<MetadataEntry> MetadataShardRouter::get(
    MetadataPartitionKey partition,
    const std::string& key
) const {
    total_operations_.fetch_add(1, std::memory_order_relaxed);
    
    std::string target_shard = routeToShard(partition, key);
    
    /**
     * @brief Lock.
     * @param[in] shards_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(shards_mutex_);
    auto it = shards_.find(target_shard);
    if (it == shards_.end()) {
        routing_errors_.fetch_add(1, std::memory_order_relaxed);
        return std::nullopt;
    }
    
    return it->second->get(partition, key);
}

/**
 * @brief Put.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: fetch_add(), routeToShard(), lock(), find(), end().
 */
bool MetadataShardRouter::put(
    MetadataPartitionKey partition,
    const std::string& key,
    const nlohmann::json& value
) {
    total_operations_.fetch_add(1, std::memory_order_relaxed);
    
    std::string target_shard = routeToShard(partition, key);
    
    std::lock_guard<std::mutex> lock(shards_mutex_);
    auto it = shards_.find(target_shard);
    if (it == shards_.end()) {
        routing_errors_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    
    return it->second->put(partition, key, value);
}

/**
 * @brief Remove.
 * @param[in] partition Input parameter.
 * @param[in] key Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: fetch_add(), routeToShard(), lock(), find(), end().
 */
bool MetadataShardRouter::remove(
    MetadataPartitionKey partition,
    const std::string& key
) {
    total_operations_.fetch_add(1, std::memory_order_relaxed);
    
    std::string target_shard = routeToShard(partition, key);
    
    std::lock_guard<std::mutex> lock(shards_mutex_);
    auto it = shards_.find(target_shard);
    if (it == shards_.end()) {
        routing_errors_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    
    return it->second->remove(partition, key);
}

std::vector<std::string> MetadataShardRouter::listKeys(MetadataPartitionKey partition) const {
    /**
     * @brief Lock.
     * @param[in] shards_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(shards_mutex_);
    
    std::vector<std::string> all_keys;
    
    // Scatter-gather across all shards
    for (const auto& pair : shards_) {
        auto shard_keys = pair.second->listKeys(partition);
        all_keys.insert(all_keys.end(), shard_keys.begin(), shard_keys.end());
    }
    
    return all_keys;
}

nlohmann::json MetadataShardRouter::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] shards_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(shards_mutex_);
    
    nlohmann::json stats = {
        {"num_shards",shards_.size()},
        {"total_operations", total_operations_.load()},
        {"routing_errors", routing_errors_.load()}
    };
    
    nlohmann::json shard_stats = nlohmann::json::array();
    for (const auto& pair : shards_) {
        shard_stats.push_back(pair.second->getStatistics());
    }
    stats["shards"] = shard_stats;
    
    return stats;
}

std::string MetadataShardRouter::routeToShard(
    MetadataPartitionKey partition,
    const std::string& key
) const {
    size_t hash = hashKey(key);
    size_t shard_index = hash % num_shards_;
    return "shard_" + std::to_string(shard_index);
}

size_t MetadataShardRouter::hashKey(const std::string& key) const {
    return std::hash<std::string>{}(key);
}

// Phase 2.2: Recovery and Snapshot methods

bool MetadataShard::createPeriodicSnapshot() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    spdlog::error("Metadata snapshot creation is disabled: a durable WAL anchor "
                  "is not available for shard {}", config_.shard_id);
    return false;
}

/**
 * @brief Recover From WAL.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::info(), loadLatestSnapshot(), has_value(), lock(), clear(), MetadataEntry::fromJson(), size(), LSN().
 */
bool MetadataShard::recoverFromWAL() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!wal_ || !snapshot_manager_) {
        return false;
    }
    
    try {
        spdlog::info("Starting metadata recovery for shard {}", config_.shard_id);
        
        // Existing snapshots lack a crash-durable binding to their WAL prefix.
        // Neither their checksum nor an LSN proves that they contain that prefix.
        if (!snapshot_manager_->listSnapshots().empty()) {
            throw std::runtime_error(
                "metadata snapshot has no verified durable WAL anchor; "
                "recovery requires operator investigation");
        }

        // readEntries rejects an evicted prefix rather than returning a suffix.
        auto wal_entries = wal_->readEntries(LSN(0, 0));
        MetadataRecoveryState recovered;
        for (auto partition : config_.partitions) {
            recovered.storage.try_emplace(partition);
        }
        for (const auto& entry : wal_entries) {
            applyRecoveredMetadata(recovered, entry);
        }
        {
            std::lock_guard<std::mutex> lock(storage_mutex_);
            storage_ = std::move(recovered.storage);
            last_applied_lsn_ = recovered.last_lsn;
        }
        if (cache_) {
            cache_->clear();
        }
        spdlog::info("Metadata recovery complete: {} WAL entries replayed",
                     wal_entries.size());
        return true;
        
    } catch (const std::exception& e) {
        spdlog::error("Exception during metadata recovery: {}", e.what());
        return false;
    }
}

} // namespace sharding
} // namespace themisdb

