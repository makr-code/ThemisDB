#include "index/secondary_index.h"
#include "index/secondary_index_metadata_cache.h"
#include "metadata/schema_manager.h"
#include "sharding/raft_db_state_machine.h"
#include "sharding/raft_log.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using themisdb::sharding::LogEntry;
using themisdb::sharding::RaftDbStateMachine;
using themisdb::sharding::RaftLog;
using themisdb::sharding::RaftShardManager;

class RaftDbStateMachineTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        database_directory_ = std::filesystem::temp_directory_path() /
            ("themis_raft_db_state_machine_" + std::to_string(nonce));
        std::filesystem::create_directories(database_directory_);
        ASSERT_TRUE(openDatabase());
    }

    void TearDown() override {
        machine_.reset();
        secondary_index_.reset();
        if (storage_) {
            storage_->close();
            storage_.reset();
        }
        std::error_code error;
        std::filesystem::remove_all(database_directory_, error);
    }

    bool openDatabase() {
        themis::RocksDBWrapper::Config config;
        config.db_path = (database_directory_ / "db").string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        if (!storage_->open()) {
            return false;
        }
        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        machine_ = std::make_shared<RaftDbStateMachine>(
            storage_, secondary_index_,
            RaftDbStateMachine::Config{"group-a", "generation-a"});
        return true;
    }

    std::string entityKey(std::string_view table, std::string_view pk) const {
        return themis::KeySchema::makeRelationalKey(table, pk);
    }

    std::vector<std::pair<std::string, std::string>> contents(
        themis::RocksDBWrapper& db) {
        std::vector<std::pair<std::string, std::string>> result;
        auto iterator_result = db.newSafeIterator();
        EXPECT_TRUE(iterator_result.has_value());
        if (!iterator_result) {
            return result;
        }
        auto iterator = std::move(iterator_result.value());
        for (iterator.SeekToFirst(); iterator.Valid(); iterator.Next()) {
            result.emplace_back(iterator.key(), iterator.value());
        }
        EXPECT_TRUE(iterator.statusMessage().empty()) << iterator.statusMessage();
        return result;
    }

    std::filesystem::path database_directory_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<RaftDbStateMachine> machine_;
};

TEST_F(RaftDbStateMachineTest, ConstructorRejectsForeignIndexBeforeDatabaseOperations) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    auto other = std::make_shared<themis::RocksDBWrapper>(config);
    auto other_index = std::make_shared<themis::SecondaryIndexManager>(*other);

    // Neither wrapper needs to be open for identity validation.
    config.db_path = (database_directory_ / "closed").string();
    auto closed = std::make_shared<themis::RocksDBWrapper>(config);
    EXPECT_THROW((void)RaftDbStateMachine(
        closed, other_index, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_NO_THROW((void)RaftDbStateMachine(
        other, other_index, {"group-a", "generation-a"}));
    EXPECT_FALSE(closed->isOpen());
    EXPECT_FALSE(other->isOpen());
    ASSERT_TRUE(other->open());
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index->createIndex("accounts", "email", true).ok);
    const auto first_before = contents(*storage_);
    const auto other_before = contents(*other);
    EXPECT_THROW((void)RaftDbStateMachine(
        storage_, other_index, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine(
        other, secondary_index_, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_EQ(contents(*storage_), first_before);
    EXPECT_EQ(contents(*other), other_before);
    EXPECT_NO_THROW((void)RaftDbStateMachine(
        other, other_index, {"group-a", "generation-a"}));
}

TEST_F(RaftDbStateMachineTest, ForeignIndexHandlesCannotStageMutations) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index.createIndex("accounts", "email", true).ok);

    const themis::BaseEntity::FieldMap original_fields{{"email", std::string("old@test")}};
    const themis::BaseEntity::FieldMap replacement_fields{{"email", std::string("new@test")}};
    const auto original = themis::BaseEntity::fromFields("existing", original_fields);
    const auto replacement = themis::BaseEntity::fromFields("existing", replacement_fields);
    ASSERT_TRUE(secondary_index_->put("accounts", original).ok);
    ASSERT_TRUE(other_index.put("accounts", original).ok);

    for (const bool owner_is_other : {false, true}) {
        SCOPED_TRACE(owner_is_other);
        auto& owner = owner_is_other ? other : *storage_;
        auto& owner_index = owner_is_other ? other_index : *secondary_index_;
        auto& foreign_index = owner_is_other ? *secondary_index_ : other_index;
        for (const bool transactional : {false, true}) {
            SCOPED_TRACE(transactional);
            const auto first_before = contents(*storage_);
            const auto other_before = contents(other);
            for (const bool erase : {false, true}) {
                SCOPED_TRACE(erase);
                auto check_foreign = [&](auto& handle) {
                    const auto status = erase
                        ? foreign_index.erase("accounts", "existing", handle)
                        : foreign_index.put("accounts", replacement, handle);
                    EXPECT_FALSE(status.ok);
                    EXPECT_FALSE(status.message.empty());
                    EXPECT_TRUE(handle.commit());
                };
                if (transactional) {
                    auto handle = owner.beginTransaction();
                    ASSERT_NE(handle, nullptr);
                    ASSERT_TRUE(handle->isActive());
                    check_foreign(*handle);
                } else {
                    auto handle = owner.createWriteBatch();
                    ASSERT_NE(handle, nullptr);
                    check_foreign(*handle);
                }
                EXPECT_EQ(contents(*storage_), first_before);
                EXPECT_EQ(contents(other), other_before);
            }

            const auto valid = themis::BaseEntity::fromFields("valid", replacement_fields);
            if (transactional) {
                auto handle = owner.beginTransaction();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.put("accounts", valid, *handle).ok);
                ASSERT_TRUE(handle->commit());
                handle = owner.beginTransaction();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.erase("accounts", "valid", *handle).ok);
                ASSERT_TRUE(handle->commit());
            } else {
                auto handle = owner.createWriteBatch();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.put("accounts", valid, *handle).ok);
                ASSERT_TRUE(handle->commit());
                handle = owner.createWriteBatch();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.erase("accounts", "valid", *handle).ok);
                ASSERT_TRUE(handle->commit());
            }
            EXPECT_EQ(contents(*storage_), first_before);
            EXPECT_EQ(contents(other), other_before);
        }
    }
}

