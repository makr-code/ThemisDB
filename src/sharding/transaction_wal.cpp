/**
 * @file transaction_wal.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/transaction_wal.h"
#include <spdlog/spdlog.h>
#include <filesystem>
#include <chrono>
#include <stdexcept>

namespace sharding {

// TWAL-2: static_assert guards lock the TransactionWALEntryType enum values so
// that a future enum change causes a compile-time error instead of a silent
// recovery failure (wrong entries silently filtered out in readEntries()).
static_assert(static_cast<uint8_t>(TransactionWALEntryType::BEGIN)      == 130,
              "TWAL-2: TransactionWALEntryType::BEGIN must stay at 130 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::PREPARE)    == 131,
              "TWAL-2: TransactionWALEntryType::PREPARE must stay at 131 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::PREPARED)   == 132,
              "TWAL-2: TransactionWALEntryType::PREPARED must stay at 132 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::COMMIT)     == 133,
              "TWAL-2: TransactionWALEntryType::COMMIT must stay at 133 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::COMMITTED)  == 134,
              "TWAL-2: TransactionWALEntryType::COMMITTED must stay at 134 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::ABORT)      == 135,
              "TWAL-2: TransactionWALEntryType::ABORT must stay at 135 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::ABORTED)    == 136,
              "TWAL-2: TransactionWALEntryType::ABORTED must stay at 136 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionWALEntryType::COMPENSATE) == 137,
              "TWAL-2: TransactionWALEntryType::COMPENSATE must stay at 137 for WAL compatibility");
static_assert(static_cast<uint8_t>(TransactionProtocol::TWO_PHASE_COMMIT) == 0 &&
                  static_cast<uint8_t>(TransactionProtocol::THREE_PHASE_COMMIT) == 1 &&
                  static_cast<uint8_t>(TransactionProtocol::SAGA) == 2 &&
                  static_cast<uint8_t>(TransactionProtocol::PERCOLATOR) == 3 &&
                  static_cast<uint8_t>(TransactionProtocol::CALVIN) == 4,
              "TransactionProtocol values are persisted in shared transaction WAL records");

TransactionWAL::TransactionWAL(const TransactionWALConfig& config)
    : config_(config), current_lsn_(0, 0) {}

TransactionWAL::~TransactionWAL() = default;

/**
 * @brief Initialize.
 * @return True when the operation succeeds.
 * @details Calls: std::filesystem::exists(), std::filesystem::create_directories(), spdlog::info(), spdlog::error(), what().
 */
bool TransactionWAL::initialize() {
    try {
        if (wal_manager_) {
            return wal_manager_->hasCompleteRecoveryReplay();
        }
        if (config_.shared_wal_owner) {
            if (!config_.wal_directory.empty() ||
                config_.shared_wal_stream_id.empty() ||
                config_.shared_wal_shard_id.empty()) {
                throw std::invalid_argument(
                    "shared transaction WAL requires an owner, stream, and shard binding without a dedicated directory");
            }
        } else if (!config_.shared_wal_stream_id.empty() ||
                   !config_.shared_wal_shard_id.empty()) {
            throw std::invalid_argument(
                "transaction WAL stream and shard binding require a shared owner");
        }

        if (!config_.shared_wal_owner) {
            if (!std::filesystem::exists(config_.wal_directory)) {
                std::filesystem::create_directories(config_.wal_directory);
                spdlog::info("Created transaction WAL directory: {}", config_.wal_directory);
            }
        }

        // Create snapshot directory
        if (!std::filesystem::exists(config_.snapshot_directory)) {
            std::filesystem::create_directories(config_.snapshot_directory);
            spdlog::info("Created transaction snapshot directory: {}", config_.snapshot_directory);
        }

        // Initialize WAL manager
        themis::sharding::WALManagerConfig wal_config;
        wal_config.wal_directory = config_.wal_directory;
        wal_config.segment_size = config_.segment_size;
        wal_config.sync_on_write = config_.sync_on_write;
        if (config_.shared_wal_owner) {
            wal_config.shared_owner = config_.shared_wal_owner;
            wal_config.shared_stream_id = config_.shared_wal_stream_id;
            wal_config.shared_codec_id =
                std::string(themis::sharding::kTransactionSharedWALCodec);
            wal_config.shared_shard_id = config_.shared_wal_shard_id;
        }

        wal_manager_ = std::make_unique<WALManager>(
            wal_config, themis::sharding::WALTypeDomain::TRANSACTION);

        spdlog::info("Transaction WAL initialized successfully");
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to initialize transaction WAL: {}", e.what());
        return false;
    }
}

