/**
 * @file wal_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "sharding/wal_manager.h"
#include "storage/wal_storage.h"
#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace themis::sharding {

namespace {

[[nodiscard]] bool isAllowedWALType(WALEntryType type, WALTypeDomain domain) {
    const auto value = static_cast<uint8_t>(type);
    switch (domain) {
    case WALTypeDomain::CANONICAL:
        return value == static_cast<uint8_t>(WALEntryType::INSERT) ||
               value == static_cast<uint8_t>(WALEntryType::UPDATE) ||
               value == static_cast<uint8_t>(WALEntryType::DELETE) ||
               value == static_cast<uint8_t>(WALEntryType::BEGIN_TX) ||
               value == static_cast<uint8_t>(WALEntryType::COMMIT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::ABORT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::CHECKPOINT) ||
               value == static_cast<uint8_t>(WALEntryType::PREPARE_TX);
    case WALTypeDomain::PAXOS:
        return value == 110 || value == 111 || value == 112 || value == 113 ||
               value == 114 || value == 115 || value == 116;
    case WALTypeDomain::METADATA:
        return value == 120 || value == 121 || value == 122;
    case WALTypeDomain::TRANSACTION:
        return value == 130 || value == 131 || value == 132 || value == 133 ||
               value == 134 || value == 135 || value == 136 || value == 137;
    }
    throw std::invalid_argument("Unknown WAL type domain");
}

[[nodiscard]] std::string walDomainName(WALTypeDomain domain) {
    switch (domain) {
    case WALTypeDomain::CANONICAL:
        return "canonical";
    case WALTypeDomain::PAXOS:
        return "paxos";
    case WALTypeDomain::METADATA:
        return "metadata";
    case WALTypeDomain::TRANSACTION:
        return "transaction";
    }
    throw std::invalid_argument("Unknown WAL type domain");
}

void validateWALType(WALEntryType type, WALTypeDomain domain) {
    if (!isAllowedWALType(type, domain)) {
        throw std::runtime_error(
            "WAL entry type " + std::to_string(static_cast<unsigned>(type)) +
            " is not allowed in the " + walDomainName(domain) + " type domain");
    }
}

} // namespace

// ============================================================================
// LSN Implementation
// ============================================================================

LSN LSN::fromString(const std::string& str) {
    size_t pos = str.find('/');
    if (pos == std::string::npos) {
        throw std::invalid_argument("Invalid LSN format: " + str);
    }

    uint64_t segment = std::stoull(str.substr(0, pos));
    uint64_t offset = std::stoull(str.substr(pos + 1));

    return LSN(segment, offset);
}

// ============================================================================
// WALEntry Implementation
// ============================================================================

std::vector<uint8_t> WALEntry::serialize() const {
    std::vector<uint8_t> result;

    // Format: [type:1][timestamp:8][lsn_segment:8][lsn_offset:8][tx_id_len:4][tx_id][data_len:4][data]
    result.push_back(static_cast<uint8_t>(type));

    for (int i = 7; i >= 0; --i) {
        result.push_back((timestamp >> (i * 8)) & 0xFF);
    }
    for (int i = 7; i >= 0; --i) {
        result.push_back((lsn.segment >> (i * 8)) & 0xFF);
    }
    for (int i = 7; i >= 0; --i) {
        result.push_back((lsn.offset >> (i * 8)) & 0xFF);
    }

    uint32_t tx_id_len = static_cast<uint32_t>(transaction_id.size());
    for (int i = 3; i >= 0; --i) {
        result.push_back((tx_id_len >> (i * 8)) & 0xFF);
    }
    result.insert(result.end(), transaction_id.begin(), transaction_id.end());

    std::string data_str = data.dump();
    uint32_t data_len = static_cast<uint32_t>(data_str.size());
    for (int i = 3; i >= 0; --i) {
        result.push_back((data_len >> (i * 8)) & 0xFF);
    }
    result.insert(result.end(), data_str.begin(), data_str.end());

    return result;
}

WALEntry WALEntry::deserialize(const std::vector<uint8_t>& bytes) {
    return deserialize(bytes, WALTypeDomain::CANONICAL);
}

WALEntry WALEntry::deserialize(const std::vector<uint8_t>& bytes,
                               WALTypeDomain domain) {
    if (bytes.size() < 29) {
        throw std::runtime_error("WAL entry too small");
    }

    WALEntry entry;
    size_t pos = 0;

    entry.type = static_cast<WALEntryType>(bytes[pos++]);

    entry.timestamp = 0;
    for (int i = 0; i < 8; ++i) {
        entry.timestamp = (entry.timestamp << 8) | bytes[pos++];
    }

    entry.lsn.segment = 0;
    for (int i = 0; i < 8; ++i) {
        entry.lsn.segment = (entry.lsn.segment << 8) | bytes[pos++];
    }

    entry.lsn.offset = 0;
    for (int i = 0; i < 8; ++i) {
        entry.lsn.offset = (entry.lsn.offset << 8) | bytes[pos++];
    }

    uint32_t tx_id_len = 0;
    for (int i = 0; i < 4; ++i) {
        tx_id_len = (tx_id_len << 8) | bytes[pos++];
    }

    if (pos + tx_id_len > bytes.size()) {
        throw std::runtime_error("WAL entry truncated: transaction_id overruns buffer");
    }
    entry.transaction_id = std::string(bytes.begin() + pos, bytes.begin() + pos + tx_id_len);
    pos += tx_id_len;

    if (pos + 4 > bytes.size()) {
        throw std::runtime_error("WAL entry truncated: missing data_len field");
    }
    uint32_t data_len = 0;
    for (int i = 0; i < 4; ++i) {
        data_len = (data_len << 8) | bytes[pos++];
    }

    if (pos + data_len != bytes.size()) {
        throw std::runtime_error("WAL entry truncated: data overruns buffer");
    }
    std::string data_str(bytes.begin() + pos, bytes.begin() + pos + data_len);
    entry.data = nlohmann::json::parse(data_str);
    validateWALType(entry.type, domain);

    return entry;
}

size_t WALEntry::size() const {
    return 1 + 8 + 8 + 8 + 4 + transaction_id.size() + 4 + data.dump().size();
}

// ============================================================================
// WALManager Implementation
// ============================================================================

WALManager::WALManager(const WALManagerConfig& config)
    : WALManager(config, WALTypeDomain::CANONICAL) {
}

WALManager::WALManager(const WALManagerConfig& config, WALTypeDomain domain)
    : config_(config), type_domain_(domain), current_lsn_(1, 0),
      oldest_lsn_(1, 0) {
    // Validate even for an empty/new directory before any storage side effect.
    (void)walDomainName(type_domain_);
    if (config_.max_entry_bytes == 0 ||
        config_.max_entry_bytes > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument("WAL max_entry_bytes is outside the supported range");
    }
    std::error_code ec = {};
    std::filesystem::create_directories(config_.wal_directory, ec);

    themis::WALStorage::Config durability_cfg;
    durability_cfg.dir = config_.wal_directory;
    durability_cfg.rotation_threshold_bytes = config_.segment_size;
    durability_cfg.fsync_on_write = config_.sync_on_write;
    durability_cfg.reject_incomplete_tail = config_.reject_incomplete_tail;
    durability_cfg.max_key_bytes = 4096;
    durability_cfg.max_value_bytes =
        static_cast<uint32_t>(config_.max_entry_bytes);

    uint64_t previous_sequence = 0;
    uint64_t recovery_records = 0;
    uint64_t recovery_bytes = 0;
    auto open_res = themis::WALStorage::open(
        durability_cfg,
        [this, &previous_sequence, &recovery_records, &recovery_bytes](
            const themis::WALStorage::Entry& recovered) {
            if (recovered.sequence != previous_sequence + 1) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
            }
            previous_sequence = recovered.sequence;
            current_lsn_ = sequenceToLsn(recovered.sequence + 1);
            ++recovery_records;
            if (recovery_records > config_.max_recovery_records ||
                recovered.value.size() >
                    config_.max_recovery_bytes - recovery_bytes) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            recovery_bytes += recovered.value.size();
            if (recovered.type != themis::WALStorage::EntryType::PUT) {
                if (type_domain_ == WALTypeDomain::METADATA) {
                    recovery_replay_complete_ = false;
                    complete_history_ = false;
                    return false;
                }
                return true;
            }
            if (recovered.key != "wal_entry") {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            if (recovered.value.size() > config_.max_entry_bytes) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }

            std::vector<uint8_t> payload(recovered.value.begin(), recovered.value.end());
            WALEntry entry;
            try {
                entry = WALEntry::deserialize(payload, type_domain_);
            } catch (...) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            entry.lsn = sequenceToLsn(recovered.sequence);
            if (config_.recovery_callback && !config_.recovery_callback(entry)) {
                return false;
            }
            entries_.push_back(entry);
            cached_bytes_ += payload.size();
            trimInMemoryEntries();
            total_entries_++;
            total_bytes_ += payload.size();
            return true;
        },
        &recovery_result_);

    if (!open_res) {
        throw std::runtime_error(
            "Failed to initialize WALStorage for sharding WAL manager: " +
            open_res.error().context());
    }

    durability_wal_ = std::move(*open_res);
    config_.recovery_callback = {};
    if (recovery_result_.status != themis::WALStorage::RecoveryStatus::Complete) {
        recovery_replay_complete_ = false;
        complete_history_ = false;
    }
    if (!entries_.empty()) {
        oldest_lsn_ = entries_.front().lsn;
    }
}

WALManager::~WALManager() {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)flushUnlocked();
}

LSN WALManager::append(const WALEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!durability_wal_) {
        throw std::runtime_error("WALManager append called before durability WAL initialization");
    }
    validateWALType(entry.type, type_domain_);

    WALEntry entry_copy = entry;
    entry_copy.lsn = sequenceToLsn(durability_wal_->lastSequence() + 1);
    entry_copy.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    const auto payload = entry_copy.serialize();
    if (payload.size() > config_.max_entry_bytes) {
        throw std::runtime_error("WAL entry exceeds configured max_entry_bytes");
    }
    std::string value(payload.begin(), payload.end());
    // Any append advances the tail and invalidates our durable-flush marker.
    // Set this before the storage operation so even a partial/failed append
    // cannot leave a stale "durable" result visible to a later flushDurable().
    durability_confirmed_ = false;
    const bool history_was_complete = complete_history_;
    complete_history_ = false;
    auto append_res = [&] {
        try {
            return durability_wal_->appendPut("wal_entry", value);
        } catch (...) {
            recovery_replay_complete_ = false;
            throw;
        }
    }();
    if (!append_res) {
        recovery_replay_complete_ = false;
        throw std::runtime_error("WALManager durable append failed: " +
                                 append_res.error().context());
    }

    entry_copy.lsn = sequenceToLsn(*append_res);
    entries_.push_back(entry_copy);
    cached_bytes_ += payload.size();
    const auto entries_before_trim = entries_.size();
    trimInMemoryEntries();
    const bool retained_all = entries_.size() == entries_before_trim;
    current_lsn_ = sequenceToLsn(*append_res + 1);
    if (entries_.size() == 1) {
        oldest_lsn_ = entry_copy.lsn;
    }

    total_entries_++;
    total_bytes_ += payload.size();
    complete_history_ = history_was_complete && retained_all;

    if (config_.sync_on_write) {
        // WALStorage::appendPut() applies its fsync_on_write policy and reports
        // sync failures before returning. Do not issue a second fsync here.
        durability_confirmed_ = true;
    }

    return entry_copy.lsn;
}

std::optional<WALEntry> WALManager::read(const LSN& lsn) {
    auto entries = readRange(lsn, LSN(lsn.segment, lsn.offset + 1));
    if (entries.empty()) {
        return std::nullopt;
    }
    return entries[0];
}

std::vector<WALEntry> WALManager::readRange(const LSN& start_lsn,
                                            const std::optional<LSN>& end_lsn) {
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<WALEntry> result = {};
    result.reserve(entries_.size());
    for (const auto& entry : entries_) {
        if (entry.lsn < start_lsn) {
            continue;
        }
        if (end_lsn.has_value() && entry.lsn >= *end_lsn) {
            break;
        }
        result.push_back(entry);
    }
    return result;
}

std::vector<WALEntry> WALManager::readCompleteHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!complete_history_) {
        throw std::runtime_error(
            "WAL history is not provably complete; reconciliation required");
    }
    return entries_;
}

bool WALManager::hasCompleteRecoveryReplay() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recovery_replay_complete_;
}

LSN WALManager::getCurrentLSN() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_lsn_;
}

LSN WALManager::getOldestLSN() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return oldest_lsn_;
}

void WALManager::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)flushUnlocked();
}

bool WALManager::flushDurable() {
    std::lock_guard<std::mutex> lock(mutex_);
    // A synchronous append already flushed and validated its stable-storage
    // operation. A caller's immediate confirmation must not repeat that I/O.
    // Buffered WAL policy still performs every explicitly requested flush.
    if (config_.sync_on_write && durability_confirmed_) {
        return true;
    }
    const bool flushed = flushUnlocked();
    if (flushed) {
        durability_confirmed_ = true;
    } else {
        recovery_replay_complete_ = false;
    }
    return flushed;
}

bool WALManager::flushUnlocked() {
    if (!durability_wal_) {
        THEMIS_WARN("Sharding WALManager flush failed: WAL storage is unavailable");
        return false;
    }
    auto flush_res = durability_wal_->flush();
    if (!flush_res) {
        THEMIS_WARN("Sharding WALManager flush failed: {}", flush_res.error().context());
        return false;
    }
    return true;
}

LSN WALManager::checkpoint() {
    WALEntry checkpoint_entry;
    checkpoint_entry.type = WALEntryType::CHECKPOINT;
    checkpoint_entry.data = {
        {"checkpoint_lsn", getCurrentLSN().toString()}
    };

    const LSN lsn = append(checkpoint_entry);

    std::lock_guard<std::mutex> lock(mutex_);
    // The checkpoint marker is a separate storage operation after append().
    // Do not let a later explicit flush be elided by the append's marker.
    durability_confirmed_ = false;
    if (durability_wal_) {
        const bool history_was_complete = complete_history_;
        complete_history_ = false;
        try {
            auto res = durability_wal_->checkpoint(false);
            if (res) {
                complete_history_ = history_was_complete;
                current_lsn_ = sequenceToLsn(*res + 1);
            } else {
                recovery_replay_complete_ = false;
                THEMIS_WARN("Sharding WALManager checkpoint durability marker failed: {}",
                            res.error().context());
            }
        } catch (...) {
            recovery_replay_complete_ = false;
            throw;
        }
    }
    return lsn;
}

void WALManager::truncate(const LSN& lsn) {
    // Destructive cleanup requires proof stronger than a logical tail:
    // WALStorage::checkpoint(true) deletes complete segments and the manager
    // has no durable snapshot manifest or transaction tying `lsn` to an
    // installed recovery image. Keep this public boundary fail-closed until
    // such a protocol exists. In particular, do not evict serving-cache state
    // before physical cleanup has been made atomically recoverable.
    (void)lsn;
    throw std::runtime_error(
        "WALManager truncate is disabled: no verified durable snapshot anchor "
        "protocol is available for segment deletion");
}

WALManager::Statistics WALManager::getStatistics() const {
    std::lock_guard<std::mutex> lock(mutex_);

    Statistics stats;
    stats.total_entries = total_entries_;
    stats.total_bytes = total_bytes_;
    stats.current_lsn = current_lsn_;
    stats.oldest_lsn = oldest_lsn_;
    stats.segments = durability_wal_ ? durability_wal_->segmentCount() : 0;
    return stats;
}

themis::WALStorage::RecoveryResult WALManager::getRecoveryResult() const {
    return recovery_result_;
}

void WALManager::trimInMemoryEntries() {
    if (config_.max_in_memory_entries == 0) {
        if (!entries_.empty()) {
            complete_history_ = false;
        }
        cached_bytes_ = 0;
        entries_.clear();
        oldest_lsn_ = current_lsn_;
        return;
    }

    size_t drop_count = 0;
    while (drop_count < entries_.size() &&
           (entries_.size() - drop_count > config_.max_in_memory_entries ||
            cached_bytes_ > config_.max_in_memory_bytes)) {
        cached_bytes_ -= entries_[drop_count].size();
        ++drop_count;
    }
    if (drop_count == 0) {
        if (!entries_.empty()) {
            oldest_lsn_ = entries_.front().lsn;
        }
        return;
    }

    complete_history_ = false;
    entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(drop_count));
    if (!entries_.empty()) {
        oldest_lsn_ = entries_.front().lsn;
    }
}

LSN WALManager::sequenceToLsn(uint64_t sequence) const {
    if (sequence == 0) {
        return LSN(1, 0);
    }
    return LSN(1, sequence);
}

} // namespace themis::sharding