TEST_F(RaftDbStateMachineTest, ForeignRejectionPreservesPreviouslyStagedWrites) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    const themis::BaseEntity::FieldMap fields{{"email", std::string("new@test")}};
    const auto entity = themis::BaseEntity::fromFields("new", fields);
    const std::vector<uint8_t> marker{'o', 'k'};
    for (const bool transactional : {false, true}) {
        const auto key = transactional ? "existing-transaction-write" : "existing-batch-write";
        if (transactional) {
            auto handle = other.beginTransaction();
            ASSERT_NE(handle, nullptr);
            ASSERT_TRUE(handle->put(key, marker));
            EXPECT_FALSE(secondary_index_->put("accounts", entity, *handle).ok);
            ASSERT_TRUE(handle->commit());
        } else {
            auto handle = other.createWriteBatch();
            ASSERT_NE(handle, nullptr);
            handle->put(key, marker);
            EXPECT_FALSE(secondary_index_->put("accounts", entity, *handle).ok);
            ASSERT_TRUE(handle->commit());
        }
        EXPECT_EQ(other.get(key), std::optional<std::vector<uint8_t>>(marker));
        EXPECT_FALSE(other.get(entityKey("accounts", "new")).has_value());
    }
}

TEST_F(RaftDbStateMachineTest, GenesisRefusesExistingDatabaseContents) {
    ASSERT_TRUE(storage_->put("existing-data", "preserve-me"));

    const auto result = machine_->initializeEmptyDatabase();

    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
    const auto existing = storage_->get("existing-data");
    ASSERT_TRUE(existing.has_value());
    EXPECT_EQ(std::string(existing->begin(), existing->end()), "preserve-me");
    EXPECT_EQ(machine_->getAppliedWatermark().status,
              RaftDbStateMachine::Status::REJECTED);
}

TEST_F(RaftDbStateMachineTest, IndexMetadataIsIsolatedAcrossDatabases) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "other-db").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);

    for (const bool first_unique : {false, true}) {
        for (const bool transactional : {false, true}) {
            const auto table = std::string(first_unique ? "unique_" : "ordinary_") +
                               (transactional ? "txn" : "direct");
            ASSERT_TRUE(secondary_index_->createIndex(table, "email", first_unique).ok);
            ASSERT_TRUE(other_index.createIndex(table, "email", !first_unique).ok);
            const themis::BaseEntity::FieldMap fields{{"email", std::string("same@example.test")}};
            ASSERT_TRUE(secondary_index_->put(table, themis::BaseEntity::fromFields("a", fields)).ok);

            if (transactional) {
                auto first = other.beginTransaction();
                ASSERT_NE(first, nullptr);
                ASSERT_TRUE(other_index.put(table, themis::BaseEntity::fromFields("b1", fields), *first).ok);
                ASSERT_TRUE(first->commit());
                first.reset();
                auto second = other.beginTransaction();
                ASSERT_NE(second, nullptr);
                const auto status = other_index.put(table, themis::BaseEntity::fromFields("b2", fields), *second);
                EXPECT_EQ(status.ok, first_unique) << status.message;
                if (status.ok) {
                    ASSERT_TRUE(second->commit());
                } else {
                    second->rollback();
                }
            } else {
                ASSERT_TRUE(other_index.put(table, themis::BaseEntity::fromFields("b1", fields)).ok);
                const auto status = other_index.put(table, themis::BaseEntity::fromFields("b2", fields));
                EXPECT_EQ(status.ok, first_unique) << status.message;
            }
            if (transactional) {
                auto removal = other.beginTransaction();
                ASSERT_NE(removal, nullptr);
                ASSERT_TRUE(other_index.erase(table, "b1", *removal).ok);
                ASSERT_TRUE(removal->commit());
            } else {
                ASSERT_TRUE(other_index.erase(table, "b1").ok);
            }
            const auto [first_status, first_keys] =
                secondary_index_->scanKeysEqual(table, "email", "same@example.test");
            const auto [other_status, other_keys] =
                other_index.scanKeysEqual(table, "email", "same@example.test");
            ASSERT_TRUE(first_status.ok);
            ASSERT_TRUE(other_status.ok);
            EXPECT_EQ(first_keys, std::vector<std::string>{"a"});
            EXPECT_EQ(other_keys, first_unique ? std::vector<std::string>{"b2"} :
                                                 std::vector<std::string>{});
        }
    }
}

TEST_F(RaftDbStateMachineTest, IndexCacheInvalidationIsSharedAndClearedOnReopen) {
    themis::SecondaryIndexManager another_manager(*storage_);
    const themis::BaseEntity::FieldMap fields{{"email", std::string("same@example.test")}};
    ASSERT_TRUE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("warm", fields)).ok);
    ASSERT_TRUE(another_manager.createIndex("accounts", "email", true).ok);
    ASSERT_TRUE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("first", fields)).ok);
    EXPECT_FALSE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("duplicate", fields)).ok);

    storage_->close();
    {
        themis::RocksDBWrapper::Config config;
        config.db_path = (database_directory_ / "db").string();
        themis::RocksDBWrapper replacement(config);
        ASSERT_TRUE(replacement.open());
        themis::SecondaryIndexManager replacement_index(replacement);
        ASSERT_TRUE(replacement_index.dropIndex("accounts", "email").ok);
        ASSERT_TRUE(replacement_index.createIndex("accounts", "email", false).ok);
    }
    ASSERT_TRUE(storage_->open());
    EXPECT_TRUE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("after-reopen", fields)).ok);
}

TEST_F(RaftDbStateMachineTest, IndexCacheRejectsStalePublicationAndFollowsMove) {
    auto& cache = storage_->secondaryIndexMetadataCache();
    const auto [metadata, generation] = cache.getWithGeneration("accounts");
    EXPECT_FALSE(metadata.has_value());
    cache.invalidate("accounts");
    themis::SecondaryIndexMetadataCache::IndexMetadata scanned;
    scanned.regular_indexes = {"email"};
    EXPECT_FALSE(cache.setIfGeneration("accounts", scanned, generation));
    EXPECT_FALSE(cache.get("accounts").has_value());
    cache.set("accounts", scanned);

    machine_.reset();
    secondary_index_.reset();
    themis::RocksDBWrapper moved(std::move(*storage_));
    EXPECT_THROW((void)storage_->secondaryIndexMetadataCache(), std::logic_error);
    ASSERT_TRUE(moved.secondaryIndexMetadataCache().get("accounts").has_value());
    moved.close();
    EXPECT_FALSE(moved.secondaryIndexMetadataCache().get("accounts").has_value());
}

TEST_F(RaftDbStateMachineTest, IndexCacheMoveAssignmentAndAddressReuse) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "move-source").string();
    themis::RocksDBWrapper source(config);
    themis::SecondaryIndexMetadataCache::IndexMetadata metadata;
    metadata.regular_indexes = {"email"};
    source.secondaryIndexMetadataCache().set("accounts", metadata);

    std::optional<themis::RocksDBWrapper> target;
    target.emplace(config);
    auto* const reused_address = &*target;
    *target = std::move(source);
    ASSERT_TRUE(target->secondaryIndexMetadataCache().get("accounts").has_value());
    EXPECT_THROW((void)source.secondaryIndexMetadataCache(), std::logic_error);
    target.reset();
    target.emplace(config);
    EXPECT_EQ(&*target, reused_address);
    EXPECT_FALSE(target->secondaryIndexMetadataCache().get("accounts").has_value());
}

