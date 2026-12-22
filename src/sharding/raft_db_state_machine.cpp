/**
 * @file raft_db_state_machine.cpp
 * @brief Transactional application of committed entity commands to shard storage.
 */

#include "sharding/raft_db_state_machine.h"

#include "index/secondary_index.h"
#include "sharding/raft_log.h"
#include "storage/base_entity.h"
#include "storage/hlc.h"
#include "storage/key_schema.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"
#include "raft_two_phase_commit_decision_internal.h"

#include <openssl/sha.h>
#include <nlohmann/json.hpp>

#include <array>
#include <algorithm>
#include <filesystem>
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
constexpr std::string_view kTwoPhaseCommitBatchPrefix = "themisdb.db.2pc-batch.v1:";
constexpr std::string_view kOwnerCommandPrefix = "themisdb.lora.owner.v1:";
constexpr std::string_view kOwnerReadBarrierCommandPrefix =
    "themisdb.lora.owner.read-barrier.v1:";
constexpr std::string_view kOwnerKeyPrefix = "themisdb.raft.owner-state.v1:";
constexpr std::string_view kTwoPhaseCommitReceiptPrefix =
    "themisdb.raft.2pc-receipt.v1:";
constexpr std::string_view kTwoPhaseCommitDecisionPrefix =
    "themisdb.2pc.decision.v1:";
constexpr uint32_t kCommandSchemaVersion = 1;
constexpr uint32_t kWatermarkSchemaVersion = 1;
constexpr std::size_t kMaxIdentityBytes = 256;

bool prefixesOverlap(std::string_view left, std::string_view right) {
    return left.starts_with(right) || right.starts_with(left);
}

bool validDelegatedPrefixes(
    const std::vector<std::string>& prefixes, std::string& error) {
    constexpr std::array<std::string_view, 5> built_in_prefixes{
        kCommandPrefix, kTwoPhaseCommitBatchPrefix, kOwnerCommandPrefix,
        kOwnerReadBarrierCommandPrefix, kTwoPhaseCommitDecisionPrefix};
    for (size_t i = 0; i < prefixes.size(); ++i) {
        if (prefixes[i].empty()) {
            error = "Delegated Raft command prefix cannot be empty";
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (prefixesOverlap(prefixes[i], prefixes[j])) {
                error = "Delegated Raft command prefixes overlap";
                return false;
            }
        }
        for (const auto built_in : built_in_prefixes) {
            if (prefixesOverlap(prefixes[i], built_in)) {
                error = "Delegated Raft command prefix overlaps a DB-owned command";
                return false;
            }
        }
    }
    return true;
}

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

