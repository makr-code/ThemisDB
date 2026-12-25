/**
 * @file wal_applier.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/wal_applier.h"
#include "sharding/wal_replica_apply.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "cdc/outbox.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include <iostream>
#include <algorithm>
#include <optional>
#include <initializer_list>
#include <set>
#include <thread>
#include <limits>
#include <vector>

namespace themis::sharding {

namespace {

constexpr uint64_t kWalReplicaRecordVersion = 2;
constexpr size_t kMaxReplicaStateRecordBytes = 64ULL * 1024 * 1024;

enum class ReplicaStateDisposition {
    NewEntry,
    ExactDuplicate,
    Reject,
};

struct ParsedCursorRecord {
    std::string source_id;
    uint64_t source_epoch = 0;
    LSN lsn;
};

struct ParsedMarkerRecord {
    std::string source_id;
    uint64_t source_epoch = 0;
    LSN lsn;
};

std::vector<uint8_t> bytesOf(std::string_view value) {
    return {value.begin(), value.end()};
}

bool isValidDecimalComponent(std::string_view component) {
    if (component.empty() ||
        (component.size() > 1 && component.front() == '0')) {
        return false;
    }
    return std::all_of(
        component.begin(), component.end(),
        [](const unsigned char ch) { return ch >= '0' && ch <= '9'; });
}

bool equalBytes(
    const std::vector<uint8_t>& stored,
    const std::vector<uint8_t>& expected) {
    return stored == expected;
}

bool stageReplicaCDCOutbox(
    RocksDBWrapper& db,
    RocksDBWrapper::TransactionWrapper& transaction,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch) {
    try {
        cdc::OutboxWriter outbox_writer(db.getRawDB());
        cdc::OutboxRecord record;
        record.collection =
            entry.data["collection"].get<std::string>();
        const auto primary_key =
            entry.data["primary_key"].get<std::string>();
        record.key = record.collection + ":" + primary_key;
        if (entry.type == WALEntryType::DELETE) {
            record.event_type =
                Changefeed::ChangeEventType::EVENT_DELETE;
            record.value = std::nullopt;
            record.metadata["cdc_operation"] = "DELETE";
        } else if (entry.type == WALEntryType::INSERT) {
            record.event_type =
                Changefeed::ChangeEventType::EVENT_PUT;
            record.value = entry.data["entity"].dump();
            record.metadata["cdc_operation"] = "INSERT";
        } else {
            record.event_type =
                Changefeed::ChangeEventType::EVENT_PUT;
            record.value = entry.data["entity"].dump();
            record.metadata["cdc_operation"] = "UPDATE";
        }
        record.after_snapshot = record.value;
        if (entry.type != WALEntryType::INSERT) {
            const auto relational_key =
                KeySchema::makeRelationalKey(
                    record.collection, primary_key);
            auto preimage =
                transaction.getChecked(
                    relational_key,
                    kMaxReplicaStateRecordBytes);
            if (!preimage) {
                return false;
            }
            if (preimage.value()) {
                record.before_snapshot =
                    BaseEntity::deserialize(
                        primary_key, *preimage.value()).toJson();
            } else if (entry.type == WALEntryType::UPDATE) {
                return false;
            } else {
                // Match local entity erase semantics: an absent entity
                // advances replica state without publishing a CDC DELETE.
                return true;
            }
        }

        record.metadata["collection"] = record.collection;
        record.metadata["pk"] = primary_key;
        record.metadata["wal_source_id"] = std::string(source_id);
        record.metadata["wal_source_epoch"] = source_epoch;
        record.metadata["wal_lsn"] = entry.lsn.toString();
        record.metadata["wal_transaction_id"] = entry.transaction_id;
        outbox_writer.writeToOutbox(transaction, record);
        return true;
    } catch (const std::exception&) {
        return false;
    } catch (...) {
        return false;
    }
}

bool stageReplicaGraphCDCOutbox(
    RocksDBWrapper& db,
    RocksDBWrapper::TransactionWrapper& transaction,
    GraphIndexManager& graph_index,
    const WALEntry& entry,
    const std::optional<std::string>& before_snapshot,
    std::string_view source_id,
    uint64_t source_epoch) {
    try {
        cdc::OutboxWriter outbox_writer(db.getRawDB());
        cdc::OutboxRecord record;
        record.collection =
            "graph-v1/" +
            entry.data.at("graph_id").get<std::string>() + "/" +
            entry.data.at("object_type").get<std::string>() + "s";
        const auto object_id =
            entry.data.at("object_id").get<std::string>();
        const auto object_type =
            entry.data.at("object_type").get<std::string>();
        record.key = record.collection + ":" + object_id;
        if (entry.type == WALEntryType::DELETE) {
            if (!before_snapshot) {
                // Match local graph erase semantics: an absent object
                // advances replica state without publishing a CDC DELETE.
                return true;
            }
            record.event_type =
                Changefeed::ChangeEventType::EVENT_DELETE;
            record.value = std::nullopt;
            record.before_snapshot = before_snapshot;
            record.metadata["cdc_operation"] = "DELETE";
        } else if (entry.type == WALEntryType::INSERT) {
            if (before_snapshot) {
                return false;
            }
            record.event_type =
                Changefeed::ChangeEventType::EVENT_PUT;
            record.metadata["cdc_operation"] = "INSERT";
        } else {
            if (!before_snapshot) {
                return false;
            }
            record.event_type =
                Changefeed::ChangeEventType::EVENT_PUT;
            record.before_snapshot = before_snapshot;
            record.metadata["cdc_operation"] = "UPDATE";
        }
        if (entry.type != WALEntryType::DELETE) {
            const auto stored = object_type == "edge"
                ? graph_index.readEdgeDocument(object_id, transaction)
                : graph_index.readNodeDocument(object_id, transaction);
            if (!stored.first.ok || !stored.second) {
                return false;
            }
            const auto canonical =
                BaseEntity::deserialize(object_id, *stored.second);
            if (!canonical.isParseSuccessful()) {
                return false;
            }
            record.value = canonical.toJson();
            record.after_snapshot = record.value;
        }
        record.metadata["collection"] = record.collection;
        record.metadata["pk"] = object_id;
        record.metadata["wal_source_id"] = std::string(source_id);
        record.metadata["wal_source_epoch"] = source_epoch;
        record.metadata["wal_lsn"] = entry.lsn.toString();
        record.metadata["wal_transaction_id"] = entry.transaction_id;
        outbox_writer.writeToOutbox(transaction, record);
        return true;
    } catch (const std::exception&) {
        return false;
    } catch (...) {
        return false;
    }
}

bool captureReplicaGraphCDCPreimage(
    GraphIndexManager& graph_index,
    RocksDBWrapper::TransactionWrapper& transaction,
    const WALEntry& entry,
    std::optional<std::string>& before_snapshot) {
    before_snapshot.reset();
    try {
        const auto object_type =
            entry.data.at("object_type").get<std::string>();
        const auto object_id =
            entry.data.at("object_id").get<std::string>();
        const auto stored = object_type == "edge"
            ? graph_index.readEdgeDocument(object_id, transaction)
            : graph_index.readNodeDocument(object_id, transaction);
        if (!stored.first.ok) {
            return false;
        }
        if (!stored.second) {
            return entry.type != WALEntryType::UPDATE;
        }
        const auto canonical =
            BaseEntity::deserialize(object_id, *stored.second);
        if (!canonical.isParseSuccessful()) {
            return false;
        }
        if (entry.type == WALEntryType::INSERT) {
            return false;
        }
        before_snapshot = canonical.toJson();
        return true;
    } catch (const std::exception&) {
        return false;
    } catch (...) {
        return false;
    }
}

nlohmann::json parseStrictJson(std::string_view bytes) {
    bool duplicate = false;
    std::vector<std::set<std::string>> object_keys;
    const nlohmann::json::parser_callback_t callback =
        [&object_keys, &duplicate](
            int,
            nlohmann::json::parse_event_t event,
            nlohmann::json& value) {
            if (event == nlohmann::json::parse_event_t::object_start) {
                object_keys.emplace_back();
            } else if (event == nlohmann::json::parse_event_t::key) {
                if (object_keys.empty() ||
                    !object_keys.back()
                         .insert(value.get<std::string>())
                         .second) {
                    duplicate = true;
                }
            } else if (event == nlohmann::json::parse_event_t::object_end &&
                       !object_keys.empty()) {
                object_keys.pop_back();
            }
            return true;
        };
    auto parsed = nlohmann::json::parse(
        bytes.begin(), bytes.end(), callback, false);
    if (duplicate || parsed.is_discarded()) {
        return nlohmann::json{};
    }
    return parsed;
}

bool parseExactLSN(std::string_view text, LSN& lsn) {
    const auto slash = text.find('/');
    if (slash == std::string::npos || slash == 0 ||
        slash + 1 >= text.size() ||
        text.find('/', slash + 1) != std::string::npos) {
        return false;
    }
    const auto segment_text = text.substr(0, slash);
    const auto offset_text = text.substr(slash + 1);
    if (!isValidDecimalComponent(segment_text) ||
        !isValidDecimalComponent(offset_text)) {
        return false;
    }
    try {
        std::size_t segment_consumed = 0;
        std::size_t offset_consumed = 0;
        const uint64_t segment =
            std::stoull(
                std::string(segment_text), &segment_consumed, 10);
        const uint64_t offset =
            std::stoull(
                std::string(offset_text), &offset_consumed, 10);
        if (segment_consumed != segment_text.size() ||
            offset_consumed != offset_text.size()) {
            return false;
        }
        lsn = LSN(segment, offset);
        return lsn.toString() == text &&
               lsn >= LSN(1, 1) &&
               lsn.segment != std::numeric_limits<uint64_t>::max() &&
               lsn.offset != std::numeric_limits<uint64_t>::max();
    } catch (const std::exception&) {
        return false;
    }
}

bool hasExactFields(
    const nlohmann::json& value,
    std::initializer_list<std::string_view> fields) {
    if (!value.is_object() || value.size() != fields.size()) {
        return false;
    }
    return std::all_of(
        fields.begin(), fields.end(),
        [&value](const std::string_view field) {
            return value.contains(std::string(field));
        });
}

bool parseCursorRecord(
    const std::vector<uint8_t>& bytes,
    ParsedCursorRecord& cursor) {
    const nlohmann::json value = parseStrictJson(
        std::string_view(
            reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    if (!value.is_object() || value.size() != 4 ||
        !value.contains("version") ||
        !value["version"].is_number_unsigned() ||
        value["version"].get<uint64_t>() != kWalReplicaRecordVersion ||
        !value.contains("source_id") ||
        !value["source_id"].is_string() ||
        !value.contains("source_epoch") ||
        !value["source_epoch"].is_number_unsigned() ||
        !value.contains("lsn") ||
        !value["lsn"].is_string()) {
        return false;
    }
    cursor.source_id = value["source_id"].get<std::string>();
    if (cursor.source_id.empty()) {
        return false;
    }
    cursor.source_epoch = value["source_epoch"].get<uint64_t>();
    if (cursor.source_epoch == 0) {
        return false;
    }
    return parseExactLSN(
        value["lsn"].get<std::string>(), cursor.lsn);
}

bool parseMarkerRecord(
    const std::vector<uint8_t>& bytes,
    ParsedMarkerRecord& marker) {
    const nlohmann::json value = parseStrictJson(
        std::string_view(
            reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    if (!value.is_object() || value.size() != 6 ||
        !value.contains("version") ||
        !value["version"].is_number_unsigned() ||
        value["version"].get<uint64_t>() != kWalReplicaRecordVersion ||
        !value.contains("source_id") ||
        !value["source_id"].is_string() ||
        !value.contains("source_epoch") ||
        !value["source_epoch"].is_number_unsigned() ||
        !value.contains("lsn") ||
        !value["lsn"].is_string() ||
        !value.contains("type") ||
        (!value["type"].is_number_integer() &&
         !value["type"].is_number_unsigned()) ||
        !value.contains("data")) {
        return false;
    }
    uint64_t raw_type = 0;
    try {
        raw_type = value["type"].get<uint64_t>();
    } catch (const nlohmann::json::exception&) {
        return false;
    }
    if (raw_type < static_cast<uint64_t>(WALEntryType::INSERT) ||
        raw_type > static_cast<uint64_t>(WALEntryType::COMMIT_INTENT)) {
        return false;
    }
    marker.source_id = value["source_id"].get<std::string>();
    if (marker.source_id.empty()) {
        return false;
    }
    marker.source_epoch = value["source_epoch"].get<uint64_t>();
    if (marker.source_epoch == 0) {
        return false;
    }
    if (!parseExactLSN(
            value["lsn"].get<std::string>(), marker.lsn)) {
        return false;
    }
    WALEntry semantic_entry;
    semantic_entry.lsn = marker.lsn;
    semantic_entry.type = static_cast<WALEntryType>(raw_type);
    semantic_entry.data = value["data"];
    std::string validation_error;
    return validateWalReplicaApplyEntry(
        semantic_entry, validation_error);
}

std::vector<uint8_t> encodeMarkerRecord(
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch) {
    const nlohmann::json value = {
        {"version", kWalReplicaRecordVersion},
        {"source_id", std::string(source_id)},
        {"source_epoch", source_epoch},
        {"lsn", entry.lsn.toString()},
        {"type", static_cast<uint64_t>(entry.type)},
        {"data", entry.data},
    };
    const std::string serialized = value.dump();
    return bytesOf(serialized);
}

std::vector<uint8_t> encodeCursorRecord(
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch) {
    const nlohmann::json value = {
        {"version", kWalReplicaRecordVersion},
        {"source_id", std::string(source_id)},
        {"source_epoch", source_epoch},
        {"lsn", entry.lsn.toString()},
    };
    const std::string serialized = value.dump();
    return bytesOf(serialized);
}

bool decodeWalReplicaSourceId(
    std::string_view encoded,
    std::string& source_id) {
    if (encoded.empty() || (encoded.size() % 2) != 0) {
        return false;
    }
    source_id.clear();
    source_id.reserve(encoded.size() / 2);
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return ch - 'a' + 10;
        }
        return -1;
    };
    for (std::size_t index = 0; index < encoded.size(); index += 2) {
        const int high = nibble(encoded[index]);
        const int low = nibble(encoded[index + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        source_id.push_back(
            static_cast<char>((high << 4) | low));
    }
    return encodeWalReplicaSourceId(source_id) == encoded;
}

bool parseMarkerKey(
    std::string_view key,
    std::string& source_id,
    LSN& lsn) {
    if (!key.starts_with(kWalReplicaMarkerPrefix)) {
        return false;
    }
    const std::string_view suffix =
        key.substr(kWalReplicaMarkerPrefix.size());
    const auto slash = suffix.find('/');
    if (slash == std::string_view::npos || slash == 0 ||
        slash + 1 >= suffix.size()) {
        return false;
    }
    if (!decodeWalReplicaSourceId(
            suffix.substr(0, slash), source_id)) {
        return false;
    }
    return parseExactLSN(std::string(suffix.substr(slash + 1)), lsn);
}

ReplicaStateDisposition evaluateReplicaState(
    const std::optional<std::vector<uint8_t>>& cursor_bytes,
    const std::optional<std::vector<uint8_t>>& marker_bytes,
    const std::vector<uint8_t>& expected_marker,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch) {
    std::optional<ParsedCursorRecord> cursor;
    if (cursor_bytes) {
        ParsedCursorRecord parsed;
        if (!parseCursorRecord(*cursor_bytes, parsed) ||
            parsed.source_id != source_id ||
            parsed.source_epoch != source_epoch) {
            return ReplicaStateDisposition::Reject;
        }
        cursor = std::move(parsed);
    }

    if (marker_bytes) {
        if (!cursor || cursor->lsn < entry.lsn ||
            !equalBytes(*marker_bytes, expected_marker)) {
            return ReplicaStateDisposition::Reject;
        }
        return ReplicaStateDisposition::ExactDuplicate;
    }

    if (cursor && entry.lsn <= cursor->lsn) {
        return ReplicaStateDisposition::Reject;
    }
    return ReplicaStateDisposition::NewEntry;
}

}  // namespace

bool parseWalReplicaLSN(
    std::string_view text,
    LSN& lsn,
    std::string& error) {
    error.clear();
    if (text.empty()) {
        error = "WAL LSN is missing or empty";
        return false;
    }
    if (!parseExactLSN(text, lsn)) {
        error =
            "WAL LSN must be canonical segment/offset text at or after 1/1";
        return false;
    }
    return true;
}

bool validateWalReplicaApplyEntry(
    const WALEntry& entry,
    std::string& error) {
    error.clear();
    if (entry.lsn < LSN(1, 1) ||
        entry.lsn.segment == std::numeric_limits<uint64_t>::max() ||
        entry.lsn.offset == std::numeric_limits<uint64_t>::max()) {
        error = "WAL replica entries require an LSN at or after 1/1";
        return false;
    }

    const auto raw_type = static_cast<uint16_t>(entry.type);
    if (raw_type == 0 ||
        raw_type > static_cast<uint16_t>(WALEntryType::COMMIT_INTENT)) {
        error = "WAL entry type is unknown";
        return false;
    }
    if (entry.type != WALEntryType::INSERT &&
        entry.type != WALEntryType::UPDATE &&
        entry.type != WALEntryType::DELETE) {
        error = "WAL entry type has no supported semantic replica apply";
        return false;
    }

    if (!entry.data.is_object() ||
        !entry.data.contains("representation") ||
        !entry.data["representation"].is_string()) {
        error = "WAL entry data requires an explicit representation";
        return false;
    }
    const std::string representation =
        entry.data["representation"].get<std::string>();

    if (representation == "raw-kv-v1") {
        const bool is_delete =
            entry.type == WALEntryType::DELETE;
        if (!hasExactFields(
                entry.data,
                is_delete
                    ? std::initializer_list<std::string_view>{
                          "representation", "key"}
                    : std::initializer_list<std::string_view>{
                          "representation", "key", "value"})) {
            error =
                "raw-kv-v1 requires exact representation/key fields "
                "plus value for INSERT or UPDATE";
            return false;
        }
        if (!entry.data["key"].is_string() ||
            entry.data["key"].get<std::string>().empty()) {
            error = "raw-kv-v1 key must be a non-empty string";
            return false;
        }
        const std::string key =
            entry.data["key"].get<std::string>();
        if (key.starts_with(kWalReplicaInternalPrefix) ||
            key.starts_with(kWalReplicaLegacyMarkerPrefix)) {
            error = "raw-kv-v1 key uses a reserved replica namespace";
            return false;
        }
        return true;
    }

    if (representation == "entity-v1") {
        const bool is_delete =
            entry.type == WALEntryType::DELETE;
        EntityWALBatchIdentity identity;
        std::string batch_error;
        if (!parseEntityWALBatchIdentity(
                entry, identity, batch_error)) {
            error = batch_error;
            return false;
        }
        const auto expected_size =
            static_cast<size_t>(4 + (!is_delete ? 1 : 0) +
                                 (identity.present ? 3 : 0));
        if (!entry.data.is_object() ||
            entry.data.size() != expected_size ||
            !entry.data.contains("representation") ||
            !entry.data.contains("collection") ||
            !entry.data.contains("primary_key") ||
            !entry.data.contains("entity_version") ||
            (!is_delete && !entry.data.contains("entity"))) {
            error =
                "entity-v1 requires exact representation/collection/"
                "primary_key/entity_version fields plus entity for INSERT "
                "or UPDATE and an optional complete batch identity";
            return false;
        }
        if (!entry.data["collection"].is_string() ||
            entry.data["collection"].get<std::string>().empty()) {
            error = "entity-v1 collection must be a non-empty string";
            return false;
        }
        if (!entry.data["primary_key"].is_string() ||
            entry.data["primary_key"].get<std::string>().empty()) {
            error = "entity-v1 primary_key must be a non-empty string";
            return false;
        }
        if (!entry.data["entity_version"].is_number_unsigned()) {
            error = "entity-v1 entity_version must be unsigned";
            return false;
        }
        if (!is_delete &&
            entry.data["entity_version"].get<uint64_t>() == 0) {
            error =
                "entity-v1 INSERT or UPDATE entity_version must be positive";
            return false;
        }
        if (!is_delete && !entry.data["entity"].is_object()) {
            error =
                "entity-v1 INSERT or UPDATE requires an entity object";
            return false;
        }
        return true;
    }

    if (representation == "graph-v1") {
        const bool is_delete = entry.type == WALEntryType::DELETE;
        GraphWALBatchIdentity identity;
        std::string batch_error;
        if (!parseGraphWALBatchIdentity(
                entry, identity, batch_error)) {
            error = batch_error;
            return false;
        }
        const auto expected_size =
            static_cast<size_t>(
                4 + (!is_delete ? 1 : 0) +
                (identity.present ? 3 : 0));
        if (entry.data.size() != expected_size ||
            !entry.data.contains("graph_id") ||
            !entry.data.contains("object_type") ||
            !entry.data.contains("object_id") ||
            (!is_delete && !entry.data.contains("entity"))) {
            error =
                "graph-v1 requires exact representation/graph_id/object_type/"
                "object_id fields plus entity for INSERT or UPDATE";
            return false;
        }
        if (!entry.data["graph_id"].is_string() ||
            !entry.data["object_type"].is_string() ||
            !entry.data["object_id"].is_string() ||
            entry.data["graph_id"].get_ref<const std::string&>().empty() ||
            entry.data["object_id"].get_ref<const std::string&>().empty()) {
            error = "graph-v1 identity fields have invalid types or are empty";
            return false;
        }
        const auto object_type =
            entry.data["object_type"].get<std::string>();
        if (object_type != "node" && object_type != "edge") {
            error = "graph-v1 object_type must be node or edge";
            return false;
        }
        if (!is_delete && !entry.data["entity"].is_object()) {
            error = "graph-v1 PUT operation requires an entity object";
            return false;
        }
        if (object_type == "node" &&
            entry.data["graph_id"].get<std::string>() != "default") {
            error = "graph-v1 nodes are supported only in graph default";
            return false;
        }
        if (!is_delete) {
            try {
                const auto object_id =
                    entry.data["object_id"].get<std::string>();
                const auto entity =
                    BaseEntity::fromJson(
                        object_id, entry.data["entity"].dump());
                const auto stored_id =
                    entity.getFieldAsString("id");
                if (!stored_id || *stored_id != object_id) {
                    error = "graph-v1 entity id does not match object_id";
                    return false;
                }
                if (object_type == "edge") {
                    const auto from =
                        entity.getFieldAsString("_from");
                    const auto to =
                        entity.getFieldAsString("_to");
                    const auto stored_graph =
                        entity.getFieldAsString("_graph")
                            .value_or(std::string{});
                    const auto graph_id =
                        entry.data["graph_id"].get<std::string>();
                    if (!from || from->empty() || !to || to->empty() ||
                        (graph_id == "default"
                             ? !stored_graph.empty() &&
                               stored_graph != "default"
                             : stored_graph != graph_id)) {
                        error =
                            "graph-v1 edge entity endpoints or graph identity do not match";
                        return false;
                    }
                }
            } catch (const std::exception&) {
                error = "graph-v1 entity cannot be decoded";
                return false;
            }
        }
        return true;
    }

    error = "WAL entry representation is unsupported";
    return false;
}

bool parseEntityWALBatchIdentity(
    const WALEntry& entry,
    EntityWALBatchIdentity& identity,
    std::string& error) {
    identity = {};
    error.clear();
    if (!entry.data.is_object() ||
        entry.data.value("representation", std::string{}) != "entity-v1") {
        return true;
    }
    const bool has_batch_id = entry.data.contains("batch_id");
    const bool has_batch_index = entry.data.contains("batch_index");
    const bool has_batch_size = entry.data.contains("batch_size");
    if (!has_batch_id && !has_batch_index && !has_batch_size) {
        return true;
    }
    if (!has_batch_id || !has_batch_index || !has_batch_size ||
        !entry.data.at("batch_id").is_string() ||
        entry.data.at("batch_id").get_ref<const std::string&>().empty() ||
        !entry.data.at("batch_index").is_number_unsigned() ||
        !entry.data.at("batch_size").is_number_unsigned()) {
        error = "entity-v1 batch identity must contain complete typed fields";
        return false;
    }
    identity.present = true;
    identity.batch_id = entry.data.at("batch_id").get<std::string>();
    identity.batch_index =
        entry.data.at("batch_index").get<uint64_t>();
    identity.batch_size =
        entry.data.at("batch_size").get<uint64_t>();
    if (identity.batch_size == 0 ||
        identity.batch_index >= identity.batch_size) {
        error = "entity-v1 batch index is outside its non-empty batch";
        return false;
    }
    return true;
}

bool validateEntityWALBatch(
    const std::vector<WALEntry>& entries,
    EntityWALBatchIdentity& identity,
    std::string& error) {
    identity = {};
    error.clear();
    if (entries.empty()) {
        error = "entity-v1 replication batch is empty";
        return false;
    }
    for (size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        std::string entry_error;
        if (!validateWalReplicaApplyEntry(entry, entry_error)) {
            error = "invalid entity-v1 batch entry " +
                    std::to_string(index) + ": " + entry_error;
            return false;
        }
        EntityWALBatchIdentity member;
        if (!parseEntityWALBatchIdentity(
                entry, member, entry_error)) {
            error = entry_error;
            return false;
        }
        if (!member.present) {
            error =
                "entity-v1 replication batch member " +
                std::to_string(index) + " is missing batch identity";
            return false;
        }
        if (index == 0) {
            identity = member;
        }
        if (member.batch_id != identity.batch_id ||
            member.batch_size != identity.batch_size ||
            member.batch_index != static_cast<uint64_t>(index)) {
            error =
                "entity-v1 replication batch has mismatched identity or order";
            return false;
        }
        if (index > 0 &&
            !(entries[index - 1].lsn < entry.lsn)) {
            error = "entity-v1 replication batch LSNs are not ordered";
            return false;
        }
    }
    if (identity.batch_size != entries.size()) {
        error = "entity-v1 replication batch is incomplete";
        return false;
    }
    return true;
}

bool parseGraphWALBatchIdentity(
    const WALEntry& entry,
    GraphWALBatchIdentity& identity,
    std::string& error) {
    identity = {};
    error.clear();
    if (!entry.data.is_object() ||
        entry.data.value("representation", std::string{}) != "graph-v1") {
        return true;
    }
    const bool has_batch_id = entry.data.contains("batch_id");
    const bool has_batch_index = entry.data.contains("batch_index");
    const bool has_batch_size = entry.data.contains("batch_size");
    if (!has_batch_id && !has_batch_index && !has_batch_size) {
        return true;
    }
    if (!has_batch_id || !has_batch_index || !has_batch_size ||
        !entry.data.at("batch_id").is_string() ||
        entry.data.at("batch_id").get_ref<const std::string&>().empty() ||
        !entry.data.at("batch_index").is_number_unsigned() ||
        !entry.data.at("batch_size").is_number_unsigned()) {
        error = "graph-v1 batch identity must contain complete typed fields";
        return false;
    }
    identity.present = true;
    identity.batch_id = entry.data.at("batch_id").get<std::string>();
    identity.batch_index =
        entry.data.at("batch_index").get<uint64_t>();
    identity.batch_size =
        entry.data.at("batch_size").get<uint64_t>();
    if (identity.batch_size == 0 ||
        identity.batch_index >= identity.batch_size) {
        error = "graph-v1 batch index is outside its non-empty batch";
        return false;
    }
    return true;
}

bool validateGraphWALBatch(
    const std::vector<WALEntry>& entries,
    GraphWALBatchIdentity& identity,
    std::string& error) {
    identity = {};
    error.clear();
    if (entries.empty()) {
        error = "graph-v1 replication batch is empty";
        return false;
    }
    for (size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        std::string entry_error;
        if (!validateWalReplicaApplyEntry(entry, entry_error)) {
            error =
                "invalid graph-v1 batch entry " +
                std::to_string(index) + ": " + entry_error;
            return false;
        }
        GraphWALBatchIdentity member;
        if (!parseGraphWALBatchIdentity(
                entry, member, entry_error)) {
            error = entry_error;
            return false;
        }
        if (!member.present) {
            error =
                "graph-v1 replication batch member " +
                std::to_string(index) + " is missing batch identity";
            return false;
        }
        if (index == 0) {
            identity = member;
        }
        if (member.batch_id != identity.batch_id ||
            member.batch_size != identity.batch_size ||
            member.batch_index != static_cast<uint64_t>(index)) {
            error =
                "graph-v1 replication batch has mismatched identity or order";
            return false;
        }
        if (index > 0 && !(entries[index - 1].lsn < entry.lsn)) {
            error = "graph-v1 replication batch LSNs are not ordered";
            return false;
        }
    }
    if (identity.batch_size != entries.size()) {
        error = "graph-v1 replication batch is incomplete";
        return false;
    }
    return true;
}

std::string encodeWalReplicaSourceId(std::string_view source_id) {
    if (source_id.empty()) {
        return {};
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(source_id.size() * 2);
    for (const unsigned char byte : source_id) {
        encoded.push_back(hex[byte >> 4]);
        encoded.push_back(hex[byte & 0x0f]);
    }
    return encoded;
}

std::string walReplicaMarkerKey(
    std::string_view source_id,
    const LSN& lsn) {
    return std::string(kWalReplicaMarkerPrefix) +
           encodeWalReplicaSourceId(source_id) + "/" + lsn.toString();
}

bool recoverWALReplicaStateFromRocksDB(
    RocksDBWrapper& db,
    WALReplicaRecoveryState& state,
    std::string& error) {
    state = {};
    error.clear();

    bool legacy_marker_found = false;
    const auto legacy_scan = db.scanPrefix(
        kWalReplicaLegacyMarkerPrefix,
        [&legacy_marker_found](std::string_view, std::string_view) {
            legacy_marker_found = true;
            return false;
        });
    if (!legacy_scan) {
        error = "failed to scan legacy WAL replica markers: " +
                legacy_scan.error().message();
        return false;
    }
    if (legacy_marker_found) {
        error = "unsupported replica_applied/ marker format is present";
        return false;
    }

    bool cursor_seen = false;
    bool semantic_error = false;
    ParsedCursorRecord cursor;
    bool marker_seen = false;
    std::string marker_source_id;
    uint64_t marker_source_epoch = 0;
    LSN marker_max_lsn;
    const auto scan = db.scanPrefix(
        kWalReplicaInternalPrefix,
        [&](std::string_view key, std::string_view value) {
            const std::vector<uint8_t> bytes(value.begin(), value.end());
            if (key == kWalReplicaCursorKey) {
                if (cursor_seen ||
                    !parseCursorRecord(bytes, cursor)) {
                    semantic_error = true;
                    error = "corrupt or ambiguous WAL replica cursor";
                    return false;
                }
                cursor_seen = true;
                return true;
            }
            if (!key.starts_with(kWalReplicaMarkerPrefix)) {
                semantic_error = true;
                error = "unknown reserved WAL replica key";
                return false;
            }
            std::string key_source;
            LSN key_lsn;
            ParsedMarkerRecord marker;
            if (!parseMarkerKey(key, key_source, key_lsn) ||
                !parseMarkerRecord(bytes, marker) ||
                marker.source_id != key_source ||
                marker.source_epoch == 0 ||
                marker.lsn != key_lsn) {
                semantic_error = true;
                error = "corrupt WAL replica identity marker";
                return false;
            }
            if (!marker_seen) {
                marker_source_id = marker.source_id;
                marker_source_epoch = marker.source_epoch;
                marker_max_lsn = marker.lsn;
                marker_seen = true;
            } else if (marker.source_id != marker_source_id ||
                       marker.source_epoch != marker_source_epoch) {
                semantic_error = true;
                error = "multiple WAL replica marker sources are forbidden";
                return false;
            } else if (marker.lsn > marker_max_lsn) {
                marker_max_lsn = marker.lsn;
            }
            if (cursor_seen &&
                (marker.source_id != cursor.source_id ||
                 marker.source_epoch != cursor.source_epoch ||
                 marker.lsn > cursor.lsn)) {
                semantic_error = true;
                error =
                    "WAL replica marker is incompatible with the persisted cursor";
                return false;
            }
            return true;
        });
    if (!scan) {
        error = "failed to scan WAL replica recovery state: " +
                scan.error().message();
        return false;
    }
    if (semantic_error) {
        return false;
    }
    if (!cursor_seen && !marker_seen) {
        return true;
    }
    if (!cursor_seen || !marker_seen) {
        error = "WAL replica cursor and marker state are not paired";
        return false;
    }

    if (marker_source_id != cursor.source_id) {
        error = "multiple WAL replica marker sources are forbidden";
        return false;
    }
    if (marker_source_epoch != cursor.source_epoch) {
        error = "multiple WAL replica source epochs are forbidden";
        return false;
    }
    if (marker_max_lsn > cursor.lsn) {
        error = "WAL replica marker is ahead of the persisted cursor";
        return false;
    }
    if (marker_max_lsn != cursor.lsn) {
        error = "WAL replica cursor has no matching identity marker";
        return false;
    }

    state.source_id = cursor.source_id;
    state.source_epoch = cursor.source_epoch;
    state.current_lsn = cursor.lsn;
    state.has_progress = true;
    return true;
}

bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    std::function<void()> after_duplicate_check) {
    std::string validation_error;
    if (source_id.empty() || source_epoch == 0 ||
        !validateWalReplicaApplyEntry(entry, validation_error) ||
        !entry.data.contains("representation") ||
        entry.data["representation"] != "raw-kv-v1") {
        return false;
    }

    const std::string marker_key =
        walReplicaMarkerKey(source_id, entry.lsn);
    const std::vector<uint8_t> marker_value =
        encodeMarkerRecord(entry, source_id, source_epoch);
    const std::vector<uint8_t> cursor_value =
        encodeCursorRecord(entry, source_id, source_epoch);

    const auto cursor_before = db.get(kWalReplicaCursorKey);
    if (!cursor_before) {
        return false;
    }
    const auto marker_before = db.get(marker_key);
    if (!marker_before) {
        return false;
    }
    const auto before =
        evaluateReplicaState(
            cursor_before.value(), marker_before.value(),
            marker_value, entry, source_id, source_epoch);
    if (before == ReplicaStateDisposition::ExactDuplicate) {
        return true;
    }
    if (before == ReplicaStateDisposition::Reject) {
        return false;
    }

    if (after_duplicate_check) {
        after_duplicate_check();
    }

    auto transaction = db.beginDurableTransaction();
    if (!transaction || !transaction->isActive()) {
        return false;
    }
    if (!transaction->getForUpdate(std::string(kWalReplicaCursorKey)) ||
        !transaction->getForUpdate(marker_key)) {
        transaction->rollback();
        return false;
    }
    const auto cursor_locked =
        transaction->getChecked(
            kWalReplicaCursorKey, kMaxReplicaStateRecordBytes);
    const auto marker_locked =
        transaction->getChecked(marker_key, kMaxReplicaStateRecordBytes);
    if (!cursor_locked || !marker_locked) {
        transaction->rollback();
        return false;
    }
    const auto locked =
        evaluateReplicaState(
            cursor_locked.value(), marker_locked.value(),
            marker_value, entry, source_id, source_epoch);
    if (locked == ReplicaStateDisposition::ExactDuplicate) {
        transaction->rollback();
        return true;
    }
    if (locked == ReplicaStateDisposition::Reject) {
        transaction->rollback();
        return false;
    }

    const std::string user_key =
        entry.data["key"].get<std::string>();
    if (entry.type == WALEntryType::DELETE) {
        if (!transaction->del(user_key)) {
            transaction->rollback();
            return false;
        }
    } else {
        const std::string value = entry.data["value"].dump();
        if (!transaction->put(
                user_key,
                std::vector<uint8_t>(value.begin(), value.end()))) {
            transaction->rollback();
            return false;
        }
    }

    if (!transaction->put(
            marker_key,
            marker_value)) {
        transaction->rollback();
        return false;
    }
    if (!transaction->put(
            kWalReplicaCursorKey,
            cursor_value)) {
        transaction->rollback();
        return false;
    }
    if (!transaction->commit()) {
        transaction->rollback();
        return false;
    }
    return true;
}

bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    SecondaryIndexManager& secondary_index,
    std::function<void()> after_duplicate_check) {
    std::string validation_error;
    if (source_id.empty() || source_epoch == 0 ||
        !validateWalReplicaApplyEntry(entry, validation_error) ||
        entry.data["representation"] != "entity-v1" ||
        !secondary_index.isBoundTo(db) ||
        !entry.data["collection"].is_string() ||
        entry.data["collection"].get<std::string>().empty() ||
        !entry.data["primary_key"].is_string() ||
        entry.data["primary_key"].get<std::string>().empty()) {
        return false;
    }

    const std::string collection =
        entry.data["collection"].get<std::string>();
    const std::string primary_key =
        entry.data["primary_key"].get<std::string>();
    const std::string entity_version_key =
        storage::makeEntityOCCVersionKey(collection, primary_key);
    const uint64_t entity_version =
        entry.data["entity_version"].get<uint64_t>();
    const std::string marker_key =
        walReplicaMarkerKey(source_id, entry.lsn);
    const std::vector<uint8_t> marker_value =
        encodeMarkerRecord(entry, source_id, source_epoch);
    const std::vector<uint8_t> cursor_value =
        encodeCursorRecord(entry, source_id, source_epoch);
    const auto cursor_before = db.get(kWalReplicaCursorKey);
    const auto marker_before = db.get(marker_key);
    if (!cursor_before || !marker_before) {
        return false;
    }
    const auto before = evaluateReplicaState(
        cursor_before.value(), marker_before.value(),
        marker_value, entry, source_id, source_epoch);
    if (before == ReplicaStateDisposition::ExactDuplicate) {
        return true;
    }
    if (before == ReplicaStateDisposition::Reject) {
        return false;
    }

    themis::BaseEntity entity(primary_key);
    try {
        if (entry.type != WALEntryType::DELETE) {
            entity = BaseEntity::fromJson(
                primary_key, entry.data["entity"].dump());
        }
    } catch (const std::exception&) {
        return false;
    }

    if (after_duplicate_check) {
        after_duplicate_check();
    }
    auto transaction = db.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(std::string(kWalReplicaCursorKey)) ||
        !transaction->getForUpdate(marker_key) ||
        !transaction->getForUpdate(entity_version_key)) {
        if (transaction) {
            transaction->rollback();
        }
        return false;
    }
    const auto cursor_locked =
        transaction->getChecked(
            kWalReplicaCursorKey, kMaxReplicaStateRecordBytes);
    const auto marker_locked =
        transaction->getChecked(marker_key, kMaxReplicaStateRecordBytes);
    if (!cursor_locked || !marker_locked) {
        transaction->rollback();
        return false;
    }
    const auto locked = evaluateReplicaState(
        cursor_locked.value(), marker_locked.value(),
        marker_value, entry, source_id, source_epoch);
    if (locked == ReplicaStateDisposition::ExactDuplicate) {
        transaction->rollback();
        return true;
    }
    if (locked == ReplicaStateDisposition::Reject) {
        transaction->rollback();
        return false;
    }

    if (!stageReplicaCDCOutbox(
            db, *transaction, entry, source_id, source_epoch)) {
        transaction->rollback();
        return false;
    }
    const auto mutation = entry.type == WALEntryType::DELETE
        ? secondary_index.erase(collection, primary_key, *transaction)
        : secondary_index.put(collection, entity, *transaction);
    const bool version_mutation =
        entity_version == 0
            ? transaction->del(entity_version_key)
            : transaction->put(
                  entity_version_key,
                  storage::encodeEntityOCCVersion(entity_version));
    if (!mutation.ok ||
        !version_mutation ||
        !transaction->put(marker_key, marker_value) ||
        !transaction->put(kWalReplicaCursorKey, cursor_value) ||
        !transaction->commit()) {
        transaction->rollback();
        return false;
    }
    return true;
}

bool applyReplicaBatchToRocksDB(
    RocksDBWrapper& db,
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch,
    SecondaryIndexManager& secondary_index,
    std::function<void()> after_duplicate_check) {
    EntityWALBatchIdentity identity;
    std::string validation_error;
    if (source_id.empty() || source_epoch == 0 ||
        !validateEntityWALBatch(entries, identity, validation_error) ||
        !secondary_index.isBoundTo(db)) {
        return false;
    }

    struct ParsedBatchMember {
        std::string marker_key;
        std::vector<uint8_t> marker_value;
        std::string entity_version_key;
        uint64_t entity_version = 0;
        BaseEntity entity;
        bool is_duplicate = false;
    };
    std::vector<ParsedBatchMember> members;
    members.reserve(entries.size());
    bool all_duplicates = true;

    const auto cursor_before = db.get(kWalReplicaCursorKey);
    if (!cursor_before) {
        return false;
    }
    for (const auto& entry : entries) {
        ParsedBatchMember member;
        member.marker_key = walReplicaMarkerKey(source_id, entry.lsn);
        member.marker_value =
            encodeMarkerRecord(entry, source_id, source_epoch);
        member.entity_version_key =
            storage::makeEntityOCCVersionKey(
                entry.data["collection"].get<std::string>(),
                entry.data["primary_key"].get<std::string>());
        member.entity_version =
            entry.data["entity_version"].get<uint64_t>();
        if (entry.type == WALEntryType::DELETE) {
            member.entity =
                BaseEntity(entry.data["primary_key"].get<std::string>());
        } else {
            try {
                member.entity = BaseEntity::fromJson(
                    entry.data["primary_key"].get<std::string>(),
                    entry.data["entity"].dump());
            } catch (const std::exception&) {
                return false;
            }
        }
        const auto marker_before =
            db.get(member.marker_key);
        if (!marker_before) {
            return false;
        }
        const auto disposition = evaluateReplicaState(
            cursor_before.value(), marker_before.value(),
            member.marker_value, entry, source_id, source_epoch);
        if (disposition == ReplicaStateDisposition::Reject) {
            return false;
        }
        member.is_duplicate =
            disposition == ReplicaStateDisposition::ExactDuplicate;
        all_duplicates = all_duplicates && member.is_duplicate;
        members.push_back(std::move(member));
    }
    if (all_duplicates) {
        return true;
    }
    if (after_duplicate_check) {
        after_duplicate_check();
    }

    auto transaction = db.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(
            std::string(kWalReplicaCursorKey))) {
        if (transaction) {
            transaction->rollback();
        }
        return false;
    }
    for (const auto& member : members) {
        if (!transaction->getForUpdate(member.marker_key) ||
            !transaction->getForUpdate(member.entity_version_key)) {
            transaction->rollback();
            return false;
        }
    }

    const auto cursor_locked =
        transaction->getChecked(
            kWalReplicaCursorKey, kMaxReplicaStateRecordBytes);
    if (!cursor_locked) {
        transaction->rollback();
        return false;
    }
    bool has_new_member = false;
    for (size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        auto& member = members[index];
        const auto marker_locked =
            transaction->getChecked(
                member.marker_key, kMaxReplicaStateRecordBytes);
        if (!marker_locked) {
            transaction->rollback();
            return false;
        }
        const auto disposition = evaluateReplicaState(
            cursor_locked.value(), marker_locked.value(),
            member.marker_value, entry, source_id, source_epoch);
        if (disposition == ReplicaStateDisposition::Reject) {
            transaction->rollback();
            return false;
        }
        member.is_duplicate =
            disposition == ReplicaStateDisposition::ExactDuplicate;
        if (member.is_duplicate) {
            continue;
        }
        has_new_member = true;
        if (!stageReplicaCDCOutbox(
                db, *transaction, entry, source_id, source_epoch)) {
            transaction->rollback();
            return false;
        }
        const auto mutation = entry.type == WALEntryType::DELETE
            ? secondary_index.erase(
                  entry.data["collection"].get<std::string>(),
                  entry.data["primary_key"].get<std::string>(),
                  *transaction)
            : secondary_index.put(
                  entry.data["collection"].get<std::string>(),
                  member.entity,
                  *transaction);
        const bool version_mutation =
            member.entity_version == 0
                ? transaction->del(member.entity_version_key)
                : transaction->put(
                      member.entity_version_key,
                      storage::encodeEntityOCCVersion(
                          member.entity_version));
        if (!mutation.ok ||
            !version_mutation ||
            !transaction->put(
                member.marker_key, member.marker_value)) {
            transaction->rollback();
            return false;
        }
    }
    if (!has_new_member) {
        transaction->rollback();
        return true;
    }
    const auto cursor_value =
        encodeCursorRecord(entries.back(), source_id, source_epoch);
    if (!transaction->put(kWalReplicaCursorKey, cursor_value) ||
        !transaction->commit()) {
        transaction->rollback();
        return false;
    }
    return true;
}

bool applyReplicaEntryToRocksDB(
    RocksDBWrapper& db,
    const WALEntry& entry,
    std::string_view source_id,
    uint64_t source_epoch,
    GraphIndexManager& graph_index,
    std::function<void()> after_duplicate_check) {
    std::string validation_error;
    if (source_id.empty() || source_epoch == 0 ||
        !validateWalReplicaApplyEntry(entry, validation_error) ||
        entry.data.value("representation", std::string{}) != "graph-v1" ||
        !graph_index.isBoundTo(db)) {
        return false;
    }

    const std::string marker_key =
        walReplicaMarkerKey(source_id, entry.lsn);
    const std::vector<uint8_t> marker_value =
        encodeMarkerRecord(entry, source_id, source_epoch);
    const std::vector<uint8_t> cursor_value =
        encodeCursorRecord(entry, source_id, source_epoch);
    const auto cursor_before = db.get(kWalReplicaCursorKey);
    const auto marker_before = db.get(marker_key);
    if (!cursor_before || !marker_before) {
        return false;
    }
    const auto before = evaluateReplicaState(
        cursor_before.value(), marker_before.value(),
        marker_value, entry, source_id, source_epoch);
    if (before == ReplicaStateDisposition::ExactDuplicate) {
        return true;
    }
    if (before == ReplicaStateDisposition::Reject) {
        return false;
    }

    const auto object_type =
        entry.data.at("object_type").get<std::string>();
    const auto object_id =
        entry.data.at("object_id").get<std::string>();
    const auto graph_id =
        entry.data.at("graph_id").get<std::string>();
    BaseEntity graph_entity(object_id);
    if (entry.type != WALEntryType::DELETE) {
        try {
            graph_entity =
                BaseEntity::fromJson(
                    object_id, entry.data.at("entity").dump());
            if (object_type == "edge") {
                const auto stored_id =
                    graph_entity.getFieldAsString("id");
                const auto stored_graph =
                    graph_entity.getFieldAsString("_graph")
                        .value_or(std::string{});
                if (!stored_id || *stored_id != object_id ||
                    (graph_id == "default"
                         ? !stored_graph.empty()
                           && stored_graph != "default"
                         : stored_graph != graph_id) ||
                    !graph_entity.getFieldAsString("_from") ||
                    !graph_entity.getFieldAsString("_to")) {
                    return false;
                }
            }
        } catch (const std::exception&) {
            return false;
        }
    }

    if (after_duplicate_check) {
        after_duplicate_check();
    }
    auto transaction = db.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(
            std::string(kWalReplicaCursorKey)) ||
        !transaction->getForUpdate(marker_key)) {
        if (transaction) {
            transaction->rollback();
        }
        return false;
    }
    const auto cursor_locked =
        transaction->getChecked(
            kWalReplicaCursorKey, kMaxReplicaStateRecordBytes);
    const auto marker_locked =
        transaction->getChecked(
            marker_key, kMaxReplicaStateRecordBytes);
    if (!cursor_locked || !marker_locked) {
        transaction->rollback();
        return false;
    }
    const auto locked = evaluateReplicaState(
        cursor_locked.value(), marker_locked.value(),
        marker_value, entry, source_id, source_epoch);
    if (locked == ReplicaStateDisposition::ExactDuplicate) {
        transaction->rollback();
        return true;
    }
    if (locked == ReplicaStateDisposition::Reject) {
        transaction->rollback();
        return false;
    }

    std::optional<std::string> before_snapshot;
    if (!captureReplicaGraphCDCPreimage(
            graph_index, *transaction, entry, before_snapshot)) {
        transaction->rollback();
        return false;
    }
    GraphIndexManager::Status mutation;
    if (entry.type == WALEntryType::DELETE) {
        mutation = object_type == "edge"
            ? graph_index.deleteEdge(object_id, *transaction)
            : graph_index.deleteNode(object_id, *transaction);
    } else {
        mutation = object_type == "edge"
            ? graph_index.addEdge(graph_entity, *transaction)
            : graph_index.putNode(graph_entity, *transaction);
    }
    if (!mutation.ok ||
        !stageReplicaGraphCDCOutbox(
            db, *transaction, graph_index, entry, before_snapshot,
            source_id, source_epoch) ||
        !transaction->put(marker_key, marker_value) ||
        !transaction->put(kWalReplicaCursorKey, cursor_value) ||
        !transaction->commit()) {
        transaction->rollback();
        return false;
    }
    return true;
}

bool applyReplicaBatchToRocksDB(
    RocksDBWrapper& db,
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch,
    GraphIndexManager& graph_index,
    std::function<void()> after_duplicate_check) {
    GraphWALBatchIdentity identity;
    std::string validation_error;
    if (source_id.empty() || source_epoch == 0 ||
        !validateGraphWALBatch(
            entries, identity, validation_error) ||
        !graph_index.isBoundTo(db)) {
        return false;
    }

    struct Member {
        std::string marker_key;
        std::vector<uint8_t> marker_value;
        BaseEntity entity;
        std::string object_type;
        std::string object_id;
        bool duplicate = false;
    };
    std::vector<Member> members;
    members.reserve(entries.size());
    bool all_duplicates = true;
    const auto cursor_before = db.get(kWalReplicaCursorKey);
    if (!cursor_before) {
        return false;
    }
    for (const auto& entry : entries) {
        Member member;
        member.marker_key =
            walReplicaMarkerKey(source_id, entry.lsn);
        member.marker_value =
            encodeMarkerRecord(entry, source_id, source_epoch);
        member.object_type =
            entry.data.at("object_type").get<std::string>();
        member.object_id =
            entry.data.at("object_id").get<std::string>();
        if (entry.type != WALEntryType::DELETE) {
            try {
                member.entity =
                    BaseEntity::fromJson(
                        member.object_id,
                        entry.data.at("entity").dump());
                if (member.object_type == "edge") {
                    const auto stored_id =
                        member.entity.getFieldAsString("id");
                    const auto graph_id =
                        entry.data.at("graph_id").get<std::string>();
                    const auto stored_graph =
                        member.entity.getFieldAsString("_graph")
                            .value_or(std::string{});
                    if (!stored_id || *stored_id != member.object_id ||
                        (graph_id == "default"
                             ? !stored_graph.empty() &&
                               stored_graph != "default"
                             : stored_graph != graph_id)) {
                        return false;
                    }
                }
            } catch (const std::exception&) {
                return false;
            }
        } else {
            member.entity = BaseEntity(member.object_id);
        }
        const auto marker_before = db.get(member.marker_key);
        if (!marker_before) {
            return false;
        }
        const auto disposition = evaluateReplicaState(
            cursor_before.value(), marker_before.value(),
            member.marker_value, entry, source_id, source_epoch);
        if (disposition == ReplicaStateDisposition::Reject) {
            return false;
        }
        member.duplicate =
            disposition == ReplicaStateDisposition::ExactDuplicate;
        all_duplicates = all_duplicates && member.duplicate;
        members.push_back(std::move(member));
    }
    if (all_duplicates) {
        return true;
    }
    if (after_duplicate_check) {
        after_duplicate_check();
    }

    auto transaction = db.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(
            std::string(kWalReplicaCursorKey))) {
        if (transaction) {
            transaction->rollback();
        }
        return false;
    }
    for (const auto& member : members) {
        if (!transaction->getForUpdate(member.marker_key)) {
            transaction->rollback();
            return false;
        }
    }
    const auto cursor_locked =
        transaction->getChecked(
            kWalReplicaCursorKey, kMaxReplicaStateRecordBytes);
    if (!cursor_locked) {
        transaction->rollback();
        return false;
    }
    bool has_new_member = false;
    for (size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        auto& member = members[index];
        const auto marker_locked =
            transaction->getChecked(
                member.marker_key, kMaxReplicaStateRecordBytes);
        if (!marker_locked) {
            transaction->rollback();
            return false;
        }
        const auto disposition = evaluateReplicaState(
            cursor_locked.value(), marker_locked.value(),
            member.marker_value, entry, source_id, source_epoch);
        if (disposition == ReplicaStateDisposition::Reject) {
            transaction->rollback();
            return false;
        }
        member.duplicate =
            disposition == ReplicaStateDisposition::ExactDuplicate;
        if (member.duplicate) {
            continue;
        }
        std::optional<std::string> before_snapshot;
        if (!captureReplicaGraphCDCPreimage(
                graph_index, *transaction, entry, before_snapshot)) {
            transaction->rollback();
            return false;
        }
        GraphIndexManager::Status mutation;
        if (entry.type == WALEntryType::DELETE) {
            mutation = member.object_type == "edge"
                ? graph_index.deleteEdge(member.object_id, *transaction)
                : graph_index.deleteNode(member.object_id, *transaction);
        } else {
            mutation = member.object_type == "edge"
                ? graph_index.addEdge(member.entity, *transaction)
                : graph_index.putNode(member.entity, *transaction);
        }
        if (!mutation.ok ||
            !stageReplicaGraphCDCOutbox(
                db, *transaction, graph_index, entry, before_snapshot,
                source_id, source_epoch) ||
            !transaction->put(
                member.marker_key, member.marker_value)) {
            transaction->rollback();
            return false;
        }
        has_new_member = true;
    }
    if (!has_new_member) {
        transaction->rollback();
        return true;
    }
    const auto cursor_value =
        encodeCursorRecord(entries.back(), source_id, source_epoch);
    if (!transaction->put(kWalReplicaCursorKey, cursor_value) ||
        !transaction->commit()) {
        transaction->rollback();
        return false;
    }
    return true;
}

WALApplier::WALApplier(const WALApplierConfig& config)
    : config_(config), current_lsn_(0, 0) {
}

WALApplier::~WALApplier() {
}

/**
 * @brief Set Apply Handler.
 * @param[in] handler Input parameter.
 * @details Calls: lock().
 */
