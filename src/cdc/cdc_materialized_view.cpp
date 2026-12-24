/**
 * @file cdc_materialized_view.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC-based Materialized View Maintenance — Implementation
 *
 * Converts Changefeed::ChangeEvent records to analytics::ChangeRecord and
 * dispatches them to IncrementalViewManager for delta-based view maintenance.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "cdc/cdc_materialized_view.h"
#include "storage/rocksdb_wrapper.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef DELETE
#undef DELETE
#endif

namespace themis {
namespace cdc {

namespace {

constexpr int kMaterializedViewStateVersion = 1;
constexpr const char* kMaterializedViewStateFormat =
    "themis.cdc.materialized-view-state";
constexpr const char* kMaterializedViewStateKeyPrefix =
    "cdc_materialized_view_state:v1:";
constexpr size_t kMaxMaterializedViewStateBytes =
    256ULL * 1024 * 1024;

std::string hexEncode(std::string_view input) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string output;
    output.resize(input.size() * 2);
    for (size_t index = 0; index < input.size(); ++index) {
        const auto byte = static_cast<unsigned char>(input[index]);
        output[index * 2] = kHex[byte >> 4];
        output[index * 2 + 1] = kHex[byte & 0x0f];
    }
    return output;
}

nlohmann::json parseStrictState(
    std::string_view serialized,
    bool& duplicate) {
    std::vector<std::set<std::string>> object_keys;
    duplicate = false;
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
                         .insert(value.template get<std::string>())
                         .second) {
                    duplicate = true;
                }
            } else if (
                event == nlohmann::json::parse_event_t::object_end &&
                !object_keys.empty()) {
                object_keys.pop_back();
            }
            return true;
        };
    return nlohmann::json::parse(
        serialized.begin(), serialized.end(), callback, false);
}

bool hasExactStateFields(
    const nlohmann::json& value,
    std::initializer_list<const char*> fields) {
    if (!value.is_object() || value.size() != fields.size()) {
        return false;
    }
    return std::all_of(
        fields.begin(), fields.end(),
        [&value](const char* field) {
            return value.contains(field);
        });
}

std::string sha256Hex(std::string_view input) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(
            input.data(), input.size(), digest.data(), &digest_size,
            EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        throw std::runtime_error(
            "CDCMaterializedViewStateStore: SHA-256 computation failed");
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0');
    for (unsigned int index = 0; index < digest_size; ++index) {
        stream << std::setw(2)
               << static_cast<unsigned int>(digest[index]);
    }
    return stream.str();
}

nlohmann::json statePayload(
    std::string_view state_id,
    std::string_view tenant_id,
    const CDCMaterializedViewState& state) {
    return {
        {"format", kMaterializedViewStateFormat},
        {"version", kMaterializedViewStateVersion},
        {"state_id", std::string(state_id)},
        {"tenant_id", std::string(tenant_id)},
        {"checkpoint_sequence", state.checkpoint_sequence},
        {"view_snapshot", state.view_snapshot}};
}

}  // namespace

CDCMaterializedViewStateStore::CDCMaterializedViewStateStore(
    RocksDBWrapper& database,
    std::string state_id,
    std::string tenant_id)
    : database_(&database),
      state_id_(std::move(state_id)),
      tenant_id_(std::move(tenant_id)),
      storage_key_(
          std::string(kMaterializedViewStateKeyPrefix) +
          hexEncode(state_id_)) {
    if (state_id_.empty() || state_id_.size() > 256) {
        throw std::invalid_argument(
            "CDCMaterializedViewStateStore: state_store_id must contain 1-256 bytes");
    }
}

CDCMaterializedViewStateLoadResult
CDCMaterializedViewStateStore::load() const {
    auto transaction = database_->beginTransaction();
    if (!transaction || !transaction->isActive()) {
        return {
            CDCMaterializedViewStateLoadStatus::IO_ERROR,
            {},
            "RocksDB materialized-view state read could not start"};
    }
    auto read = transaction->getChecked(
        storage_key_, kMaxMaterializedViewStateBytes);
    if (!read) {
        return {
            CDCMaterializedViewStateLoadStatus::IO_ERROR,
            {},
            read.error().message()};
    }
    if (!*read) {
        return {
            CDCMaterializedViewStateLoadStatus::NOT_FOUND,
            {},
            {}};
    }
    const std::string serialized(
        reinterpret_cast<const char*>((*read)->data()),
        (*read)->size());
    try {
        bool duplicate = false;
        auto envelope = parseStrictState(serialized, duplicate);
        if (duplicate ||
            !hasExactStateFields(
                envelope,
                {"format", "version", "state_id", "tenant_id",
                 "checkpoint_sequence", "view_snapshot",
                 "sha256"}) ||
            !envelope["format"].is_string() ||
            envelope["format"].template get<std::string>() !=
                kMaterializedViewStateFormat ||
            !envelope["version"].is_number_integer() ||
            envelope["version"].template get<int>() !=
                kMaterializedViewStateVersion ||
            !envelope["state_id"].is_string() ||
            !envelope["tenant_id"].is_string() ||
            !envelope["checkpoint_sequence"].is_number_unsigned() ||
            !envelope["view_snapshot"].is_string() ||
            !envelope["sha256"].is_string() ||
            envelope["state_id"].template get<std::string>() != state_id_ ||
            envelope["tenant_id"].template get<std::string>() != tenant_id_) {
            return {
                CDCMaterializedViewStateLoadStatus::CORRUPT,
                {},
                "materialized-view state envelope is invalid or scoped to a different identity"};
        }
        CDCMaterializedViewState state;
        state.checkpoint_sequence =
            envelope["checkpoint_sequence"].template get<uint64_t>();
        state.view_snapshot =
            envelope["view_snapshot"].template get<std::string>();
        const auto expected_digest =
            sha256Hex(statePayload(
                state_id_, tenant_id_, state).dump());
        if (expected_digest !=
            envelope["sha256"].template get<std::string>()) {
            return {
                CDCMaterializedViewStateLoadStatus::CORRUPT,
                {},
                "materialized-view state checksum does not match"};
        }
        return {
            CDCMaterializedViewStateLoadStatus::LOADED,
            std::move(state),
            {}};
    } catch (const std::exception& error) {
        return {
            CDCMaterializedViewStateLoadStatus::CORRUPT,
            {},
            std::string(
                "materialized-view state cannot be decoded: ") +
                error.what()};
    }
}

CDCMaterializedViewStateCommitResult
CDCMaterializedViewStateStore::commit(
    const CDCMaterializedViewState& state) const {
    if (state.view_snapshot.empty() ||
        state.view_snapshot.size() >= kMaxMaterializedViewStateBytes / 2) {
        return {
            CDCMaterializedViewStateCommitStatus::INVALID_STATE,
            "materialized-view snapshot has an invalid size"};
    }
    try {
        auto envelope = statePayload(state_id_, tenant_id_, state);
        envelope["sha256"] = sha256Hex(envelope.dump());
        const auto serialized = envelope.dump();
        if (serialized.size() > kMaxMaterializedViewStateBytes) {
            return {
                CDCMaterializedViewStateCommitStatus::INVALID_STATE,
                "materialized-view state exceeds the durable value limit"};
        }
        auto transaction =
            database_->beginDurableTransaction();
        if (!transaction || !transaction->isActive()) {
            return {
                CDCMaterializedViewStateCommitStatus::STORAGE_ERROR,
                "RocksDB durable transaction could not start"};
        }
        const std::vector<uint8_t> bytes(
            serialized.begin(), serialized.end());
        if (!transaction->put(storage_key_, bytes)) {
            transaction->rollback();
            return {
                CDCMaterializedViewStateCommitStatus::STORAGE_ERROR,
                "RocksDB could not stage the materialized-view state"};
        }
        const auto outcome = transaction->commitWithOutcome();
        if (outcome == RocksDBWrapper::CommitOutcome::Committed) {
            return {
                CDCMaterializedViewStateCommitStatus::COMMITTED,
                {}};
        }
        if (outcome ==
            RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed) {
            return {
                CDCMaterializedViewStateCommitStatus::
                    DURABILITY_UNCONFIRMED,
                "RocksDB could not confirm synchronous commit durability"};
        }
        return {
            CDCMaterializedViewStateCommitStatus::STORAGE_ERROR,
            "RocksDB rejected the materialized-view state commit"};
    } catch (const std::exception& error) {
        return {
            CDCMaterializedViewStateCommitStatus::STORAGE_ERROR,
            error.what()};
    }
}

CDCMaterializedViewMaintainer::CDCMaterializedViewMaintainer(
    RocksDBWrapper& database,
    CDCMaterializedViewOptions options)
    : state_store_(
          database,
          std::move(options.state_store_id),
          options.tenant_id),
      tenant_id_(std::move(options.tenant_id)) {
    const auto restored = state_store_.load();
    if (restored.status ==
        CDCMaterializedViewStateLoadStatus::NOT_FOUND) {
        return;
    }
    if (!restored.found()) {
        throw std::runtime_error(
            "CDCMaterializedViewMaintainer: durable state load failed: " +
            restored.message);
    }
    try {
        view_manager_.restoreState(restored.state.view_snapshot);
        last_applied_sequence_.store(
            restored.state.checkpoint_sequence,
            std::memory_order_release);
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "CDCMaterializedViewMaintainer: durable aggregate state is corrupt: " +
            std::string(error.what()));
    }
}

CDCMaterializedViewMaintainer::~CDCMaterializedViewMaintainer() = default;

// ============================================================================
// View lifecycle
// ============================================================================

/**
 * @brief Create View.
 * @param[in] def Input parameter.
 * @return True when the operation succeeds.
 * @details Implements createView without additional internal calls.
 */