struct ParsedTwoPhaseCommitBatch {
    std::string coordinator_id;
    std::string transaction_id;
    int64_t commit_timestamp_ns = 0;
    std::vector<ParsedCommand> operations;
    std::string canonical_payload;
    std::string payload_sha256;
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
    std::vector<std::set<std::string>> object_keys;
    const Json::parser_callback_t callback =
        [&object_keys, &duplicate](
            int, Json::parse_event_t event, Json& value) {
            if (event == Json::parse_event_t::object_start) {
                object_keys.emplace_back();
            } else if (event == Json::parse_event_t::key) {
                if (object_keys.empty()) {
                    duplicate = true;
                } else if (!object_keys.back()
                                .insert(value.get<std::string>())
                                .second) {
                    duplicate = true;
                }
            } else if (event == Json::parse_event_t::object_end &&
                       !object_keys.empty()) {
                object_keys.pop_back();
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

    const auto json = parseStrictObject(bytes.substr(kCommandPrefix.size()));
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
        const auto entity = parseStrictObject(out.entity_json);
        if (!entity.is_object()) {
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

bool validBatchIdentity(std::string_view value) {
    return validOwnerIdentity(value);
}

bool validBatchTargetIdentity(std::string_view value) {
    return validBatchIdentity(value) &&
           value.find(':') == std::string_view::npos;
}

std::string batchTargetKey(std::string_view table, std::string_view primary_key) {
    std::string key;
    key.reserve(table.size() + primary_key.size() + 32);
    key.append(std::to_string(table.size())).push_back(':');
    key.append(table).append(std::to_string(primary_key.size())).push_back(':');
    key.append(primary_key);
    return key;
}

Json canonicalBatchOperation(const Json& operation) {
    const auto operation_name = operation.at("operation").get<std::string>();
    if (operation_name == "put") {
        const auto entity = parseStrictObject(
            operation.at("entity_json").get<std::string>());
        if (!entity.is_object()) {
            throw std::invalid_argument("Raft 2PC batch PUT payload must be a JSON object");
        }
        return Json{
            {"operation", "put"},
            {"table", operation.at("table").get<std::string>()},
            {"primary_key", operation.at("primary_key").get<std::string>()},
            {"entity_json", entity.dump()}
        };
    }
    if (operation_name == "delete") {
        return Json{
            {"operation", "delete"},
            {"table", operation.at("table").get<std::string>()},
            {"primary_key", operation.at("primary_key").get<std::string>()}
        };
    }
    throw std::invalid_argument("Raft 2PC batch operation is unsupported");
}

bool parseTwoPhaseCommitBatch(
    std::string_view bytes,
    ParsedTwoPhaseCommitBatch& out,
    std::string& error) {
    if (!bytes.starts_with(kTwoPhaseCommitBatchPrefix) ||
        bytes.size() > RaftAppendEntriesLimits::max_command_bytes) {
        error = "Raft 2PC batch command has an unsupported prefix or exceeds the size limit";
        return false;
    }
    try {
        const auto json =
            parseStrictObject(bytes.substr(kTwoPhaseCommitBatchPrefix.size()));
        if (!json.is_object() || json.size() != 5 ||
            !json.contains("schema_version") ||
            !json["schema_version"].is_number_unsigned() ||
            json["schema_version"].get<uint64_t>() != 1 ||
            !json.contains("coordinator_id") ||
            !json["coordinator_id"].is_string() ||
            !json.contains("transaction_id") ||
            !json["transaction_id"].is_string() ||
            !json.contains("commit_timestamp_ns") ||
            !json["commit_timestamp_ns"].is_number_integer() ||
            !json.contains("operations") ||
            !json["operations"].is_array()) {
            throw std::invalid_argument(
                "Raft 2PC batch command is malformed or has an unsupported schema");
        }

        out.coordinator_id = json["coordinator_id"].get<std::string>();
        out.transaction_id = json["transaction_id"].get<std::string>();
        out.commit_timestamp_ns = json["commit_timestamp_ns"].get<int64_t>();
        if (!validBatchIdentity(out.coordinator_id) ||
            !validBatchIdentity(out.transaction_id)) {
            throw std::invalid_argument("Raft 2PC batch identity is invalid");
        }
        if (out.commit_timestamp_ns <= 0) {
            throw std::invalid_argument(
                "Raft 2PC batch commit timestamp must be positive");
        }

        const auto& operations = json["operations"];
        if (operations.empty() ||
            operations.size() >
                RaftDbStateMachine::kMaxTwoPhaseCommitBatchOperations) {
            throw std::invalid_argument(
                "Raft 2PC batch operation count is outside the supported range");
        }

        Json canonical_operations = Json::array();
        std::set<std::string> targets;
        for (const auto& operation : operations) {
            if (!operation.is_object() ||
                !operation.contains("operation") ||
                !operation["operation"].is_string() ||
                !operation.contains("table") ||
                !operation["table"].is_string() ||
                !operation.contains("primary_key") ||
                !operation["primary_key"].is_string()) {
                throw std::invalid_argument(
                    "Raft 2PC batch operation is malformed");
            }
            const auto operation_name = operation["operation"].get<std::string>();
            if ((operation_name == "put" &&
                 (operation.size() != 4 ||
                  !operation.contains("entity_json") ||
                  !operation["entity_json"].is_string())) ||
                (operation_name == "delete" && operation.size() != 3)) {
                throw std::invalid_argument(
                    "Raft 2PC batch operation has inconsistent fields");
            }
            const auto table = operation["table"].get<std::string>();
            const auto primary_key = operation["primary_key"].get<std::string>();
            if (!validBatchTargetIdentity(table) ||
                !validBatchTargetIdentity(primary_key)) {
                throw std::invalid_argument(
                    "Raft 2PC batch target identity is invalid");
            }
            if (!targets.insert(batchTargetKey(table, primary_key)).second) {
                throw std::invalid_argument(
                    "Raft 2PC batch contains duplicate mutation targets");
            }

            const auto canonical_operation = canonicalBatchOperation(operation);
            ParsedCommand parsed;
            parsed.operation =
                operation_name == "put"
                    ? ParsedCommand::Operation::PUT
                    : ParsedCommand::Operation::DELETE;
            parsed.table = table;
            parsed.primary_key = primary_key;
            if (parsed.operation == ParsedCommand::Operation::PUT) {
                parsed.entity_json =
                    canonical_operation["entity_json"].get<std::string>();
            }
            out.operations.push_back(std::move(parsed));
            canonical_operations.push_back(canonical_operation);
        }

        const Json canonical{
            {"schema_version", 1},
            {"coordinator_id", out.coordinator_id},
            {"transaction_id", out.transaction_id},
            {"commit_timestamp_ns", out.commit_timestamp_ns},
            {"operations", std::move(canonical_operations)}
        };
        out.canonical_payload = canonical.dump();
        out.payload_sha256 = sha256Hex(out.canonical_payload);
        return true;
    } catch (const std::exception& validation_error) {
        error = validation_error.what();
        return false;
    }
}

std::string twoPhaseCommitReceiptKey(
    std::string_view group_id,
    std::string_view coordinator_id,
    std::string_view transaction_id) {
    std::string key(kTwoPhaseCommitReceiptPrefix);
    key += std::to_string(group_id.size()) + ":";
    key.append(group_id);
    key += std::to_string(coordinator_id.size()) + ":";
    key.append(coordinator_id);
    key += std::to_string(transaction_id.size()) + ":";
    key.append(transaction_id);
    return key;
}

std::string encodeTwoPhaseCommitReceipt(
    const ParsedTwoPhaseCommitBatch& batch,
    const LogEntry& entry) {
    return Json{
        {"schema_version", 1},
        {"coordinator_id", batch.coordinator_id},
        {"transaction_id", batch.transaction_id},
        {"commit_timestamp_ns", batch.commit_timestamp_ns},
        {"payload_sha256", batch.payload_sha256},
        {"first_index", entry.index},
        {"first_term", entry.term}
    }.dump();
}

bool decodeTwoPhaseCommitReceipt(
    std::string_view bytes,
    const ParsedTwoPhaseCommitBatch& batch,
    const RaftDbStateMachine::AppliedWatermark& watermark,
    RaftDbStateMachine::TwoPhaseCommitReceipt& out) {
    try {
        const auto json = parseStrictObject(bytes);
        if (!json.is_object() || json.size() != 7 ||
            !json.contains("schema_version") ||
            !json["schema_version"].is_number_unsigned() ||
            json["schema_version"].get<uint64_t>() != 1 ||
            !json.contains("coordinator_id") ||
            !json["coordinator_id"].is_string() ||
            !json.contains("transaction_id") ||
            !json["transaction_id"].is_string() ||
            !json.contains("commit_timestamp_ns") ||
            !json["commit_timestamp_ns"].is_number_integer() ||
            !json.contains("payload_sha256") ||
            !json["payload_sha256"].is_string() ||
            !json.contains("first_index") ||
            !json["first_index"].is_number_unsigned() ||
            !json.contains("first_term") ||
            !json["first_term"].is_number_unsigned()) {
            return false;
        }
        out.coordinator_id = json["coordinator_id"].get<std::string>();
        out.transaction_id = json["transaction_id"].get<std::string>();
        out.commit_timestamp_ns = json["commit_timestamp_ns"].get<int64_t>();
        out.payload_sha256 = json["payload_sha256"].get<std::string>();
        out.first_index = json["first_index"].get<uint64_t>();
        out.first_term = json["first_term"].get<uint64_t>();
        return out.coordinator_id == batch.coordinator_id &&
               out.transaction_id == batch.transaction_id &&
               out.commit_timestamp_ns > 0 &&
               isSha256Hex(out.payload_sha256) &&
               out.first_index != 0 && out.first_term != 0 &&
               out.first_index <= watermark.index &&
               out.first_term <= watermark.term;
    } catch (const Json::exception&) {
        return false;
    }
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
      mvcc_clock_(std::make_shared<themis::HybridLogicalClock>()),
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

    const auto marker = transaction->get(watermarkKey());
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
    if (transaction->commitWithOutcome() !=
        themis::RocksDBWrapper::CommitOutcome::Committed) {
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
    return applyCommittedEntriesWithDelegatedPrefixes(raft_log, {});
}

RaftDbStateMachine::Result
RaftDbStateMachine::applyCommittedEntriesWithDelegatedPrefixes(
    const RaftLog& raft_log,
    const std::vector<std::string>& delegated_command_prefixes,
    std::optional<std::pair<uint64_t, uint64_t>> verified_snapshot_boundary) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string delegated_prefix_error;
    if (!validDelegatedPrefixes(
            delegated_command_prefixes, delegated_prefix_error)) {
        return makeResult(Status::REJECTED, std::move(delegated_prefix_error));
    }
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

    const bool watermark_is_verified_snapshot_anchor =
        verified_snapshot_boundary.has_value() &&
        watermark.index == verified_snapshot_boundary->first &&
        watermark.term == verified_snapshot_boundary->second &&
        raft_log.getSnapshotIndex() == verified_snapshot_boundary->first &&
        raft_log.getSnapshotTerm() == verified_snapshot_boundary->second;
    if (watermark.index != 0 && !watermark_is_verified_snapshot_anchor) {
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

        auto applied = applyCommittedEntryLocked(
            *entry, delegated_command_prefixes);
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
    const LogEntry& entry,
    const std::vector<std::string>& delegated_command_prefixes) {
    if (!storage_->isOpen()) {
        return makeResult(Status::STORAGE_ERROR, "RocksDB is not open");
    }
    if (entry.index == 0 || entry.term == 0) {
        return makeResult(Status::REJECTED, "Committed Raft entry must have non-zero index and term");
    }

    const bool is_database_command = entry.command.starts_with(kCommandPrefix);
    const bool is_two_phase_commit_batch =
        entry.command.starts_with(kTwoPhaseCommitBatchPrefix);
    const bool is_owner_command = entry.command.starts_with(kOwnerCommandPrefix);
    const bool is_owner_read_barrier =
        entry.command.starts_with(kOwnerReadBarrierCommandPrefix);
    bool is_delegated_command = false;
    ParsedCommand command;
    ParsedTwoPhaseCommitBatch batch;
    OwnerCommand owner_command;
    OwnerReadBarrierCommand owner_read_barrier;
    std::string parse_error;
    if (is_database_command) {
        if (!parseCommand(entry.command, command, parse_error)) {
            return makeResult(Status::REJECTED, std::move(parse_error));
        }
    } else if (is_two_phase_commit_batch) {
        if (!parseTwoPhaseCommitBatch(entry.command, batch, parse_error)) {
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
        is_delegated_command = std::any_of(
            delegated_command_prefixes.begin(),
            delegated_command_prefixes.end(),
            [&](const std::string& prefix) {
                return entry.command.starts_with(prefix);
            });
        if (!is_delegated_command) {
            return makeResult(Status::REJECTED,
                              "Raft DB apply encountered an unsupported command type");
        }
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
    const auto marker = transaction->get(watermarkKey());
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
    const auto locked_marker = transaction->get(watermarkKey());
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
    auto apply_entity_operation =
        [&](const ParsedCommand& operation)
            -> themis::SecondaryIndexManager::Status {
        if (operation.operation == ParsedCommand::Operation::PUT) {
            try {
                auto entity = themis::BaseEntity::fromJson(
                    operation.primary_key, operation.entity_json);
                return secondary_index_->put(
                    operation.table, entity, *transaction);
            } catch (const std::exception& error) {
                return themis::SecondaryIndexManager::Status::Error(
                    "Raft DB PUT entity is invalid: " + std::string(error.what()));
            }
        }
        return secondary_index_->erase(
            operation.table, operation.primary_key, *transaction);
    };

    if (is_database_command) {
        const auto mutation_status = apply_entity_operation(command);
        if (!mutation_status.ok) {
            transaction->rollback();
            return makeResult(Status::REJECTED,
                              "Raft DB entity/index mutation failed: " + mutation_status.message,
                              current.value);
        }
    } else if (is_two_phase_commit_batch) {
        const auto receipt_key = twoPhaseCommitReceiptKey(
            config_.shard_id, batch.coordinator_id, batch.transaction_id);
        if (!transaction->getForUpdate(receipt_key)) {
            transaction->rollback();
            return makeResult(
                Status::STORAGE_ERROR,
                "Unable to lock Raft 2PC batch receipt",
                current.value);
        }
        const auto stored_receipt = transaction->get(receipt_key);
        if (!stored_receipt) {
            transaction->rollback();
            return makeResult(
                Status::STORAGE_ERROR,
                "Unable to read Raft 2PC batch receipt: " +
                    stored_receipt.error().message(),
                current.value);
        }

        bool duplicate_receipt = false;
        if (stored_receipt.value()) {
            TwoPhaseCommitReceipt receipt;
            if (!decodeTwoPhaseCommitReceipt(
                    byteStringView(*stored_receipt.value()),
                    batch, current.value, receipt)) {
                transaction->rollback();
                return makeResult(
                    Status::STORAGE_ERROR,
                    "Raft 2PC batch receipt is corrupt",
                    current.value);
            }
            if (receipt.commit_timestamp_ns != batch.commit_timestamp_ns ||
                receipt.payload_sha256 != batch.payload_sha256) {
                transaction->rollback();
                return makeResult(
                    Status::REJECTED,
                    "Raft 2PC batch receipt conflicts with the committed payload",
                    current.value);
            }
            duplicate_receipt = true;
        }

        if (!duplicate_receipt) {
            themis::MVCCStore mvcc_store(storage_, mvcc_clock_);
            const auto version_timestamp =
                themis::HLCTimestamp::fromUnixNanoseconds(
                    batch.commit_timestamp_ns);
            const themis::MVCCStore::VersionIdentity version_identity{
                batch.coordinator_id, batch.transaction_id};
            for (const auto& operation : batch.operations) {
                const auto mutation_status = apply_entity_operation(operation);
                if (!mutation_status.ok) {
                    transaction->rollback();
                    return makeResult(
                        Status::REJECTED,
                        "Raft 2PC batch entity/index mutation failed: " +
                            mutation_status.message,
                        current.value);
                }

                const auto logical_key = themis::KeySchema::makeRelationalKey(
                    operation.table, operation.primary_key);
                const std::string version_value =
                    operation.operation == ParsedCommand::Operation::PUT
                        ? operation.entity_json
                        : std::string{};
                const std::vector<uint8_t> version_bytes(
                    version_value.begin(), version_value.end());
                themis::MVCCStore::VersionWriteOutcome version_outcome;
                try {
                    version_outcome = mvcc_store.putVersionInTxn(
                        *transaction, logical_key, version_bytes,
                        version_timestamp, version_identity);
                } catch (const std::exception& error) {
                    transaction->rollback();
                    return makeResult(
                        Status::STORAGE_ERROR,
                        "Raft 2PC batch MVCC version staging failed: " +
                            std::string(error.what()),
                        current.value);
                }
                if (version_outcome ==
                    themis::MVCCStore::VersionWriteOutcome::CONFLICT) {
                    transaction->rollback();
                    return makeResult(
                        Status::REJECTED,
                        "Raft 2PC batch conflicts with an existing MVCC version identity or payload",
                        current.value);
                }
            }
            const auto encoded_receipt =
                encodeTwoPhaseCommitReceipt(batch, entry);
            if (!transaction->put(
                    receipt_key,
                    std::vector<uint8_t>(
                        encoded_receipt.begin(), encoded_receipt.end()))) {
                transaction->rollback();
                return makeResult(
                    Status::STORAGE_ERROR,
                    "Unable to stage Raft 2PC batch receipt",
                    current.value);
            }
        }
    } else if (is_owner_command) {
        const auto key = ownerStorageKey(config_.shard_id, owner_command.key);
        if (!transaction->getForUpdate(key)) {
            transaction->rollback();
            return makeResult(Status::STORAGE_ERROR, "Unable to lock Raft owner state",
                              current.value);
        }
        const auto stored = transaction->get(key);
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
    } else if (is_delegated_command) {
        // The registered consumer owns application data; this transaction
        // advances only the DB's contiguous shared-log cursor.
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
    if (transaction->commitWithOutcome() !=
        themis::RocksDBWrapper::CommitOutcome::Committed) {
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

RaftDbStateMachine::Result RaftDbStateMachine::createCheckpointAtRaftBoundary(
    const RaftLog& raft_log,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    const std::string& checkpoint_dir) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!raft_log.hasDurableJournal()) {
        return makeResult(Status::REJECTED,
                          "A durable Raft journal is required for a DB checkpoint");
    }
    if (!raft_log.isPersistenceHealthy()) {
        return makeResult(Status::STORAGE_ERROR,
                          "Raft journal is not healthy");
    }
    if (snapshot_index == 0 || snapshot_term == 0 || checkpoint_dir.empty()) {
        return makeResult(Status::REJECTED,
                          "Checkpoint boundary and destination must be non-empty");
    }

    const auto commit_index = raft_log.getCommitIndexChecked();
    if (!commit_index) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to read the Raft commit index");
    }
    if (snapshot_index > *commit_index) {
        return makeResult(Status::REJECTED,
                          "Checkpoint boundary is not committed");
    }

    std::optional<LogEntry> boundary_entry;
    const auto installed_snapshot_index = raft_log.getSnapshotIndex();
    const auto installed_snapshot_term = raft_log.getSnapshotTerm();
    if (snapshot_index == installed_snapshot_index) {
        if (snapshot_term != installed_snapshot_term) {
            return makeResult(Status::REJECTED,
                              "Checkpoint term does not match the installed Raft anchor");
        }
    } else if (snapshot_index > installed_snapshot_index) {
        boundary_entry = raft_log.getEntry(snapshot_index);
        if (!boundary_entry || boundary_entry->index != snapshot_index ||
            boundary_entry->term != snapshot_term) {
            return makeResult(Status::REJECTED,
                              "Checkpoint boundary does not match a retained Raft entry");
        }
    } else {
        return makeResult(Status::REJECTED,
                          "Checkpoint boundary precedes the installed Raft anchor");
    }

    std::string command_digest;
    const auto watermark_result = getAppliedWatermarkLocked(&command_digest);
    if (!watermark_result.successful() || !watermark_result.watermark) {
        return watermark_result;
    }
    const auto& watermark = *watermark_result.watermark;
    if (watermark.index != snapshot_index || watermark.term != snapshot_term) {
        return makeResult(Status::REJECTED,
                          "DB watermark does not match the requested Raft boundary",
                          watermark);
    }
    if (boundary_entry) {
        try {
            if (sha256Hex(boundary_entry->command) != command_digest) {
                return makeResult(Status::REJECTED,
                                  "DB watermark command digest does not match the Raft entry",
                                  watermark);
            }
        } catch (const std::exception& error) {
            return makeResult(Status::STORAGE_ERROR,
                              "Unable to verify checkpoint command digest: " +
                                  std::string(error.what()),
                              watermark);
        }
    }

    std::error_code filesystem_error;
    const std::filesystem::path target_path(checkpoint_dir);
    if (std::filesystem::exists(target_path, filesystem_error)) {
        return makeResult(Status::REJECTED,
                          "Checkpoint destination already exists",
                          watermark);
    }
    if (filesystem_error) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to inspect checkpoint destination: " +
                              filesystem_error.message(),
                          watermark);
    }

    filesystem_error.clear();
    const auto database_path = std::filesystem::weakly_canonical(
        storage_->getConfig().db_path, filesystem_error);
    if (filesystem_error) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to resolve live database path: " +
                              filesystem_error.message(),
                          watermark);
    }
    filesystem_error.clear();
    const auto canonical_target = std::filesystem::weakly_canonical(
        target_path, filesystem_error);
    if (filesystem_error) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to resolve checkpoint destination: " +
                              filesystem_error.message(),
                          watermark);
    }

    const auto is_within = [](const std::filesystem::path& base,
                              const std::filesystem::path& candidate,
                              std::error_code& error)
        -> std::optional<bool> {
        error.clear();
        if (base.root_name() != candidate.root_name() ||
            base.root_directory() != candidate.root_directory()) {
            return false;
        }
        const auto relative = std::filesystem::relative(candidate, base, error);
        if (error) {
            return std::nullopt;
        }
        if (relative.empty()) {
            return true;
        }
        const auto first = relative.begin();
        return first == relative.end() || *first != "..";
    };
    const auto checkpoint_within_database =
        is_within(database_path, canonical_target, filesystem_error);
    if (!checkpoint_within_database) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to compare checkpoint and database paths: " +
                              filesystem_error.message(),
                          watermark);
    }
    const auto database_within_checkpoint =
        is_within(canonical_target, database_path, filesystem_error);
    if (!database_within_checkpoint) {
        return makeResult(Status::STORAGE_ERROR,
                          "Unable to compare checkpoint and database paths: " +
                              filesystem_error.message(),
                          watermark);
    }
    if (*checkpoint_within_database || *database_within_checkpoint) {
        return makeResult(Status::REJECTED,
                          "Checkpoint destination overlaps the live database path",
                          watermark);
    }

    if (!storage_->createCheckpoint(checkpoint_dir)) {
        return makeResult(Status::STORAGE_ERROR,
                          "RocksDB failed to create the requested checkpoint",
                          watermark);
    }
    return makeResult(Status::READY, {}, watermark);
}

