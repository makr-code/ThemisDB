/**
 * @file raft_db_state_machine.cpp
 * @brief Transactional application of committed entity commands to shard storage.
 */

#include "sharding/raft_db_state_machine.h"

#include "index/secondary_index.h"
#include "sharding/raft_log.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "raft_two_phase_commit_decision_internal.h"

#include <openssl/sha.h>
#include <nlohmann/json.hpp>

#include <array>
#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace themisdb::sharding {
namespace {

using Json = nlohmann::json;
constexpr std::string_view kCommandPrefix = "themisdb.db.entity.v1:";
constexpr uint32_t kCommandSchemaVersion = 1;
constexpr uint32_t kWatermarkSchemaVersion = 1;
constexpr std::size_t kMaxIdentityBytes = 256;

struct WatermarkData {
    RaftDbStateMachine::AppliedWatermark value;
    std::string last_command_sha256;
};

struct ParsedCommand {
    enum class Operation { PUT, DELETE };
    Operation operation = Operation::PUT;
    std::string table;
    std::string primary_key;
    std::string entity_json;
};

std::string_view byteStringView(const std::vector<uint8_t>& bytes) {
    return {
        reinterpret_cast<const char*>(bytes.data()),
        bytes.size()
    };
}

RaftDbStateMachine::Result makeResult(
    RaftDbStateMachine::Status status,
    std::string error = {},
    std::optional<RaftDbStateMachine::AppliedWatermark> watermark = std::nullopt) {
    return {status, std::move(watermark), std::move(error)};
}

std::string sha256Hex(std::string_view input) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    if (SHA256(reinterpret_cast<const unsigned char*>(input.data()),
               input.size(), digest.data()) == nullptr) {
        throw std::runtime_error("SHA-256 command digest failed");
    }

    std::ostringstream encoded;
    encoded << std::hex << std::setfill('0');
    for (const auto byte : digest) {
        encoded << std::setw(2) << static_cast<unsigned int>(byte);
    }
    return encoded.str();
}

bool isSha256Hex(std::string_view digest) {
    return digest.size() == 64 &&
           std::all_of(digest.begin(), digest.end(), [](char value) {
               return (value >= '0' && value <= '9') ||
                      (value >= 'a' && value <= 'f');
           });
}

std::string encodeWatermark(const WatermarkData& watermark) {
    return Json{
        {"schema_version", kWatermarkSchemaVersion},
        {"database_generation", watermark.value.database_generation},
        {"index", watermark.value.index},
        {"term", watermark.value.term},
        {"last_command_sha256", watermark.last_command_sha256}
    }.dump();
}

bool decodeWatermark(std::string_view serialized, WatermarkData& out, std::string& error) {
    const auto json = Json::parse(std::string(serialized), nullptr, false);
    if (json.is_discarded() || !json.is_object() || json.size() != 5 ||
        !json.contains("schema_version") || !json["schema_version"].is_number_unsigned() ||
        json["schema_version"].get<uint64_t>() != kWatermarkSchemaVersion ||
        !json.contains("database_generation") || !json["database_generation"].is_string() ||
        !json.contains("index") || !json["index"].is_number_unsigned() ||
        !json.contains("term") || !json["term"].is_number_unsigned() ||
        !json.contains("last_command_sha256") || !json["last_command_sha256"].is_string()) {
        error = "Raft DB applied watermark is malformed or has an unsupported schema";
        return false;
    }

    out.value.database_generation = json["database_generation"].get<std::string>();
    out.value.index = json["index"].get<uint64_t>();
    out.value.term = json["term"].get<uint64_t>();
    out.last_command_sha256 = json["last_command_sha256"].get<std::string>();
    if (out.value.database_generation.empty() ||
        (out.value.index == 0 &&
         (out.value.term != 0 || !out.last_command_sha256.empty())) ||
        (out.value.index != 0 &&
         (out.value.term == 0 || !isSha256Hex(out.last_command_sha256)))) {
        error = "Raft DB applied watermark has inconsistent fields";
        return false;
    }
    return true;
}