bool CDCMaterializedViewMaintainer::createView(const themisdb::analytics::ViewDefinition &def) {
    std::lock_guard lock(apply_mutex_);
    if (recovery_required_.load()) {
        return false;
    }
    try {
        auto snapshot = view_manager_.snapshotState();
        themisdb::analytics::IncrementalViewManager candidate;
        candidate.restoreState(snapshot);
        if (!candidate.createView(def)) {
            return false;
        }
        return persistCandidate(
                   candidate,
                   last_applied_sequence_.load(),
                   CDCApplyStatus::APPLIED,
                   0,
                   0)
            .succeeded();
    } catch (const std::exception&) {
        return false;
    }
}

/**
 * @brief Drop View.
 * @param[in] name Input parameter.
 * @return True when the operation succeeds.
 * @details Implements dropView without additional internal calls.
 */
bool CDCMaterializedViewMaintainer::dropView(const std::string &name) {
    std::lock_guard lock(apply_mutex_);
    if (recovery_required_.load()) {
        return false;
    }
    try {
        auto snapshot = view_manager_.snapshotState();
        themisdb::analytics::IncrementalViewManager candidate;
        candidate.restoreState(snapshot);
        if (!candidate.dropView(name)) {
            return false;
        }
        return persistCandidate(
                   candidate,
                   last_applied_sequence_.load(),
                   CDCApplyStatus::APPLIED,
                   0,
                   0)
            .succeeded();
    } catch (const std::exception&) {
        return false;
    }
}

