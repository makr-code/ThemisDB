/**
 * @file consumer_group.cpp
 * @brief CDC consumer group coordination implementation.
 *
 * Manages a group of change-data-capture consumers: partition assignment,
 * offset tracking, rebalancing, and dead-consumer detection.
 */


#include "cdc/consumer_group.h"

#include <algorithm>
#include <cinttypes>
#include <iomanip>
#include <limits>
#include <memory>
#include <random>
#include <rocksdb/write_batch.h>
#include <rocksdb/utilities/transaction_db.h>
#include <sstream>
#include <stdexcept>

#include "utils/logger.h"

#ifdef FAILURE
#undef FAILURE
#endif

namespace themis {
namespace cdc {

namespace {

uint64_t parseDecimalOffset(const std::string& value,
                            const std::string& description) {
    if (value.empty() ||
        value.find_first_not_of("0123456789") != std::string::npos) {
        throw error::dbOperationFailed(
            "Parse group offset",
            "invalid decimal " + description);
    }

    try {
        size_t parsed = 0;
        const uint64_t sequence = std::stoull(value, &parsed);
        if (parsed != value.size()) {
            throw error::dbOperationFailed(
                "Parse group offset",
                "invalid decimal " + description);
        }
        return sequence;
    } catch (const CDCException&) {
        throw;
    } catch (const std::exception& e) {
        throw error::dbOperationFailed(
            "Parse group offset",
            "invalid decimal " + description + ": " + e.what());
    }
}

std::string generateLeaseInstanceId() {
    std::random_device entropy;
    std::ostringstream stream;
    stream << std::hex << std::setfill('0');
    for (int index = 0; index < 4; ++index) {
        stream << std::setw(8) << entropy();
    }
    return stream.str();
}

uint64_t millisecondsSinceEpoch(
    std::chrono::system_clock::time_point time) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            time.time_since_epoch()).count());
}

std::chrono::system_clock::time_point fromMilliseconds(uint64_t value) {
    return std::chrono::system_clock::time_point(
        std::chrono::milliseconds(value));
}

} // namespace

// ============================================================
// Static helpers
// ============================================================

/**
 * @brief Fnv1a32.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements fnv1a32 without additional internal calls.
 */
uint32_t ConsumerGroupManager::fnv1a32(const std::string &s) {
    // FNV-1a 32-bit: stable, fast, no external dependency
    uint32_t hash = 2166136261;
    for (unsigned char c : s) {
        hash ^= static_cast<uint32_t>(c);
        hash *= 16777619;
    }
    return hash;
}

/**
 * @brief Partition For Key.
 * @param[in] key Input parameter.
 * @param[in] partition_count Input parameter.
 * @return Return value.
 * @details Calls: fnv1a32().
 */
uint32_t ConsumerGroupManager::partitionForKey(const std::string &key, uint32_t partition_count) {
    if (partition_count == 0) {
        return 0;
    }
    return fnv1a32(key) % partition_count;
}

/**
 * @brief Partition For Consumer.
 * @param[in] consumer_id Identifier of the consumer.
 * @param[in] partition_count Input parameter.
 * @return Return value.
 * @details Calls: fnv1a32().
 */
uint32_t ConsumerGroupManager::partitionForConsumer(const std::string &consumer_id, uint32_t partition_count) {
    if (partition_count == 0) {
        return 0;
    }
    return fnv1a32(consumer_id) % partition_count;
}

// ============================================================
// Construction
// ============================================================

ConsumerGroupManager::ConsumerGroupManager(
    rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf,
    std::chrono::milliseconds ownership_lease_duration)
    : ConsumerGroupManager(
          db,
          cf,
          ownership_lease_duration,
          [] { return std::chrono::system_clock::now(); }) {}

ConsumerGroupManager::ConsumerGroupManager(
    rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf,
    std::chrono::milliseconds ownership_lease_duration,
    WallClockProvider wall_clock)
    : db_(db), cf_(cf), instance_id_(generateLeaseInstanceId()),
      ownership_lease_duration_(ownership_lease_duration),
      wall_clock_(std::move(wall_clock)) {
    if (!db_) {
        throw error::invalidArgument("ConsumerGroupManager: db cannot be null");
    }
    if (ownership_lease_duration_.count() <= 0) {
        throw error::invalidArgument(
            "ownership_lease_duration", "must be positive");
    }
    if (!wall_clock_) {
        throw error::invalidArgument("wall_clock", "must not be empty");
    }
}

ConsumerGroupManager::ConsumerGroupManager(
    rocksdb::TransactionDB* db, rocksdb::ColumnFamilyHandle* cf,
    std::chrono::milliseconds ownership_lease_duration,
    std::shared_ptr<utils::IWallClockProvider> wall_clock)
    : ConsumerGroupManager(
          db,
          cf,
          ownership_lease_duration,
          utils::wallClockProvider(std::move(wall_clock))) {}

std::chrono::system_clock::time_point
ConsumerGroupManager::wallClockNow() const {
    return wall_clock_();
}

// ============================================================
// Key helpers
// ============================================================

std::string ConsumerGroupManager::makeConfigKey(const std::string &group_id) const {
    return std::string(GROUP_KEY_PREFIX) + group_id + CONFIG_SUFFIX;
}

std::string ConsumerGroupManager::makeLegacyOffsetKey(
    const std::string &group_id) const {
    return std::string(GROUP_KEY_PREFIX) + group_id + OFFSET_SUFFIX;
}

std::string ConsumerGroupManager::makeOffsetKey(const std::string &group_id,
                                                 uint64_t generation,
                                                 uint32_t partition) const {
    return std::string(GROUP_KEY_PREFIX) + group_id + OFFSET_SUFFIX + ":" +
           std::to_string(generation) + ":" + std::to_string(partition);
}

std::string ConsumerGroupManager::makeOwnerKey(const std::string &group_id,
                                                uint64_t generation,
                                                uint32_t partition) const {
    return std::string(GROUP_KEY_PREFIX) + group_id + OWNER_SUFFIX + ":" +
           std::to_string(generation) + ":" + std::to_string(partition);
}