void WALApplier::setApplyHandler(ApplyHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    apply_handler_ = handler;
}

void WALApplier::setSourceAwareApplyHandler(
    SourceAwareApplyHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_aware_apply_handler_ = std::move(handler);
}

void WALApplier::setSourceAwareBatchApplyHandler(
    SourceAwareBatchApplyHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_aware_batch_apply_handler_ = std::move(handler);
}

/**
 * @brief Apply Batch.
 * @param[in] entries Input parameter.
 * @return Return value.
 * @details Calls: lock(), empty(), push_back(), max(), std::to_string(), toString(), stats_lock(), validateLSN().
 */
ApplyResult WALApplier::applyBatch(const std::vector<WALEntry>& entries) {
    return applyBatchInternal(entries, false, {}, 0);
}

ApplyResult WALApplier::applyBatch(
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch) {
    return applyBatchInternal(
        entries, true, source_id, source_epoch);
}

ApplyResult WALApplier::applyBatchInternal(
    const std::vector<WALEntry>& entries,
    bool source_aware,
    std::string_view source_id,
    uint64_t source_epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    ApplyResult result;

    if (source_aware) {
        if (source_id.empty()) {
            result.errors.push_back("Non-empty source identity is required");
            return result;
        }
        if (source_epoch == 0) {
            result.errors.push_back(
                "Source membership identity and epoch must be configured");
            return result;
        }
        if ((!config_.expected_source_id.empty() &&
             config_.expected_source_id != source_id) ||
            (config_.expected_source_epoch != 0 &&
             config_.expected_source_epoch != source_epoch)) {
            result.errors.push_back(
                "Source membership epoch is not the configured authority");
            return result;
        }
        if (has_progress_ && source_id_.empty()) {
            result.errors.push_back(
                "Cannot bind source identity to source-less replica progress");
            return result;
        }
        if (!source_id_.empty() && source_id_ != source_id) {
            result.errors.push_back(
                "Source identity changed from " + source_id_ +
                " to " + std::string(source_id));
            return result;
        }
        if (source_epoch_ != 0 && source_epoch_ != source_epoch) {
            result.errors.push_back(
                "Source epoch changed from " +
                std::to_string(source_epoch_) + " to " +
                std::to_string(source_epoch));
            return result;
        }
        if (!source_aware_apply_handler_ &&
            !source_aware_batch_apply_handler_) {
            result.errors.push_back("No source-aware apply handler set");
            return result;
        }
        for (size_t index = 0; index < entries.size(); ++index) {
            std::string validation_error;
            if (!validateWalReplicaApplyEntry(
                    entries[index], validation_error)) {
                result.errors.push_back(
                    "Invalid WAL entry at index " +
                    std::to_string(index) + ": " + validation_error);
                return result;
            }
        }
    }
    
    // W2-S03: Fail-closed on empty batch
    if (entries.empty()) {
        result.errors.push_back("Empty batch provided to applyBatch");
        return result;
    }
    
    if ((!source_aware && !apply_handler_) ||
        (source_aware &&
         !source_aware_apply_handler_ &&
         !source_aware_batch_apply_handler_)) {
        result.errors.push_back("No apply handler set");
        return result;
    }

    if (source_aware && source_aware_batch_apply_handler_) {
        bool has_batched_graph = false;
        bool all_entries_are_batched_graph = true;
        for (const auto& entry : entries) {
            GraphWALBatchIdentity identity;
            std::string identity_error;
            if (!parseGraphWALBatchIdentity(
                    entry, identity, identity_error)) {
                result.errors.push_back(identity_error);
                return result;
            }
            has_batched_graph =
                has_batched_graph || identity.present;
            all_entries_are_batched_graph =
                all_entries_are_batched_graph &&
                identity.present;
        }
        if (has_batched_graph &&
            all_entries_are_batched_graph) {
            GraphWALBatchIdentity identity;
            std::string batch_error;
            if (!validateGraphWALBatch(
                    entries, identity, batch_error)) {
                result.errors.push_back(batch_error);
                return result;
            }
            if (config_.strict_mode) {
                LSN working_lsn = current_lsn_;
                bool working_progress = has_progress_;
                for (const auto& entry : entries) {
                    const bool bootstrap_position =
                        !working_progress &&
                        working_lsn.segment == 0 &&
                        working_lsn.offset == 0;
                    const bool duplicate =
                        working_progress && entry.lsn <= working_lsn;
                    if (!duplicate && entry.lsn <= working_lsn &&
                        !(bootstrap_position &&
                          entry.lsn == LSN(1, 1))) {
                        result.errors.push_back(
                            "LSN stale or duplicate: current " +
                            working_lsn.toString() + " but got " +
                            entry.lsn.toString());
                        return result;
                    }
                    LSN expected_lsn = working_lsn;
                    expected_lsn.offset++;
                    if (!duplicate &&
                        !(bootstrap_position &&
                          entry.lsn == LSN(1, 1)) &&
                        !validateLSN(expected_lsn, entry.lsn)) {
                        result.errors.push_back(
                            "LSN mismatch: expected " +
                            expected_lsn.toString() + " but got " +
                            entry.lsn.toString());
                        return result;
                    }
                    if (entry.lsn >= working_lsn || !working_progress) {
                        working_lsn = entry.lsn;
                    }
                    working_progress = true;
                }
            }
            if (!applyEntryBatch(entries, source_id, source_epoch)) {
                result.errors.push_back(
                    "Failed to apply graph-v1 batch " +
                    identity.batch_id);
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.apply_failures++;
                return result;
            }
            if (source_id_.empty()) {
                source_id_ = std::string(source_id);
                source_epoch_ = source_epoch;
            }
            for (const auto& entry : entries) {
                if (entry.lsn >= current_lsn_ || !has_progress_) {
                    current_lsn_ = entry.lsn;
                }
            }
            has_progress_ = true;
            result.entries_applied = entries.size();
            result.last_applied_lsn = entries.back().lsn;
            result.success = true;
            std::lock_guard<std::mutex> stats_lock(stats_mutex_);
            stats_.total_entries_applied += entries.size();
            for (const auto& entry : entries) {
                stats_.total_bytes_applied += entry.size();
            }
            stats_.current_replica_lsn = current_lsn_;
            return result;
        }
        if (has_batched_graph) {
            result.errors.push_back(
                "graph-v1 batch identity must cover the complete request");
            return result;
        }

        bool has_batched_entity = false;
        bool all_entries_are_batched_entity = true;
        for (const auto& entry : entries) {
            EntityWALBatchIdentity identity;
            std::string identity_error;
            if (!parseEntityWALBatchIdentity(
                    entry, identity, identity_error)) {
                result.errors.push_back(identity_error);
                return result;
            }
            has_batched_entity =
                has_batched_entity || identity.present;
            all_entries_are_batched_entity =
                all_entries_are_batched_entity &&
                identity.present;
        }
        if (has_batched_entity &&
            all_entries_are_batched_entity) {
            EntityWALBatchIdentity identity;
            std::string batch_error;
            if (!validateEntityWALBatch(
                    entries, identity, batch_error)) {
                result.errors.push_back(batch_error);
                return result;
            }

            if (config_.strict_mode) {
                LSN working_lsn = current_lsn_;
                bool working_progress = has_progress_;
                for (size_t index = 0; index < entries.size(); ++index) {
                    const auto& entry = entries[index];
                    const bool bootstrap_position =
                        !working_progress &&
                        working_lsn.segment == 0 &&
                        working_lsn.offset == 0;
                    const bool duplicate =
                        working_progress && entry.lsn <= working_lsn;
                    if (!duplicate && entry.lsn <= working_lsn &&
                        !(bootstrap_position &&
                          entry.lsn == LSN(1, 1))) {
                        result.errors.push_back(
                            "LSN stale or duplicate: current " +
                            working_lsn.toString() + " but got " +
                            entry.lsn.toString());
                        return result;
                    }
                    LSN expected_lsn = working_lsn;
                    expected_lsn.offset++;
                    if (!duplicate &&
                        !(bootstrap_position &&
                          entry.lsn == LSN(1, 1)) &&
                        !validateLSN(expected_lsn, entry.lsn)) {
                        result.errors.push_back(
                            "LSN mismatch: expected " +
                            expected_lsn.toString() + " but got " +
                            entry.lsn.toString());
                        return result;
                    }
                    if (entry.lsn >= working_lsn || !working_progress) {
                        working_lsn = entry.lsn;
                    }
                    working_progress = true;
                }
            }

            if (!applyEntryBatch(entries, source_id, source_epoch)) {
                result.errors.push_back(
                    "Failed to apply entity-v1 batch " +
                    identity.batch_id);
                {
                    std::lock_guard<std::mutex> stats_lock(
                        stats_mutex_);
                    stats_.apply_failures++;
                }
                return result;
            }
            if (source_id_.empty()) {
                source_id_ = std::string(source_id);
                source_epoch_ = source_epoch;
            }
            for (const auto& entry : entries) {
                if (entry.lsn >= current_lsn_ || !has_progress_) {
                    current_lsn_ = entry.lsn;
                }
            }
            has_progress_ = true;
            result.entries_applied = entries.size();
            result.last_applied_lsn = entries.back().lsn;
            result.success = true;
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.total_entries_applied += entries.size();
                for (const auto& entry : entries) {
                    stats_.total_bytes_applied += entry.size();
                }
                stats_.current_replica_lsn = current_lsn_;
            }
            return result;
        }
        if (has_batched_entity) {
            result.errors.push_back(
                "entity-v1 batch identity must cover the complete request");
            return result;
        }
    }
    if (source_aware && !source_aware_apply_handler_) {
        result.errors.push_back(
            "No source-aware apply handler set for non-atomic entries");
        return result;
    }
    
    for (const auto& entry : entries) {
        // W2-S03: Fail-closed on invalid LSN bounds
        if (entry.lsn.segment == std::numeric_limits<uint64_t>::max() ||
            entry.lsn.offset == std::numeric_limits<uint64_t>::max()) {
            result.errors.push_back("Invalid LSN bounds at entry index " + std::to_string(result.entries_applied));
            return result;
        }
        
        // Validate LSN sequence if strict mode
        if (config_.strict_mode) {
            const bool bootstrap_position =
                !has_progress_ &&
                current_lsn_.segment == 0 &&
                current_lsn_.offset == 0 &&
                result.entries_applied == 0;
            const bool bootstrap_entry =
                !source_aware &&
                entry.lsn.segment == 0 &&
                entry.lsn.offset == 0;
            const bool source_aware_bootstrap =
                source_aware &&
                bootstrap_position &&
                entry.lsn == LSN(1, 1);
            const bool source_aware_duplicate =
                source_aware &&
                (has_progress_ || !bootstrap_position) &&
                entry.lsn <= current_lsn_;

            if (!bootstrap_position && !source_aware_duplicate &&
                entry.lsn <= current_lsn_) {
                std::string error = "LSN stale or duplicate: current " + current_lsn_.toString() +
                                  " but got " + entry.lsn.toString();
                result.errors.push_back(error);

                {
                    std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                    stats_.lsn_mismatches++;
                }

                return result;
            }

            LSN expected_lsn = current_lsn_;
            expected_lsn.offset++;  // Next expected

            if (!source_aware_duplicate &&
                !(bootstrap_position &&
                  (bootstrap_entry ||
                   source_aware_bootstrap ||
                   entry.lsn == expected_lsn)) &&
                !validateLSN(expected_lsn, entry.lsn)) {
                std::string error = "LSN mismatch: expected " + expected_lsn.toString() +
                                  " but got " + entry.lsn.toString();
                result.errors.push_back(error);
                
                {
                    std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                    stats_.lsn_mismatches++;
                }
                
                // In strict mode, stop on LSN mismatch
                return result;
            }
        }
        
        // Apply entry
        if (applyEntry(entry, source_aware, source_id, source_epoch)) {
            if (source_aware && source_id_.empty()) {
                source_id_ = std::string(source_id);
                source_epoch_ = source_epoch;
            }
            if (entry.lsn >= current_lsn_ || !has_progress_) {
                current_lsn_ = entry.lsn;
            }
            has_progress_ = true;
            result.entries_applied++;
            result.last_applied_lsn = entry.lsn;
            
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.total_entries_applied++;
                stats_.total_bytes_applied += entry.size();
                stats_.current_replica_lsn = current_lsn_;
            }
        } else {
            std::string error = "Failed to apply entry at LSN " + entry.lsn.toString();
            result.errors.push_back(error);
            
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.apply_failures++;
            }
            
            // Don't continue on apply failure
            return result;
        }
    }
    
    result.success = true;
    return result;
}