TEST_F(RaftDbStateMachineTest, SchemaManagerReadsOnlyItsDatabaseCache) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "schema-db").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index.createIndex("accounts", "email", true).ok);
    const themis::BaseEntity::FieldMap fields{{"email", std::string("example@test")}};
    const auto entity = themis::BaseEntity::fromFields("a", fields);
    ASSERT_TRUE(storage_->put("accounts:a", entity.serialize()));
    ASSERT_TRUE(other.put("accounts:a", entity.serialize()));
    ASSERT_TRUE(secondary_index_->put("accounts", entity).ok);
    ASSERT_TRUE(other_index.put("accounts", entity).ok);

    themis::SchemaManager first(*storage_, secondary_index_.get());
    themis::SchemaManager second(other, &other_index);
    const auto first_table = first.getTable("accounts");
    const auto second_table = second.getTable("accounts");
    ASSERT_TRUE(first_table.has_value());
    ASSERT_TRUE(second_table.has_value());
    ASSERT_EQ(first_table->indexes.size(), 1);
    ASSERT_EQ(second_table->indexes.size(), 1);
    EXPECT_FALSE(first_table->indexes[0].unique);
    EXPECT_TRUE(second_table->indexes[0].unique);
}

TEST_F(RaftDbStateMachineTest, GenesisRetryRejectsExtraKeysWithoutMutatingDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    EXPECT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    for (const std::string key : {"aaa-extra", "zzz-extra"}) {
        SCOPED_TRACE(key);
        ASSERT_TRUE(storage_->put(key, "preserve-me"));
        const auto result = machine_->initializeEmptyDatabase();
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
        EXPECT_FALSE(result.error.empty());
        const auto value = storage_->get(key);
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(std::string(value->begin(), value->end()), "preserve-me");
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 0);
        ASSERT_TRUE(storage_->del(key));
    }
    EXPECT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
}

TEST_F(RaftDbStateMachineTest, CommittedPutReplacesMalformedEntityValue) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto key = entityKey("users", "alice");
    const std::vector<uint8_t> corrupt_payload{'{'};
    ASSERT_TRUE(storage_->put(key, corrupt_payload));

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    const auto result = machine_->applyCommittedEntry(LogEntry{1, 1, command});

    ASSERT_EQ(result.status, RaftDbStateMachine::Status::APPLIED) << result.error;
    const auto persisted = storage_->get(key);
    ASSERT_TRUE(persisted.has_value());
    EXPECT_EQ(std::string(persisted->begin(), persisted->end()),
              R"({"name":"Alice"})");
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, PutDeleteReplayAndRestartPreserveAppliedBoundary) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    const auto put_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"alice@example.test","name":"Alice"})");
    const LogEntry put_entry{1, 1, put_command};
    const auto applied = machine_->applyCommittedEntry(put_entry);
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::APPLIED) << applied.error;
    ASSERT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    ASSERT_TRUE(applied.watermark.has_value());
    EXPECT_EQ(applied.watermark->index, 1);
    EXPECT_EQ(applied.watermark->term, 1);

    const auto replay = machine_->applyCommittedEntry(put_entry);
    EXPECT_EQ(replay.status, RaftDbStateMachine::Status::ALREADY_APPLIED);

    const auto conflict_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"other@example.test","name":"Alice"})");
    const auto conflict = machine_->applyCommittedEntry(
        LogEntry{1, 1, conflict_command});
    EXPECT_EQ(conflict.status, RaftDbStateMachine::Status::REJECTED);
    const auto conflict_watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(conflict_watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(conflict_watermark.watermark.has_value());
    EXPECT_EQ(conflict_watermark.watermark->index, 1);

    const auto delete_command =
        RaftDbStateMachine::encodeEntityDeleteCommand("users", "alice");
    const auto deleted = machine_->applyCommittedEntry(LogEntry{1, 2, delete_command});
    ASSERT_EQ(deleted.status, RaftDbStateMachine::Status::APPLIED) << deleted.error;
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto deleted_index = secondary_index_->scanKeysEqual(
        "users", "email", "alice@example.test");
    ASSERT_TRUE(deleted_index.first.ok) << deleted_index.first.message;
    EXPECT_TRUE(deleted_index.second.empty());

    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    const auto recovered = machine_->getAppliedWatermark();
    ASSERT_EQ(recovered.status, RaftDbStateMachine::Status::READY) << recovered.error;
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->database_generation, "generation-a");
    EXPECT_EQ(recovered.watermark->index, 2);
    EXPECT_EQ(recovered.watermark->term, 1);
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
}

TEST_F(RaftDbStateMachineTest, VolatileJournalCannotAdvanceDurableDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog log;
    const auto empty = machine_->applyCommittedEntries(log);
    EXPECT_EQ(empty.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(empty.error.empty());

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(log.append(LogEntry{1, 1, command}), 1);
    log.setCommitIndex(1);
    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, UnhealthyJournalCannotAdvanceDurableDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto path = database_directory_ / "unhealthy.wal";
    RaftLog log(path.string());
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(log.append(LogEntry{1, 1, command}), 1);
    log.setCommitIndex(1);

    // Replace the closed journal file with a directory so the next durable
    // append fails and the real journal latches its persistence failure.
    std::filesystem::rename(path, database_directory_ / "saved.wal");
    ASSERT_TRUE(std::filesystem::create_directory(path));
    EXPECT_THROW(log.append(LogEntry{1, 2, command}), std::exception);
    ASSERT_FALSE(log.isPersistenceHealthy());

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsVolatileJournalBeforePublishingGroup) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, AppliesOnlyCommittedPrefixAndResumesWhenCommitAdvances) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const auto first_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    const auto second_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"Bob"})");
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, first_command}), 1);
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, second_command}), 2);
    raft_log.setCommitIndex(1);

    const auto first_drain = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(first_drain.status, RaftDbStateMachine::Status::APPLIED)
        << first_drain.error;
    ASSERT_TRUE(first_drain.watermark.has_value());
    EXPECT_EQ(first_drain.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());

    EXPECT_EQ(machine_->applyCommittedEntries(raft_log).status,
              RaftDbStateMachine::Status::READY);

    raft_log.setCommitIndex(2);
    const auto second_drain = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(second_drain.status, RaftDbStateMachine::Status::APPLIED)
        << second_drain.error;
    ASSERT_TRUE(second_drain.watermark.has_value());
    EXPECT_EQ(second_drain.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
}

