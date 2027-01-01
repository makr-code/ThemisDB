/**
 * @file pitr_manager.cpp
 * @brief Transactional point-in-time reverse replay.
 */

#include "storage/pitr_manager.h"

#include "cdc/changefeed.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/history_manager.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/snapshot_manager.h"
#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <condition_variable>
#include <set>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace themis {
namespace {

#ifdef THEMIS_TEST_BUILD
std::mutex test_hook_mutex;
std::condition_variable test_hook_cv;
bool pause_before_commit = false;
bool commit_paused = false;
#endif

struct ReplayIdentity {
    uint64_t sequence = 0;
    uint64_t transaction_id = 0;
    uint64_t entity_version = 0;
    std::string collection;
    std::string table;
    std::string primary_key;
    std::string tenant_id;
    std::string operation;
    std::string relational_key;
    std::string occ_key;
    std::string legacy_entity_key;
};

struct ValidatedEvent {
    const Changefeed::ChangeEvent* event = nullptr;
    std::optional<ReplayIdentity> identity;
};

std::filesystem::path preRestoreCheckpoint(const RocksDBWrapper& db) {
    return std::filesystem::path(
        std::filesystem::path(db.getConfig().db_path).string() +
        ".pitr-pre-restore");
}

std::filesystem::path autoBackupCheckpoint(
    const RocksDBWrapper& db,
    const PITRManager::RestoreOptions& options) {
    return std::filesystem::path(
               std::filesystem::path(db.getConfig().db_path).string() +
               ".pitr-backups") /
           options.backup_tag;
}

std::filesystem::path rollbackCheckpoint(
    const RocksDBWrapper& db,
    const PITRManager::RestoreOptions& options) {
    return options.create_backup
               ? autoBackupCheckpoint(db, options)
               : preRestoreCheckpoint(db);
}

bool jsonString(const nlohmann::json& metadata,
                const char* field,
                std::string& value) {
    if (!metadata.contains(field) || !metadata.at(field).is_string()) {
        return false;
    }
    value = metadata.at(field).get<std::string>();
    return !value.empty();
}

bool jsonUnsigned(const nlohmann::json& metadata,
                  const char* field,
                  uint64_t& value) {
    if (!metadata.contains(field) ||
        !metadata.at(field).is_number_unsigned()) {
        return false;
    }
    value = metadata.at(field).get<uint64_t>();
    return value != 0;
}

Result<std::optional<ReplayIdentity>> validateEventIdentity(
    const Changefeed::ChangeEvent& event) {
    if (event.sequence == 0) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: changefeed event has sequence zero");
    }
    if (event.type ==
            Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT ||
        event.type ==
            Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK) {
        return Ok(std::optional<ReplayIdentity>{});
    }
    if (event.redacted) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: redacted event is not reversible at sequence " +
                std::to_string(event.sequence));
    }
    if (!event.metadata.is_object()) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: event metadata is not an identity object");
    }

    ReplayIdentity identity;
    identity.sequence = event.sequence;
    if (!jsonString(event.metadata, "collection", identity.collection) ||
        !jsonString(event.metadata, "pk", identity.primary_key) ||
        !jsonString(event.metadata, "cdc_operation", identity.operation) ||
        !jsonUnsigned(event.metadata, "tx_id", identity.transaction_id) ||
        !jsonUnsigned(
            event.metadata, "entity_version", identity.entity_version)) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: event identity is incomplete at sequence " +
                std::to_string(event.sequence));
    }
    if (event.metadata.contains("tenant_id")) {
        if (!event.metadata.at("tenant_id").is_string()) {
            return Err<std::optional<ReplayIdentity>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "PITR: tenant identity is malformed at sequence " +
                    std::to_string(event.sequence));
        }
        identity.tenant_id =
            event.metadata.at("tenant_id").get<std::string>();
    }
    if (event.key != identity.collection + ":" + identity.primary_key) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: changefeed key/collection/pk identity mismatch at "
            "sequence " +
                std::to_string(event.sequence));
    }
    if (identity.collection.find(':') != std::string::npos ||
        identity.primary_key.find(':') != std::string::npos) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: collection and primary-key identities must use canonical "
            "key components");
    }

    identity.table = identity.tenant_id.empty()
                         ? identity.collection
                         : "tenant:" + identity.tenant_id + ":" +
                               identity.collection;
    identity.relational_key =
        KeySchema::makeRelationalKey(identity.table, identity.primary_key);
    identity.occ_key =
        identity.tenant_id.empty()
            ? storage::makeEntityOCCVersionKey(
                  identity.collection, identity.primary_key)
            : "tenant:" + identity.tenant_id + ":" +
                  storage::makeEntityOCCVersionKey(
                      identity.collection, identity.primary_key);
    if (!identity.tenant_id.empty()) {
        identity.legacy_entity_key =
            "tenant:" + identity.tenant_id + ":entity:" +
            identity.collection + ":" + identity.primary_key;
    }

    const bool is_put =
        event.type == Changefeed::ChangeEventType::EVENT_PUT;
    const bool is_delete =
        event.type == Changefeed::ChangeEventType::EVENT_DELETE;
    if (!is_put && !is_delete) {
        return Err<std::optional<ReplayIdentity>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: unsupported changefeed event type");
    }
    if (is_put) {
        if (identity.operation == "INSERT") {
            if (event.before_snapshot) {
                return Err<std::optional<ReplayIdentity>>(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "PITR: INSERT event unexpectedly has a before-image");
            }
        } else if (identity.operation == "UPDATE") {
            if (!event.before_snapshot) {
                return Err<std::optional<ReplayIdentity>>(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "PITR: UPDATE event is missing its before-image");
            }
        } else {
            return Err<std::optional<ReplayIdentity>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "PITR: PUT event has an invalid CDC operation");
        }
        if (!event.value || !event.after_snapshot ||
            *event.value != *event.after_snapshot) {
            return Err<std::optional<ReplayIdentity>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "PITR: PUT after-image identity does not match event value");
        }
    } else {
        if (identity.operation != "DELETE" || event.value ||
            event.after_snapshot || !event.before_snapshot) {
            return Err<std::optional<ReplayIdentity>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "PITR: DELETE event requires exactly one real before-image");
        }
    }
    return Ok(std::optional<ReplayIdentity>{std::move(identity)});
}