LSN WALApplier::getCurrentLSN() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return current_lsn_;
}

/**
 * @brief Set Current LSN.
 * @param[in] lsn Input parameter.
 * @details Calls: lock().
 */
void WALApplier::setCurrentLSN(const LSN& lsn) {
    std::lock_guard<std::mutex> lock(mutex_);
    current_lsn_ = lsn;
    has_progress_ = lsn.segment != 0 || lsn.offset != 0;
}

bool WALApplier::initializeState(
    std::string_view source_id,
    uint64_t source_epoch,
    const LSN& lsn) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (has_progress_ || !source_id_.empty() || source_epoch_ != 0) {
        return false;
    }
    if (source_id.empty()) {
        if (source_epoch != 0 ||
            lsn.segment != 0 || lsn.offset != 0) {
            return false;
        }
        current_lsn_ = lsn;
        has_progress_ = false;
    } else {
        if ((!config_.expected_source_id.empty() &&
             config_.expected_source_id != source_id) ||
            (config_.expected_source_epoch != 0 &&
             config_.expected_source_epoch != source_epoch)) {
            source_id_.clear();
            source_epoch_ = 0;
            return false;
        }
        if (lsn < LSN(1, 1) ||
            lsn.segment == std::numeric_limits<uint64_t>::max() ||
            lsn.offset == std::numeric_limits<uint64_t>::max()) {
            return false;
        }
        source_id_ = std::string(source_id);
        source_epoch_ = source_epoch;
        if (source_epoch_ == 0) {
            source_id_.clear();
            return false;
        }
        current_lsn_ = lsn;
        has_progress_ = true;
    }
    {
        std::lock_guard<std::mutex> stats_lock(stats_mutex_);
        stats_.current_replica_lsn = current_lsn_;
    }
    return true;
}