std::string ConsumerGroupManager::makeInFlightPrefix(
    const ConsumerGroupConfig &config, uint32_t partition) const {
    return std::string(GROUP_KEY_PREFIX) + config.group_id + INFLIGHT_SUFFIX +
           ":" + std::to_string(config.assignment_generation) + ":" +
           std::to_string(partition) + ":";
}

std::string ConsumerGroupManager::makeInFlightKey(
    const ConsumerGroupConfig &config, uint32_t partition,
    uint64_t sequence) const {
    std::ostringstream suffix;
    suffix << std::setfill('0') << std::setw(20) << sequence;
    return makeInFlightPrefix(config, partition) + suffix.str();
}

// ============================================================
// Internal RocksDB helpers (mutex must be held by caller)
// ============================================================

ConsumerGroupConfig ConsumerGroupManager::readConfigLocked(const std::string &group_id) const {
    rocksdb::ReadOptions opts;
    std::string value = {};
    rocksdb::Status s;

    if (cf_) {
        s = db_->Get(opts, cf_, makeConfigKey(group_id), &value);
    } else {
        s = db_->Get(opts, makeConfigKey(group_id), &value);
    }

    if (s.IsNotFound()) {
        throw error::invalidArgument("Consumer group not found: " + group_id);
    }
    if (!s.ok()) {
        throw error::dbOperationFailed("Get group config", s.ToString());
    }

    ConsumerGroupConfig config;
    try {
        config = ConsumerGroupConfig::fromJson(nlohmann::json::parse(value));
        if (config.group_id != group_id || config.consumer_count == 0 ||
            config.assignment_generation == 0) {
            throw error::internalError(
                "Invalid group config for '" + group_id + "'");
        }
    } catch (const std::exception &e) {
        throw error::internalError("Failed to parse group config for '" + group_id + "': " + e.what());
    }

    migrateLegacyOffsetLocked(config);
    return config;
}

uint64_t ConsumerGroupManager::readOffsetLocked(
    const ConsumerGroupConfig &config, uint32_t partition) const {
    if (partition >= config.consumer_count) {
        throw error::invalidArgument("partition", "out of range");
    }

    rocksdb::ReadOptions opts;
    std::string value = {};
    rocksdb::Status s;
    const auto key =
        makeOffsetKey(config.group_id, config.assignment_generation, partition);

    if (cf_) {
        s = db_->Get(opts, cf_, key, &value);
    } else {
        s = db_->Get(opts, key, &value);
    }

    if (s.IsNotFound()) {
        return 0;
    }
    if (!s.ok()) {
        throw error::dbOperationFailed("Get group offset", s.ToString());
    }
    return parseDecimalOffset(
        value, "value for group '" + config.group_id + "'");
}

std::string ConsumerGroupManager::readOwnerLocked(
    const ConsumerGroupConfig &config, uint32_t partition) const {
    if (partition >= config.consumer_count) {
        throw error::invalidArgument("partition", "out of range");
    }

    rocksdb::ReadOptions opts;
    std::string value;
    const auto key =
        makeOwnerKey(config.group_id, config.assignment_generation, partition);
    const auto status = cf_ ? db_->Get(opts, cf_, key, &value)
                            : db_->Get(opts, key, &value);
    if (status.IsNotFound()) {
        return {};
    }
    if (!status.ok()) {
        throw error::dbOperationFailed("Get group partition owner",
                                       status.ToString());
    }
    return readOwnershipLease(value, config.group_id).consumer_id;
}

ConsumerGroupManager::OwnershipLease
ConsumerGroupManager::readOwnershipLease(
    const std::string& encoded, const std::string& group_id) const {
    if (encoded.empty()) {
        throw error::internalError(
            "Empty group partition owner for '" + group_id + "'");
    }

    nlohmann::json json;
    try {
        json = nlohmann::json::parse(encoded);
    } catch (const nlohmann::json::exception&) {
        // State written before lease introduction contains the bare consumer
        // ID. Treat it as an expired generation-zero lease so a claimant
        // atomically upgrades it to the fenced representation.
        return {
            encoded,
            {},
            0,
            std::chrono::system_clock::time_point{}};
    }

    if (!json.is_object() ||
        (!json.contains("consumer_id") &&
         !json.contains("instance_id") &&
         !json.contains("epoch") &&
         !json.contains("expires_at_ms"))) {
        return {
            encoded,
            {},
            0,
            std::chrono::system_clock::time_point{}};
    }

    try {
        OwnershipLease lease;
        lease.consumer_id = json.at("consumer_id").get<std::string>();
        lease.instance_id = json.at("instance_id").get<std::string>();
        lease.epoch = json.at("epoch").get<uint64_t>();
        lease.expires_at =
            fromMilliseconds(json.at("expires_at_ms").get<uint64_t>());
        if (lease.consumer_id.empty() || lease.instance_id.empty() ||
            lease.epoch == 0) {
            throw error::internalError(
                "Invalid group ownership lease for '" + group_id + "'");
        }
        return lease;
    } catch (const CDCException&) {
        throw;
    } catch (const nlohmann::json::exception&) {
        throw error::internalError(
            "Invalid group ownership lease for '" + group_id + "'");
    } catch (const std::exception& e) {
        throw error::internalError(
            "Failed to parse group ownership lease for '" + group_id +
            "': " + e.what());
    }
}

std::string ConsumerGroupManager::encodeOwnershipLease(
    const OwnershipLease& lease) const {
    return nlohmann::json{
        {"consumer_id", lease.consumer_id},
        {"instance_id", lease.instance_id},
        {"epoch", lease.epoch},
        {"expires_at_ms", millisecondsSinceEpoch(lease.expires_at)}}
        .dump();
}