RaftDbStateMachine::TwoPhaseCommitReceiptReadResult
RaftDbStateMachine::getTwoPhaseCommitReceipt(
    std::string_view coordinator_id,
    std::string_view transaction_id) const {
    if (!validBatchIdentity(coordinator_id) ||
        !validBatchIdentity(transaction_id)) {
        throw std::invalid_argument(
            "Raft 2PC receipt requires valid coordinator and transaction identities");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!storage_->isOpen()) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                "RocksDB is not open"};
    }

    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                "Unable to begin 2PC receipt read transaction"};
    }

    const auto marker = transaction->get(watermarkKey());
    if (!marker) {
        transaction->rollback();
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                "Unable to read Raft DB applied watermark: " +
                    marker.error().message()};
    }
    if (!marker.value()) {
        transaction->rollback();
        return {Status::REJECTED, std::nullopt, std::nullopt,
                "Raft DB genesis watermark is missing"};
    }

    WatermarkData watermark;
    std::string watermark_error;
    if (!decodeWatermark(byteStringView(*marker.value()), watermark,
                         watermark_error)) {
        transaction->rollback();
        return {Status::STORAGE_ERROR, std::nullopt, std::nullopt,
                watermark_error};
    }

    const auto receipt_key = twoPhaseCommitReceiptKey(
        config_.shard_id, coordinator_id, transaction_id);
    const auto stored_receipt = transaction->get(receipt_key);
    if (!stored_receipt) {
        transaction->rollback();
        return {Status::STORAGE_ERROR, std::nullopt, watermark.value,
                "Unable to read Raft 2PC batch receipt: " +
                    stored_receipt.error().message()};
    }
    if (!stored_receipt.value()) {
        transaction->rollback();
        return {Status::REJECTED, std::nullopt, watermark.value,
                "Raft 2PC batch receipt is missing"};
    }

    try {
        const auto json = parseStrictObject(
            byteStringView(*stored_receipt.value()));
        if (!json.is_object() || json.size() != 7 ||
            json.value("schema_version", 0) != 1 ||
            !json.contains("coordinator_id") ||
            !json["coordinator_id"].is_string() ||
            !json.contains("transaction_id") ||
            !json["transaction_id"].is_string() ||
            !json.contains("commit_timestamp_ns") ||
            !json["commit_timestamp_ns"].is_number_integer() ||
            !json.contains("payload_sha256") ||
            !json["payload_sha256"].is_string() ||
            !json.contains("first_index") ||
            !json["first_index"].is_number_unsigned() ||
            !json.contains("first_term") ||
            !json["first_term"].is_number_unsigned()) {
            transaction->rollback();
            return {Status::STORAGE_ERROR, std::nullopt, watermark.value,
                    "Raft 2PC batch receipt is malformed"};
        }

        TwoPhaseCommitReceipt receipt;
        receipt.coordinator_id = json["coordinator_id"].get<std::string>();
        receipt.transaction_id = json["transaction_id"].get<std::string>();
        receipt.commit_timestamp_ns =
            json["commit_timestamp_ns"].get<int64_t>();
        receipt.payload_sha256 = json["payload_sha256"].get<std::string>();
        receipt.first_index = json["first_index"].get<uint64_t>();
        receipt.first_term = json["first_term"].get<uint64_t>();

        if (receipt.coordinator_id != coordinator_id ||
            receipt.transaction_id != transaction_id ||
            receipt.commit_timestamp_ns <= 0 ||
            !isSha256Hex(receipt.payload_sha256) ||
            receipt.first_index == 0 || receipt.first_term == 0 ||
            receipt.first_index > watermark.value.index ||
            receipt.first_term > watermark.value.term) {
            transaction->rollback();
            return {Status::STORAGE_ERROR, std::nullopt, watermark.value,
                    "Raft 2PC batch receipt is inconsistent with the DB watermark"};
        }

        transaction->rollback();
        return {Status::READY, receipt, watermark.value, {}};
    } catch (const Json::exception& error) {
        transaction->rollback();
        return {Status::STORAGE_ERROR, std::nullopt, watermark.value,
                std::string("Unable to decode Raft 2PC batch receipt: ") +
                    error.what()};
    }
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
    const auto marker = transaction->get(watermarkKey());
    const auto stored = transaction->get(ownerStorageKey(config_.shard_id, key));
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
    const auto marker = transaction->get(watermarkKey());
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