bool parseCommand(std::string_view bytes,
                  ParsedCommand& out,
                  std::string& error) {
    if (bytes.size() > RaftAppendEntriesLimits::max_command_bytes ||
        bytes.substr(0, kCommandPrefix.size()) != kCommandPrefix) {
        error = "Raft DB command has an unsupported prefix or exceeds the size limit";
        return false;
    }

    const auto json = Json::parse(
        std::string(bytes.substr(kCommandPrefix.size())), nullptr, false);
    if (json.is_discarded() || !json.is_object() ||
        !json.contains("schema_version") ||
        !json["schema_version"].is_number_unsigned() ||
        json["schema_version"].get<uint64_t>() != kCommandSchemaVersion ||
        !json.contains("operation") || !json["operation"].is_string() ||
        !json.contains("table") || !json["table"].is_string() ||
        !json.contains("primary_key") || !json["primary_key"].is_string()) {
        error = "Raft DB command is malformed or has an unsupported schema";
        return false;
    }

    out.table = json["table"].get<std::string>();
    out.primary_key = json["primary_key"].get<std::string>();
    const auto operation = json["operation"].get<std::string>();
    if (out.table.empty() || out.primary_key.empty() ||
        out.table.size() > kMaxIdentityBytes ||
        out.primary_key.size() > kMaxIdentityBytes) {
        error = "Raft DB command has invalid table or primary-key identity";
        return false;
    }

    if (operation == "put" && json.size() == 5 &&
        json.contains("entity_json") && json["entity_json"].is_string()) {
        out.operation = ParsedCommand::Operation::PUT;
        out.entity_json = json["entity_json"].get<std::string>();
        const auto entity = Json::parse(out.entity_json, nullptr, false);
        if (entity.is_discarded() || !entity.is_object()) {
            error = "Raft DB PUT payload must be a JSON object";
            return false;
        }
        return true;
    }
    if (operation == "delete" && json.size() == 4) {
        out.operation = ParsedCommand::Operation::DELETE;
        return true;
    }

    error = "Raft DB command contains unsupported or inconsistent fields";
    return false;
}

std::string encodeCommand(const Json& json) {
    const std::string command = std::string(kCommandPrefix) + json.dump();
    if (command.size() > RaftAppendEntriesLimits::max_command_bytes) {
        throw std::invalid_argument("Raft DB command exceeds the Raft per-command size limit");
    }
    return command;
}

} // namespace

bool RaftDbStateMachine::Result::successful() const noexcept {
    return status == Status::READY || status == Status::APPLIED ||
           status == Status::ALREADY_APPLIED;
}

RaftDbStateMachine::RaftDbStateMachine(
    std::shared_ptr<themis::RocksDBWrapper> storage,
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index,
    Config config)
    : storage_(std::move(storage)),
      secondary_index_(std::move(secondary_index)),
      config_(std::move(config)) {
    if (!storage_ || !secondary_index_ || config_.shard_id.empty() ||
        config_.shard_id.size() > kMaxIdentityBytes ||
        config_.database_generation.empty() ||
        config_.database_generation.size() > kMaxIdentityBytes) {
        throw std::invalid_argument(
            "RaftDbStateMachine requires storage, secondary index, shard ID, and database generation");
    }
    if (!secondary_index_->isBoundTo(*storage_)) {
        throw std::invalid_argument(
            "RaftDbStateMachine secondary index belongs to a different storage wrapper");
    }
}

RaftDbStateMachine::Result RaftDbStateMachine::initializeEmptyDatabase() {
    std::lock_guard<std::mutex> lock(mutex_);
    return initializeEmptyDatabaseLocked();
}