Result<BaseEntity> decodeEntity(std::string_view primary_key,
                                std::string_view json_value,
                                std::string_view role) {
    try {
        auto entity = BaseEntity::fromJson(primary_key, json_value);
        if (!entity.isParseSuccessful() ||
            entity.getPrimaryKey() != std::string(primary_key)) {
            return Err<BaseEntity>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "PITR: invalid " + std::string(role) + " entity image");
        }
        return Ok(std::move(entity));
    } catch (const std::exception& error) {
        return Err<BaseEntity>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "PITR: cannot decode " + std::string(role) + " entity image: " +
                error.what());
    }
}

bool selected(const ReplayIdentity& identity,
              const PITRManager::RestoreOptions& options) {
    return options.tables.empty() ||
           std::find(options.tables.begin(),
                     options.tables.end(),
                     identity.collection) != options.tables.end();
}

PITRManager::Status stageReverse(
    const ValidatedEvent& validated,
    const PITRManager::RestoreOptions& options,
    RocksDBWrapper::TransactionWrapper& transaction,
    SecondaryIndexManager& secondary_index) {
    if (!validated.identity || !selected(*validated.identity, options)) {
        return PITRManager::Status::OK();
    }
    const auto& event = *validated.event;
    const auto& identity = *validated.identity;
    auto current = transaction.getChecked(
        identity.relational_key,
        std::numeric_limits<std::size_t>::max());
    if (!current) {
        return PITRManager::Status::Error(
            "PITR: cannot read current entity: " +
            current.error().message());
    }

    if (event.type == Changefeed::ChangeEventType::EVENT_PUT) {
        if (!current.value()) {
            return PITRManager::Status::Error(
                "PITR: expected after-image entity is absent at sequence " +
                std::to_string(event.sequence));
        }
        auto current_entity =
            BaseEntity::deserialize(identity.primary_key, *current.value());
        auto after = decodeEntity(
            identity.primary_key, *event.after_snapshot, "after-image");
        if (!after) {
            return PITRManager::Status::Error(after.error().message());
        }
        if (!current_entity.isParseSuccessful() ||
            nlohmann::json::parse(current_entity.toJson()) !=
                nlohmann::json::parse(after.value().toJson())) {
            return PITRManager::Status::Error(
                "PITR: live entity no longer matches changefeed "
                "after-image at sequence " +
                std::to_string(event.sequence));
        }
    } else if (current.value()) {
        return PITRManager::Status::Error(
            "PITR: DELETE event current state is unexpectedly present at "
            "sequence " +
            std::to_string(event.sequence));
    }

    if (event.type == Changefeed::ChangeEventType::EVENT_PUT &&
        identity.operation == "INSERT") {
        const auto index_status = secondary_index.erase(
            identity.table, identity.primary_key, transaction);
        if (!index_status.ok) {
            return PITRManager::Status::Error(index_status.message);
        }
        if (!identity.legacy_entity_key.empty()) {
            const auto deleted =
                transaction.delChecked(identity.legacy_entity_key);
            if (!deleted) {
                return PITRManager::Status::Error(
                    deleted.error().message());
            }
        }
        return PITRManager::Status::OK();
    }

    auto before = decodeEntity(
        identity.primary_key, *event.before_snapshot, "before-image");
    if (!before) {
        return PITRManager::Status::Error(before.error().message());
    }
    const auto serialized = before.value().serialize();
    const auto index_status = secondary_index.put(
        identity.table, before.value(), serialized, transaction);
    if (!index_status.ok) {
        return PITRManager::Status::Error(index_status.message);
    }
    if (!identity.legacy_entity_key.empty()) {
        const auto staged =
            transaction.putChecked(identity.legacy_entity_key, serialized);
        if (!staged) {
            return PITRManager::Status::Error(staged.error().message());
        }
    }
    return PITRManager::Status::OK();
}

