#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "cdc/changefeed.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/history_manager.h"
#include "storage/key_schema.h"
#include "storage/pitr_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/snapshot_manager.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <thread>

using namespace themis;
using namespace std::chrono_literals;

namespace {

std::filesystem::path uniquePath() {
    static std::atomic<uint64_t> sequence{0};
    return std::filesystem::temp_directory_path() /
           ("themis-pitr-atomic-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(++sequence));
}

Changefeed::ChangeEvent makeEvent(
    Changefeed::ChangeEventType type,
    std::string pk,
    std::optional<std::string> value,
    std::optional<std::string> before,
    std::string operation,
    uint64_t tx_id,
    uint64_t version) {
    Changefeed::ChangeEvent event;
    event.type = type;
    event.key = "users:" + pk;
    event.value = value;
    event.before_snapshot = std::move(before);
    event.after_snapshot = value;
    event.timestamp_ms = static_cast<int64_t>(version) * 1000;
    event.metadata = {
        {"collection", "users"},
        {"pk", std::move(pk)},
        {"cdc_operation", std::move(operation)},
        {"tx_id", tx_id},
        {"entity_version", version},
    };
    return event;
}

class PITRAtomicRecoveryTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = uniquePath();
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.enable_statistics = false;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        reopenCollaborators();
    }

    void TearDown() override {
        PITRManager::TestHooks::clear();
        pitr_.reset();
        snapshots_.reset();
        changefeed_.reset();
        index_.reset();
        db_.reset();
        std::filesystem::remove_all(path_);
        std::filesystem::remove_all(path_.string() + ".pitr-backups");
        std::filesystem::remove_all(path_.string() + ".pitr-pre-restore");
    }

    void reopenCollaborators() {
        changefeed_ = std::make_unique<Changefeed>(db_->getRawDB(), nullptr);
        snapshots_ = std::make_unique<transaction::SnapshotManager>(
            *db_, *changefeed_);
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
        pitr_ = std::make_unique<PITRManager>(
            db_.get(), changefeed_.get(), snapshots_.get());
    }

    BaseEntity entity(std::string pk, std::string name) const {
        const auto json = nlohmann::json{{"name", std::move(name)}}.dump();
        auto result = BaseEntity::fromJson(pk, json);
        EXPECT_TRUE(result.isParseSuccessful());
        return result;
    }

    void prepareIndex() {
        ASSERT_TRUE(index_->createIndex("users", "name").ok);
    }

    void stageEntity(const BaseEntity& value,
                     uint64_t tx_id,
                     uint64_t version) {
        auto transaction = db_->beginDurableTransaction();
        ASSERT_TRUE(transaction);
        ASSERT_TRUE(index_->put("users", value, *transaction).ok);
        ASSERT_TRUE(transaction->put(
            storage::makeEntityOCCVersionKey(
                "users", value.getPrimaryKey()),
            storage::encodeEntityOCCVersion(version)));
        HistoryRecord record;
        record.base_key =
            KeySchema::makeRelationalKey("users", value.getPrimaryKey());
        record.timestamp = HLCTimestamp(version);
        record.op = "put";
        record.value = value.serialize();
        record.txn_id = tx_id;
        ASSERT_TRUE(transaction->put(
            HistoryManager::historyKey(record.base_key, record.timestamp),
            HistoryManager::serializeHistoryRecord(record)));
        ASSERT_TRUE(transaction->commit());
    }

    void recordInsert(const BaseEntity& value,
                      uint64_t tx_id,
                      uint64_t version) {
        auto event = makeEvent(
            Changefeed::ChangeEventType::EVENT_PUT,
            value.getPrimaryKey(),
            value.toJson(),
            std::nullopt,
            "INSERT",
            tx_id,
            version);
        ASSERT_EQ(changefeed_->recordEvent(std::move(event)).sequence,
                  changefeed_->getLatestSequence());
    }

    void recordUpdate(const BaseEntity& before,
                      const BaseEntity& after,
                      uint64_t tx_id,
                      uint64_t version) {
        auto event = makeEvent(
            Changefeed::ChangeEventType::EVENT_PUT,
            after.getPrimaryKey(),
            after.toJson(),
            before.toJson(),
            "UPDATE",
            tx_id,
            version);
        changefeed_->recordEvent(std::move(event));
    }

    std::optional<BaseEntity> readEntity(std::string_view pk) const {
        auto value = db_->get(KeySchema::makeRelationalKey("users", pk));
        if (!value || !value.value()) {
            return std::nullopt;
        }
        auto result = BaseEntity::deserialize(pk, *value.value());
        return result.isParseSuccessful()
                   ? std::optional<BaseEntity>{std::move(result)}
                   : std::nullopt;
    }