bool CDCMaterializedViewMaintainer::hasView(const std::string &name) const {
    std::lock_guard lock(apply_mutex_);
    return view_manager_.hasView(name);
}

std::vector<std::string> CDCMaterializedViewMaintainer::listViews() const {
    std::lock_guard lock(apply_mutex_);
    return view_manager_.listViews();
}

std::shared_ptr<themisdb::analytics::IncrementalView>
CDCMaterializedViewMaintainer::getView(const std::string &name) const {
    std::lock_guard lock(apply_mutex_);
    return view_manager_.getView(name);
}

uint64_t CDCMaterializedViewMaintainer::totalEventsProcessed() const {
    std::lock_guard lock(apply_mutex_);
    return total_events_processed_.load();
}

uint64_t CDCMaterializedViewMaintainer::lastAppliedSequence() const {
    std::lock_guard lock(apply_mutex_);
    return last_applied_sequence_.load();
}

// ============================================================================
// Change ingestion
// ============================================================================

CDCApplyResult CDCMaterializedViewMaintainer::applyEvent(
    const Changefeed::ChangeEvent &event) {
    std::lock_guard lock(apply_mutex_);
    const auto checkpoint = last_applied_sequence_.load();
    if (recovery_required_.load()) {
        return {
            CDCApplyStatus::RECOVERY_REQUIRED,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            "discard this maintainer and recover its durable state"};
    }

    if (event.sequence == 0) {
        return {
            CDCApplyStatus::INVALID_SEQUENCE,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            "persisted CDC events must have a non-zero sequence"};
    }
    if (event.sequence == checkpoint) {
        return {
            CDCApplyStatus::DUPLICATE_EVENT,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            "CDC event duplicates the current checkpoint"};
    }
    if (event.sequence < checkpoint ||
        checkpoint == std::numeric_limits<uint64_t>::max() ||
        event.sequence != checkpoint + 1) {
        return {
            CDCApplyStatus::OUT_OF_ORDER_EVENT,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            "CDC replay requires the exact next sequence"};
    }

    auto validated = toChangeRecord(event);
    if (validated.status != CDCApplyStatus::APPLIED) {
        return {
            validated.status,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            std::move(validated.message)};
    }

    try {
        themisdb::analytics::IncrementalViewManager candidate;
        candidate.restoreState(view_manager_.snapshotState());
        if (validated.record) {
            candidate.applyChange(*validated.record);
        }
        auto result = persistCandidate(
            candidate,
            event.sequence,
            validated.record
                ? CDCApplyStatus::APPLIED
                : CDCApplyStatus::TRANSACTION_MARKER_APPLIED,
            validated.record ? 1 : 0,
            validated.record ? 0 : 1);
        if (result.succeeded() && validated.record) {
            total_events_processed_.fetch_add(1);
        }
        return result;
    } catch (const std::exception& error) {
        return {
            CDCApplyStatus::SNAPSHOT_ERROR,
            event.sequence,
            checkpoint,
            0,
            0,
            0,
            error.what()};
    }
}