PITRManager::Status stageHistoryCleanup(
    const ReplayIdentity& identity,
    uint64_t transaction_id,
    RocksDBWrapper::TransactionWrapper& transaction) {
    const auto prefix = HistoryManager::historyPrefix(identity.relational_key);
    std::vector<std::string> history_keys;
    const auto scan = transaction.scanPrefix(
        prefix,
        [&](std::string_view key, std::string_view value) {
            const auto record =
                HistoryManager::deserializeHistoryRecord(value);
            if (!record) {
                throw std::runtime_error(
                    "PITR: corrupt history record for " +
                    identity.relational_key);
            }
            if (record->base_key != identity.relational_key ||
                record->timestamp.value == 0) {
                throw std::runtime_error(
                    "PITR: history record identity mismatch for " +
                    identity.relational_key);
            }
            if (record->txn_id == transaction_id) {
                history_keys.emplace_back(key);
            }
            return true;
        });
    if (!scan) {
        return PITRManager::Status::Error(scan.error().message());
    }
    for (const auto& key : history_keys) {
        const auto deleted = transaction.delChecked(key);
        if (!deleted) {
            return PITRManager::Status::Error(deleted.error().message());
        }
    }
    return PITRManager::Status::OK();
}

}  // namespace

int64_t PITRManager::RestoreProgress::getCurrentTimeMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

PITRManager::PITRManager(RocksDBWrapper* db,
                         Changefeed* changefeed,
                         transaction::SnapshotManager* snapshot_mgr)
    : db_(db), changefeed_(changefeed), snapshot_mgr_(snapshot_mgr) {
    if (!db_ || !changefeed_ || !snapshot_mgr_) {
        throw std::invalid_argument(
            "PITRManager: db, changefeed and snapshot_mgr are required");
    }
}