RaftDbStateMachine::Result RaftDbStateMachine::initializeEmptyDatabaseLocked() {
    if (!storage_->isOpen()) {
        return makeResult(Status::STORAGE_ERROR, "RocksDB is not open");
    }

    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return makeResult(Status::STORAGE_ERROR, "Unable to begin durable genesis transaction");
    }

    const auto marker = transaction->getChecked(watermarkKey());
    if (!marker) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read Raft DB applied watermark: " +
                              marker.error().message());
    }
    std::optional<WatermarkData> existing;
    if (marker.value()) {
        existing.emplace();
        std::string error;
        if (!decodeWatermark(byteStringView(*marker.value()), *existing, error)) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR, std::move(error));
        }
        if (existing->value.database_generation != config_.database_generation ||
            existing->value.index != 0 || existing->value.term != 0) {
            transaction->rollback();
            return makeResult(Status::REJECTED,
                              "Database already belongs to a different generation or has advanced");
        }
    }

    auto iterator_result = storage_->newSafeIterator();
    if (!iterator_result) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to scan database before Raft genesis: " +
                              iterator_result.error().message());
    }
    auto iterator = std::move(iterator_result.value());
    iterator.SeekToFirst();
    bool found_genesis_marker = false;
    if (existing && iterator.Valid() && iterator.key() == watermarkKey()) {
        found_genesis_marker = true;
        iterator.Next();
    }
    if (iterator.Valid()) {
        transaction->rollback();
        return makeResult(Status::REJECTED,
                          "Raft genesis requires an empty database or a coordinated application snapshot");
    }
    const auto iterator_error = iterator.statusMessage();
    if (!iterator_error.empty()) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Database scan failed before Raft genesis: " + iterator_error);
    }
    if (existing) {
        transaction->rollback();
        if (!found_genesis_marker) {
            return makeResult(Status::STORAGE_ERROR,
                              "Raft genesis watermark disappeared during database scan");
        }
        return makeResult(Status::READY, {}, existing->value);
    }

    WatermarkData genesis{
        AppliedWatermark{config_.database_generation, 0, 0},
        {}
    };
    const auto encoded = encodeWatermark(genesis);
    if (!transaction->put(
            watermarkKey(),
            std::vector<uint8_t>(encoded.begin(), encoded.end()))) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR, "Unable to persist Raft DB genesis watermark");
    }
    if (!transaction->commit()) {
        return makeResult(Status::STORAGE_ERROR, "Unable to commit Raft DB genesis watermark");
    }
    return makeResult(Status::READY, {}, genesis.value);
}

RaftDbStateMachine::Result RaftDbStateMachine::applyCommittedEntry(const LogEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    return applyCommittedEntryLocked(entry);
}

RaftDbStateMachine::Result RaftDbStateMachine::applyCommittedEntries(
    const RaftLog& raft_log) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string applied_command_digest;
    auto watermark_result = getAppliedWatermarkLocked(&applied_command_digest);
    if (watermark_result.status != Status::READY ||
        !watermark_result.watermark.has_value()) {
        return watermark_result;
    }

    auto watermark = *watermark_result.watermark;
    const auto commit_index_result = raft_log.getCommitIndexChecked();
    if (!commit_index_result.has_value()) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read the Raft commit index before DB replay",
                          watermark);
    }
    const uint64_t commit_index = *commit_index_result;
    if (commit_index < watermark.index) {
        return makeResult(Status::REJECTED,
                          "Raft commit index is behind the persisted DB applied watermark",
                          watermark);
    }

    if (watermark.index != 0) {
        const auto boundary = raft_log.getEntry(watermark.index);
        if (!boundary || boundary->index != watermark.index) {
            return makeResult(
                Status::STORAGE_ERROR,
                "Raft DB applied boundary is missing or inaccessible; "
                "a compacted boundary requires coordinated recovery",
                watermark);
        }
        std::string boundary_digest;
        try {
            boundary_digest = sha256Hex(boundary->command);
        } catch (const std::exception& error) {
            return makeResult(Status::STORAGE_ERROR,
                              std::string("Unable to hash Raft DB applied boundary: ") +
                                  error.what(),
                              watermark);
        }
        if (boundary->term != watermark.term ||
            boundary_digest != applied_command_digest) {
            return makeResult(Status::REJECTED,
                              "Raft log conflicts with the persisted DB applied boundary",
                              watermark);
        }
    }

    bool applied_any = false;
    while (watermark.index < commit_index) {
        if (watermark.index == std::numeric_limits<uint64_t>::max()) {
            return makeResult(Status::REJECTED,
                              "Raft DB applied watermark cannot advance beyond the maximum index",
                              watermark);
        }

        const uint64_t next_index = watermark.index + 1;
        const auto entry = raft_log.getEntry(next_index);
        if (!entry || entry->index != next_index) {
            return makeResult(Status::STORAGE_ERROR,
                              "Raft log is missing a committed entry required by DB replay",
                              watermark);
        }

        auto applied = applyCommittedEntryLocked(*entry);
        if (applied.status != Status::APPLIED &&
            applied.status != Status::ALREADY_APPLIED) {
            return applied;
        }
        if (!applied.watermark.has_value()) {
            return makeResult(Status::STORAGE_ERROR,
                              "Successful Raft DB apply returned no watermark",
                              watermark);
        }

        applied_any = applied_any || applied.status == Status::APPLIED;
        watermark = *applied.watermark;
    }

    return makeResult(applied_any ? Status::APPLIED : Status::READY, {}, watermark);
}