CDCApplyResult CDCMaterializedViewMaintainer::applyEvents(
    const std::vector<Changefeed::ChangeEvent> &events) {
    std::lock_guard lock(apply_mutex_);
    const auto checkpoint = last_applied_sequence_.load();
    if (recovery_required_.load()) {
        return {
            CDCApplyStatus::RECOVERY_REQUIRED,
            events.empty() ? 0 : events.front().sequence,
            checkpoint,
            0,
            0,
            0,
            "discard this maintainer and recover its durable state"};
    }
    if (events.empty()) {
        return {
            CDCApplyStatus::APPLIED,
            0,
            checkpoint,
            0,
            0,
            0,
            {}};
    }

    std::vector<themisdb::analytics::ChangeRecord> records;
    records.reserve(events.size());
    uint64_t expected = checkpoint;
    size_t marker_count = 0;

    for (size_t index = 0; index < events.size(); ++index) {
        const auto& event = events[index];
        if (event.sequence == 0) {
            return {
                CDCApplyStatus::INVALID_SEQUENCE,
                event.sequence,
                checkpoint,
                index,
                0,
                0,
                "persisted CDC events must have a non-zero sequence"};
        }
        if (event.sequence == expected) {
            return {
                CDCApplyStatus::DUPLICATE_EVENT,
                event.sequence,
                checkpoint,
                index,
                0,
                0,
                "CDC batch contains a duplicate sequence"};
        }
        if (event.sequence < expected ||
            expected == std::numeric_limits<uint64_t>::max() ||
            event.sequence != expected + 1) {
            return {
                CDCApplyStatus::OUT_OF_ORDER_EVENT,
                event.sequence,
                checkpoint,
                index,
                0,
                0,
                "CDC batch is not strictly contiguous"};
        }

        auto validated = toChangeRecord(event);
        if (validated.status != CDCApplyStatus::APPLIED) {
            return {
                validated.status,
                event.sequence,
                checkpoint,
                index,
                0,
                0,
                std::move(validated.message)};
        }

        if (validated.record) {
            records.push_back(std::move(*validated.record));
        } else {
            ++marker_count;
        }
        expected = event.sequence;
    }

    const auto status =
        records.empty() && marker_count > 0
            ? CDCApplyStatus::TRANSACTION_MARKER_APPLIED
            : CDCApplyStatus::APPLIED;
    try {
        themisdb::analytics::IncrementalViewManager candidate;
        candidate.restoreState(view_manager_.snapshotState());
        if (!records.empty()) {
            candidate.applyChanges(records);
        }
        auto result = persistCandidate(
            candidate,
            expected,
            status,
            records.size(),
            marker_count);
        if (result.succeeded() && !records.empty()) {
            total_events_processed_.fetch_add(
                static_cast<uint64_t>(records.size()));
        }
        return result;
    } catch (const std::exception& error) {
        return {
            CDCApplyStatus::SNAPSHOT_ERROR,
            expected,
            checkpoint,
            0,
            0,
            0,
            error.what()};
    }
}