std::string WALApplier::getSourceId() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return source_id_;
}

uint64_t WALApplier::getSourceEpoch() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return source_epoch_;
}

std::string WALApplier::getExpectedSourceId() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.expected_source_id;
}

uint64_t WALApplier::getExpectedSourceEpoch() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.expected_source_epoch;
}

WALApplierStats WALApplier::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

/**
 * @brief Reset Statistics.
 * @details Calls: lock(), WALApplierStats().
 */
void WALApplier::resetStatistics() {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_ = WALApplierStats();
    stats_.current_replica_lsn = current_lsn_;
}

/**
 * @brief Apply Entry.
 * @param[in] entry Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: apply_handler_(), toString(), what(), std::this_thread::sleep_for(), std::chrono::milliseconds().
 */
bool WALApplier::applyEntry(
    const WALEntry& entry,
    bool source_aware,
    std::string_view source_id,
    uint64_t source_epoch) {
    for (size_t attempt = 0; attempt < config_.max_apply_retries; ++attempt) {
        try {
            // Call apply handler
            const bool applied =
                source_aware
                    ? source_aware_apply_handler_(
                          entry, source_id, source_epoch)
                    : apply_handler_(entry);
            if (applied) {
                return true;
            }
        } catch (const std::exception& e) {
            std::cerr << "WALApplier: Exception applying entry at LSN "
                      << entry.lsn.toString() << ": " << e.what() << std::endl;
        }

        // Wait before the next attempt (bounded exponential backoff, no-op on
        // the last iteration).
        if (attempt < config_.max_apply_retries - 1) {
            constexpr uint64_t kMaxBackoffMs = 30'000;
            const size_t shift = std::min<size_t>(attempt, 20);  // clamp for overflow safety
            const uint64_t factor = (1ull << shift);
            const uint64_t raw_delay =
                static_cast<uint64_t>(config_.retry_initial_delay_ms) * factor;
            const uint64_t sleep_ms = std::min<uint64_t>(raw_delay, kMaxBackoffMs);
            std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
        }
    }

    return false;
}