void ConsumerGroupManager::loadInFlightLocked(
    const ConsumerGroupConfig& config, uint32_t partition,
    const std::string& consumer_id) const {
    auto& records = inflight_[config.group_id][consumer_id];
    records.clear();

    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> iterator(
        cf_ ? db_->NewIterator(read_opts, cf_)
            : db_->NewIterator(read_opts));
    const auto prefix = makeInFlightPrefix(config, partition);
    for (iterator->Seek(prefix); iterator->Valid(); iterator->Next()) {
        const auto key = iterator->key().ToString();
        if (key.rfind(prefix, 0) != 0) {
            break;
        }
        try {
            const auto json = nlohmann::json::parse(iterator->value().ToString());
            if (json.at("consumer_id").get<std::string>() != consumer_id) {
                continue;
            }
            InFlightRecord record;
            record.sequence = parseDecimalOffset(
                key.substr(prefix.size()), "in-flight key sequence");
            record.assignment_generation = config.assignment_generation;
            record.partition = partition;
            record.delivered_at = fromMilliseconds(
                json.at("delivered_at_ms").get<uint64_t>());
            record.delivery_count =
                json.at("delivery_count").get<uint32_t>();
            if (record.sequence == 0 || record.delivery_count == 0) {
                throw error::internalError(
                    "Invalid group in-flight record for '" +
                    config.group_id + "'");
            }
            records.push_back(record);
        } catch (const CDCException&) {
            throw;
        } catch (const std::exception& e) {
            throw error::internalError(
                "Failed to parse group in-flight record for '" +
                config.group_id + "': " + e.what());
        }
    }
    if (!iterator->status().ok()) {
        throw error::dbOperationFailed(
            "Scan group in-flight state", iterator->status().ToString());
    }
}

void ConsumerGroupManager::migrateLegacyOffsetLocked(
    const ConsumerGroupConfig &config) const {
    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> migration(
        db_->BeginTransaction(write_opts));
    if (!migration) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
            "Failed to begin legacy consumer-group offset migration");
    }

    rocksdb::ReadOptions read_opts;
    std::string legacy_value;
    const auto legacy_key = makeLegacyOffsetKey(config.group_id);
    const auto legacy_status =
        cf_ ? migration->GetForUpdate(
                  read_opts, cf_, legacy_key, &legacy_value, /*exclusive=*/true)
            : migration->GetForUpdate(
                  read_opts, legacy_key, &legacy_value, /*exclusive=*/true);
    if (legacy_status.IsNotFound()) {
        return;
    }
    if (!legacy_status.ok()) {
        throw error::dbOperationFailed(
            "Lock legacy group offset", legacy_status.ToString());
    }

    const uint64_t legacy_offset = parseDecimalOffset(
        legacy_value,
        "legacy value for group '" + config.group_id + "'");

    for (uint32_t partition = 0; partition < config.consumer_count;
         ++partition) {
        const auto offset_key = makeOffsetKey(
            config.group_id, config.assignment_generation, partition);
        std::string current_value;
        const auto current_status =
            cf_ ? migration->GetForUpdate(
                      read_opts, cf_, offset_key, &current_value,
                      /*exclusive=*/true)
                : migration->GetForUpdate(
                      read_opts, offset_key, &current_value,
                      /*exclusive=*/true);
        if (!current_status.ok() && !current_status.IsNotFound()) {
            throw error::dbOperationFailed(
                "Lock migrated group offset", current_status.ToString());
        }

        const uint64_t current_offset =
            current_status.ok()
                ? parseDecimalOffset(
                      current_value,
                      "partition offset for group '" + config.group_id + "'")
                : 0;
        const auto migrated_value =
            std::to_string((std::max)(legacy_offset, current_offset));
        const auto put_status =
            cf_ ? migration->Put(cf_, offset_key, migrated_value)
                : migration->Put(offset_key, migrated_value);
        if (!put_status.ok()) {
            throw error::dbOperationFailed(
                "Stage migrated group offset", put_status.ToString());
        }
    }

    const auto commit_status = migration->Commit();
    if (!commit_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Legacy consumer-group offset migration commit unconfirmed",
            commit_status.ToString());
    }

    const auto delete_status =
        cf_ ? db_->Delete(write_opts, cf_, legacy_key)
            : db_->Delete(write_opts, legacy_key);
    if (!delete_status.ok()) {
        throw error::dbOperationFailed(
            "Delete committed legacy group offset",
            delete_status.ToString());
    }
}

/**
 * @brief Write Config Locked.
 * @param[in] config Input parameter.
 * @throws error::dbOperationFailed if an error occurs.
 * @details Calls: toJson(), dump(), Put(), makeConfigKey(), ok(), ToString().
 */
void ConsumerGroupManager::writeConfigLocked(const ConsumerGroupConfig &config) {
    rocksdb::WriteOptions opts;
    opts.sync = true;
    opts.disableWAL = false;
    std::string value = config.toJson().dump();
    rocksdb::Status s;

    if (cf_) {
        s = db_->Put(opts, cf_, makeConfigKey(config.group_id), value);
    } else {
        s = db_->Put(opts, makeConfigKey(config.group_id), value);
    }

    if (!s.ok()) {
        throw error::dbOperationFailed("Put group config", s.ToString());
    }
}

void ConsumerGroupManager::claimOwnerLocked(
    const ConsumerGroupConfig &config, uint32_t partition,
    const std::string &consumer_id) {
    if (consumer_id.empty()) {
        throw error::invalidArgument("consumer_id", "must not be empty");
    }
    rocksdb::WriteOptions opts;
    opts.sync = true;
    opts.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> claim(
        db_->BeginTransaction(opts));
    if (!claim) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
            "Failed to begin group partition owner claim");
    }

    const auto key =
        makeOwnerKey(config.group_id, config.assignment_generation, partition);
    rocksdb::ReadOptions read_opts;
    std::string owner;
    const auto lock_status =
        cf_ ? claim->GetForUpdate(
                  read_opts, cf_, key, &owner, /*exclusive=*/true)
            : claim->GetForUpdate(
                  read_opts, key, &owner, /*exclusive=*/true);
    if (!lock_status.ok() && !lock_status.IsNotFound()) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
            "Failed to acquire group partition owner lock",
            lock_status.ToString());
    }
    OwnershipLease next;
    const auto now = wallClockNow();
    if (lock_status.ok()) {
        const auto current = readOwnershipLease(owner, config.group_id);
        const bool expired = current.expires_at <= now;
        auto local_group = local_lease_epochs_.find(config.group_id);
        bool has_local_lease = false;
        if (local_group != local_lease_epochs_.end()) {
            has_local_lease =
                local_group->second.find(partition) != local_group->second.end();
        }

        if (current.consumer_id == consumer_id &&
            current.instance_id == instance_id_) {
            next = current;
        } else if (current.consumer_id != consumer_id) {
            if (!expired) {
                throw error::invalidArgument(
                    "consumer_id",
                    "partition lease is owned by another consumer");
            }
        } else {
            // A fresh manager may immediately supersede a valid lease held by
            // the same logical consumer (restart/reconnect). A manager that
            // previously held this lease is fenced and cannot reclaim it.
            if (has_local_lease && !expired) {
                throw error::invalidArgument(
                    "consumer_id",
                    "consumer-group lease is stale for this manager");
            }
        }
        next.epoch = current.epoch + 1;
        if (next.epoch == 0) {
            throw error::internalError(
                "Consumer-group ownership lease epoch exhausted");
        }
    } else {
        next.epoch = 1;
    }

    next.consumer_id = consumer_id;
    next.instance_id = instance_id_;
    next.expires_at = now + ownership_lease_duration_;
    const auto encoded = encodeOwnershipLease(next);
    const auto put_status =
        cf_ ? claim->Put(cf_, key, encoded)
            : claim->Put(key, encoded);
    if (!put_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Failed to stage group partition owner",
            put_status.ToString());
    }
    const auto commit_status = claim->Commit();
    if (!commit_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Group partition owner claim commit unconfirmed",
            commit_status.ToString());
    }
    local_lease_epochs_[config.group_id][partition] = next.epoch;
}