CDCApplyResult CDCMaterializedViewMaintainer::persistCandidate(
    const themisdb::analytics::IncrementalViewManager& candidate,
    uint64_t checkpoint_sequence,
    CDCApplyStatus success_status,
    size_t events_applied,
    size_t transaction_markers_applied) {
    std::string snapshot;
    try {
        snapshot = candidate.snapshotState();
    } catch (const std::exception& error) {
        return {
            CDCApplyStatus::SNAPSHOT_ERROR,
            checkpoint_sequence,
            last_applied_sequence_.load(),
            0,
            0,
            0,
            error.what()};
    }

    const auto commit = state_store_.commit(
        CDCMaterializedViewState{
            .checkpoint_sequence = checkpoint_sequence,
            .view_snapshot = snapshot});
    if (commit.status ==
        CDCMaterializedViewStateCommitStatus::DURABILITY_UNCONFIRMED) {
        recovery_required_.store(true);
        return {
            CDCApplyStatus::DURABILITY_UNCONFIRMED,
            checkpoint_sequence,
            last_applied_sequence_.load(),
            0,
            0,
            0,
            commit.message};
    }
    if (!commit.succeeded()) {
        return {
            CDCApplyStatus::PERSISTENCE_FAILED,
            checkpoint_sequence,
            last_applied_sequence_.load(),
            0,
            0,
            0,
            commit.message};
    }

    try {
        view_manager_.restoreState(snapshot);
    } catch (const std::exception& error) {
        recovery_required_.store(true);
        return {
            CDCApplyStatus::DURABILITY_UNCONFIRMED,
            checkpoint_sequence,
            last_applied_sequence_.load(),
            0,
            0,
            0,
            std::string(
                "durable commit succeeded but in-memory publication failed: ") +
                error.what()};
    }
    last_applied_sequence_.store(
        checkpoint_sequence, std::memory_order_release);
    return {
        success_status,
        checkpoint_sequence,
        checkpoint_sequence,
        0,
        events_applied,
        transaction_markers_applied,
        {}};
}

// ============================================================================
// Query
// ============================================================================

themisdb::analytics::ViewQueryResult
CDCMaterializedViewMaintainer::query(const std::string &view_name,
                                     const std::vector<themisdb::analytics::ViewFilter> &filters, int64_t limit,
                                     int64_t offset) const {
    std::lock_guard lock(apply_mutex_);
    return view_manager_.query(view_name, filters, limit, offset);
}

// ============================================================================
// Private helpers
// ============================================================================

std::optional<std::string> CDCMaterializedViewMaintainer::extractCollection(
    const Changefeed::ChangeEvent& event,
    std::string& error) {
    if (event.metadata.is_null()) {
        // Direct producers may omit metadata and use the key prefix.
    } else if (!event.metadata.is_object()) {
        error = "event metadata must be a JSON object";
        return std::nullopt;
    }

    std::optional<std::string> explicit_collection;
    if (event.metadata.is_object()) {
        for (const char* field : {"table", "collection"}) {
            if (!event.metadata.contains(field)) {
                continue;
            }
            if (!event.metadata[field].is_string()) {
                error = std::string("metadata.") + field + " must be a string";
                return std::nullopt;
            }
            const auto candidate =
                event.metadata[field].template get<std::string>();
            if (candidate.empty()) {
                error = std::string("metadata.") + field + " must not be empty";
                return std::nullopt;
            }
            if (explicit_collection && *explicit_collection != candidate) {
                error = "metadata table and collection disagree";
                return std::nullopt;
            }
            explicit_collection = candidate;
        }
    }

    if (event.key.empty()) {
        error = "event key must not be empty";
        return std::nullopt;
    }

    const auto separator = event.key.find(':');
    if (separator != std::string::npos) {
        if (separator == 0 || separator + 1 == event.key.size()) {
            error = "event key must have nonempty collection and primary key";
            return std::nullopt;
        }
        const auto key_collection = event.key.substr(0, separator);
        if (explicit_collection && *explicit_collection != key_collection) {
            error = "event key and metadata collection disagree";
            return std::nullopt;
        }
        return key_collection;
    }

    if (!explicit_collection) {
        error = "event key must contain a collection prefix without metadata collection";
        return std::nullopt;
    }
    return explicit_collection;
}