TEST_F(RaftDbStateMachineTest, ReplayRejectsConflictingAppliedBoundaryBeforeNewEntries) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto applied_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, applied_command}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto conflicting_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"different"})");
    const auto next_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"must-not-replay"})");

    for (const bool different_term : {false, true}) {
        SCOPED_TRACE(different_term);
        RaftLog log((database_directory_ /
            (different_term ? "different-term.wal" : "different-command.wal")).string());
        log.append(LogEntry{different_term ? 2u : 1u, 1,
                            different_term ? applied_command : conflicting_command});
        log.append(LogEntry{2, 2, next_command});
        log.setCommitIndex(2);
        const auto result = machine_->applyCommittedEntries(log);
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
        EXPECT_FALSE(result.error.empty());
        EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 1);
    }
}

TEST_F(RaftDbStateMachineTest, ReplayRejectsCompactedAppliedBoundaryWithoutProof) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    const auto next = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"must-not-replay"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    RaftLog log((database_directory_ / "compacted.wal").string());
    log.append(LogEntry{1, 1, first});
    log.setCommitIndex(1);
    log.compactUpTo(1, 1);
    log.append(LogEntry{1, 2, next});
    log.setCommitIndex(2);

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ReplayChecksBoundaryEvenWhenAlreadyCaughtUp) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, command}).status,
              RaftDbStateMachine::Status::APPLIED);
    RaftLog log((database_directory_ / "caught-up.wal").string());
    log.append(LogEntry{1, 1, RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"different"})")});
    log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsConflictingAppliedBoundaryBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto applied = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, applied}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto raft_path = (database_directory_ / "conflicting-boundary.wal").string();
    {
        RaftLog log(raft_path);
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, RaftDbStateMachine::encodeEntityPutCommand(
            "users", "alice", R"({"name":"different"})")});
        log.append(LogEntry{1, 2, RaftDbStateMachine::encodeEntityPutCommand(
            "users", "bob", R"({"name":"must-not-replay"})")});
        log.setCommitIndex(2);
    }
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ManagerRestartsWithMatchingBoundaryAndReplaysNextEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    const auto next = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"replayed"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto raft_path = (database_directory_ / "matching-boundary.wal").string();
    {
        RaftLog log(raft_path);
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, first});
        log.append(LogEntry{1, 2, next});
        log.setCommitIndex(2);
    }
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    ASSERT_NE(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    EXPECT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 2);
}

TEST_F(RaftDbStateMachineTest, IndependentReplicasConvergeAfterQuorumLoss) {
    struct Replica {
        std::shared_ptr<themis::RocksDBWrapper> storage;
        std::shared_ptr<themis::SecondaryIndexManager> index;
        std::shared_ptr<RaftDbStateMachine> machine;
        std::unique_ptr<RaftShardManager> manager;
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
    };
    const std::vector<std::string> members{"node-a", "node-b", "node-c"};
    std::vector<Replica> replicas;
    replicas.reserve(members.size());
    for (const auto& member : members) {
        const auto root = database_directory_ / member;
        std::filesystem::create_directories(root);
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = (root / "db").string();
        Replica replica;
        replica.storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
        ASSERT_TRUE(replica.storage->open());
        replica.index = std::make_shared<themis::SecondaryIndexManager>(*replica.storage);
        replica.machine = std::make_shared<RaftDbStateMachine>(
            replica.storage, replica.index,
            RaftDbStateMachine::Config{"group-a", "generation-a"});
        ASSERT_EQ(replica.machine->initializeEmptyDatabase().status,
                  RaftDbStateMachine::Status::READY);
        ASSERT_TRUE(replica.index->createIndex("users", "email", true).ok);

        RaftShardManager::Config config;
        config.replication_factor = 3;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = member;
        config.raft_config.raft_config.persistence_path = (root / "raft.wal").string();
        config.raft_db_state_machine_resolver =
            [state_machine = replica.machine](const std::string&) { return state_machine; };
        replica.manager = std::make_unique<RaftShardManager>(config);
        ASSERT_TRUE(replica.manager->initializeShard("group-a", members));
        replica.raft = replica.manager->getRaftInstance("group-a");
        ASSERT_NE(replica.raft, nullptr);
        replicas.push_back(std::move(replica));
    }

    auto& leader = *replicas[0].raft;
    leader.getRaftState().becomeCandidate();
    themisdb::sharding::VoteRequest vote{};
    vote.candidate_id = "node-a";
    vote.term = leader.getCurrentTerm();
    const auto response = replicas[1].raft->getRaftState().handleVoteRequest(vote);
    ASSERT_TRUE(response.vote_granted);
    ASSERT_EQ(response.term, vote.term);
    leader.getRaftState().receiveVote("node-b", response.vote_granted, vote.term);
    ASSERT_TRUE(leader.isLeader());

    bool connected = true;
    leader.setReplicationCallback(
        [&](const std::string& peer, const themisdb::sharding::AppendEntriesRequest& request) {
            if (connected) {
                for (size_t i = 1; i < members.size(); ++i) {
                    if (peer == members[i]) {
                        return replicas[i].raft->getRaftState().handleAppendEntries(request);
                    }
                }
            }
            return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
        });

    const auto alice = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"alice@example.test"})");
    const auto bob = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"email":"bob@example.test"})");
    const auto carol = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "carol", R"({"email":"carol@example.test"})");
    ASSERT_EQ(leader.proposeWithIndex(alice), std::optional<uint64_t>{1});
    connected = false;
    EXPECT_FALSE(leader.proposeWithIndex(bob).has_value());
    EXPECT_EQ(leader.getRaftState().getLog().getCommitIndex(), 1);
    for (const auto& replica : replicas) {
        EXPECT_FALSE(replica.storage->get(entityKey("users", "bob")).has_value());
    }
    connected = true;
    ASSERT_EQ(leader.proposeWithIndex(carol), std::optional<uint64_t>{3});
    const auto& leader_log = leader.getRaftState().getLog();
    for (size_t i = 1; i < replicas.size(); ++i) {
        themisdb::sharding::AppendEntriesRequest catch_up;
        catch_up.term = leader.getCurrentTerm();
        catch_up.leader_id = "node-a";
        catch_up.leader_commit = 3;
        for (uint64_t index = 1; index <= 3; ++index) {
            const auto entry = leader_log.getEntry(index);
            ASSERT_TRUE(entry.has_value());
            catch_up.entries.push_back(*entry);
        }
        EXPECT_TRUE(replicas[i].raft->getRaftState().handleAppendEntries(catch_up).success);
    }
    for (const auto& replica : replicas) {
        const auto watermark = replica.machine->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 3);
        EXPECT_EQ(watermark.watermark->term, 1);
        for (const auto& key : {"alice", "bob", "carol"}) {
            const auto expected = replicas[0].storage->get(entityKey("users", key));
            const auto actual = replica.storage->get(entityKey("users", key));
            ASSERT_TRUE(expected.has_value());
            ASSERT_TRUE(actual.has_value());
            EXPECT_EQ(*actual, *expected);
            const auto email = std::string(key) + "@example.test";
            const auto indexed = replica.index->scanKeysEqual("users", "email", email);
            ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
            EXPECT_EQ(indexed.second, std::vector<std::string>{key});
        }
    }

    auto& restarted = replicas[2];
    restarted.raft.reset();
    restarted.manager.reset();
    restarted.machine.reset();
    restarted.index.reset();
    restarted.storage->close();
    restarted.storage.reset();

    themis::RocksDBWrapper::Config reopened_config;
    reopened_config.db_path = (database_directory_ / "node-c" / "db").string();
    restarted.storage = std::make_shared<themis::RocksDBWrapper>(reopened_config);
    ASSERT_TRUE(restarted.storage->open());
    restarted.index = std::make_shared<themis::SecondaryIndexManager>(*restarted.storage);
    restarted.machine = std::make_shared<RaftDbStateMachine>(
        restarted.storage, restarted.index,
        RaftDbStateMachine::Config{"group-a", "generation-a"});
    RaftShardManager::Config config;
    config.replication_factor = 3;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-c";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "node-c" / "raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = restarted.machine](const std::string&) { return state_machine; };
    restarted.manager = std::make_unique<RaftShardManager>(config);
    ASSERT_TRUE(restarted.manager->initializeShard("group-a", members));
    const auto recovered = restarted.machine->getAppliedWatermark();
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->index, 3);
    for (const auto& key : {"alice", "bob", "carol"}) {
        const auto expected = replicas[0].storage->get(entityKey("users", key));
        const auto actual = restarted.storage->get(entityKey("users", key));
        ASSERT_TRUE(expected.has_value());
        ASSERT_TRUE(actual.has_value());
        EXPECT_EQ(*actual, *expected);
        const auto indexed = restarted.index->scanKeysEqual(
            "users", "email", std::string(key) + "@example.test");
        ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
        EXPECT_EQ(indexed.second, std::vector<std::string>{key});
    }
}