    std::filesystem::path path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<Changefeed> changefeed_;
    std::unique_ptr<transaction::SnapshotManager> snapshots_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::unique_ptr<PITRManager> pitr_;
};

TEST_F(PITRAtomicRecoveryTest, ReverseRestoresPrimaryIndexOccAndHistoryAcrossReopen) {
    prepareIndex();
    const auto old_value = entity("1", "before");
    const auto new_value = entity("1", "after");
    stageEntity(old_value, 10, 1);
    recordInsert(old_value, 10, 1);
    stageEntity(new_value, 20, 2);
    recordUpdate(old_value, new_value, 20, 2);

    PITRManager::RestoreOptions options;
    options.create_backup = false;
    const auto status = pitr_->restoreToSequence(1, options);
    ASSERT_TRUE(status.ok) << status.message;

    pitr_.reset();
    snapshots_.reset();
    changefeed_.reset();
    index_.reset();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());
    reopenCollaborators();

    const auto restored = readEntity("1");
    ASSERT_TRUE(restored);
    EXPECT_EQ(nlohmann::json::parse(restored->toJson())["name"], "before");
    EXPECT_THAT(index_->scanKeysEqual("users", "name", "before").second,
                ::testing::ElementsAre("1"));
    EXPECT_TRUE(index_->scanKeysEqual("users", "name", "after").second.empty());
    const auto occ = db_->get(
        storage::makeEntityOCCVersionKey("users", "1"));
    ASSERT_TRUE(occ && occ.value());
    EXPECT_EQ(storage::decodeEntityOCCVersion(*occ.value()), 1u);

    const auto history_prefix =
        HistoryManager::historyPrefix(KeySchema::makeRelationalKey("users", "1"));
    size_t history_count = 0;
    ASSERT_TRUE(db_->scanPrefix(
        history_prefix,
        [&](std::string_view, std::string_view) {
            ++history_count;
            return true;
        }));
    EXPECT_EQ(history_count, 1u);
}

TEST_F(PITRAtomicRecoveryTest, LateFailureRollsBackEveryEarlierReplayMutation) {
    prepareIndex();
    const auto a1 = entity("a", "a1");
    const auto a2 = entity("a", "a2");
    const auto b1 = entity("b", "b1");
    const auto b2 = entity("b", "b2");
    stageEntity(a1, 10, 1);
    recordInsert(a1, 10, 1);
    stageEntity(a2, 20, 2);
    recordUpdate(a1, a2, 20, 2);
    stageEntity(b1, 25, 1);
    stageEntity(b2, 30, 2);
    recordUpdate(b1, b2, 30, 2);
    ASSERT_TRUE(db_->del(KeySchema::makeRelationalKey("users", "a")));

    PITRManager::RestoreOptions options;
    options.create_backup = false;
    const auto status = pitr_->restoreToSequence(1, options);
    EXPECT_FALSE(status.ok);
    EXPECT_THAT(status.message, ::testing::HasSubstr("expected after-image"));

    EXPECT_EQ(nlohmann::json::parse(readEntity("b")->toJson())["name"], "b2");
    EXPECT_FALSE(readEntity("a"));
    const auto occ_b = db_->get(
        storage::makeEntityOCCVersionKey("users", "b"));
    ASSERT_TRUE(occ_b && occ_b.value());
    EXPECT_EQ(storage::decodeEntityOCCVersion(*occ_b.value()), 2u);
}

TEST_F(PITRAtomicRecoveryTest, MissingBeforeImageFailsClosedWithoutMutation) {
    prepareIndex();
    const auto original = entity("1", "original");
    stageEntity(original, 10, 1);
    recordInsert(original, 10, 1);

    Changefeed::ChangeEvent update;
    update.type = Changefeed::ChangeEventType::EVENT_PUT;
    update.key = "users:1";
    update.value = R"({"name":"new"})";
    update.after_snapshot = update.value;
    update.metadata = {
        {"collection", "users"}, {"pk", "1"},
        {"cdc_operation", "UPDATE"}, {"tx_id", 20},
        {"entity_version", 2}};
    changefeed_->recordEvent(std::move(update));

    PITRManager::RestoreOptions options;
    options.create_backup = false;
    const auto status = pitr_->restoreToSequence(1, options);
    EXPECT_FALSE(status.ok);
    EXPECT_THAT(status.message, ::testing::HasSubstr("missing its before-image"));
    EXPECT_EQ(nlohmann::json::parse(readEntity("1")->toJson())["name"],
              "original");
}

