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
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace themisdb::sharding {
namespace {

using Json = nlohmann::json;
constexpr std::string_view kCommandPrefix = "themisdb.db.entity.v1:";
constexpr std::string_view kOwnerCommandPrefix = "themisdb.lora.owner.v1:";
constexpr std::string_view kOwnerReadBarrierCommandPrefix =
    "themisdb.lora.owner.read-barrier.v1:";
constexpr std::string_view kOwnerKeyPrefix = "themisdb.raft.owner-state.v1:";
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

struct OwnerCommand {
    std::string group_id;
    RaftDbStateMachine::OwnerKey key;
    uint64_t expected_epoch = 0;
    std::string expected_owner;
    std::string new_owner;
};

struct OwnerReadBarrierCommand {
    std::string group_id;
    RaftDbStateMachine::OwnerKey key;
};

struct OwnerData {
    RaftDbStateMachine::OwnerState state;
    std::string last_transition_sha256;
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

bool validOwnerIdentity(std::string_view value) {
    if (value.empty() || value.size() > kMaxIdentityBytes ||
        std::any_of(value.begin(), value.end(), [](unsigned char ch) {
            return ch < 0x20 || ch == 0x7f;
        })) {
        return false;
    }
    try {
        (void)Json(std::string(value)).dump();
        return true;
    } catch (const Json::exception&) {
        return false;
    }
}

bool validOwnerKey(const RaftDbStateMachine::OwnerKey& key) {
    return validOwnerIdentity(key.tenant_id) && validOwnerIdentity(key.domain) &&
           isSha256Hex(key.base_model_digest);
}

bool validOwnerCommand(const OwnerCommand& command) {
    return validOwnerIdentity(command.group_id) && validOwnerKey(command.key) &&
           command.expected_epoch < std::numeric_limits<uint64_t>::max() &&
           ((command.expected_epoch == 0 && command.expected_owner.empty()) ||
            (command.expected_epoch != 0 && validOwnerIdentity(command.expected_owner))) &&
           validOwnerIdentity(command.new_owner);
}

Json parseStrictObject(std::string_view bytes) {
    bool duplicate = false;
    std::set<std::string> keys;
    const Json::parser_callback_t callback =
        [&keys, &duplicate](int, Json::parse_event_t event, Json& value) {
            if (event == Json::parse_event_t::key &&
                !keys.insert(value.get<std::string>()).second) {
                duplicate = true;
            }
            return true;
        };
    auto parsed = Json::parse(bytes.begin(), bytes.end(), callback, false);
    if (duplicate || parsed.is_discarded() || !parsed.is_object()) {
        return Json{};
    }
    return parsed;
}

bool parseOwnerCommand(std::string_view bytes, OwnerCommand& command) {
    if (!bytes.starts_with(kOwnerCommandPrefix) ||
        bytes.size() > RaftAppendEntriesLimits::max_command_bytes) {
        return false;
    }
    const auto json = parseStrictObject(bytes.substr(kOwnerCommandPrefix.size()));
    if (!json.is_object() || json.size() != 8 ||
        !json.contains("schema_version") || !json["schema_version"].is_number_unsigned() ||
        json["schema_version"].get<uint64_t>() != 1 ||
        !json.contains("group_id") || !json["group_id"].is_string() ||
        !json.contains("tenant_id") || !json["tenant_id"].is_string() ||
        !json.contains("domain") || !json["domain"].is_string() ||
        !json.contains("base_model_digest") || !json["base_model_digest"].is_string() ||
        !json.contains("expected_epoch") || !json["expected_epoch"].is_number_unsigned() ||
        !json.contains("expected_owner") || !json["expected_owner"].is_string() ||
        !json.contains("new_owner") || !json["new_owner"].is_string()) {
        return false;
    }
    command.group_id = json["group_id"].get<std::string>();
    command.key = {json["tenant_id"].get<std::string>(),
                   json["domain"].get<std::string>(),
                   json["base_model_digest"].get<std::string>()};
    command.expected_epoch = json["expected_epoch"].get<uint64_t>();
    command.expected_owner = json["expected_owner"].get<std::string>();
    command.new_owner = json["new_owner"].get<std::string>();
    return validOwnerCommand(command);
}

bool parseOwnerReadBarrierCommand(std::string_view bytes,
                                  OwnerReadBarrierCommand& command) {
    if (!bytes.starts_with(kOwnerReadBarrierCommandPrefix) ||
        bytes.size() > RaftAppendEntriesLimits::max_command_bytes) {
        return false;
    }
    const auto json = parseStrictObject(bytes.substr(kOwnerReadBarrierCommandPrefix.size()));
    if (!json.is_object() || json.size() != 5 ||
        !json.contains("schema_version") || !json["schema_version"].is_number_unsigned() ||
        json["schema_version"].get<uint64_t>() != 1 ||
        !json.contains("group_id") || !json["group_id"].is_string() ||
        !json.contains("tenant_id") || !json["tenant_id"].is_string() ||
        !json.contains("domain") || !json["domain"].is_string() ||
        !json.contains("base_model_digest") || !json["base_model_digest"].is_string()) {
        return false;
    }
    command.group_id = json["group_id"].get<std::string>();
    command.key = {json["tenant_id"].get<std::string>(),
                   json["domain"].get<std::string>(),
                   json["base_model_digest"].get<std::string>()};
    return validOwnerIdentity(command.group_id) && validOwnerKey(command.key);
}

std::string ownerStorageKey(std::string_view group_id,
                            const RaftDbStateMachine::OwnerKey& key) {
    std::string result(kOwnerKeyPrefix);
    for (const std::string_view part :
         {group_id, std::string_view(key.tenant_id), std::string_view(key.domain),
          std::string_view(key.base_model_digest)}) {
        result += std::to_string(part.size()) + ":";
        result.append(part);
    }
    return result;
}

std::string_view ownerOutcomeName(RaftDbStateMachine::OwnerOutcome outcome) {
    switch (outcome) {
        case RaftDbStateMachine::OwnerOutcome::TRANSITIONED: return "transitioned";
        case RaftDbStateMachine::OwnerOutcome::DUPLICATE: return "duplicate";
        case RaftDbStateMachine::OwnerOutcome::STALE: return "stale";
    }
    throw std::logic_error("invalid owner outcome");
}

std::string encodeOwnerData(std::string_view group_id,
                            const RaftDbStateMachine::OwnerKey& key,
                            const OwnerData& data) {
    return Json{{"schema_version", 1},
                {"group_id", group_id},
                {"tenant_id", key.tenant_id},
                {"domain", key.domain},
                {"base_model_digest", key.base_model_digest},
                {"epoch", data.state.epoch},
                {"owner", data.state.owner},
                {"last_transition_sha256", data.last_transition_sha256},
                {"command_index", data.state.command_index},
                {"command_term", data.state.command_term},
                {"outcome", ownerOutcomeName(data.state.outcome)}}.dump();
}

bool decodeOwnerData(std::string_view bytes, std::string_view group_id,
                     const RaftDbStateMachine::OwnerKey& key,
                     const RaftDbStateMachine::AppliedWatermark& watermark,
                     OwnerData& data) {
    const auto json = parseStrictObject(bytes);
    if (!json.is_object() || json.size() != 11 ||
        !json.contains("schema_version") || !json["schema_version"].is_number_unsigned() ||
        json["schema_version"].get<uint64_t>() != 1 ||
        !json.contains("group_id") || !json["group_id"].is_string() ||
        json["group_id"].get<std::string>() != group_id ||
        !json.contains("tenant_id") || !json["tenant_id"].is_string() ||
        json["tenant_id"].get<std::string>() != key.tenant_id ||
        !json.contains("domain") || !json["domain"].is_string() ||
        json["domain"].get<std::string>() != key.domain ||
        !json.contains("base_model_digest") || !json["base_model_digest"].is_string() ||
        json["base_model_digest"].get<std::string>() != key.base_model_digest ||
        !json.contains("epoch") || !json["epoch"].is_number_unsigned() ||
        !json.contains("owner") || !json["owner"].is_string() ||
        !json.contains("last_transition_sha256") || !json["last_transition_sha256"].is_string() ||
        !json.contains("command_index") || !json["command_index"].is_number_unsigned() ||
        !json.contains("command_term") || !json["command_term"].is_number_unsigned() ||
        !json.contains("outcome") || !json["outcome"].is_string()) {
        return false;
    }
    data.state.epoch = json["epoch"].get<uint64_t>();
    data.state.owner = json["owner"].get<std::string>();
    data.last_transition_sha256 = json["last_transition_sha256"].get<std::string>();
    data.state.command_index = json["command_index"].get<uint64_t>();
    data.state.command_term = json["command_term"].get<uint64_t>();
    const auto outcome = json["outcome"].get<std::string>();
    if (outcome == "transitioned") {
        data.state.outcome = RaftDbStateMachine::OwnerOutcome::TRANSITIONED;
    } else if (outcome == "duplicate") {
        data.state.outcome = RaftDbStateMachine::OwnerOutcome::DUPLICATE;
    } else if (outcome == "stale") {
        data.state.outcome = RaftDbStateMachine::OwnerOutcome::STALE;
    } else {
        return false;
    }
    return data.state.command_index != 0 && data.state.command_term != 0 &&
           data.state.command_index <= watermark.index &&
           data.state.command_term <= watermark.term &&
           (data.state.command_index != watermark.index ||
            data.state.command_term == watermark.term) &&
           data.state.epoch <= data.state.command_index &&
           ((data.state.epoch == 0 && data.state.owner.empty() &&
             data.last_transition_sha256.empty() &&
             data.state.outcome == RaftDbStateMachine::OwnerOutcome::STALE) ||
            (data.state.epoch != 0 && validOwnerIdentity(data.state.owner) &&
             isSha256Hex(data.last_transition_sha256)));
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
    if (!raft_log.hasDurableJournal() || !raft_log.isPersistenceHealthy()) {
        return makeResult(Status::STORAGE_ERROR,
                          "Raft DB replay requires a healthy durable Raft journal");
    }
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
    const bool is_owner_command = entry.command.starts_with(kOwnerCommandPrefix);
    const bool is_owner_read_barrier =
        entry.command.starts_with(kOwnerReadBarrierCommandPrefix);
    ParsedCommand command;
    OwnerCommand owner_command;
    OwnerReadBarrierCommand owner_read_barrier;
    std::string parse_error;
    if (is_database_command) {
        if (!parseCommand(entry.command, command, parse_error)) {
            return makeResult(Status::REJECTED, std::move(parse_error));
        }
    } else if (is_owner_command) {
        if (!parseOwnerCommand(entry.command, owner_command) ||
            owner_command.group_id != config_.shard_id) {
            return makeResult(Status::REJECTED,
                              "Raft owner command is malformed or belongs to a different group");
        }
    } else if (is_owner_read_barrier) {
        if (!parseOwnerReadBarrierCommand(entry.command, owner_read_barrier) ||
            owner_read_barrier.group_id != config_.shard_id) {
            return makeResult(
                Status::REJECTED,
                "Raft owner read barrier is malformed or belongs to a different group");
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
    } else if (is_owner_command) {
        const auto key = ownerStorageKey(config_.shard_id, owner_command.key);
        if (!transaction->getForUpdate(key)) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR, "Unable to lock Raft owner state",
                              current.value);
        }
        const auto stored = transaction->getChecked(key);
        if (!stored) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR,
                              "Unable to read Raft owner state: " + stored.error().message(),
                              current.value);
        }
        OwnerData owner;
        if (stored.value() &&
            !decodeOwnerData(byteStringView(*stored.value()), config_.shard_id,
                             owner_command.key, current.value, owner)) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR, "Raft owner state is corrupt",
                              current.value);
        }
        if (owner.state.epoch == owner_command.expected_epoch &&
            owner.state.owner == owner_command.expected_owner) {
            owner.state.epoch = owner_command.expected_epoch + 1;
            owner.state.owner = owner_command.new_owner;
            owner.state.outcome = OwnerOutcome::TRANSITIONED;
            owner.last_transition_sha256 = command_digest;
        } else if (owner.state.epoch == owner_command.expected_epoch + 1 &&
                   owner.state.owner == owner_command.new_owner &&
                   owner.last_transition_sha256 == command_digest) {
            owner.state.outcome = OwnerOutcome::DUPLICATE;
        } else {
            owner.state.outcome = OwnerOutcome::STALE;
        }
        owner.state.command_index = entry.index;
        owner.state.command_term = entry.term;
        const auto encoded_owner = encodeOwnerData(config_.shard_id, owner_command.key, owner);
        if (!transaction->put(key, std::vector<uint8_t>(encoded_owner.begin(), encoded_owner.end()))) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR, "Unable to stage Raft owner state",
                              current.value);
        }
    } else if (is_owner_read_barrier) {
        // The committed index is the read's linearization point; only the
        // shared applied watermark changes for this recognized no-op.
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

RaftDbStateMachine::OwnerReadResult RaftDbStateMachine::getOwnerState(
    const OwnerKey& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!validOwnerKey(key)) {
        return {Status::REJECTED, std::nullopt, std::nullopt, "Invalid Raft owner key"};
    }
    if (!storage_->isOpen()) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt, "RocksDB is not open"};
    }
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                "Unable to begin Raft owner read transaction"};
    }
    const auto marker = transaction->getChecked(watermarkKey());
    const auto stored = transaction->getChecked(ownerStorageKey(config_.shard_id, key));
    transaction->rollback();
    if (!marker || !stored) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                "Unable to read Raft owner state or DB watermark"};
    }
    if (!marker.value()) {
        return {Status::REJECTED, std::nullopt, std::nullopt,
                "Raft DB genesis watermark is not initialized"};
    }
    WatermarkData watermark;
    std::string error;
    if (!decodeWatermark(byteStringView(*marker.value()), watermark, error)) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt, std::move(error)};
    }
    if (watermark.value.database_generation != config_.database_generation) {
        return {Status::REJECTED, std::nullopt, watermark.value,
                "Configured database generation does not match persisted watermark"};
    }
    if (!stored.value()) {
        return {Status::READY, std::nullopt, watermark.value, {}};
    }
    OwnerData owner;
    if (!decodeOwnerData(byteStringView(*stored.value()), config_.shard_id,
                         key, watermark.value, owner)) {
        return {Status::STORAGE_ERROR, std::nullopt, watermark.value,
                "Raft owner state is corrupt"};
    }
    return {Status::READY, owner.state, watermark.value, {}};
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

