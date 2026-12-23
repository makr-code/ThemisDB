#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "sharding/entity_wal_outbox.h"
#include "storage/base_entity.h"
#include "storage/entity_wal_outbox_schema.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

using json = nlohmann::json;
using namespace themis;

class ScopedEnvVar {
public:
    explicit ScopedEnvVar(const char* name, const char* value)
        : name_(name) {
        if (const char* previous = std::getenv(name)) {
            previous_ = previous;
        }
        set(value);
    }

    ~ScopedEnvVar() {
        set(previous_ ? previous_->c_str() : nullptr);
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

    [[nodiscard]] static bool isSet(const char* name) {
        const char* value = std::getenv(name);
        return value && value[0] != '\0';
    }

private:
    void set(const char* value) const {
#if defined(_WIN32)
        (void)::_putenv_s(name_, value ? value : "");
#else
        if (value) {
            (void)::setenv(name_, value, 1);
        } else {
            (void)::unsetenv(name_);
        }
#endif
    }

    const char* name_;
    std::optional<std::string> previous_;
};

template <class Predicate>
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return predicate();
}

class EntityWALOutboxTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        bool allocated = false;
        for (size_t attempt = 0; attempt < 100; ++attempt) {
            root_ = std::filesystem::current_path() /
                ("entity-wal-outbox-test-" +
                 std::to_string(
                     std::chrono::steady_clock::now()
                         .time_since_epoch().count()) + "-" +
                 std::to_string(sequence.fetch_add(1)));
            std::error_code ignored;
            if (!std::filesystem::exists(root_, ignored)) {
                allocated = true;
                break;
            }
        }
        ASSERT_TRUE(allocated);

        RocksDBWrapper::Config config;
        config.db_path = root_.string();
        config.enable_statistics = false;
        storage_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());
        secondary_index_ =
            std::make_shared<SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<VectorIndexManager>(*storage_);
        transactions_ = std::make_shared<TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);

        wal_config_.wal_directory =
            (root_ / "logical-wal").string();
    }

    void TearDown() override {
        transactions_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        storage_.reset();
        std::filesystem::remove_all(root_);
    }

    BaseEntity entity(std::string primary_key, std::string value) const {
        BaseEntity result;
        result.setPrimaryKey(std::move(primary_key));
        result.setField("value", std::move(value));
        return result;
    }

    json insertPayload(const BaseEntity& value) const {
        return {
            {"representation", "entity-v1"},
            {"collection", "outbox"},
            {"primary_key", value.getPrimaryKey()},
            {"entity", json::parse(value.toJson())},
        };
    }

    json deletePayload(std::string primary_key) const {
        return {
            {"representation", "entity-v1"},
            {"collection", "outbox"},
            {"primary_key", std::move(primary_key)},
        };
    }

    [[nodiscard]] bool valueExists(std::string_view key) const {
        const auto value = storage_->get(key);
        return value && value.value().has_value();
    }

    std::filesystem::path root_;
    themis::sharding::WALManagerConfig wal_config_;
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<GraphIndexManager> graph_index_;
    std::shared_ptr<VectorIndexManager> vector_index_;
    std::shared_ptr<TransactionManager> transactions_;
};

TEST_F(EntityWALOutboxTest, StagesCanonicalEntityVersionsForPutAndDeletes) {
    const auto value = entity("existing", "first");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);

    ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
    uint64_t put_operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(value).dump(), put_operation_id).ok);

    ASSERT_TRUE(transaction->eraseEntity("outbox", "existing").ok);
    uint64_t delete_operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "DELETE", deletePayload("existing").dump(), delete_operation_id).ok);

    ASSERT_TRUE(transaction->eraseEntity("outbox", "absent").ok);
    uint64_t absent_delete_operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "DELETE", deletePayload("absent").dump(),
        absent_delete_operation_id).ok);
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    const auto read_version = [&](uint64_t operation_id) {
        const auto pending =
            storage_->get(
                themis::storage::entityWALOutboxPendingKey(operation_id));
        EXPECT_TRUE(pending);
        if (!pending) {
            return uint64_t{0};
        }
        EXPECT_TRUE(pending.value().has_value());
        if (!pending.value()) {
            return uint64_t{0};
        }
        const auto record =
            json::parse(pending.value()->begin(), pending.value()->end());
        return record.at("wal_entry")
            .at("data")
            .at("entity_version")
            .get<uint64_t>();
    };

    EXPECT_EQ(read_version(put_operation_id), 1u);
    EXPECT_EQ(read_version(delete_operation_id), 2u);
    EXPECT_EQ(read_version(absent_delete_operation_id), 0u);
}