// ============================================================
// Group lifecycle
// ============================================================

/**
 * @brief Create Group.
 * @param[in] config Input parameter.
 * @throws error::invalidArgument if an error occurs.
 * @details Calls: empty(), lock(), writeConfigLocked(), THEMIS_INFO().
 */
void ConsumerGroupManager::createGroup(const ConsumerGroupConfig &config) {
    if (config.group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    if (config.consumer_count == 0) {
        throw error::invalidArgument("consumer_count", "must be >= 1");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto persisted = config;
    bool assignment_changed = true;
    rocksdb::ReadOptions read_opts;
    std::string existing_json;
    const auto existing_status = cf_
        ? db_->Get(read_opts, cf_, makeConfigKey(config.group_id), &existing_json)
        : db_->Get(read_opts, makeConfigKey(config.group_id), &existing_json);
    if (!existing_status.ok() && !existing_status.IsNotFound()) {
        throw error::dbOperationFailed("Get group config",
                                       existing_status.ToString());
    }
    if (existing_status.ok()) {
        try {
            const auto existing =
                ConsumerGroupConfig::fromJson(nlohmann::json::parse(existing_json));
            if (existing.group_id != config.group_id ||
                existing.consumer_count == 0 ||
                existing.assignment_generation == 0) {
                throw error::internalError(
                    "Invalid existing group config for '" + config.group_id + "'");
            }
            persisted.assignment_generation =
                existing.consumer_count == config.consumer_count
                    ? existing.assignment_generation
                    : existing.assignment_generation + 1;
            assignment_changed =
                persisted.assignment_generation !=
                existing.assignment_generation;
            if (persisted.assignment_generation == 0) {
                throw error::invalidArgument(
                    "assignment_generation", "exhausted");
            }
        } catch (const CDCException&) {
            throw;
        } catch (const std::exception& e) {
            throw error::internalError(
                "Failed to parse existing group config for '" +
                config.group_id + "': " + e.what());
        }
        if (persisted.consumer_count != config.consumer_count) {
            throw error::internalError("group configuration mismatch");
        }
    } else if (persisted.assignment_generation == 0) {
        persisted.assignment_generation = 1;
    }

    writeConfigLocked(persisted);
    if (assignment_changed) {
        inflight_.erase(persisted.group_id);
        local_lease_epochs_.erase(persisted.group_id);
    }
    THEMIS_INFO("CDC ConsumerGroup created: group={} partitions={}", config.group_id, config.consumer_count);
}

/**
 * @brief Delete Group.
 * @param[in] group_id Identifier of the group.
 * @throws error::invalidArgument if an error occurs.
 * @throws error::dbOperationFailed if an error occurs.
 * @details Calls: empty(), lock(), Delete(), makeConfigKey(), makeOffsetKey(), ok(), IsNotFound(), ToString().
 */
void ConsumerGroupManager::deleteGroup(const std::string &group_id) {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }

    std::lock_guard<std::mutex> lock(mutex_);

    rocksdb::WriteBatch batch;
    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it(
        cf_ ? db_->NewIterator(read_opts, cf_) : db_->NewIterator(read_opts));
    const auto prefix = std::string(GROUP_KEY_PREFIX) + group_id + ":";
    for (it->Seek(prefix); it->Valid(); it->Next()) {
        const auto key = it->key().ToString();
        if (key.rfind(prefix, 0) != 0) {
            break;
        }
        if (cf_) {
            batch.Delete(cf_, key);
        } else {
            batch.Delete(key);
        }
    }
    if (!it->status().ok()) {
        throw error::dbOperationFailed("Scan group state", it->status().ToString());
    }
    if (batch.Count() == 0) {
        return;
    }

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    const auto status = db_->Write(write_opts, &batch);
    if (!status.ok()) {
        throw error::dbOperationFailed("Delete consumer group",
                                       status.ToString());
    }

    // Also clear any in-flight state for this group so stale records don't
    // surface if the group is recreated with the same ID.
    inflight_.erase(group_id);
    local_lease_epochs_.erase(group_id);

    THEMIS_INFO("CDC ConsumerGroup deleted: group={}", group_id);
}

bool ConsumerGroupManager::groupExists(const std::string &group_id) const {
    if (group_id.empty()) {
        return false;
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    rocksdb::ReadOptions opts;
    std::string value = {};
    rocksdb::Status s;

    if (cf_) {
        s = db_->Get(opts, cf_, makeConfigKey(group_id), &value);
    } else {
        s = db_->Get(opts, makeConfigKey(group_id), &value);
    }

    return s.ok();
}

ConsumerGroupConfig ConsumerGroupManager::getGroupConfig(const std::string &group_id) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return readConfigLocked(group_id);
}

ConsumerGroupInfo ConsumerGroupManager::getGroupInfo(const std::string &group_id) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    ConsumerGroupInfo info;
    info.config             = readConfigLocked(group_id);
    info.committed_sequence = 0;
    for (uint32_t partition = 0; partition < info.config.consumer_count;
         ++partition) {
        const auto offset = readOffsetLocked(info.config, partition);
        if (partition == 0 || offset < info.committed_sequence) {
            info.committed_sequence = offset;
        }
    }
    return info;
}