PITRManager::Status PITRManager::restoreToSequence(
    uint64_t target_sequence,
    const RestoreOptions& options) {
    bool expected = false;
    if (!restore_owner_ ||
        !restore_owner_->compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        return Status::Error("Restore already in progress");
    }
    struct ReleaseOwner {
        std::atomic<bool>* owner;
        ~ReleaseOwner() { owner->store(false, std::memory_order_release); }
    } release{restore_owner_.get()};

    auto storage_guard = db_->acquirePITRRestoreGuard();
    auto changefeed_guard = changefeed_->acquireReplayGuard();

    progress_ = RestoreProgress{};
    progress_.phase = RestoreProgress::Phase::VALIDATING;
    progress_.start_time_ms = RestoreProgress::getCurrentTimeMs();
    uint64_t current_sequence = 0;
    try {
        current_sequence = changefeed_->getLatestSequence();
    } catch (const std::exception& error) {
        progress_.phase = RestoreProgress::Phase::FAILED;
        progress_.last_error = error.what();
        return Status::Error(progress_.last_error);
    }
    const auto validation = validate(target_sequence, current_sequence);
    if (!validation.ok) {
        progress_.phase = RestoreProgress::Phase::FAILED;
        progress_.last_error = validation.message;
        return validation;
    }

    if (options.create_backup && !options.dry_run) {
        progress_.phase = RestoreProgress::Phase::CREATING_BACKUP;
        const auto backup = createAutoBackup(options);
        if (!backup.ok) {
            progress_.phase = RestoreProgress::Phase::FAILED;
            progress_.last_error = backup.message;
            return backup;
        }
    }

    progress_.phase = RestoreProgress::Phase::REPLAYING_EVENTS;
    const auto replay =
        replayBackward(current_sequence, target_sequence, options);
    if (!replay.ok) {
        progress_.phase = RestoreProgress::Phase::FAILED;
        progress_.last_error = replay.message;
        return replay;
    }

    progress_.phase = RestoreProgress::Phase::COMPLETED;
    progress_.end_time_ms = RestoreProgress::getCurrentTimeMs();
    return Status::WithProgress(progress_);
}

PITRManager::Status PITRManager::restoreToTag(
    const std::string& tag_name,
    const RestoreOptions& options) {
    try {
        const auto snapshot = snapshot_mgr_->getTag(tag_name);
        if (!snapshot) {
            return Status::Error("Tag not found: " + tag_name);
        }
        return restoreToSequence(snapshot->sequence_number, options);
    } catch (const std::exception& error) {
        return Status::Error("Cannot resolve PITR tag: " +
                             std::string(error.what()));
    }
}

PITRManager::Status PITRManager::restoreToTimestamp(
    int64_t timestamp_ms,
    const RestoreOptions& options) {
    try {
        const auto sequence = findSequenceForTimestamp(timestamp_ms);
        if (!sequence) {
            return Status::Error(
                "No events found at or before the given timestamp");
        }
        return restoreToSequence(*sequence, options);
    } catch (const std::exception& error) {
        return Status::Error("Cannot resolve PITR timestamp: " +
                             std::string(error.what()));
    }
}

PITRManager::RestorePreview PITRManager::previewRestore(
    uint64_t target_sequence,
    const RestoreOptions& options) const {
    RestorePreview preview{};
    preview.target_sequence = target_sequence;
    preview.current_sequence = changefeed_->getLatestSequence();
    if (target_sequence >= preview.current_sequence) {
        return preview;
    }
    Changefeed::ListOptions list_options;
    list_options.from_sequence = target_sequence;
    list_options.to_sequence = preview.current_sequence;
    list_options.limit =
        static_cast<size_t>(preview.current_sequence - target_sequence);
    const auto events = changefeed_->listEvents(list_options);
    std::set<std::string> tables;
    for (const auto& event : events) {
        const auto identity = validateEventIdentity(event);
        if (!identity) {
            continue;
        }
        if (!identity.value() || !selected(*identity.value(), options)) {
            continue;
        }
        ++preview.events_to_replay;
        tables.insert(identity.value()->collection);
        if (preview.affected_keys.size() < 100) {
            preview.affected_keys.push_back(event.key);
        }
        preview.estimated_size_bytes += event.key.size();
        if (event.value) {
            preview.estimated_size_bytes += event.value->size();
        }
        if (event.before_snapshot) {
            preview.estimated_size_bytes += event.before_snapshot->size();
        }
    }
    preview.affected_tables.assign(tables.begin(), tables.end());
    preview.estimated_duration_sec =
        std::max<int64_t>(1, static_cast<int64_t>(
                                  preview.events_to_replay / 1000));
    return preview;
}

std::optional<PITRManager::RestoreProgress>
PITRManager::getProgress() const {
    if (progress_.phase == RestoreProgress::Phase::NOT_STARTED) {
        return std::nullopt;
    }
    return progress_;
}

bool PITRManager::isRestoreInProgress() const {
    return restore_owner_ &&
           restore_owner_->load(std::memory_order_acquire);
}