TEST_F(EntityWALOutboxTest, RollbackRemovesEntityAndTransactionOwnedSequence) {
    const auto value = entity("rolled-back", "first");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity("outbox", value).ok);

    uint64_t operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(value).dump(), operation_id).ok);
    EXPECT_EQ(operation_id, 1u);
    EXPECT_FALSE(valueExists(
        KeySchema::makeRelationalKey("outbox", "rolled-back")));
    EXPECT_FALSE(valueExists(
        themis::storage::entityWALOutboxPendingKey(operation_id)));

    ASSERT_EQ(
        transactions_->rollbackTransactionOutcome(transaction_id),
        TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_FALSE(valueExists(
        KeySchema::makeRelationalKey("outbox", "rolled-back")));
    EXPECT_FALSE(valueExists(
        themis::storage::entityWALOutboxPendingKey(operation_id)));
    EXPECT_FALSE(valueExists(
        themis::storage::kEntityWALOutboxSequenceKey));
}

TEST_F(EntityWALOutboxTest,
       RestartReusesWalAppendAndPublishesInOperationOrder) {
    auto first = entity("first", "one");
    auto second = entity("second", "two");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);

    ASSERT_TRUE(transaction->putEntity("outbox", first).ok);
    uint64_t first_operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(first).dump(), first_operation_id).ok);
    ASSERT_TRUE(transaction->putEntity("outbox", second).ok);
    uint64_t second_operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(second).dump(), second_operation_id).ok);
    EXPECT_EQ(first_operation_id, 1u);
    EXPECT_EQ(second_operation_id, 2u);
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    const auto pending =
        storage_->get(
            themis::storage::entityWALOutboxPendingKey(first_operation_id));
    ASSERT_TRUE(pending);
    ASSERT_TRUE(pending.value().has_value());
    const auto encoded =
        json::parse(pending.value()->begin(), pending.value()->end());
    ASSERT_EQ(encoded.at("state"), "pending");

    themis::sharding::WALEntry already_appended;
    already_appended.type = themis::sharding::WALEntryType::INSERT;
    already_appended.timestamp =
        encoded.at("created_at_ms").get<uint64_t>();
    already_appended.transaction_id =
        encoded.at("wal_entry").at("transaction_id").get<std::string>();
    already_appended.data = encoded.at("wal_entry").at("data");

    themis::sharding::LSN first_lsn;
    {
        auto wal = std::make_shared<themis::sharding::WALManager>(
            wal_config_);
        first_lsn = wal->appendIdempotent(already_appended);
        ASSERT_TRUE(wal->flushDurable());
    }

    auto reopened_wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, reopened_wal);
    const auto publication = relay->publishPending();
    EXPECT_EQ(publication.records_published, 2u);
    ASSERT_TRUE(publication.tail_lsn.has_value());

    const auto entries =
        reopened_wal->readRange(reopened_wal->getOldestLSN());
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries.front().lsn, first_lsn);
    EXPECT_TRUE(entries.front().lsn < entries.back().lsn);
    EXPECT_EQ(
        entries.front().transaction_id,
        themis::storage::entityWALOutboxTransactionId(1));
    EXPECT_EQ(
        entries.back().transaction_id,
        themis::storage::entityWALOutboxTransactionId(2));
    EXPECT_FALSE(entries.front().data.contains("batch_id"));
    EXPECT_FALSE(valueExists(
        themis::storage::entityWALOutboxPendingKey(first_operation_id)));
    EXPECT_FALSE(valueExists(
        themis::storage::entityWALOutboxPendingKey(second_operation_id)));

    const auto published_first =
        storage_->get(
            themis::storage::entityWALOutboxPublishedKey(
                first_operation_id));
    ASSERT_TRUE(published_first);
    ASSERT_TRUE(published_first.value().has_value());
    const auto published_json =
        json::parse(
            published_first.value()->begin(),
            published_first.value()->end());
    EXPECT_EQ(published_json.at("state"), "published");
    EXPECT_EQ(
        published_json.at("wal_lsn").get<std::string>(),
        first_lsn.toString());

    const auto repeated = relay->publishPending();
    EXPECT_EQ(repeated.records_published, 0u);
    EXPECT_EQ(
        reopened_wal->readRange(reopened_wal->getOldestLSN()).size(),
        2u);
}