std::vector<std::string> ConsumerGroupManager::listGroups() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<std::string> groups;
    rocksdb::ReadOptions opts;

    std::unique_ptr<rocksdb::Iterator> it = {};

    if (cf_) {
        it.reset(db_->NewIterator(opts, cf_));
    } else {
        it.reset(db_->NewIterator(opts));
    }

    const std::string prefix     = std::string(GROUP_KEY_PREFIX);
    const std::string config_sfx = CONFIG_SUFFIX;

    for (it->Seek(prefix); it->Valid(); it->Next()) {
        std::string key = it->key().ToString();
        if (key.rfind(prefix, 0) != 0) {
            break; // past prefix
        }

        // Only emit config keys (not offset keys)
        if (key.size() > config_sfx.size()
            && key.compare(key.size() - config_sfx.size() ,config_sfx.size(), config_sfx) == 0) {
            // Strip prefix and suffix to get group_id
            std::string gid = key.substr(prefix.size(), key.size() - prefix.size() - config_sfx.size() );
            if (!gid.empty()) {
                groups.push_back(std::move(gid));
            }
        }
    }

    return groups;
}

// ============================================================
// Offset tracking
// ============================================================

uint64_t ConsumerGroupManager::getCommittedOffset(const std::string &group_id) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    const auto config = readConfigLocked(group_id);
    uint64_t committed = 0;
    for (uint32_t partition = 0; partition < config.consumer_count;
         ++partition) {
        const auto offset = readOffsetLocked(config, partition);
        if (partition == 0 || offset < committed) {
            committed = offset;
        }
    }
    return committed;
}

uint64_t ConsumerGroupManager::getCommittedOffset(
    const std::string &group_id, const std::string &consumer_id) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    if (consumer_id.empty()) {
        throw error::invalidArgument("consumer_id", "must not be empty");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto config = readConfigLocked(group_id);
    const auto partition =
        partitionForConsumer(consumer_id, config.consumer_count);
    const auto owner = readOwnerLocked(config, partition);
    if (!owner.empty() && owner != consumer_id) {
        throw error::invalidArgument(
            "consumer_id", "partition is owned by another consumer");
    }
    return readOffsetLocked(config, partition);
}

void ConsumerGroupManager::recordDelivery(
    const std::string &group_id, const std::string &consumer_id,
    const Changefeed::ChangeEvent &event) {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    if (consumer_id.empty()) {
        throw error::invalidArgument("consumer_id", "must not be empty");
    }
    if (event.sequence == 0) {
        throw error::invalidArgument("event.sequence", "must be non-zero");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto config = readConfigLocked(group_id);
    const auto partition =
        partitionForConsumer(consumer_id, config.consumer_count);
    if (partitionForKey(event.key, config.consumer_count) != partition) {
        throw error::invalidArgument(
            "event.key", "event does not belong to this consumer partition");
    }
    claimOwnerLocked(config, partition, consumer_id);

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> delivery(
        db_->BeginTransaction(write_opts));
    if (!delivery) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
            "Failed to begin group delivery transaction");
    }

    rocksdb::ReadOptions read_opts;
    std::string config_value;
    const auto config_key = makeConfigKey(group_id);
    const auto config_status =
        cf_ ? delivery->GetForUpdate(
                  read_opts, cf_, config_key, &config_value, true)
            : delivery->GetForUpdate(
                  read_opts, config_key, &config_value, true);
    if (!config_status.ok()) {
        throw config_status.IsNotFound()
            ? error::invalidArgument("Consumer group not found: " + group_id)
            : error::dbOperationFailed(
                  "Lock group config for delivery", config_status.ToString());
    }
    const auto current_config =
        ConsumerGroupConfig::fromJson(nlohmann::json::parse(config_value));
    if (current_config.assignment_generation != config.assignment_generation ||
        current_config.consumer_count != config.consumer_count ||
        current_config.group_id != group_id) {
        throw error::invalidArgument(
            "event.sequence", "group assignment changed during delivery");
    }

    const auto owner_key =
        makeOwnerKey(group_id, config.assignment_generation, partition);
    std::string owner_value;
    const auto owner_status =
        cf_ ? delivery->GetForUpdate(
                  read_opts, cf_, owner_key, &owner_value, true)
            : delivery->GetForUpdate(
                  read_opts, owner_key, &owner_value, true);
    if (!owner_status.ok()) {
        throw owner_status.IsNotFound()
            ? error::invalidArgument(
                  "consumer_id", "consumer does not own the partition")
            : error::dbOperationFailed(
                  "Lock group lease for delivery", owner_status.ToString());
    }
    const auto lease = readOwnershipLease(owner_value, group_id);
    if (lease.consumer_id != consumer_id ||
        lease.instance_id != instance_id_ ||
        local_lease_epochs_[group_id][partition] != lease.epoch ||
        lease.expires_at <= wallClockNow()) {
        throw error::invalidArgument(
            "consumer_id", "consumer-group lease is stale");
    }

    const auto offset_key =
        makeOffsetKey(group_id, config.assignment_generation, partition);
    std::string offset_value;
    const auto offset_status =
        cf_ ? delivery->GetForUpdate(
                  read_opts, cf_, offset_key, &offset_value, true)
            : delivery->GetForUpdate(
                  read_opts, offset_key, &offset_value, true);
    if (!offset_status.ok() && !offset_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock group offset for delivery", offset_status.ToString());
    }
    const auto committed = offset_status.ok()
        ? parseDecimalOffset(
              offset_value,
              "partition offset for group '" + group_id + "'")
        : 0;
    if (event.sequence <= committed) {
        throw error::invalidArgument(
            "event.sequence", "event is already committed");
    }

    const auto inflight_key =
        makeInFlightKey(config, partition, event.sequence);
    std::string inflight_value;
    const auto inflight_status =
        cf_ ? delivery->GetForUpdate(
                  read_opts, cf_, inflight_key, &inflight_value, true)
            : delivery->GetForUpdate(
                  read_opts, inflight_key, &inflight_value, true);
    if (!inflight_status.ok() && !inflight_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock group in-flight delivery", inflight_status.ToString());
    }
    uint32_t delivery_count = 1;
    if (inflight_status.ok()) {
        const auto existing = nlohmann::json::parse(inflight_value);
        delivery_count =
            existing.at("delivery_count").get<uint32_t>() + 1;
        if (delivery_count == 0) {
            throw error::internalError(
                "Group in-flight delivery count exhausted");
        }
    }
    const auto encoded_inflight = nlohmann::json{
        {"consumer_id", consumer_id},
        {"delivered_at_ms",
         millisecondsSinceEpoch(wallClockNow())},
        {"delivery_count", delivery_count}}
        .dump();
    const auto put_status =
        cf_ ? delivery->Put(cf_, inflight_key, encoded_inflight)
            : delivery->Put(inflight_key, encoded_inflight);
    if (!put_status.ok()) {
        throw error::dbOperationFailed(
            "Stage group in-flight delivery", put_status.ToString());
    }
    const auto commit_status = delivery->Commit();
    if (!commit_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Group delivery commit unconfirmed", commit_status.ToString());
    }
}