/**
 * @brief Log Begin.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] protocol Input parameter.
 * @param[in] participants Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logBegin(const std::string& transaction_id,
                              TransactionProtocol protocol,
                              const std::vector<std::string>& participants) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::BEGIN;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.protocol = protocol;
    entry.participants = participants;

    nlohmann::json data;
    data["transaction_id"] = transaction_id;
    data["protocol"] = static_cast<int>(protocol);
    data["participants"] = participants;
    entry.data = data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged BEGIN for transaction {} at LSN {}", transaction_id, lsn.toString());
    return lsn;
}

/**
 * @brief Log Prepare.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] participant_id Identifier of the participant.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logPrepare(const std::string& transaction_id,
                                const std::string& participant_id,
                                const nlohmann::json& data) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::PREPARE;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.participant_id = participant_id;
    entry.data = data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged PREPARE for transaction {} participant {} at LSN {}",
                  transaction_id, participant_id, lsn.toString());
    return lsn;
}

/**
 * @brief Log Prepared.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] participant_id Identifier of the participant.
 * @param[in] vote Input parameter.
 * @param[in] response Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logPrepared(const std::string& transaction_id,
                                 const std::string& participant_id,
                                 bool vote,
                                 const std::string& response) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::PREPARED;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.participant_id = participant_id;
    entry.vote = vote;
    entry.reason = response;

    nlohmann::json data;
    data["vote"] = vote;
    data["response"] = response;
    entry.data = data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged PREPARED for transaction {} participant {} vote={} at LSN {}",
                  transaction_id, participant_id, vote, lsn.toString());
    return lsn;
}

/**
 * @brief Log Commit.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logCommit(const std::string& transaction_id,
                               const nlohmann::json& data) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::COMMIT;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.data = data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged COMMIT for transaction {} at LSN {}", transaction_id, lsn.toString());
    return lsn;
}

/**
 * @brief Log Committed.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] participant_id Identifier of the participant.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logCommitted(const std::string& transaction_id,
                                  const std::string& participant_id) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::COMMITTED;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.participant_id = participant_id;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged COMMITTED for transaction {} participant {} at LSN {}",
                  transaction_id, participant_id, lsn.toString());
    return lsn;
}

/**
 * @brief Log Abort.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] reason Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logAbort(const std::string& transaction_id,
                              const std::string& reason) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::ABORT;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.reason = reason;

    nlohmann::json data;
    data["reason"] = reason;
    entry.data = data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged ABORT for transaction {} reason='{}' at LSN {}",
                  transaction_id, reason, lsn.toString());
    return lsn;
}

/**
 * @brief Log Aborted.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] participant_id Identifier of the participant.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logAborted(const std::string& transaction_id,
                                const std::string& participant_id) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::ABORTED;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.participant_id = participant_id;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged ABORTED for transaction {} participant {} at LSN {}",
                  transaction_id, participant_id, lsn.toString());
    return lsn;
}

/**
 * @brief Log Compensate.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] step_id Identifier of the step.
 * @param[in] compensation_data Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), toWALEntry(), append(), lsn_guard(), getCurrentLSN(), spdlog::debug().
 */
LSN TransactionWAL::logCompensate(const std::string& transaction_id,
                                   const std::string& step_id,
                                   const nlohmann::json& compensation_data) {
    TransactionWALEntry entry;
    entry.type = TransactionWALEntryType::COMPENSATE;
    entry.timestamp = std::chrono::system_clock::now().time_since_epoch().count();
    entry.transaction_id = transaction_id;
    entry.participant_id = step_id;  // Use participant_id field for step_id
    entry.data = compensation_data;

    auto wal_entry = toWALEntry(entry);
    LSN lsn = wal_manager_->append(wal_entry);
    
    { std::lock_guard<std::mutex> lsn_guard(lsn_mutex_); current_lsn_ = wal_manager_->getCurrentLSN(); }
    entry.lsn = lsn;

    spdlog::debug("Logged COMPENSATE for transaction {} step {} at LSN {}",
                  transaction_id, step_id, lsn.toString());
    return lsn;
}

/**
 * @brief Read Entries.
 * @param[in] start_lsn Input parameter.
 * @return Return value.
 * @details Calls: readRange(), fromWALEntry(), has_value(), push_back(), value(), spdlog::debug(), size(), toString().
 */