TEST_F(PITRAtomicRecoveryTest, CorruptHistoryFailsClosed) {
    prepareIndex();
    const auto old_value = entity("1", "old");
    const auto new_value = entity("1", "new");
    stageEntity(old_value, 10, 1);
    recordInsert(old_value, 10, 1);
    stageEntity(new_value, 20, 2);
    recordUpdate(old_value, new_value, 20, 2);
    const auto base = KeySchema::makeRelationalKey("users", "1");
    ASSERT_TRUE(db_->put(
        HistoryManager::historyKey(base, HLCTimestamp(99)),
        std::vector<uint8_t>{'b', 'a', 'd'}));

    PITRManager::RestoreOptions options;
    options.create_backup = false;
    const auto status = pitr_->restoreToSequence(1, options);
    EXPECT_FALSE(status.ok);
    EXPECT_THAT(status.message, ::testing::HasSubstr("corrupt history"));
    EXPECT_EQ(nlohmann::json::parse(readEntity("1")->toJson())["name"], "new");
}

TEST_F(PITRAtomicRecoveryTest, AutoBackupIsARealReopenableCheckpoint) {
    prepareIndex();
    const auto old_value = entity("1", "old");
    const auto new_value = entity("1", "new");
    stageEntity(old_value, 10, 1);
    recordInsert(old_value, 10, 1);
    stageEntity(new_value, 20, 2);
    recordUpdate(old_value, new_value, 20, 2);

    PITRManager::RestoreOptions options;
    options.create_backup = true;
    options.backup_tag = "pre-restore";
    ASSERT_TRUE(pitr_->restoreToSequence(1, options).ok);

    RocksDBWrapper::Config backup_config;
    backup_config.db_path =
        (std::filesystem::path(path_.string() + ".pitr-backups") /
         options.backup_tag)
            .string();
    auto backup = std::make_unique<RocksDBWrapper>(backup_config);
    ASSERT_TRUE(backup->open());
    const auto backup_value =
        backup->get(KeySchema::makeRelationalKey("users", "1"));
    ASSERT_TRUE(backup_value && backup_value.value());
    const auto backup_entity =
        BaseEntity::deserialize("1", *backup_value.value());
    EXPECT_EQ(nlohmann::json::parse(backup_entity.toJson())["name"], "new");
}

TEST_F(PITRAtomicRecoveryTest, RestoreOwnsConcurrentMutationAndRestoreLocks) {
    prepareIndex();
    const auto old_value = entity("1", "old");
    const auto new_value = entity("1", "new");
    stageEntity(old_value, 10, 1);
    recordInsert(old_value, 10, 1);
    stageEntity(new_value, 20, 2);
    recordUpdate(old_value, new_value, 20, 2);

    PITRManager::TestHooks::pauseBeforeCommit();
    std::promise<PITRManager::Status> restore_promise;
    auto restore = restore_promise.get_future();
    std::thread restore_thread([&] {
        PITRManager::RestoreOptions options;
        options.create_backup = false;
        restore_promise.set_value(pitr_->restoreToSequence(1, options));
    });
    ASSERT_TRUE(PITRManager::TestHooks::waitUntilCommitPaused(5000));

    PITRManager::RestoreOptions second_options;
    second_options.create_backup = false;
    EXPECT_FALSE(pitr_->restoreToSequence(1, second_options).ok);

    std::promise<void> writer_started;
    auto started = writer_started.get_future();
    std::promise<bool> writer_result;
    auto writer = writer_result.get_future();
    std::thread writer_thread([&] {
        writer_started.set_value();
        writer_result.set_value(db_->put("concurrent", "blocked"));
    });
    started.wait();
    EXPECT_EQ(writer.wait_for(50ms), std::future_status::timeout);

    PITRManager::TestHooks::resumeCommit();
    restore_thread.join();
    writer_thread.join();
    EXPECT_TRUE(restore.get().ok);
    EXPECT_TRUE(writer.get());
}

TEST(PITRIdentityContract, PartialReplayLimitIsRejected) {
    const auto path = uniquePath();
    RocksDBWrapper::Config config;
    config.db_path = path.string();
    auto db = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    auto feed = std::make_unique<Changefeed>(db->getRawDB(), nullptr);
    auto snapshots =
        std::make_unique<transaction::SnapshotManager>(*db, *feed);
    auto manager =
        std::make_unique<PITRManager>(db.get(), feed.get(), snapshots.get());
    feed->recordEvent(makeEvent(
        Changefeed::ChangeEventType::EVENT_PUT,
        "1", R"({"name":"one"})", std::nullopt, "INSERT", 1, 1));
    feed->recordEvent(makeEvent(
        Changefeed::ChangeEventType::EVENT_PUT,
        "1", R"({"name":"two"})", R"({"name":"one"})",
        "UPDATE", 2, 2));

    PITRManager::RestoreOptions options;
    options.create_backup = false;
    options.max_events_to_replay = 1;
    const auto status = manager->restoreToSequence(0, options);
    EXPECT_FALSE(status.ok);
    EXPECT_THAT(status.message, ::testing::HasSubstr("partial restore"));
    db.reset();
    std::filesystem::remove_all(path);
}

}  // namespace