TEST_F(RaftDbStateMachineTest, ValidatesAndAdvancesAcrossCommittedTwoPhaseCommitEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const std::string decision_command =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-a\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123}";
    const auto entity_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, decision_command}), 1);
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, entity_command}), 2);
    raft_log.setCommitIndex(2);

    const auto result = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(result.status, RaftDbStateMachine::Status::APPLIED) << result.error;
    ASSERT_TRUE(result.watermark.has_value());
    EXPECT_EQ(result.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
}

TEST_F(RaftDbStateMachineTest, RejectsMalformedTwoPhaseCommitEntryWithoutAdvancingWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    ASSERT_EQ(raft_log.append(LogEntry{
                  1, 1, "themisdb.2pc.decision.v1:{malformed"}),
              1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, RejectsForeignGroupTwoPhaseCommitEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const std::string decision_command =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-b\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123}";
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, decision_command}), 1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_NE(result.error.find("different group"), std::string::npos);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, RejectsUnsupportedCommandTypeWithoutAdvancingWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, "unknown.command.v1:{}"}), 1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_NE(result.error.find("unsupported command type"), std::string::npos);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, OwnerCommittedTransitionsDuplicatesAndRestartReplay) {
    using Outcome = RaftDbStateMachine::OwnerOutcome;
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const RaftDbStateMachine::OwnerKey other{"tenant-b", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto moved = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 2, "owner-b", "owner-c");
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto path = (database_directory_ / "owner-raft.wal").string();
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = path;
    {
        config.raft_db_state_machine_resolver =
            [state_machine = machine_](const std::string&) { return state_machine; };
        RaftShardManager manager(config);
        ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
        auto raft = manager.getRaftInstance("group-a");
        ASSERT_NE(raft, nullptr);
        raft->getRaftState().becomeCandidate();
        ASSERT_TRUE(raft->isLeader());
        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{1});
        auto state = machine_->getOwnerState(key);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 1);
        EXPECT_EQ(state.owner->owner, "owner-a");
        EXPECT_EQ(state.owner->outcome, Outcome::TRANSITIONED);
        EXPECT_EQ(state.owner->command_index, state.watermark->index);
        EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
                  RaftDbStateMachine::Status::ALREADY_APPLIED);

        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{2});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->outcome, Outcome::DUPLICATE);
        EXPECT_EQ(state.owner->epoch, 1);
        ASSERT_EQ(raft->proposeWithIndex(moved), std::optional<uint64_t>{3});
        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{4});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 2);
        EXPECT_EQ(state.owner->owner, "owner-b");
        EXPECT_EQ(state.owner->outcome, Outcome::STALE);
        EXPECT_EQ(state.watermark->index, 4);
        ASSERT_EQ(raft->proposeWithIndex(moved), std::optional<uint64_t>{5});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->outcome, Outcome::DUPLICATE);
        EXPECT_EQ(state.owner->command_index, 5);
        const auto absent = machine_->getOwnerState(other);
        EXPECT_EQ(absent.status, RaftDbStateMachine::Status::READY);
        EXPECT_FALSE(absent.owner.has_value());
    }
    config.raft_db_state_machine_resolver = {};
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());
    {
        RaftLog log(path);
        log.persistHardState(2, {});
        ASSERT_EQ(log.append(LogEntry{2, 6, next}), 6);
        log.setCommitIndex(6);
    }
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager recovered(config);
    ASSERT_TRUE(recovered.initializeShard("group-a", {"node-a"}));
    const auto state = machine_->getOwnerState(key);
    ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->epoch, 3);
    EXPECT_EQ(state.owner->owner, "owner-c");
    EXPECT_EQ(state.owner->outcome, Outcome::TRANSITIONED);
    EXPECT_EQ(state.owner->command_index, 6);
    EXPECT_EQ(state.owner->command_term, 2);
    EXPECT_EQ(state.watermark->index, 6);
    EXPECT_EQ(state.watermark->term, 2);
}