bool CDCMaterializedViewMaintainer::parseJsonRow(
    const std::string &json_str,
    themisdb::analytics::ChangeRecord::Row& row,
    std::string& error) {
    if (json_str.empty()) {
        error = "row image is empty";
        return false;
    }
    try {
        auto j = nlohmann::json::parse(json_str);
        if (!j.is_object()) {
            error = "row image must encode a JSON object";
            return false;
        }
        if (j.empty()) {
            error = "row image must encode a nonempty JSON object";
            return false;
        }
        for (auto it = j.begin(); it != j.end(); ++it) {
            const auto &v = it.value();
            if (v.is_null()) {
                row[it.key()] = themisdb::analytics::FieldValue{nullptr};
            } else if (v.is_boolean()) {
                row[it.key()] = themisdb::analytics::FieldValue{v.get<bool>()};
            } else if (v.is_number_unsigned()) {
                const auto unsigned_value = v.get<uint64_t>();
                if (unsigned_value >
                    static_cast<uint64_t>(
                        std::numeric_limits<int64_t>::max())) {
                    error = "row image contains an integer outside int64 range";
                    return false;
                }
                row[it.key()] = themisdb::analytics::FieldValue{
                    static_cast<int64_t>(unsigned_value)};
            } else if (v.is_number_integer()) {
                row[it.key()] = themisdb::analytics::FieldValue{v.get<int64_t>()};
            } else if (v.is_number_float()) {
                row[it.key()] = themisdb::analytics::FieldValue{v.get<double>()};
            } else if (v.is_string()) {
                row[it.key()] = themisdb::analytics::FieldValue{v.get<std::string>()};
            } else {
                row[it.key()] = themisdb::analytics::FieldValue{v.dump()};
            }
        }
    } catch (const nlohmann::json::exception &e) {
        error = e.what();
        return false;
    }
    return true;
}

bool CDCMaterializedViewMaintainer::isTransactionMarker(
    Changefeed::ChangeEventType type) noexcept {
    return type == Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT ||
           type == Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK;
}