TEST_F(EntityWALOutboxTest,
       RelayStartupRejectsPublishedStateMissingRecoveredWALIdentity) {
    const auto value = entity("missing-recovered-wal", "one");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
    uint64_t operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(value).dump(), operation_id).ok);
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    {
        auto wal =
            std::make_shared<themis::sharding::WALManager>(wal_config_);
        auto relay =
            std::make_shared<themis::sharding::EntityWALOutboxRelay>(
                storage_, wal);
        const auto publication = relay->publishThrough(operation_id);
        ASSERT_TRUE(publication.tail_lsn.has_value());
    }

    std::error_code ignored;
    ASSERT_TRUE(std::filesystem::remove_all(
        wal_config_.wal_directory, ignored) > 0);
    auto reopened_wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    auto reopened_relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, reopened_wal);
    EXPECT_THROW(reopened_relay->start(), std::runtime_error);
}

TEST_F(EntityWALOutboxTest, PublishThroughCrossesConfiguredScanBound) {
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    uint64_t target_operation_id = 0;
    for (size_t index = 0; index < 5; ++index) {
        const auto value =
            entity("bounded-" + std::to_string(index), "value");
        ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
        uint64_t operation_id = 0;
        ASSERT_TRUE(transaction->stageEntityWALOutbox(
            "INSERT", insertPayload(value).dump(), operation_id).ok);
        target_operation_id = operation_id;
    }
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    auto wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    themis::sharding::EntityWALOutboxRelayConfig relay_config;
    relay_config.max_scan_records = 2;
    themis::sharding::EntityWALOutboxRelay relay(
        storage_, wal, relay_config);
    const auto publication =
        relay.publishThrough(target_operation_id);
    EXPECT_EQ(publication.records_published, 5u);
    ASSERT_TRUE(publication.tail_lsn.has_value());
    EXPECT_TRUE(publication.published_lsns.empty());
    EXPECT_EQ(
        wal->readRange(wal->getOldestLSN()).size(),
        5u);
}

TEST_F(EntityWALOutboxTest, StagesAndPublishesPrimaryTransactionBatchIdentity) {
    auto first = entity("batch-first", "one");
    auto second = entity("batch-second", "two");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);

    const std::string batch_id =
        std::to_string(transaction->getId());
    for (size_t index = 0; index < 2; ++index) {
        auto& value = index == 0 ? first : second;
        ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
        auto payload = insertPayload(value);
        payload["batch_id"] = batch_id;
        payload["batch_index"] = index;
        payload["batch_size"] = 2u;
        uint64_t operation_id = 0;
        ASSERT_TRUE(transaction->stageEntityWALOutbox(
            "INSERT", payload.dump(), operation_id).ok);
    }
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    auto wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    themis::sharding::EntityWALOutboxRelay relay(storage_, wal);
    ASSERT_EQ(relay.publishPending().records_published, 2u);
    const auto entries =
        wal->readRange(wal->getOldestLSN());
    ASSERT_EQ(entries.size(), 2u);
    for (size_t index = 0; index < entries.size(); ++index) {
        EXPECT_EQ(
            entries[index].data.at("batch_id").get<std::string>(),
            batch_id);
        EXPECT_EQ(
            entries[index].data.at("batch_index").get<size_t>(),
            index);
        EXPECT_EQ(entries[index].data.at("batch_size").get<size_t>(), 2u);
    }
}