std::optional<uint64_t> PITRManager::getSequenceForTag(
    const std::string& tag_name) const {
    const auto snapshot = snapshot_mgr_->getTag(tag_name);
    return snapshot ? std::optional<uint64_t>{snapshot->sequence_number}
                    : std::nullopt;
}

std::optional<uint64_t> PITRManager::getSequenceForTimestamp(
    int64_t timestamp_ms) const {
    return findSequenceForTimestamp(timestamp_ms);
}

std::optional<uint64_t> PITRManager::findSequenceForTimestamp(
    int64_t timestamp_ms) const {
    const auto events = changefeed_->listEvents();
    uint64_t best = 0;
    bool found = false;
    for (const auto& event : events) {
        if (event.timestamp_ms <= timestamp_ms && event.sequence > best) {
            best = event.sequence;
            found = true;
        }
    }
    return found ? std::optional<uint64_t>{best} : std::nullopt;
}

PITRManager::Status PITRManager::replayBackward(
    uint64_t from_sequence,
    uint64_t to_sequence,
    const RestoreOptions& options) {
    if (from_sequence <= to_sequence) {
        return Status::Error(
            "Invalid replay range: from_sequence must be greater than "
            "to_sequence");
    }
    const uint64_t range = from_sequence - to_sequence;
    if (options.max_events_to_replay != 0 &&
        options.max_events_to_replay < range) {
        return Status::Error(
            "PITR replay limit would produce a partial restore; full range "
            "is required");
    }

    try {
        Changefeed::ListOptions replay_options;
        replay_options.from_sequence = to_sequence;
        replay_options.to_sequence = from_sequence;
        replay_options.limit = static_cast<size_t>(range);
        auto events = changefeed_->listEvents(replay_options);
        if (events.size() != range) {
            return Status::Error(
                "WAL replay coverage incomplete: expected " +
                std::to_string(range) + " event(s), found " +
                std::to_string(events.size()));
        }

        std::vector<ValidatedEvent> validated;
        validated.reserve(events.size());
        for (const auto& event : events) {
            const auto identity = validateEventIdentity(event);
            if (!identity) {
                return Status::Error(identity.error().message());
            }
            validated.push_back({&event, identity.value()});
        }

        std::unordered_map<
            std::string, const Changefeed::ChangeEvent*> target_versions;
        if (to_sequence > 0) {
            Changefeed::ListOptions history_options;
            history_options.from_sequence = 0;
            history_options.to_sequence = to_sequence;
            history_options.limit = static_cast<size_t>(to_sequence);
            const auto history = changefeed_->listEvents(history_options);
            if (history.size() != to_sequence) {
                return Status::Error(
                    "PITR target history is incomplete or has identity gaps");
            }
            for (const auto& event : history) {
                const auto identity = validateEventIdentity(event);
                if (!identity) {
                    return Status::Error(identity.error().message());
                }
                if (identity.value() &&
                    selected(*identity.value(), options)) {
                    target_versions[identity.value()->relational_key] = &event;
                }
            }
        }

        progress_.total_events = validated.size();
        progress_.events_processed = 0;
        if (options.dry_run) {
            for (const auto& event : validated) {
                static_cast<void>(event);
                ++progress_.events_processed;
            }
            return Status::OK();
        }

        const auto checkpoint = rollbackCheckpoint(*db_, options);
        std::error_code filesystem_error;
        if (!options.create_backup &&
            std::filesystem::exists(checkpoint, filesystem_error)) {
            return Status::Error(
                "PITR rollback checkpoint path already exists: " +
                checkpoint.string());
        }
        if (filesystem_error) {
            return Status::Error(filesystem_error.message());
        }
        if (!options.create_backup &&
            !db_->createCheckpoint(checkpoint.string())) {
            return Status::Error(
                "PITR: failed to create pre-restore rollback checkpoint");
        }
        struct CheckpointCleanup {
            std::filesystem::path path;
            bool remove = false;
            ~CheckpointCleanup() {
                if (remove) {
                    std::error_code ignored;
                    std::filesystem::remove_all(path, ignored);
                }
            }
        } checkpoint_cleanup{
            checkpoint, !options.create_backup};

        SecondaryIndexManager secondary_index(*db_);
        auto transaction = db_->beginDurableTransaction(
            RocksDBWrapper::TransactionIsolationLevel::Snapshot);
        if (!transaction || !transaction->isActive()) {
            if (!options.create_backup) {
                std::filesystem::remove_all(
                    checkpoint, filesystem_error);
            }
            return Status::Error(
                "PITR: failed to begin durable atomic transaction");
        }

        std::size_t pending_outbox = 0;
        const auto pending_scan = transaction->scanPrefix(
            "cdc_outbox_pending:",
            [&](std::string_view, std::string_view) {
                ++pending_outbox;
                return false;
            });
        if (!pending_scan) {
            return Status::Error(
                "PITR: cannot validate CDC publication state: " +
                pending_scan.error().message());
        }
        if (pending_outbox != 0) {
            return Status::Error(
                "PITR: pending transactional CDC publication blocks restore");
        }

        std::vector<ValidatedEvent> reverse(validated.rbegin(),
                                            validated.rend());
        for (const auto& item : reverse) {
            const auto status =
                stageReverse(item, options, *transaction, secondary_index);
            if (!status.ok) {
                transaction->rollback();
                if (!options.create_backup) {
                    std::filesystem::remove_all(
                        checkpoint, filesystem_error);
                }
                progress_.phase = RestoreProgress::Phase::ROLLED_BACK;
                return status;
            }
            if (item.identity && selected(*item.identity, options)) {
                const auto history_status = stageHistoryCleanup(
                    *item.identity,
                    item.identity->transaction_id,
                    *transaction);
                if (!history_status.ok) {
                    transaction->rollback();
                    if (!options.create_backup) {
                        std::filesystem::remove_all(
                            checkpoint, filesystem_error);
                    }
                    progress_.phase = RestoreProgress::Phase::ROLLED_BACK;
                    return history_status;
                }
            }
            ++progress_.events_processed;
        }

        std::set<std::string> affected_keys;
        for (const auto& item : validated) {
            if (item.identity && selected(*item.identity, options)) {
                affected_keys.insert(item.identity->relational_key);
            }
        }
        for (const auto& key : affected_keys) {
            const auto* final_event = target_versions.count(key)
                                          ? target_versions.at(key)
                                          : nullptr;
            std::optional<uint64_t> final_version;
            if (final_event) {
                auto final_identity = validateEventIdentity(*final_event);
                if (!final_identity || !final_identity.value()) {
                    transaction->rollback();
                    return Status::Error(
                        "PITR: target version identity is invalid");
                }
                final_version =
                    final_identity.value()->entity_version;
            }

            std::string occ_key;
            for (const auto& item : validated) {
                if (item.identity &&
                    item.identity->relational_key == key) {
                    occ_key = item.identity->occ_key;
                    break;
                }
            }
            if (final_version) {
                const auto staged = transaction->putChecked(
                    occ_key,
                    storage::encodeEntityOCCVersion(*final_version));
                if (!staged) {
                    transaction->rollback();
                    return Status::Error(staged.error().message());
                }
            } else {
                const auto staged = transaction->delChecked(occ_key);
                if (!staged) {
                    transaction->rollback();
                    return Status::Error(staged.error().message());
                }
            }
        }

        progress_.phase = RestoreProgress::Phase::COMMITTING;
#ifdef THEMIS_TEST_BUILD
        {
            std::unique_lock<std::mutex> lock(test_hook_mutex);
            if (pause_before_commit) {
                commit_paused = true;
                test_hook_cv.notify_all();
                test_hook_cv.wait(lock, [] { return !pause_before_commit; });
                commit_paused = false;
            }
        }
#endif
        const auto outcome = transaction->commitWithOutcome();
        if (outcome != RocksDBWrapper::CommitOutcome::Committed) {
            const bool uncertainty =
                outcome ==
                    RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed ||
                outcome ==
                    RocksDBWrapper::CommitOutcome::UnsupportedDurability;
            if (transaction->isActive()) {
                (void)transaction->rollbackWithStatus();
            }
            transaction.reset();
            if (uncertainty) {
                const auto rollback = db_->restoreFromCheckpointDetailed(
                    checkpoint.string());
                if (!rollback.ok) {
                    return Status::Error(
                        "PITR commit outcome is uncertain and rollback failed "
                        "in phase " +
                        std::to_string(static_cast<int>(rollback.phase)) +
                        ": " + rollback.message);
                }
            }
            if (!options.create_backup) {
                std::filesystem::remove_all(
                    checkpoint, filesystem_error);
            }
            progress_.phase = RestoreProgress::Phase::ROLLED_BACK;
            return Status::Error(
                "PITR durable transaction did not confirm commit");
        }

        transaction.reset();
        return Status::OK();
    } catch (const std::exception& error) {
        progress_.phase = RestoreProgress::Phase::FAILED;
        return Status::Error(
            "PITR replay failed before publication: " +
            std::string(error.what()));
    }
}