// ============================================================
// Partition assignment
// ============================================================

uint32_t ConsumerGroupManager::getConsumerPartition(const std::string &group_id, const std::string &consumer_id) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerGroupConfig cfg = readConfigLocked(group_id);
    return partitionForConsumer(consumer_id, cfg.consumer_count);
}

bool ConsumerGroupManager::consumerHandlesKey(const std::string &group_id, const std::string &consumer_id,
                                              const std::string &event_key) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerGroupConfig cfg = readConfigLocked(group_id);

    uint32_t consumer_partition = partitionForConsumer(consumer_id, cfg.consumer_count);
    uint32_t key_partition      = partitionForKey(event_key, cfg.consumer_count);
    return consumer_partition == key_partition;
}

uint32_t ConsumerGroupManager::getPartitionForKey(const std::string &group_id, const std::string &key) const {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerGroupConfig cfg = readConfigLocked(group_id);
    return partitionForKey(key, cfg.consumer_count);
}

// ============================================================
// Event fetching
// ============================================================

std::vector<Changefeed::ChangeEvent> ConsumerGroupManager::fetchEvents(const std::string &group_id,
                                                                       const std::string &consumer_id,
                                                                       const Changefeed &changefeed,
                                                                       size_t limit) {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }

    // Read group config and committed offset under lock, then release
    ConsumerGroupConfig cfg;
    uint64_t committed = 0;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        cfg       = readConfigLocked(group_id);
        const auto partition =
            partitionForConsumer(consumer_id, cfg.consumer_count);
        claimOwnerLocked(cfg, partition, consumer_id);
        committed = readOffsetLocked(cfg, partition);
    }

    const uint32_t consumer_partition = partitionForConsumer(consumer_id, cfg.consumer_count);

    // Fetch a broader batch from the changefeed; we may need to over-fetch
    // because some events belong to other partitions and are filtered out.
    // We fetch min(limit * consumer_count, 10000) events to bound memory.
    const size_t effective_limit = (limit == 0) ? 100 : limit;
    const size_t fetch_limit     = std::min<size_t>(effective_limit * static_cast<size_t>(cfg.consumer_count), 10000);

    Changefeed::ListOptions opts;
    opts.from_sequence = committed; // listEvents returns events *after* from_sequence
    opts.limit         = fetch_limit;

    std::vector<Changefeed::ChangeEvent> all_events = changefeed.listEvents(opts);

    // Filter to this consumer's partition
    std::vector<Changefeed::ChangeEvent> result;
    result.reserve(effective_limit);

    for (auto &ev : all_events) {
        uint32_t key_partition = partitionForKey(ev.key, cfg.consumer_count);
        if (key_partition == consumer_partition) {
            result.push_back(std::move(ev));
            if (result.size() >= effective_limit) {
                break;
            }
        }
    }

    return result;
}

// ============================================================
// At-least-once delivery
// ============================================================

std::vector<Changefeed::ChangeEvent>
ConsumerGroupManager::fetchEventsAtLeastOnce(const std::string &group_id, const std::string &consumer_id,
                                             const Changefeed &changefeed, size_t limit, uint32_t ack_timeout_ms) {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    if (consumer_id.empty()) {
        throw error::invalidArgument("consumer_id", "must not be empty");
    }

    const size_t effective_limit = (limit == 0) ? 100 : limit;
    const auto timeout           = std::chrono::milliseconds(ack_timeout_ms);
    const auto now               = wallClockNow();

    // Step 1: Read group config, committed offset, and in-flight state.
    ConsumerGroupConfig cfg;
    uint64_t committed        = 0;
    uint64_t highest_inflight = 0;
    std::vector<uint64_t> overdue_seqs;

    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        cfg       = readConfigLocked(group_id); // throws if not found
        const auto partition =
            partitionForConsumer(consumer_id, cfg.consumer_count);
        claimOwnerLocked(cfg, partition, consumer_id);
        committed = readOffsetLocked(cfg, partition);
        loadInFlightLocked(cfg, partition, consumer_id);

        const auto& records = inflight_[group_id][consumer_id];
        for (const auto& rec : records) {
            highest_inflight = (std::max)(highest_inflight, rec.sequence);
            if (ack_timeout_ms > 0 && (now - rec.delivered_at) >= timeout) {
                overdue_seqs.push_back(rec.sequence);
            }
        }
    }

    const uint32_t consumer_partition = partitionForConsumer(consumer_id, cfg.consumer_count);

    std::vector<Changefeed::ChangeEvent> result;
    result.reserve(effective_limit);

    // Step 2: Re-fetch and return timed-out (overdue) in-flight events.
    for (uint64_t seq : overdue_seqs) {
        if (result.size() >= effective_limit) {
            break;
        }
        try {
            result.push_back(changefeed.getEvent(seq));
        } catch (const std::exception &e) {
            THEMIS_ERROR(
                "fetchEventsAtLeastOnce: redelivery failed for seq={}: {}",
                seq, e.what());
            throw;
        }
    }

    // Step 3: Fetch new events beyond the current in-flight range.
    if (result.size() < effective_limit) {
        // Start after the highest in-flight sequence (or committed, whichever is
        // larger) to avoid duplicating events already tracked as in-flight.
        const uint64_t from_seq  = (std::max)(committed, highest_inflight);
        const size_t remaining   = effective_limit - result.size() ;
        const size_t fetch_limit = std::min<size_t>(remaining * static_cast<size_t>(cfg.consumer_count), 10000);

        Changefeed::ListOptions opts;
        opts.from_sequence = from_seq;
        opts.limit         = fetch_limit;

        auto all_events = changefeed.listEvents(opts);
        for (auto &ev : all_events) {
            if (result.size() >= effective_limit) {
                break;
            }
            if (partitionForKey(ev.key, cfg.consumer_count) != consumer_partition) {
                continue;
            }
            result.push_back(std::move(ev));
        }
    }

    // Step 4: Atomically fence ownership and durably authorize every result.
    for (const auto& event : result) {
        recordDelivery(group_id, consumer_id, event);
    }
    if (!overdue_seqs.empty()) {
        THEMIS_DEBUG("fetchEventsAtLeastOnce: redelivered {} overdue events "
                     "for group={} consumer={}",
                     overdue_seqs.size(), group_id, consumer_id);
    }

    return result;
}