RaftDbStateMachine::Result RaftDbStateMachine::applyCommittedEntryLocked(
    const LogEntry& entry) {
    if (!storage_->isOpen()) {
        return makeResult(Status::STORAGE_ERROR, "RocksDB is not open");
    }
    if (entry.index == 0 || entry.term == 0) {
        return makeResult(Status::REJECTED, "Committed Raft entry must have non-zero index and term");
    }

    const bool is_database_command = entry.command.starts_with(kCommandPrefix);
    ParsedCommand command;
    std::string parse_error;
    if (is_database_command) {
        if (!parseCommand(entry.command, command, parse_error)) {
            return makeResult(Status::REJECTED, std::move(parse_error));
        }
    } else if (themis::sharding::detail::hasRaftTwoPhaseCommitDecisionPrefix(
                   entry.command)) {
        if (!themis::sharding::detail::validateRaftTwoPhaseCommitDecisionEntry(
                entry, config_.shard_id, parse_error)) {
            return makeResult(Status::REJECTED, std::move(parse_error));
        }
    } else {
        return makeResult(Status::REJECTED,
                          "Raft DB apply encountered an unsupported command type");
    }
    std::string command_digest;
    try {
        command_digest = sha256Hex(entry.command);
    } catch (const std::exception& error) {
        return makeResult(Status::STORAGE_ERROR,
                          std::string("Unable to hash Raft DB command: ") + error.what());
    }

    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return makeResult(Status::STORAGE_ERROR, "Unable to begin durable Raft apply transaction");
    }
    const auto marker = transaction->getChecked(watermarkKey());
    if (!marker) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read Raft DB applied watermark: " +
                              marker.error().message());
    }
    if (!marker.value()) {
        transaction->rollback();
        return makeResult(Status::REJECTED,
                          "Raft DB genesis watermark is missing; initialize an empty DB or install a coordinated snapshot");
    }
    if (!transaction->getForUpdate(watermarkKey())) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to lock Raft DB applied watermark");
    }
    const auto locked_marker = transaction->getChecked(watermarkKey());
    if (!locked_marker) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read locked Raft DB applied watermark: " +
                              locked_marker.error().message());
    }
    if (!locked_marker.value()) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Raft DB applied watermark disappeared while acquiring its lock");
    }

    WatermarkData current;
    std::string watermark_error;
    if (!decodeWatermark(
            std::string_view(
                reinterpret_cast<const char*>(locked_marker.value()->data()),
                locked_marker.value()->size()),
            current, watermark_error)) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR, std::move(watermark_error));
    }
    if (current.value.database_generation != config_.database_generation) {
        transaction->rollback();
        return makeResult(Status::REJECTED,
                          "Configured database generation does not match persisted watermark",
                          current.value);
    }

    if (entry.index == current.value.index) {
        transaction->rollback();
        if (entry.term == current.value.term &&
            command_digest == current.last_command_sha256) {
            return makeResult(Status::ALREADY_APPLIED, {}, current.value);
        }
        return makeResult(Status::REJECTED,
                          "Conflicting Raft entry replay at the applied watermark",
                          current.value);
    }
    if (entry.index < current.value.index ||
        current.value.index == std::numeric_limits<uint64_t>::max() ||
        entry.index != current.value.index + 1) {
        transaction->rollback();
        return makeResult(Status::REJECTED,
                          "Raft DB apply requires the next unapplied log index",
                          current.value);
    }
    if (entry.term < current.value.term) {
        transaction->rollback();
        return makeResult(Status::REJECTED,
                          "Raft DB apply term regresses the persisted watermark",
                          current.value);
    }

    // The 2PC store owns decision state; the DB watermark still covers this shared log index.
    if (is_database_command) {
        themis::SecondaryIndexManager::Status mutation_status;
        if (command.operation == ParsedCommand::Operation::PUT) {
            try {
                auto entity = themis::BaseEntity::fromJson(
                    command.primary_key, command.entity_json);
                mutation_status = secondary_index_->put(command.table, entity, *transaction);
            } catch (const std::exception& error) {
                transaction->rollback();
                return makeResult(Status::REJECTED,
                                  std::string("Raft DB PUT entity is invalid: ") + error.what(),
                                  current.value);
            }
        } else {
            mutation_status = secondary_index_->erase(
                command.table, command.primary_key, *transaction);
        }
        if (!mutation_status.ok) {
            transaction->rollback();
            return makeResult(Status::REJECTED,
                              "Raft DB entity/index mutation failed: " + mutation_status.message,
                              current.value);
        }
    }

    WatermarkData updated{
        AppliedWatermark{config_.database_generation, entry.index, entry.term},
        command_digest
    };
    const auto encoded = encodeWatermark(updated);
    if (!transaction->put(
            watermarkKey(),
            std::vector<uint8_t>(encoded.begin(), encoded.end()))) {
        transaction->rollback();
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to stage Raft DB applied watermark",
                          current.value);
    }
    if (!transaction->commit()) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to atomically commit Raft DB mutation and applied watermark",
                          current.value);
    }
    return makeResult(Status::APPLIED, {}, updated.value);
}