bool WALApplier::applyEntryBatch(
    const std::vector<WALEntry>& entries,
    std::string_view source_id,
    uint64_t source_epoch) {
    for (size_t attempt = 0;
         attempt < config_.max_apply_retries;
         ++attempt) {
        try {
            if (source_aware_batch_apply_handler_(
                    entries, source_id, source_epoch)) {
                return true;
            }
        } catch (const std::exception& error) {
            std::cerr << "WALApplier: Exception applying entity-v1 batch: "
                      << error.what() << std::endl;
        }
        if (attempt < config_.max_apply_retries - 1) {
            constexpr uint64_t kMaxBackoffMs = 30'000;
            const size_t shift = std::min<size_t>(attempt, 20);
            const uint64_t factor = 1ull << shift;
            const uint64_t raw_delay =
                static_cast<uint64_t>(
                    config_.retry_initial_delay_ms) * factor;
            const uint64_t sleep_ms =
                std::min<uint64_t>(raw_delay, kMaxBackoffMs);
            std::this_thread::sleep_for(
                std::chrono::milliseconds(sleep_ms));
        }
    }
    return false;
}

/**
 * @brief Validate LSN.
 * @param[in] expected Input parameter.
 * @param[in] actual Input parameter.
 * @return True when the operation succeeds.
 * @details Implements validateLSN without additional internal calls.
 */
bool WALApplier::validateLSN(const LSN& expected, const LSN& actual) {
    // Same segment: must be exact successor offset.
    if (expected.segment == actual.segment) {
        return actual.offset == expected.offset;
    }
    
    // Allow next segment if offset is 0
    if (actual.segment == expected.segment + 1 && actual.offset == 0) {
        return true;
    }
    
    return false;
}

/**
 * @brief Handle Conflict.
 * @param[in] entry Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), toString().
 */
bool WALApplier::handleConflict(const WALEntry& entry) {
    if (!config_.enable_conflict_detection) {
        return true;  // Conflicts ignored
    }
    
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_.conflicts_detected++;
    }
    
    // Conflict resolution strategy (can be extended)
    // For now, log and continue
    std::cerr << "WALApplier: Conflict detected for entry at LSN " 
              << entry.lsn.toString() << std::endl;
    
    return true;  // Continue applying
}

} // namespace themis::sharding