TEST_F(RaftDbStateMachineTest, OwnerAppliesOnlyCommittedAndRejectsTermOrReplayConflict) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    RaftLog log((database_directory_ / "owner-prefix.wal").string());
    ASSERT_EQ(log.append(LogEntry{2, 1, first}), 1);
    EXPECT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::READY);
    EXPECT_FALSE(machine_->getOwnerState(key).owner.has_value());
    log.setCommitIndex(1);
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 1, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 2, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 3, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    const auto state = machine_->getOwnerState(key);
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->owner, "owner-a");
    EXPECT_EQ(state.owner->epoch, 1);
    EXPECT_EQ(state.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, OwnerTransitionSurvivesInProcessRaftLeaderChange) {
    struct Replica {
        std::shared_ptr<themis::RocksDBWrapper> storage;
        std::shared_ptr<themis::SecondaryIndexManager> index;
        std::shared_ptr<RaftDbStateMachine> machine;
        std::unique_ptr<RaftShardManager> manager;
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
    };
    const std::vector<std::string> members{"node-a", "node-b", "node-c"};
    std::vector<Replica> replicas;
    replicas.reserve(members.size());
    for (const auto& member : members) {
        const auto root = database_directory_ / member;
        std::filesystem::create_directories(root);
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = (root / "db").string();
        Replica replica;
        replica.storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
        ASSERT_TRUE(replica.storage->open());
        replica.index = std::make_shared<themis::SecondaryIndexManager>(*replica.storage);
        replica.machine = std::make_shared<RaftDbStateMachine>(
            replica.storage, replica.index, RaftDbStateMachine::Config{"group-a", "generation-a"});
        ASSERT_EQ(replica.machine->initializeEmptyDatabase().status,
                  RaftDbStateMachine::Status::READY);
        RaftShardManager::Config config;
        config.replication_factor = 3;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = member;
        config.raft_config.raft_config.persistence_path = (root / "raft.wal").string();
        config.raft_db_state_machine_resolver =
            [machine = replica.machine](const std::string&) { return machine; };
        replica.manager = std::make_unique<RaftShardManager>(config);
        ASSERT_TRUE(replica.manager->initializeShard("group-a", members));
        replica.raft = replica.manager->getRaftInstance("group-a");
        ASSERT_NE(replica.raft, nullptr);
        replicas.push_back(std::move(replica));
    }

    auto elect = [&](size_t candidate, size_t voter) {
        auto& raft = *replicas[candidate].raft;
        raft.getRaftState().becomeCandidate();
        themisdb::sharding::VoteRequest request{};
        request.candidate_id = members[candidate];
        request.term = raft.getCurrentTerm();
        request.last_log_index = raft.getRaftState().getLog().getLastLogIndex();
        request.last_log_term = raft.getRaftState().getLog().getLastLogTerm();
        const auto response = replicas[voter].raft->getRaftState().handleVoteRequest(request);
        ASSERT_TRUE(response.vote_granted);
        raft.getRaftState().receiveVote(members[voter], response.vote_granted, request.term);
        ASSERT_TRUE(raft.isLeader());
    };
    auto wire = [&](size_t leader) {
        replicas[leader].raft->setReplicationCallback(
            [&](const std::string& peer, const themisdb::sharding::AppendEntriesRequest& request) {
                for (size_t i = 0; i < members.size(); ++i) {
                    if (peer == members[i]) {
                        return replicas[i].raft->getRaftState().handleAppendEntries(request);
                    }
                }
                return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
            });
    };
    auto catch_up = [&](size_t leader) {
        const auto& log = replicas[leader].raft->getRaftState().getLog();
        for (size_t i = 0; i < members.size(); ++i) {
            if (i == leader) continue;
            themisdb::sharding::AppendEntriesRequest request;
            request.term = replicas[leader].raft->getCurrentTerm();
            request.leader_id = members[leader];
            request.leader_commit = log.getCommitIndex();
            for (uint64_t index = 1; index <= request.leader_commit; ++index) {
                const auto entry = log.getEntry(index);
                ASSERT_TRUE(entry.has_value());
                request.entries.push_back(*entry);
            }
            ASSERT_TRUE(replicas[i].raft->getRaftState().handleAppendEntries(request).success);
        }
    };
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto moved = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    elect(0, 1);
    const auto unavailable_read =
        replicas[0].manager->readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(unavailable_read.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(unavailable_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(unavailable_read.quorum_barrier_index, 0);
    const auto before_quorum = replicas[0].machine->getAppliedWatermark();
    ASSERT_TRUE(before_quorum.watermark.has_value());
    EXPECT_EQ(before_quorum.watermark->index, 0);
    wire(0);
    ASSERT_EQ(replicas[0].raft->proposeWithIndex(first), std::optional<uint64_t>{1});
    const auto first_read =
        replicas[0].manager->readOwnerStateWithQuorum("group-a", key);
    ASSERT_EQ(first_read.status, RaftDbStateMachine::Status::READY) << first_read.error;
    EXPECT_EQ(first_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::QUORUM_COMMITTED);
    EXPECT_EQ(first_read.quorum_barrier_index, 2);
    ASSERT_TRUE(first_read.owner.has_value());
    EXPECT_EQ(first_read.owner->epoch, 1);
    ASSERT_TRUE(first_read.watermark.has_value());
    EXPECT_EQ(first_read.watermark->index, first_read.quorum_barrier_index);
    catch_up(0);
    elect(1, 2);
    EXPECT_EQ(replicas[1].raft->getCurrentTerm(), 2);
    wire(1);
    ASSERT_EQ(replicas[1].raft->proposeWithIndex(moved), std::optional<uint64_t>{3});
    ASSERT_EQ(replicas[1].raft->proposeWithIndex(first), std::optional<uint64_t>{4});
    const auto moved_read =
        replicas[1].manager->readOwnerStateWithQuorum("group-a", key);
    ASSERT_EQ(moved_read.status, RaftDbStateMachine::Status::READY) << moved_read.error;
    EXPECT_EQ(moved_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::QUORUM_COMMITTED);
    EXPECT_EQ(moved_read.quorum_barrier_index, 5);
    ASSERT_TRUE(moved_read.owner.has_value());
    EXPECT_EQ(moved_read.owner->epoch, 2);
    EXPECT_EQ(moved_read.owner->owner, "owner-b");
    catch_up(1);
    for (const auto& replica : replicas) {
        const auto state = replica.machine->getOwnerState(key);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 2);
        EXPECT_EQ(state.owner->owner, "owner-b");
        EXPECT_EQ(state.owner->outcome, RaftDbStateMachine::OwnerOutcome::STALE);
        EXPECT_EQ(state.watermark->index, 5);
        EXPECT_EQ(state.watermark->term, 2);
    }
    replicas[1].raft->setReplicationCallback(
        [](const std::string&, const themisdb::sharding::AppendEntriesRequest& request) {
            return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
        });
    const auto no_quorum =
        replicas[1].manager->readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(no_quorum.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(no_quorum.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(no_quorum.quorum_barrier_index, 0);
    const auto after_failure = replicas[1].machine->getAppliedWatermark();
    ASSERT_TRUE(after_failure.watermark.has_value());
    EXPECT_EQ(after_failure.watermark->index, 5);
    EXPECT_EQ(replicas[1].raft->getRaftState().getLog().getCommitIndex(), 5);
}

TEST_F(RaftDbStateMachineTest, OwnerQuorumReadRejectsMissingLocalApply) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "owner-read-no-apply.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().becomeCandidate();
    ASSERT_TRUE(raft->isLeader());
    raft->setCommittedEntriesCallback({});

    const RaftDbStateMachine::OwnerKey key{
        "tenant-a", "domain-a", std::string(64, 'a')};
    const auto result = manager.readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_EQ(result.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(result.quorum_barrier_index, 0);
    ASSERT_TRUE(result.watermark.has_value());
    EXPECT_EQ(result.watermark->index, 0);
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 1);
}

TEST_F(RaftDbStateMachineTest, OwnerReadBarrierRejectsMalformedAndForeignCommands) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const RaftDbStateMachine::OwnerKey key{
        "tenant-a", "domain-a", std::string(64, 'a')};
    const auto valid =
        RaftDbStateMachine::encodeOwnerReadBarrierCommand("group-a", key);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, valid}).status,
              RaftDbStateMachine::Status::APPLIED);

    const std::string prefix = "themisdb.lora.owner.read-barrier.v1:";
    auto invalid_key = key;
    invalid_key.base_model_digest.front() = 'A';
    EXPECT_THROW(
        static_cast<void>(
            RaftDbStateMachine::encodeOwnerReadBarrierCommand("group-a", invalid_key)),
        std::invalid_argument);

    EXPECT_EQ(machine_->applyCommittedEntry(
                  LogEntry{2, 1,
                      prefix + R"({"schema_version":1,"group_id":"group-b","tenant_id":"tenant-a","domain":"domain-a","base_model_digest":")" +
                          std::string(64, 'a') + R"("})"})
                  .status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(
                  LogEntry{2, 1,
                      prefix + R"({"schema_version":1,"group_id":"group-a","tenant_id":"tenant-a","domain":"domain-a","base_model_digest":")" +
                          std::string(64, 'A') + R"("})"})
                  .status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 1, prefix + "{}"}).status,
              RaftDbStateMachine::Status::REJECTED);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, OwnerRejectsMalformedForeignAndDuplicateFields) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto valid = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto foreign = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-b", key, 0, "", "owner-a");
    const std::string prefix = "themisdb.lora.owner.v1:";
    const std::string duplicate =
        prefix + "{\"schema_version\":1,\"group_id\":\"group-a\","
        "\"tenant_id\":\"tenant-a\",\"tenant_id\":\"tenant-b\","
        "\"domain\":\"domain-a\",\"base_model_digest\":\"" + std::string(64, 'a') +
        "\",\"expected_epoch\":0,\"expected_owner\":\"\",\"new_owner\":\"owner-a\"}";
    auto replace = [](std::string value, const std::string& from, const std::string& to) {
        const auto position = value.find(from);
        if (position == std::string::npos) throw std::logic_error("missing test field");
        value.replace(position, from.size(), to);
        return value;
    };
    const std::vector<std::string> invalid_commands{
        foreign, duplicate, prefix + "{}", valid + "x",
        "themisdb.lora.owner.v2:{}",
        replace(valid, "\"tenant_id\":\"tenant-a\"", "\"tenant_id\":\"\""),
        replace(valid, "\"expected_epoch\":0", "\"expected_epoch\":-1"),
        replace(valid, "\"expected_epoch\":0", "\"expected_epoch\":0.0"),
        replace(valid, "\"expected_owner\":\"\"", "\"expected_owner\":\"owner-a\""),
        replace(valid, std::string(64, 'a'), std::string(64, 'A')),
        replace(valid, "\"tenant_id\":\"tenant-a\"", "\"tenant_id\":\"tenant\\u0000a\""),
        replace(valid, "\"schema_version\":1", "\"schema_version\":2"),
        replace(valid, "\"schema_version\":1", "\"schema_version\":1,\"extra\":true")
    };
    for (const auto& command : invalid_commands) {
        SCOPED_TRACE(command);
        EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, command}).status,
                  RaftDbStateMachine::Status::REJECTED);
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 0);
        EXPECT_FALSE(machine_->getOwnerState(key).owner.has_value());
    }
    auto invalid = key;
    invalid.tenant_id.clear();
    EXPECT_EQ(machine_->getOwnerState(invalid).status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", invalid, 0, "", "owner-a"), std::invalid_argument);
    invalid = key;
    invalid.base_model_digest = std::string(64, 'A');
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", invalid, 0, "", "owner-a"), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "", "owner-a"), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, std::numeric_limits<uint64_t>::max(), "owner-a", "owner-b"),
        std::invalid_argument);
}