/**
 * @brief Acknowledge Events.
 * @param[in] group_id Identifier of the group.
 * @param[in] consumer_id Identifier of the consumer.
 * @param[in] up_to_sequence Input parameter.
 * @throws error::invalidArgument if an error occurs.
 * @details Locks and revalidates the active config, owner, and offset in one
 *          synchronous RocksDB transaction before changing in-memory state.
 */
void ConsumerGroupManager::acknowledgeEvents(const std::string &group_id, const std::string &consumer_id,
                                             uint64_t up_to_sequence) {
    if (group_id.empty()) {
        throw error::invalidArgument("group_id", "must not be empty");
    }
    if (consumer_id.empty()) {
        throw error::invalidArgument("consumer_id", "must not be empty");
    }

    std::lock_guard<std::mutex> lock(mutex_);

    const auto preliminary_config = readConfigLocked(group_id);
    const auto preliminary_partition =
        partitionForConsumer(consumer_id, preliminary_config.consumer_count);
    claimOwnerLocked(
        preliminary_config, preliminary_partition, consumer_id);
    loadInFlightLocked(
        preliminary_config, preliminary_partition, consumer_id);
    auto& records = inflight_[group_id][consumer_id];
    const auto exact = std::find_if(
        records.begin(), records.end(),
        [up_to_sequence](const InFlightRecord& record) {
            return record.sequence == up_to_sequence;
        });
    if (exact == records.end()) {
        throw error::invalidArgument(
            "up_to_sequence",
            "sequence is not an in-flight delivery for the current assignment");
    }

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> acknowledgement(
        db_->BeginTransaction(write_opts));
    if (!acknowledgement) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
            "Failed to begin group acknowledgement");
    }

    rocksdb::ReadOptions read_opts;
    std::string config_value;
    const auto config_key = makeConfigKey(group_id);
    const auto config_status =
        cf_ ? acknowledgement->GetForUpdate(
                  read_opts, cf_, config_key, &config_value,
                  /*exclusive=*/true)
            : acknowledgement->GetForUpdate(
                  read_opts, config_key, &config_value,
                  /*exclusive=*/true);
    if (config_status.IsNotFound()) {
        throw error::invalidArgument("Consumer group not found: " + group_id);
    }
    if (!config_status.ok()) {
        throw error::dbOperationFailed(
            "Lock group config for acknowledgement",
            config_status.ToString());
    }

    ConsumerGroupConfig config;
    try {
        config = ConsumerGroupConfig::fromJson(
            nlohmann::json::parse(config_value));
        if (config.group_id != group_id || config.consumer_count == 0 ||
            config.assignment_generation == 0) {
            throw error::internalError(
                "Invalid group config for '" + group_id + "'");
        }
    } catch (const CDCException&) {
        throw;
    } catch (const std::exception& e) {
        throw error::internalError(
            "Failed to parse group config for '" + group_id + "': " +
            e.what());
    }

    const auto partition =
        partitionForConsumer(consumer_id, config.consumer_count);
    if (exact->assignment_generation != config.assignment_generation ||
        exact->partition != partition) {
        throw error::invalidArgument(
            "up_to_sequence",
            "sequence belongs to a stale group assignment");
    }

    const auto owner_key =
        makeOwnerKey(group_id, config.assignment_generation, partition);
    std::string owner;
    const auto owner_status =
        cf_ ? acknowledgement->GetForUpdate(
                  read_opts, cf_, owner_key, &owner,
                  /*exclusive=*/true)
            : acknowledgement->GetForUpdate(
                  read_opts, owner_key, &owner,
                  /*exclusive=*/true);
    if (owner_status.IsNotFound()) {
        throw error::invalidArgument(
            "consumer_id", "consumer does not own the partition");
    }
    if (!owner_status.ok()) {
        throw error::dbOperationFailed(
            "Lock group partition owner for acknowledgement",
            owner_status.ToString());
    }
    if (owner.empty()) {
        throw error::internalError(
            "Empty group partition owner for '" + group_id + "'");
    }
    const auto owner_lease = readOwnershipLease(owner, group_id);
    const auto local_group = local_lease_epochs_.find(group_id);
    const bool has_local_lease =
        local_group != local_lease_epochs_.end() &&
        local_group->second.find(partition) != local_group->second.end();
    if (owner_lease.consumer_id != consumer_id ||
        owner_lease.instance_id != instance_id_ || !has_local_lease ||
        local_group->second.at(partition) != owner_lease.epoch) {
        throw error::invalidArgument(
            "consumer_id", "consumer-group ownership lease is stale");
    }
    const auto renewal_now = wallClockNow();
    OwnershipLease renewed_lease = owner_lease;
    renewed_lease.expires_at =
        renewal_now + ownership_lease_duration_;
    const auto renew_status =
        cf_ ? acknowledgement->Put(
                  cf_, owner_key, encodeOwnershipLease(renewed_lease))
            : acknowledgement->Put(
                  owner_key, encodeOwnershipLease(renewed_lease));
    if (!renew_status.ok()) {
        throw error::dbOperationFailed(
            "Renew group lease for acknowledgement",
            renew_status.ToString());
    }

    const auto offset_key =
        makeOffsetKey(group_id, config.assignment_generation, partition);
    std::string offset_value;
    const auto offset_status =
        cf_ ? acknowledgement->GetForUpdate(
                  read_opts, cf_, offset_key, &offset_value,
                  /*exclusive=*/true)
            : acknowledgement->GetForUpdate(
                  read_opts, offset_key, &offset_value,
                  /*exclusive=*/true);
    if (!offset_status.ok() && !offset_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock group offset for acknowledgement",
            offset_status.ToString());
    }
    const auto current =
        offset_status.ok()
            ? parseDecimalOffset(
                  offset_value,
                  "partition offset for group '" + group_id + "'")
            : 0;
    if (up_to_sequence <= current) {
        throw error::invalidArgument(
            "up_to_sequence", "duplicate or backward acknowledgement");
    }

    for (const auto& record : records) {
        if (record.assignment_generation != config.assignment_generation ||
            record.partition != partition ||
            record.sequence > up_to_sequence) {
            continue;
        }
        const auto inflight_key =
            makeInFlightKey(config, partition, record.sequence);
        std::string inflight_value;
        const auto inflight_status =
            cf_ ? acknowledgement->GetForUpdate(
                      read_opts, cf_, inflight_key, &inflight_value, true)
                : acknowledgement->GetForUpdate(
                      read_opts, inflight_key, &inflight_value, true);
        if (inflight_status.IsNotFound()) {
            continue;
        }
        if (!inflight_status.ok()) {
            throw error::dbOperationFailed(
                "Lock delivered group event for acknowledgement",
                inflight_status.ToString());
        }
        const auto inflight_json =
            nlohmann::json::parse(inflight_value);
        if (inflight_json.at("consumer_id").get<std::string>() != consumer_id) {
            throw error::internalError(
                "Group in-flight delivery changed consumer");
        }
        const auto delete_status =
            cf_ ? acknowledgement->Delete(cf_, inflight_key)
                : acknowledgement->Delete(inflight_key);
        if (!delete_status.ok()) {
            throw error::dbOperationFailed(
                "Stage group in-flight acknowledgement",
                delete_status.ToString());
        }
    }

    const auto put_status =
        cf_ ? acknowledgement->Put(
                  cf_, offset_key, std::to_string(up_to_sequence))
            : acknowledgement->Put(
                  offset_key, std::to_string(up_to_sequence));
    if (!put_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Failed to stage group acknowledgement",
            put_status.ToString());
    }
    const auto commit_status = acknowledgement->Commit();
    if (!commit_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
            "Group acknowledgement commit unconfirmed",
            commit_status.ToString());
    }

    records.erase(
        std::remove_if(
            records.begin(), records.end(),
            [up_to_sequence, generation = config.assignment_generation,
             partition](const InFlightRecord& record) {
                return record.assignment_generation == generation &&
                       record.partition == partition &&
                       record.sequence <= up_to_sequence;
            }),
        records.end());
    THEMIS_DEBUG("acknowledgeEvents: group={} consumer={} partition={} acked up_to={}",
                 group_id, consumer_id, partition, up_to_sequence);
}