TEST_F(EntityWALOutboxTest, RejectsPartialBatchIdentityBeforeStaging) {
    auto value = entity("partial-batch-identity", "one");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity("outbox", value).ok);

    auto payload = insertPayload(value);
    payload["batch_id"] = "transaction-partial";
    uint64_t operation_id = 0;
    const auto status = transaction->stageEntityWALOutbox(
        "INSERT", payload.dump(), operation_id);
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(operation_id, 0u);
    ASSERT_EQ(
        transactions_->rollbackTransactionOutcome(transaction_id),
        TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_FALSE(valueExists(
        KeySchema::makeRelationalKey(
            "outbox", "partial-batch-identity")));
}

TEST_F(EntityWALOutboxTest,
       ConflictingStableIdDoesNotAppendAnotherWalRecord) {
    auto wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    themis::sharding::WALEntry entry;
    entry.type = themis::sharding::WALEntryType::INSERT;
    entry.transaction_id =
        themis::storage::entityWALOutboxTransactionId(7);
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", "outbox"},
        {"primary_key", "stable"},
        {"entity", {{"value", "original"}}},
    };
    const auto lsn = wal->appendIdempotent(entry);
    EXPECT_EQ(wal->appendIdempotent(entry), lsn);

    entry.data["entity"]["value"] = "conflict";
    EXPECT_THROW((void)wal->appendIdempotent(entry), std::runtime_error);
    EXPECT_EQ(
        wal->readRange(wal->getOldestLSN()).size(),
        1u);
}

TEST_F(EntityWALOutboxTest, PublishPendingMakesProgressAcrossByteBoundedBatches) {
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);

    for (size_t index = 0; index < 3; ++index) {
        const auto value =
            entity("bounded-" + std::to_string(index),
                   std::string(512, static_cast<char>('a' + index)));
        ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
        uint64_t operation_id = 0;
        ASSERT_TRUE(transaction->stageEntityWALOutbox(
            "INSERT", insertPayload(value).dump(), operation_id).ok);
    }
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    auto wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    themis::sharding::EntityWALOutboxRelay relay(
        storage_, wal,
        themis::sharding::EntityWALOutboxRelayConfig{
            .max_scan_records = 10,
            .max_scan_bytes = 900,
        });
    const auto result = relay.publishPending();
    EXPECT_EQ(result.records_published, 3u);
    EXPECT_EQ(
        wal->readRange(wal->getOldestLSN()).size(),
        3u);
}

TEST_F(EntityWALOutboxTest, WorkerRetriesAfterTransientWalFsyncFailure) {
    const auto value = entity("worker-retry", "durable");
    const auto transaction_id = transactions_->beginTransaction();
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity("outbox", value).ok);
    uint64_t operation_id = 0;
    ASSERT_TRUE(transaction->stageEntityWALOutbox(
        "INSERT", insertPayload(value).dump(), operation_id).ok);
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);

    // Buffer the append, then exercise the relay's explicit durability
    // confirmation. The one-shot fsync failure occurs after the physical
    // append, so the retry must reuse that idempotent WAL identity.
    wal_config_.sync_on_write = false;
    auto wal =
        std::make_shared<themis::sharding::WALManager>(wal_config_);
    themis::sharding::EntityWALOutboxRelay relay(
        storage_, wal,
        themis::sharding::EntityWALOutboxRelayConfig{
            .poll_interval_ms = 60'000,
            .retry_backoff_initial_ms = 100,
            .retry_backoff_max_ms = 100,
        });
    ScopedEnvVar fail_fsync("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");

    relay.start();
    relay.notify();
    ASSERT_TRUE(waitUntil(
        [] {
            return !ScopedEnvVar::isSet(
                "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE");
        },
        std::chrono::seconds(5)));
    ASSERT_TRUE(waitUntil(
        [&] {
            return valueExists(
                       themis::storage::entityWALOutboxPublishedKey(
                           operation_id));
        },
        std::chrono::seconds(5)));

    relay.stop();
    relay.stop();
    EXPECT_FALSE(valueExists(
        themis::storage::entityWALOutboxPendingKey(operation_id)));
    EXPECT_EQ(
        wal->readRange(wal->getOldestLSN()).size(),
        1u);
}

}  // namespace