TEST_F(RaftDbStateMachineTest, OwnerKeySeparatesTenantDomainDigestAndDelimiters) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const std::vector<RaftDbStateMachine::OwnerKey> keys{
        {"tenant:a", "b", std::string(64, 'a')},
        {"tenant", "a:b", std::string(64, 'a')},
        {"tenant:a", "b", std::string(64, 'b')}
    };
    RaftLog log((database_directory_ / "owner-keys.wal").string());
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto command = RaftDbStateMachine::encodeOwnerTransitionCommand(
            "group-a", keys[i], 0, "", "owner-" + std::to_string(i));
        ASSERT_EQ(log.append(LogEntry{1, i + 1, command}), i + 1);
    }
    log.setCommitIndex(keys.size());
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto state = machine_->getOwnerState(keys[i]);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->epoch, 1);
        EXPECT_EQ(state.owner->owner, "owner-" + std::to_string(i));
        EXPECT_EQ(state.owner->command_index, i + 1);
    }
}

TEST_F(RaftDbStateMachineTest, OwnerInvalidCommittedEntryAndCompactionFailClosed) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    {
        RaftLog invalid((database_directory_ / "invalid-owner.wal").string());
        ASSERT_EQ(invalid.append(LogEntry{1, 1, "themisdb.lora.owner.v1:{}"}), 1);
        ASSERT_EQ(invalid.append(LogEntry{1, 2, first}), 2);
        invalid.setCommitIndex(2);
        EXPECT_EQ(machine_->applyCommittedEntries(invalid).status,
                  RaftDbStateMachine::Status::REJECTED);
        const auto state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.watermark->index, 0);
        EXPECT_FALSE(state.owner.has_value());
    }
    RaftLog log((database_directory_ / "compacted-owner.wal").string());
    ASSERT_EQ(log.append(LogEntry{1, 1, first}), 1);
    log.setCommitIndex(1);
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    log.compactUpTo(1, 1);
    ASSERT_EQ(log.append(LogEntry{1, 2, next}), 2);
    log.setCommitIndex(2);
    EXPECT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto state = machine_->getOwnerState(key);
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->owner, "owner-a");
    EXPECT_EQ(state.owner->epoch, 1);
    EXPECT_EQ(state.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, CorruptOwnerStateBlocksReadAndNextApply) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    auto keys = contents(*storage_);
    const auto it = std::find_if(keys.begin(), keys.end(), [](const auto& item) {
        return item.first.starts_with("themisdb.raft.owner-state.v1:");
    });
    ASSERT_NE(it, keys.end());
    ASSERT_TRUE(storage_->put(it->first, "corrupt"));
    EXPECT_EQ(machine_->getOwnerState(key).status, RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 2, next}).status,
              RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ManagerReplaysStartupPrefixAndAppliesLeaderCommit) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "manager-raft.wal").string();
    const auto startup_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "startup", R"({"name":"replayed"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{1, 1, startup_command}), 1);
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) {
            return state_machine;
        };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));

    const auto recovered = machine_->getAppliedWatermark();
    ASSERT_EQ(recovered.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "startup")).has_value());
    const auto recovered_info = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(recovered_info.has_value());
    ASSERT_TRUE(recovered_info->last_applied.has_value());
    EXPECT_EQ(*recovered_info->last_applied, 1);

    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().becomeCandidate();
    ASSERT_TRUE(raft->isLeader());
    const auto next_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "leader", R"({"name":"committed"})");
    const auto proposed = raft->proposeWithIndex(next_command);
    ASSERT_TRUE(proposed.has_value());
    EXPECT_EQ(*proposed, 2);

    const auto applied = machine_->getAppliedWatermark();
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(applied.watermark.has_value());
    EXPECT_EQ(applied.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "leader")).has_value());
    const auto info = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(info.has_value());
    ASSERT_TRUE(info->last_applied.has_value());
    EXPECT_EQ(*info->last_applied, info->commit_index);

    raft->setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected local apply failure";
            return false;
        });
    const auto unreported = raft->proposeWithIndex(
        RaftDbStateMachine::encodeEntityPutCommand(
            "users", "not-applied", R"({"name":"blocked"})"));
    EXPECT_FALSE(unreported.has_value());
    EXPECT_TRUE(raft->isReadOnly());
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 3);
    const auto failed_apply = machine_->getAppliedWatermark();
    ASSERT_EQ(failed_apply.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(failed_apply.watermark.has_value());
    EXPECT_EQ(failed_apply.watermark->index, 2);
    const auto unhealthy = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(unhealthy.has_value());
    EXPECT_FALSE(unhealthy->is_healthy);
    ASSERT_TRUE(unhealthy->last_applied.has_value());
    EXPECT_EQ(*unhealthy->last_applied, 2);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsInconsistentHardStateBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "inconsistent-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "blocked", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{2, 1, command}), 1);
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "blocked")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsRegressingRetainedTermsBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "regressing-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "blocked", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(3, {});
        raft_log.append(LogEntry{2, 1, command});
        raft_log.append(LogEntry{1, 2, command});
        raft_log.append(LogEntry{3, 3, command});
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "blocked")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsStateMachineForDifferentGroupBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "mismatched-group-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "foreign-group", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{1, 1, command}), 1);
        raft_log.setCommitIndex(1);
    }

    std::string requested_group;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_, &requested_group](const std::string& shard_id) {
            requested_group = shard_id;
            return state_machine;
        };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(requested_group, "group-b");
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "foreign-group")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, FollowerApplyFailureRequiresStartupReplayBeforeAck) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 2;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-b";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "follower-raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) {
            return state_machine;
        };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "follower", R"({"name":"replicated"})");
    themisdb::sharding::AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node-a";
    request.entries.emplace_back(1, 1, command);
    request.leader_commit = 1;

    raft->setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected apply refusal";
            return false;
        });
    const auto refused = raft->getRaftState().handleAppendEntries(request);
    EXPECT_FALSE(refused.success);
    EXPECT_TRUE(raft->isReadOnly());
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 1);
    auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);

    raft->setCommittedEntriesCallback(
        [state_machine = machine_](const RaftLog& log, std::string& error) {
            const auto result = state_machine->applyCommittedEntries(log);
            if (!result.successful()) {
                error = result.error;
                return false;
            }
            return true;
        });
    EXPECT_FALSE(raft->getRaftState().handleAppendEntries(request).success);
    EXPECT_TRUE(raft->isReadOnly());
    manager.removeShard("group-a");
    raft.reset();
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    EXPECT_FALSE(raft->isReadOnly());
    watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "follower")).has_value());
    EXPECT_TRUE(raft->getRaftState().handleAppendEntries(request).success);
}