size_t ConsumerGroupManager::getInFlightCount(const std::string &group_id, const std::string &consumer_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    rocksdb::ReadOptions existence_opts;
    std::string config_value;
    const auto config_status =
        cf_ ? db_->Get(existence_opts, cf_, makeConfigKey(group_id),
                       &config_value)
            : db_->Get(existence_opts, makeConfigKey(group_id),
                       &config_value);
    if (config_status.IsNotFound()) {
        inflight_[group_id].erase(consumer_id);
        return 0;
    }
    if (!config_status.ok()) {
        throw error::dbOperationFailed(
            "Get group config for in-flight count",
            config_status.ToString());
    }
    const auto config = readConfigLocked(group_id);
    const auto partition =
        partitionForConsumer(consumer_id, config.consumer_count);
    loadInFlightLocked(config, partition, consumer_id);
    auto git = inflight_.find(group_id);
    if (git == inflight_.end()) {
        return 0;
    }
    auto cit = git->second.find(consumer_id);
    if (cit == git->second.end()) {
        return 0;
    }
    return cit->second.size();
}

InFlightStats ConsumerGroupManager::getInFlightStats(const std::string &group_id, const std::string &consumer_id,
                                                     uint32_t ack_timeout_ms) const {
    InFlightStats stats;
    stats.group_id    = group_id;
    stats.consumer_id = consumer_id;

    const auto now     = wallClockNow();
    const auto timeout = std::chrono::milliseconds(ack_timeout_ms);

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    rocksdb::ReadOptions existence_opts;
    std::string config_value;
    const auto config_status =
        cf_ ? db_->Get(existence_opts, cf_, makeConfigKey(group_id),
                       &config_value)
            : db_->Get(existence_opts, makeConfigKey(group_id),
                       &config_value);
    if (config_status.IsNotFound()) {
        inflight_[group_id].erase(consumer_id);
        return stats;
    }
    if (!config_status.ok()) {
        throw error::dbOperationFailed(
            "Get group config for in-flight stats",
            config_status.ToString());
    }
    const auto config = readConfigLocked(group_id);
    const auto partition =
        partitionForConsumer(consumer_id, config.consumer_count);
    loadInFlightLocked(config, partition, consumer_id);
    auto git = inflight_.find(group_id);
    if (git == inflight_.end()) {
        return stats;
    }
    auto cit = git->second.find(consumer_id);
    if (cit == git->second.end()) {
        return stats;
    }

    const auto &records  = cit->second;
    stats.inflight_count = records.size();
    for (const auto &rec : records) {
        if (stats.oldest_inflight_sequence == 0 || rec.sequence < stats.oldest_inflight_sequence) {
            stats.oldest_inflight_sequence = rec.sequence;
        }
        if (ack_timeout_ms > 0 && (now - rec.delivered_at) >= timeout) {
            stats.overdue_count++;
        }
    }

    return stats;
}

} // namespace cdc
} // namespace themis