std::string RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
    std::string_view coordinator_id,
    std::string_view transaction_id,
    int64_t commit_timestamp_ns,
    const std::vector<TwoPhaseCommitBatchOperation>& operations) {
    if (!validBatchIdentity(coordinator_id) ||
        !validBatchIdentity(transaction_id)) {
        throw std::invalid_argument(
            "Raft 2PC batch requires valid coordinator and transaction identities");
    }
    if (commit_timestamp_ns <= 0) {
        throw std::invalid_argument(
            "Raft 2PC batch commit timestamp must be positive");
    }
    if (operations.empty() ||
        operations.size() > kMaxTwoPhaseCommitBatchOperations) {
        throw std::invalid_argument(
            "Raft 2PC batch operation count is outside the supported range");
    }

    Json encoded_operations = Json::array();
    std::set<std::string> targets;
    for (const auto& operation : operations) {
        if (!validBatchTargetIdentity(operation.table) ||
            !validBatchTargetIdentity(operation.primary_key)) {
            throw std::invalid_argument(
                "Raft 2PC batch requires valid table and primary-key identities");
        }
        if (!targets.insert(
                batchTargetKey(operation.table, operation.primary_key)).second) {
            throw std::invalid_argument(
                "Raft 2PC batch contains duplicate mutation targets");
        }

        if (operation.type == TwoPhaseCommitBatchOperation::Type::PUT) {
            const auto entity = parseStrictObject(operation.entity_json);
            if (!entity.is_object()) {
                throw std::invalid_argument(
                    "Raft 2PC batch PUT payload must be a JSON object");
            }
            encoded_operations.push_back(Json{
                {"operation", "put"},
                {"table", operation.table},
                {"primary_key", operation.primary_key},
                {"entity_json", entity.dump()}
            });
        } else if (operation.type ==
                   TwoPhaseCommitBatchOperation::Type::ERASE) {
            if (!operation.entity_json.empty()) {
                throw std::invalid_argument(
                    "Raft 2PC batch DELETE must not contain an entity payload");
            }
            encoded_operations.push_back(Json{
                {"operation", "delete"},
                {"table", operation.table},
                {"primary_key", operation.primary_key}
            });
        } else {
            throw std::invalid_argument(
                "Raft 2PC batch operation type is unsupported");
        }
    }

    const std::string command =
        std::string(kTwoPhaseCommitBatchPrefix) +
        Json{{"schema_version", 1},
             {"coordinator_id", std::string(coordinator_id)},
             {"transaction_id", std::string(transaction_id)},
             {"commit_timestamp_ns", commit_timestamp_ns},
             {"operations", std::move(encoded_operations)}}.dump();
    if (command.size() > RaftAppendEntriesLimits::max_command_bytes) {
        throw std::invalid_argument(
            "Raft 2PC batch exceeds the Raft per-command size limit");
    }
    return command;
}

std::string RaftDbStateMachine::watermarkKey() const {
    return "themisdb.raft.db.applied.v1:" +
           std::to_string(config_.shard_id.size()) + ":" + config_.shard_id;
}

} // namespace themisdb::sharding