CDCMaterializedViewMaintainer::ValidatedEvent
CDCMaterializedViewMaintainer::toChangeRecord(
    const Changefeed::ChangeEvent &event) const {
    switch (event.type) {
        case Changefeed::ChangeEventType::EVENT_PUT:
        case Changefeed::ChangeEventType::EVENT_DELETE:
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT:
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK:
            break;
        default:
            return {
                CDCApplyStatus::INVALID_EVENT_TYPE,
                std::nullopt,
                "unsupported Changefeed event type"};
    }

    if (!event.metadata.is_null() && !event.metadata.is_object()) {
        return {
            CDCApplyStatus::INVALID_METADATA,
            std::nullopt,
            "event metadata must be a JSON object"};
    }
    if (!tenant_id_.empty()) {
        std::optional<std::string> event_tenant;
        if (event.metadata.is_object()) {
            for (const char* field : {"tenant", "tenant_id"}) {
                if (!event.metadata.contains(field)) {
                    continue;
                }
                if (!event.metadata[field].is_string()) {
                    return {
                        CDCApplyStatus::INVALID_METADATA,
                        std::nullopt,
                        std::string("metadata.") + field + " must be a string"};
                }
                const auto value =
                    event.metadata[field].template get<std::string>();
                if (event_tenant && *event_tenant != value) {
                    return {
                        CDCApplyStatus::INVALID_METADATA,
                        std::nullopt,
                        "metadata tenant fields disagree"};
                }
                event_tenant = value;
            }
        }
        if (!event_tenant || *event_tenant != tenant_id_) {
            return {
                CDCApplyStatus::TENANT_MISMATCH,
                std::nullopt,
                "event does not match the configured tenant scope"};
        }
    }

    if (isTransactionMarker(event.type)) {
        if (event.value || event.before_snapshot || event.after_snapshot) {
            return {
                CDCApplyStatus::INVALID_TRANSACTION_MARKER,
                std::nullopt,
                "transaction markers must not contain row images"};
        }
        return {CDCApplyStatus::APPLIED, std::nullopt, {}};
    }
    if (event.redacted) {
        return {
            CDCApplyStatus::REDACTED_EVENT,
            std::nullopt,
            "redacted rows cannot be used to maintain aggregate state"};
    }

    std::string error;
    auto collection = extractCollection(event, error);
    if (!collection) {
        return {
            CDCApplyStatus::INVALID_COLLECTION,
            std::nullopt,
            std::move(error)};
    }

    themisdb::analytics::ChangeRecord rec;
    rec.collection = std::move(*collection);
    rec.change_time = std::chrono::system_clock::time_point{
        std::chrono::milliseconds{event.timestamp_ms}};

    const bool is_outbox =
        event.metadata.is_object() &&
        event.metadata.contains("_cdc_outbox_sequence");
    std::optional<std::string> outbox_operation;
    if (is_outbox) {
        if (!event.metadata.contains("cdc_operation") ||
            !event.metadata["cdc_operation"].is_string()) {
            return {
                CDCApplyStatus::MISSING_OUTBOX_OPERATION,
                std::nullopt,
                "outbox events require metadata.cdc_operation"};
        }
        outbox_operation =
            event.metadata["cdc_operation"].template get<std::string>();
        const bool valid_insert =
            *outbox_operation == "INSERT" &&
            event.type == Changefeed::ChangeEventType::EVENT_PUT;
        const bool valid_update =
            *outbox_operation == "UPDATE" &&
            event.type == Changefeed::ChangeEventType::EVENT_PUT;
        const bool valid_delete =
            *outbox_operation == "DELETE" &&
            event.type == Changefeed::ChangeEventType::EVENT_DELETE;
        if (!valid_insert && !valid_update && !valid_delete) {
            return {
                CDCApplyStatus::INVALID_METADATA,
                std::nullopt,
                "metadata.cdc_operation conflicts with the event type"};
        }
    }

    if (event.type == Changefeed::ChangeEventType::EVENT_DELETE) {
        if (!event.before_snapshot) {
            return {
                CDCApplyStatus::MISSING_BEFORE_IMAGE,
                std::nullopt,
                "DELETE requires before_snapshot"};
        }
        rec.type = themisdb::analytics::ChangeType::DELETE;
        if (!parseJsonRow(
                *event.before_snapshot, rec.before_row, error)) {
            return {
                CDCApplyStatus::INVALID_BEFORE_IMAGE,
                std::nullopt,
                std::move(error)};
        }
        return {CDCApplyStatus::APPLIED, std::move(rec), {}};
    }

    if (!event.after_snapshot && !event.value) {
        return {
            CDCApplyStatus::MISSING_AFTER_IMAGE,
            std::nullopt,
            "PUT requires after_snapshot or value"};
    }
    if (event.after_snapshot && event.value &&
        *event.after_snapshot != *event.value) {
        return {
            CDCApplyStatus::INCONSISTENT_IMAGES,
            std::nullopt,
            "after_snapshot and value disagree"};
    }
    const auto& after_image =
        event.after_snapshot ? *event.after_snapshot : *event.value;
    if (!parseJsonRow(after_image, rec.after_row, error)) {
        return {
            CDCApplyStatus::INVALID_AFTER_IMAGE,
            std::nullopt,
            std::move(error)};
    }

    const bool is_update =
        outbox_operation
            ? *outbox_operation == "UPDATE"
            : event.before_snapshot.has_value();
    if (is_update) {
        if (!event.before_snapshot) {
            return {
                CDCApplyStatus::MISSING_BEFORE_IMAGE,
                std::nullopt,
                "outbox UPDATE requires before_snapshot"};
        }
        rec.type = themisdb::analytics::ChangeType::UPDATE;
        if (!parseJsonRow(
                *event.before_snapshot, rec.before_row, error)) {
            return {
                CDCApplyStatus::INVALID_BEFORE_IMAGE,
                std::nullopt,
                std::move(error)};
        }
    } else {
        if (outbox_operation && event.before_snapshot) {
            return {
                CDCApplyStatus::INVALID_METADATA,
                std::nullopt,
                "outbox INSERT must not contain before_snapshot"};
        }
        rec.type = themisdb::analytics::ChangeType::INSERT;
    }

    return {CDCApplyStatus::APPLIED, std::move(rec), {}};
}

} // namespace cdc
} // namespace themis