#ifdef THEMIS_TEST_BUILD
void PITRManager::TestHooks::pauseBeforeCommit() {
    std::lock_guard<std::mutex> lock(test_hook_mutex);
    pause_before_commit = true;
    commit_paused = false;
}

bool PITRManager::TestHooks::waitUntilCommitPaused(int timeout_ms) {
    std::unique_lock<std::mutex> lock(test_hook_mutex);
    return test_hook_cv.wait_for(
        lock, std::chrono::milliseconds(timeout_ms),
        [] { return commit_paused; });
}

void PITRManager::TestHooks::resumeCommit() {
    {
        std::lock_guard<std::mutex> lock(test_hook_mutex);
        pause_before_commit = false;
    }
    test_hook_cv.notify_all();
}

void PITRManager::TestHooks::clear() noexcept {
    try {
        {
            std::lock_guard<std::mutex> lock(test_hook_mutex);
            pause_before_commit = false;
            commit_paused = false;
        }
        test_hook_cv.notify_all();
    } catch (...) {
    }
}
#endif

PITRManager::Status PITRManager::createAutoBackup(
    const RestoreOptions& options) {
    if (!transaction::SnapshotManager::isValidTagName(options.backup_tag)) {
        return Status::Error("Invalid PITR backup tag");
    }
    const auto checkpoint = autoBackupCheckpoint(*db_, options);
    std::error_code error;
    if (std::filesystem::exists(checkpoint, error) || error) {
        return Status::Error(
            error ? error.message()
                  : "PITR backup tag already exists: " + options.backup_tag);
    }
    const auto parent = checkpoint.parent_path();
    std::filesystem::create_directories(parent, error);
    if (error || !db_->createCheckpoint(checkpoint.string())) {
        return Status::Error(
            "Failed to create real PITR checkpoint: " +
            (error ? error.message() : checkpoint.string()));
    }
    nlohmann::json manifest{
        {"format_version", 1},
        {"backup_tag", options.backup_tag},
        {"changefeed_sequence", changefeed_->getLatestSequence()},
        {"created_at_ms", RestoreProgress::getCurrentTimeMs()}};
    std::ofstream output(checkpoint / "THEMIS_PITR_BACKUP.json",
                         std::ios::binary | std::ios::trunc);
    output << manifest.dump(2);
    output.close();
    if (!output) {
        std::filesystem::remove_all(checkpoint, error);
        return Status::Error(
            "Failed to finalize PITR checkpoint manifest");
    }
    return Status::OK();
}

PITRManager::Status PITRManager::validate(
    uint64_t target_sequence,
    uint64_t current_sequence) const {
    if (target_sequence >= current_sequence) {
        return Status::Error(
            "Target sequence must be less than current sequence");
    }
    return Status::OK();
}

void PITRManager::updateProgress(RestoreProgress::Phase phase,
                                 const std::string& message) {
    progress_.phase = phase;
    if (!message.empty()) {
        progress_.last_error = message;
    }
}

namespace {
const PITRManager::RestoreOptions kDefaultRestoreOptions{};
}

PITRManager::Status PITRManager::restoreToSequence(
    uint64_t target_sequence) {
    return restoreToSequence(target_sequence, kDefaultRestoreOptions);
}

PITRManager::Status PITRManager::restoreToTag(
    const std::string& tag_name) {
    return restoreToTag(tag_name, kDefaultRestoreOptions);
}

PITRManager::Status PITRManager::restoreToTimestamp(int64_t timestamp_ms) {
    return restoreToTimestamp(timestamp_ms, kDefaultRestoreOptions);
}

PITRManager::RestorePreview PITRManager::previewRestore(
    uint64_t target_sequence) const {
    return previewRestore(target_sequence, kDefaultRestoreOptions);
}

}  // namespace themis