TEST_F(RaftDbStateMachineTest, TwoPhaseAuthorityFailsClosedAfterRealDbApplyFailure) {
    ASSERT_TRUE(machine_->initializeEmptyDatabase().successful());
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "authority-raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().startElection();
    ASSERT_TRUE(raft->isLeader());
    themis::sharding::RaftTwoPhaseCommitDecisionStore store(raft, "group-a");
    ASSERT_TRUE(store.writer()("coord", "first", {true, 1}));
    ASSERT_TRUE(store.lookup()("coord", "first").has_value());
    auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful());
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1u);
    EXPECT_EQ(watermark.watermark->term, raft->getCurrentTerm());

    // A real unsupported committed command causes the actual DB drain to fail
    // after commit, leaving the durable watermark behind and latching failure.
    EXPECT_FALSE(raft->proposeWithIndex("unsupported-db-command").has_value());
    ASSERT_TRUE(raft->isReadOnly());
    ASSERT_EQ(raft->getRaftState().getLog().getCommitIndex(), 2u);
    watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful());
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1u);
    EXPECT_THROW((void)store.lookup()("coord", "first"), std::runtime_error);
    EXPECT_THROW((void)store.writer()("coord", "first", {true, 1}), std::runtime_error);
    EXPECT_THROW((void)store.captureSnapshotState(1, raft->getCurrentTerm()), std::runtime_error);
}

TEST_F(RaftDbStateMachineTest, RejectedGapGenerationAndUniqueIndexFailureDoNotAdvanceWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    const auto first_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"same@example.test"})");
    const auto first = machine_->applyCommittedEntry(LogEntry{1, 1, first_command});
    ASSERT_EQ(first.status, RaftDbStateMachine::Status::APPLIED) << first.error;

    const auto gap_command = RaftDbStateMachine::encodeEntityDeleteCommand(
        "users", "missing");
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 3, gap_command}).status,
              RaftDbStateMachine::Status::REJECTED);

    RaftDbStateMachine wrong_generation(
        storage_, secondary_index_,
        RaftDbStateMachine::Config{"group-a", "generation-b"});
    EXPECT_EQ(wrong_generation.applyCommittedEntry(
                  LogEntry{1, 2, gap_command}).status,
              RaftDbStateMachine::Status::REJECTED);

    const auto duplicate_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"email":"same@example.test"})");
    const auto duplicate = machine_->applyCommittedEntry(
        LogEntry{1, 2, duplicate_command});
    EXPECT_EQ(duplicate.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(duplicate.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
    const auto matching_index = secondary_index_->scanKeysEqual(
        "users", "email", "same@example.test");
    ASSERT_TRUE(matching_index.first.ok) << matching_index.first.message;
    EXPECT_EQ(matching_index.second, std::vector<std::string>{"alice"});
}

} // namespace