std::string RaftDbStateMachine::encodeOwnerTransitionCommand(
    std::string_view group_id, const OwnerKey& key, uint64_t expected_epoch,
    std::string_view expected_owner, std::string_view new_owner) {
    const OwnerCommand command{std::string(group_id), key, expected_epoch,
                               std::string(expected_owner), std::string(new_owner)};
    if (!validOwnerCommand(command)) {
        throw std::invalid_argument("Invalid Raft owner transition");
    }
    const auto bytes = std::string(kOwnerCommandPrefix) +
        Json{{"schema_version", 1},
             {"group_id", command.group_id},
             {"tenant_id", key.tenant_id},
             {"domain", key.domain},
             {"base_model_digest", key.base_model_digest},
             {"expected_epoch", expected_epoch},
             {"expected_owner", command.expected_owner},
             {"new_owner", command.new_owner}}.dump();
    if (bytes.size() > RaftAppendEntriesLimits::max_command_bytes) {
        throw std::invalid_argument("Raft owner command exceeds the Raft per-command size limit");
    }
    return bytes;
}

std::string RaftDbStateMachine::encodeOwnerReadBarrierCommand(
    std::string_view group_id,
    const OwnerKey& key) {
    if (!validOwnerIdentity(group_id) || !validOwnerKey(key)) {
        throw std::invalid_argument("Invalid Raft owner read-barrier group or DomainKey");
    }
    const auto bytes = std::string(kOwnerReadBarrierCommandPrefix) +
        Json{{"schema_version", 1},
             {"group_id", std::string(group_id)},
             {"tenant_id", key.tenant_id},
             {"domain", key.domain},
             {"base_model_digest", key.base_model_digest}}.dump();
    if (bytes.size() > RaftAppendEntriesLimits::max_command_bytes) {
        throw std::invalid_argument(
            "Raft owner read-barrier command exceeds the Raft per-command size limit");
    }
    return bytes;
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