std::vector<TransactionWALEntry> TransactionWAL::readEntries(LSN start_lsn) {
    std::vector<TransactionWALEntry> entries;

    try {
        auto wal_entries = wal_manager_->readRange(start_lsn);
        
        for (const auto& wal_entry : wal_entries) {
            const auto wal_type = static_cast<uint8_t>(wal_entry.type);
            if (wal_type != static_cast<uint8_t>(TransactionWALEntryType::BEGIN) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::PREPARE) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::PREPARED) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::COMMIT) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::COMMITTED) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::ABORT) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::ABORTED) &&
                wal_type != static_cast<uint8_t>(TransactionWALEntryType::COMPENSATE)) {
                throw std::runtime_error("non-transaction entry in transaction WAL manager");
            }
            auto txn_entry = fromWALEntry(wal_entry);
            if (txn_entry.has_value()) {
                entries.push_back(txn_entry.value());
            } else {
                throw std::runtime_error("invalid transaction WAL payload");
            }
        }

        spdlog::debug("Read {} transaction WAL entries from LSN {}",entries.size(), start_lsn.toString());
    } catch (const std::exception& e) {
        spdlog::error("Failed to read transaction WAL entries: {}", e.what());
        throw;
    }
    return entries;
}

bool TransactionWAL::shouldCreateSnapshot(uint64_t operations_count) const {
    return operations_count >= config_.snapshot_interval;
}

LSN TransactionWAL::getCurrentLSN() const {
    if (wal_manager_) {
        return wal_manager_->getCurrentLSN();
    }
    /**
     * @brief Lsn guard.
     * @param[in] lsn_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lsn_guard(lsn_mutex_);
    return current_lsn_;
}

/**
 * @brief To WALEntry.
 * @param[in] txn_entry Input parameter.
 * @return Return value.
 * @details Calls: empty(), is_null().
 */
WALEntry TransactionWAL::toWALEntry(const TransactionWALEntry& txn_entry) {
    WALEntry wal_entry;
    wal_entry.lsn = txn_entry.lsn;
    wal_entry.type = static_cast<themis::sharding::WALEntryType>(static_cast<uint8_t>(txn_entry.type));
    wal_entry.timestamp = txn_entry.timestamp;

    // Serialize to JSON
    nlohmann::json payload;
    payload["transaction_id"] = txn_entry.transaction_id;
    payload["protocol"] = static_cast<int>(txn_entry.protocol);
    
    if (!txn_entry.participants.empty()) {
        payload["participants"] = txn_entry.participants;
    }
    
    if (!txn_entry.participant_id.empty()) {
        payload["participant_id"] = txn_entry.participant_id;
    }
    
    if (!txn_entry.data.is_null()) {
        payload["data"] = txn_entry.data;
    }
    
    if (txn_entry.type == TransactionWALEntryType::PREPARED) {
        payload["vote"] = txn_entry.vote;
    }
    
    if (!txn_entry.reason.empty()) {
        payload["reason"] = txn_entry.reason;
    }

    wal_entry.data = payload;
    return wal_entry;
}

/**
 * @brief From WALEntry.
 * @param[in] wal_entry Input parameter.
 * @return Return value.
 * @details Calls: value(), contains(), spdlog::error(), what().
 */
std::optional<TransactionWALEntry> TransactionWAL::fromWALEntry(const WALEntry& wal_entry) {
    try {
        const auto raw_type = static_cast<uint8_t>(wal_entry.type);
        if (raw_type != static_cast<uint8_t>(TransactionWALEntryType::BEGIN) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::PREPARE) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::PREPARED) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::COMMIT) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::COMMITTED) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::ABORT) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::ABORTED) &&
            raw_type != static_cast<uint8_t>(TransactionWALEntryType::COMPENSATE)) {
            return std::nullopt;
        }
        TransactionWALEntry txn_entry;
        txn_entry.lsn = wal_entry.lsn;
        txn_entry.type = static_cast<TransactionWALEntryType>(static_cast<uint8_t>(wal_entry.type));
        txn_entry.timestamp = wal_entry.timestamp;

        // Deserialize from JSON
        nlohmann::json payload = wal_entry.data;
        
        txn_entry.transaction_id = payload.value("transaction_id", "");
        txn_entry.protocol = static_cast<TransactionProtocol>(
            payload.value("protocol", 0)
        );
        
        if (payload.contains("participants")) {
            txn_entry.participants = payload["participants"].get<std::vector<std::string>>();
        }
        
        if (payload.contains("participant_id")) {
            txn_entry.participant_id = payload["participant_id"].get<std::string>();
        }
        
        if (payload.contains("data")) {
            txn_entry.data = payload["data"];
        }
        
        if (payload.contains("vote")) {
            txn_entry.vote = payload["vote"].get<bool>();
        }
        
        if (payload.contains("reason")) {
            txn_entry.reason = payload["reason"].get<std::string>();
        }

        return txn_entry;
    } catch (const std::exception& e) {
        spdlog::error("Failed to deserialize transaction WAL entry: {}", e.what());
        return std::nullopt;
    }
}

} // namespace sharding