RaftDbStateMachine::Result RaftDbStateMachine::getAppliedWatermark() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return getAppliedWatermarkLocked();
}

RaftDbStateMachine::Result RaftDbStateMachine::getAppliedWatermarkLocked(
    std::string* command_digest) const {
    if (!storage_->isOpen()) {
        return makeResult(Status::STORAGE_ERROR, "RocksDB is not open");
    }

    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return makeResult(Status::STORAGE_ERROR, "Unable to begin watermark read transaction");
    }
    const auto marker = transaction->getChecked(watermarkKey());
    transaction->rollback();
    if (!marker) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read Raft DB applied watermark: " +
                              marker.error().message());
    }
    if (!marker.value()) {
        return makeResult(Status::REJECTED, "Raft DB genesis watermark is not initialized");
    }

    WatermarkData watermark;
    std::string error;
    if (!decodeWatermark(byteStringView(*marker.value()), watermark, error)) {
        return makeResult(Status::STORAGE_ERROR, std::move(error));
    }
    if (watermark.value.database_generation != config_.database_generation) {
        return makeResult(Status::REJECTED,
                          "Configured database generation does not match persisted watermark",
                          watermark.value);
    }
    if (command_digest) {
        *command_digest = std::move(watermark.last_command_sha256);
    }
    return makeResult(Status::READY, {}, watermark.value);
}

std::string RaftDbStateMachine::encodeEntityPutCommand(
    std::string_view table,
    std::string_view primary_key,
    std::string_view entity_json) {
    if (table.empty() || primary_key.empty() ||
        table.size() > kMaxIdentityBytes ||
        primary_key.size() > kMaxIdentityBytes) {
        throw std::invalid_argument("Raft DB PUT requires valid table and primary-key identities");
    }
    const auto entity = Json::parse(std::string(entity_json), nullptr, false);
    if (entity.is_discarded() || !entity.is_object()) {
        throw std::invalid_argument("Raft DB PUT payload must be a JSON object");
    }
    return encodeCommand(Json{
        {"schema_version", kCommandSchemaVersion},
        {"operation", "put"},
        {"table", table},
        {"primary_key", primary_key},
        {"entity_json", entity.dump()}
    });
}

std::string RaftDbStateMachine::encodeEntityDeleteCommand(
    std::string_view table,
    std::string_view primary_key) {
    if (table.empty() || primary_key.empty() ||
        table.size() > kMaxIdentityBytes ||
        primary_key.size() > kMaxIdentityBytes) {
        throw std::invalid_argument("Raft DB DELETE requires valid table and primary-key identities");
    }
    return encodeCommand(Json{
        {"schema_version", kCommandSchemaVersion},
        {"operation", "delete"},
        {"table", table},
        {"primary_key", primary_key}
    });
}

std::string RaftDbStateMachine::watermarkKey() const {
    return "themisdb.raft.db.applied.v1:" +
           std::to_string(config_.shard_id.size()) + ":" + config_.shard_id;
}

} // namespace themisdb::sharding
