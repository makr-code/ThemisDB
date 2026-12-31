#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "cdc/changefeed.h"
#include "cdc/outbox.h"
#include "server/transaction_api_handler.h"
#include "storage/base_entity.h"
#include "storage/entity_wal_outbox_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/crash_recovery_manager.h"
#include "transaction/saga.h"
#include "transaction/transaction_manager.h"

#include <rocksdb/env.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>

namespace themis {
namespace {

class WalAppendFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_relaxed);
    }

    void disarm() noexcept {
        armed_.store(false, std::memory_order_relaxed);
    }

    bool shouldFail() noexcept {
        if (!armed_.load(std::memory_order_relaxed)) {
            return false;
        }
        triggered_.store(true, std::memory_order_relaxed);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class FaultInjectingWalFile final : public rocksdb::WritableFileWrapper {
public:
    FaultInjectingWalFile(std::unique_ptr<rocksdb::WritableFile> target,
                          WalAppendFailure& failure)
        : rocksdb::WritableFileWrapper(target.get())
        , target_(std::move(target))
        , failure_(failure) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        if (failure_.shouldFail()) {
            return rocksdb::Status::IOError("injected transaction WAL append failure");
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    WalAppendFailure& failure_;
};

class FaultInjectingWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit FaultInjectingWalEnv(WalAppendFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default())
        , failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        constexpr std::string_view wal_suffix = ".log";
        if (!status.ok() || filename.size() < wal_suffix.size() ||
            filename.compare(filename.size() - wal_suffix.size(),
                             wal_suffix.size(), wal_suffix) != 0) {
            return status;
        }

        *result = std::make_unique<FaultInjectingWalFile>(
            std::move(*result), failure_);
        return status;
    }

private:
    WalAppendFailure& failure_;
};

class TransactionFinalizationTest : public ::testing::Test {
protected:
    virtual rocksdb::Env* testEnv() { return nullptr; }
    virtual void configureDb(RocksDBWrapper::Config&) {}

    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto nonce = static_cast<uint64_t>(
                std::chrono::steady_clock::now().time_since_epoch().count());
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis-transaction-finalization-" +
                 std::to_string(nonce) + "-" + std::to_string(random()) + "-" +
                 std::to_string(sequence.fetch_add(1)));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                test_dir_ = candidate;
                owns_test_dir_ = true;
                break;
            }
            ASSERT_FALSE(error)
                << "Unable to create isolated transaction test directory: "
                << error.message();
        }
        ASSERT_TRUE(owns_test_dir_)
            << "Unable to allocate a unique transaction test directory";

        RocksDBWrapper::Config config;
        config.db_path = test_dir_.string();
        config.env = testEnv();
        configureDb(config);
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_ = std::make_unique<GraphIndexManager>(*db_);
        vector_ = std::make_unique<VectorIndexManager>(*db_);
        manager_ = std::make_shared<TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
    }

    void TearDown() override {
        manager_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        if (owns_test_dir_) {
            std::error_code ignored;
            std::filesystem::remove_all(test_dir_, ignored);
            owns_test_dir_ = false;
        }
    }

    bool entityExists(std::string_view key) const {
        auto read = db_->get(key);
        return read && read.value().has_value();
    }

    std::filesystem::path test_dir_;
    bool owns_test_dir_{false};
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_;
    std::unique_ptr<GraphIndexManager> graph_;
    std::unique_ptr<VectorIndexManager> vector_;
    std::shared_ptr<TransactionManager> manager_;
};

class TransactionWalFailureTest : public TransactionFinalizationTest {
protected:
    rocksdb::Env* testEnv() override { return &env_; }
    void configureDb(RocksDBWrapper::Config& config) override {
        config.write_policy = RocksDBWrapper::Config::WritePolicy::WriteCommitted;
        config.force_sync_on_write = true;
    }

    void armWalFailure() noexcept { failure_.arm(); }
    void disarmWalFailure() noexcept { failure_.disarm(); }
    bool walFailureTriggered() const noexcept { return failure_.triggered(); }
    bool primeOutboxSequenceReservation() {
        const auto id = manager_->beginTransaction();
        auto txn = manager_->getTransaction(id);
        if (!txn) {
            return false;
        }
        BaseEntity entity("wal-failure-primer");
        return txn->putEntity("users", entity).ok &&
            manager_->commitTransaction(id).ok;
    }

private:
    WalAppendFailure failure_;
    FaultInjectingWalEnv env_{failure_};
};

TEST_F(TransactionFinalizationTest, CanonicalEntityWALRequiredRejectsUnstagedMutation) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("unstaged");
    entity.setField("value", std::string("must-not-commit"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    const auto commit = manager_->commitTransaction(id);
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_NE(
        commit.message.find("canonical entity WAL outbox coverage mismatch"),
        std::string::npos);
    EXPECT_FALSE(entityExists("rel:users:unstaged"));
    EXPECT_FALSE(entityExists("occ:ver:users:unstaged"));
    EXPECT_FALSE(entityExists(
        std::string(storage::kEntityWALOutboxSequenceKey)));
}

TEST_F(TransactionFinalizationTest, CanonicalEntityWALRequiredCommitsExactOutboxCoverage) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("covered");
    entity.setField("value", std::string("committed"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    const nlohmann::json payload = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "covered"},
        {"entity", nlohmann::json::parse(entity.toJson())},
        {"batch_id", std::to_string(id)},
        {"batch_index", 0u},
        {"batch_size", 1u},
    };
    uint64_t operation_id = 0;
    ASSERT_TRUE(txn->stageEntityWALOutbox(
        "INSERT", payload.dump(), operation_id).ok);
    EXPECT_EQ(operation_id, 1u);

    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::Committed);
    EXPECT_TRUE(entityExists("rel:users:covered"));
    EXPECT_TRUE(entityExists("occ:ver:users:covered"));
    EXPECT_TRUE(entityExists(
        storage::entityWALOutboxPendingKey(operation_id)));
    EXPECT_EQ(
        db_->get(storage::entityWALOutboxPublishedKey(operation_id))
            .value()
            .value_or(std::vector<uint8_t>{})
            .empty(),
        true);
}

TEST_F(
    TransactionFinalizationTest,
    CDCOutboxPublishesOnlyAfterEntityTransactionCommit) {
    Changefeed changefeed(db_->getRawDB(), nullptr);
    cdc::OutboxRelay relay(db_->getRawDB(), nullptr, changefeed);

    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("atomic");
    entity.setField("value", std::string("committed"));
    TransactionManager::Transaction::EntityCDCContext context;
    context.tenant_id = "tenant-a";
    context.principal_id = "writer-a";
    ASSERT_TRUE(txn->putEntity("users", entity, context).ok);

    EXPECT_EQ(relay.relayOnce(), 0u);
    EXPECT_TRUE(changefeed.listEvents().empty());
    EXPECT_FALSE(entityExists("rel:users:atomic"));
    size_t cdc_records_before_commit = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records_before_commit](std::string_view, std::string_view) {
            ++cdc_records_before_commit;
            return true;
        }));
    EXPECT_EQ(cdc_records_before_commit, 0u);

    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;
    EXPECT_TRUE(entityExists("rel:users:atomic"));
    size_t cdc_records_after_commit = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records_after_commit](std::string_view, std::string_view) {
            ++cdc_records_after_commit;
            return true;
        }));
    EXPECT_EQ(cdc_records_after_commit, 1u);
    ASSERT_EQ(relay.relayOnce(), 1u);

    const auto events = changefeed.listEvents();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().key, "users:atomic");
    EXPECT_EQ(events.front().metadata.value("tenant_id", ""), "tenant-a");
    EXPECT_EQ(events.front().metadata.value("collection", ""), "users");
    EXPECT_EQ(events.front().metadata.value("cdc_operation", ""), "INSERT");
    EXPECT_FALSE(events.front().metadata.value("cdc_event_id", "").empty());
    EXPECT_FALSE(events.front().before_snapshot.has_value());
    ASSERT_TRUE(events.front().after_snapshot.has_value());
    EXPECT_EQ(
        nlohmann::json::parse(*events.front().after_snapshot)["value"],
        "committed");
}

TEST_F(
    TransactionFinalizationTest,
    CDCDisabledRejectsEntityAndGraphMutationsWithoutOutbox) {
    manager_->setCDCOutboxEnabled(false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    EXPECT_FALSE(
        txn->putEntity("users", BaseEntity("cdc-disabled-entity")).ok);

    BaseEntity edge("cdc-disabled-edge");
    edge.setField("id", std::string("cdc-disabled-edge"));
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    EXPECT_FALSE(txn->addEdge(edge).ok);

    EXPECT_FALSE(entityExists("rel:users:cdc-disabled-entity"));
    EXPECT_FALSE(entityExists("edge:cdc-disabled-edge"));
    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 0u);
}

TEST_F(TransactionFinalizationTest, DefaultCDCContextOmitsIdentityAndBatch) {
    manager_->setCDCOutboxEnabled(true);
    Changefeed changefeed(db_->getRawDB(), nullptr);
    cdc::OutboxRelay relay(db_->getRawDB(), nullptr, changefeed);

    const auto put_id = manager_->beginTransaction();
    auto put = manager_->getTransaction(put_id);
    ASSERT_NE(put, nullptr);
    BaseEntity entity("default-context");
    ASSERT_TRUE(put->putEntity("users", entity).ok);
    ASSERT_TRUE(manager_->commitTransaction(put_id).ok);

    const auto erase_id = manager_->beginTransaction();
    auto erase = manager_->getTransaction(erase_id);
    ASSERT_NE(erase, nullptr);
    ASSERT_TRUE(erase->eraseEntity("users", "default-context").ok);
    ASSERT_TRUE(manager_->commitTransaction(erase_id).ok);

    ASSERT_EQ(relay.relayOnce(), 2u);
    const auto events = changefeed.listEvents();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].metadata.value("cdc_operation", ""), "INSERT");
    EXPECT_EQ(events[1].metadata.value("cdc_operation", ""), "DELETE");
    for (const auto& event : events) {
        EXPECT_FALSE(event.metadata.contains("tenant_id"));
        EXPECT_FALSE(event.metadata.contains("principal_id"));
        EXPECT_FALSE(event.metadata.contains("batch_id"));
        EXPECT_FALSE(event.metadata.contains("batch_index"));
        EXPECT_FALSE(event.metadata.contains("batch_size"));
    }
}

TEST_F(
    TransactionFinalizationTest,
    MixedEntityGraphCDCCommitIsAtomicAndPreservesSnapshots) {
    const auto seed_id = manager_->beginTransaction();
    auto seed = manager_->getTransaction(seed_id);
    ASSERT_NE(seed, nullptr);
    BaseEntity original_entity("mixed-entity");
    original_entity.setField("value", std::string("before-entity"));
    ASSERT_TRUE(seed->putEntity("users", original_entity).ok);
    ASSERT_TRUE(manager_->commitTransaction(seed_id).ok);

    BaseEntity original_edge("mixed-edge");
    original_edge.setField("id", std::string("mixed-edge"));
    original_edge.setField("_from", std::string("source-old"));
    original_edge.setField("_to", std::string("target-old"));
    original_edge.setField("_graph", std::string("default"));
    ASSERT_TRUE(graph_->addEdge(original_edge).ok);

    Changefeed changefeed(db_->getRawDB(), nullptr);
    cdc::OutboxRelay relay(db_->getRawDB(), nullptr, changefeed);
    ASSERT_EQ(relay.relayOnce(), 1u);
    const size_t seed_event_count = changefeed.listEvents().size();
    size_t seed_cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&seed_cdc_records](std::string_view, std::string_view) {
            ++seed_cdc_records;
            return true;
        }));
    ASSERT_EQ(seed_cdc_records, 1u);

    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity replacement_entity("mixed-entity");
    replacement_entity.setField("value", std::string("after-entity"));
    TransactionManager::Transaction::EntityCDCContext context;
    context.principal_id = "mixed-writer";
    ASSERT_TRUE(txn->putEntity(
        "users", replacement_entity, context).ok);

    BaseEntity replacement_edge("mixed-edge");
    replacement_edge.setField("id", std::string("mixed-edge"));
    replacement_edge.setField("_from", std::string("source-new"));
    replacement_edge.setField("_to", std::string("target-new"));
    replacement_edge.setField("_graph", std::string("default"));
    ASSERT_TRUE(txn->addEdge(replacement_edge).ok);

    EXPECT_EQ(relay.relayOnce(), 0u);
    EXPECT_EQ(changefeed.listEvents().size(), seed_event_count);
    size_t cdc_records_before_commit = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records_before_commit](std::string_view, std::string_view) {
            ++cdc_records_before_commit;
            return true;
        }));
    EXPECT_EQ(cdc_records_before_commit, seed_cdc_records);

    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::Committed);
    ASSERT_EQ(relay.relayOnce(), 2u);

    const auto stored_entity = db_->get("rel:users:mixed-entity");
    ASSERT_TRUE(stored_entity);
    ASSERT_TRUE(stored_entity.value());
    EXPECT_EQ(
        nlohmann::json::parse(
            BaseEntity::deserialize(
                "mixed-entity", *stored_entity.value()).toJson())["value"],
        "after-entity");
    const auto stored_edge = graph_->readEdgeDocument("mixed-edge");
    ASSERT_TRUE(stored_edge);
    EXPECT_EQ(
        BaseEntity::deserialize("mixed-edge", *stored_edge)
            .getFieldAsString("_from"),
        std::optional<std::string>{"source-new"});

    const auto events = changefeed.listEvents();
    ASSERT_EQ(events.size(), seed_event_count + 2u);
    const auto entity_event = std::find_if(
        events.rbegin(), events.rend(),
        [](const auto& event) {
            return event.key == "users:mixed-entity";
        });
    ASSERT_NE(entity_event, events.rend());
    EXPECT_EQ(entity_event->metadata.value("collection", ""), "users");
    EXPECT_EQ(entity_event->metadata.value("pk", ""), "mixed-entity");
    EXPECT_EQ(
        entity_event->metadata.value("cdc_operation", ""), "UPDATE");
    EXPECT_EQ(
        entity_event->metadata.value("principal_id", ""), "mixed-writer");
    EXPECT_EQ(
        entity_event->metadata.value("entity_version", 0u), 2u);
    ASSERT_TRUE(entity_event->before_snapshot);
    ASSERT_TRUE(entity_event->after_snapshot);
    EXPECT_EQ(
        nlohmann::json::parse(*entity_event->before_snapshot)["value"],
        "before-entity");
    EXPECT_EQ(
        nlohmann::json::parse(*entity_event->after_snapshot)["value"],
        "after-entity");

    const auto graph_event = std::find_if(
        events.begin(), events.end(),
        [](const auto& event) {
            return event.key ==
                "graph-v1/default/edges:mixed-edge";
        });
    ASSERT_NE(graph_event, events.end());
    EXPECT_EQ(
        graph_event->metadata.value("collection", ""),
        "graph-v1/default/edges");
    EXPECT_EQ(graph_event->metadata.value("pk", ""), "mixed-edge");
    EXPECT_EQ(
        graph_event->metadata.value("cdc_operation", ""), "UPDATE");
    EXPECT_EQ(
        graph_event->metadata.value("tx_id", uint64_t{0}),
        id);
    ASSERT_TRUE(graph_event->before_snapshot);
    ASSERT_TRUE(graph_event->after_snapshot);
    EXPECT_EQ(
        nlohmann::json::parse(*graph_event->before_snapshot)["_from"],
        "source-old");
    EXPECT_EQ(
        nlohmann::json::parse(*graph_event->after_snapshot)["_from"],
        "source-new");

    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 3u);
}

TEST_F(
    TransactionFinalizationTest,
    MixedEntityGraphCDCRollbackPublishesNothing) {
    Changefeed changefeed(db_->getRawDB(), nullptr);
    cdc::OutboxRelay relay(db_->getRawDB(), nullptr, changefeed);

    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("mixed-rollback-entity");
    entity.setField("value", std::string("rolled-back"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    BaseEntity edge("mixed-rollback-edge");
    edge.setField("id", std::string("mixed-rollback-edge"));
    edge.setField("_from", std::string("rollback-source"));
    edge.setField("_to", std::string("rollback-target"));
    edge.setField("_graph", std::string("default"));
    ASSERT_TRUE(txn->addEdge(edge).ok);

    EXPECT_EQ(relay.relayOnce(), 0u);
    ASSERT_TRUE(manager_->rollbackTransaction(id));
    EXPECT_EQ(relay.relayOnce(), 0u);
    EXPECT_TRUE(changefeed.listEvents().empty());
    EXPECT_FALSE(entityExists("rel:users:mixed-rollback-entity"));
    EXPECT_FALSE(entityExists("edge:mixed-rollback-edge"));
    EXPECT_FALSE(entityExists(
        "graph:out:rollback-source:mixed-rollback-edge"));
    EXPECT_FALSE(entityExists(
        "graph:in:rollback-target:mixed-rollback-edge"));
    EXPECT_FALSE(entityExists("cdc_outbox_sequence"));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 0u);
}

TEST_F(TransactionFinalizationTest, CanonicalGraphCommitStagesDataIndexCDCAndOutbox) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    BaseEntity edge("graph-edge");
    edge.setField("id", std::string("graph-edge"));
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    edge.setField("_graph", std::string("default"));
    ASSERT_TRUE(txn->addEdge(edge).ok);

    uint64_t operation_id = 0;
    const nlohmann::json payload = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "edge"},
        {"object_id", "graph-edge"},
        {"entity", nlohmann::json::parse(edge.toJson())},
    };
    ASSERT_TRUE(txn->stageGraphWALOutbox(
        "INSERT", payload.dump(), operation_id).ok);
    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;

    EXPECT_TRUE(entityExists("edge:graph-edge"));
    EXPECT_TRUE(entityExists("graph:out:source:graph-edge"));
    EXPECT_TRUE(entityExists("graph:in:target:graph-edge"));
    EXPECT_TRUE(entityExists(
        storage::entityWALOutboxPendingKey(operation_id)));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 1u);
}

TEST_F(
    TransactionFinalizationTest,
    TransactionalGraphMutationsExposeExactPredecessorForNotifications) {
    BaseEntity original("notification-edge");
    original.setField("id", std::string("notification-edge"));
    original.setField("_from", std::string("old-source"));
    original.setField("_to", std::string("old-target"));
    ASSERT_TRUE(graph_->addEdge(original).ok);

    const auto replace_id = manager_->beginTransaction();
    auto replace = manager_->getTransaction(replace_id);
    ASSERT_NE(replace, nullptr);
    BaseEntity replacement("notification-edge");
    replacement.setField("id", std::string("notification-edge"));
    replacement.setField("_from", std::string("new-source"));
    replacement.setField("_to", std::string("new-target"));
    TransactionManager::Transaction::GraphMutationOutcome replace_outcome;
    ASSERT_TRUE(replace->addEdge(replacement, replace_outcome).ok);
    ASSERT_TRUE(replace_outcome.previous_from.has_value());
    ASSERT_TRUE(replace_outcome.previous_to.has_value());
    EXPECT_EQ(*replace_outcome.previous_from, "old-source");
    EXPECT_EQ(*replace_outcome.previous_to, "old-target");
    ASSERT_TRUE(manager_->rollbackTransaction(replace_id));

    const auto delete_id = manager_->beginTransaction();
    auto remove = manager_->getTransaction(delete_id);
    ASSERT_NE(remove, nullptr);
    TransactionManager::Transaction::GraphMutationOutcome delete_outcome;
    ASSERT_TRUE(remove->deleteEdge(
        "notification-edge", delete_outcome).ok);
    ASSERT_TRUE(delete_outcome.previous_from.has_value());
    ASSERT_TRUE(delete_outcome.previous_to.has_value());
    EXPECT_EQ(*delete_outcome.previous_from, "old-source");
    EXPECT_EQ(*delete_outcome.previous_to, "old-target");

    ASSERT_TRUE(manager_->rollbackTransaction(delete_id));
}

TEST_F(TransactionFinalizationTest, CanonicalGraphCoverageMismatchRollsBack) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    BaseEntity edge("uncovered-edge");
    edge.setField("id", std::string("uncovered-edge"));
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    ASSERT_TRUE(txn->addEdge(edge).ok);

    const auto commit = manager_->commitTransaction(id);
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_NE(
        commit.message.find("canonical graph WAL outbox coverage mismatch"),
        std::string::npos);
    EXPECT_FALSE(entityExists("edge:uncovered-edge"));
    EXPECT_FALSE(entityExists("graph:out:source:uncovered-edge"));
    EXPECT_FALSE(entityExists(
        std::string(storage::kEntityWALOutboxSequenceKey)));
}

TEST_F(TransactionFinalizationTest, CanonicalEntityWALCoverageRestoresAcrossSavepoint) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->setSavePoint().ok);

    BaseEntity entity("savepoint-covered");
    entity.setField("value", std::string("rolled-back"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    const nlohmann::json payload = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "savepoint-covered"},
        {"entity", nlohmann::json::parse(entity.toJson())},
    };
    uint64_t operation_id = 0;
    ASSERT_TRUE(txn->stageEntityWALOutbox(
        "INSERT", payload.dump(), operation_id).ok);
    ASSERT_TRUE(txn->rollbackToSavePoint().ok);

    const auto commit = manager_->commitTransaction(id);
    ASSERT_TRUE(commit.ok) << commit.message;
    EXPECT_FALSE(entityExists("rel:users:savepoint-covered"));
    EXPECT_FALSE(entityExists(
        storage::entityWALOutboxPendingKey(operation_id)));
    EXPECT_FALSE(entityExists(
        std::string(storage::kEntityWALOutboxSequenceKey)));
}

TEST_F(TransactionFinalizationTest, SavepointPopFailureKeepsRetryStackDeterministic) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->setSavePoint().ok);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("savepoint-pop-retry")).ok);

    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::SavepointPop);
    auto failed = txn->popSavePoint();
    EXPECT_FALSE(failed.ok);
    EXPECT_NE(failed.message.find("retry is required"), std::string::npos);
    EXPECT_EQ(txn->pendingTestStorageFaults(), 0u);
    const auto blocked_commit = txn->commit();
    EXPECT_FALSE(blocked_commit.ok);
    EXPECT_EQ(blocked_commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::NotAttempted);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_FALSE(txn->rollbackToSavePoint().ok)
        << "a different savepoint operation must not supersede the retry";

    EXPECT_TRUE(txn->popSavePoint().ok);
    ASSERT_TRUE(txn->commit().ok);
    EXPECT_TRUE(entityExists("rel:users:savepoint-pop-retry"));
}

TEST_F(TransactionFinalizationTest,
       SavepointRollbackFailureRetainsExactOperationForRetry) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->createSavepoint("before-retry").ok);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("savepoint-rollback-retry")).ok);

    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::SavepointRollback);
    auto failed = txn->rollbackToSavepoint("before-retry");
    EXPECT_FALSE(failed.ok);
    EXPECT_NE(failed.message.find("retry is required"), std::string::npos);
    EXPECT_TRUE(txn->hasSavepoint("before-retry"));
    EXPECT_FALSE(txn->releaseSavepoint("before-retry").ok);

    EXPECT_TRUE(txn->rollbackToSavepoint("before-retry").ok);
    EXPECT_FALSE(txn->hasSavepoint("before-retry"));
    ASSERT_TRUE(txn->commit().ok);
    EXPECT_FALSE(entityExists("rel:users:savepoint-rollback-retry"));
}

TEST_F(TransactionFinalizationTest,
       SavepointRetryStateMayBeDiscardedByWholeTransactionRollback) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->setSavePoint().ok);
    ASSERT_TRUE(txn->putEntity(
        "users", BaseEntity("savepoint-retry-aborted")).ok);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::SavepointPop);
    EXPECT_FALSE(txn->popSavePoint().ok);

    EXPECT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:savepoint-retry-aborted"));
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
}

TEST_F(TransactionFinalizationTest, CanonicalEntityWALRejectsDuplicateCoverage) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    BaseEntity first("wal-identity-first");
    first.setField("value", std::string("first"));
    BaseEntity second("wal-identity-second");
    second.setField("value", std::string("second"));
    ASSERT_TRUE(txn->putEntity("users", first).ok);
    ASSERT_TRUE(txn->putEntity("users", second).ok);

    const nlohmann::json first_payload = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", first.getPrimaryKey()},
        {"entity", nlohmann::json::parse(first.toJson())},
    };
    uint64_t operation_id = 0;
    ASSERT_TRUE(txn->stageEntityWALOutbox(
        "INSERT", first_payload.dump(), operation_id).ok);
    const auto duplicate = txn->stageEntityWALOutbox(
        "INSERT", first_payload.dump(), operation_id);
    EXPECT_FALSE(duplicate.ok);
    EXPECT_NE(
        duplicate.message.find("does not exactly match one staged entity mutation"),
        std::string::npos);
    EXPECT_EQ(
        manager_->commitTransaction(id).finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:wal-identity-first"));
    EXPECT_FALSE(entityExists("rel:users:wal-identity-second"));
}

TEST_F(TransactionFinalizationTest, CanonicalEntityWALRejectsMismatchedTypeAndBody) {
    manager_->setEntityWALOutboxRequired(true);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("wal-identity-body");
    entity.setField("value", std::string("canonical"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    uint64_t operation_id = 0;

    const nlohmann::json wrong_type = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", entity.getPrimaryKey()},
    };
    EXPECT_FALSE(txn->stageEntityWALOutbox(
        "DELETE", wrong_type.dump(), operation_id).ok);

    auto wrong_body = nlohmann::json::parse(entity.toJson());
    wrong_body["value"] = "different";
    const nlohmann::json wrong_payload = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", entity.getPrimaryKey()},
        {"entity", wrong_body},
    };
    EXPECT_FALSE(txn->stageEntityWALOutbox(
        "INSERT", wrong_payload.dump(), operation_id).ok);
    EXPECT_FALSE(entityExists("rel:users:wal-identity-body"));
    EXPECT_EQ(
        manager_->commitTransaction(id).finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
}

TEST_F(TransactionFinalizationTest, DirectMovePreservesCanonicalEntityWALPolicy) {
    manager_->setEntityWALOutboxRequired(true);
    auto source = manager_->begin();
    BaseEntity entity("wal-policy-moved");
    entity.setField("value", std::string("must-not-bypass"));
    ASSERT_TRUE(source.putEntity("users", entity).ok);

    auto moved = std::move(source);
    const auto commit = moved.commit();
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:wal-policy-moved"));
}

TEST_F(TransactionFinalizationTest, DirectMovePreservesDDLGenerationFence) {
    ASSERT_TRUE(db_->put("idxddl:generation", std::string_view("7")));
    auto source = manager_->begin();
    auto moved = std::move(source);
    BaseEntity entity("ddl-fence-moved");
    entity.setField("value", std::string("allowed"));
    EXPECT_TRUE(moved.putEntity("users", entity).ok);
    EXPECT_TRUE(moved.commit().ok);
    EXPECT_TRUE(entityExists("rel:users:ddl-fence-moved"));
}

TEST_F(TransactionFinalizationTest, CommitRechecksDDLGenerationBeforePersistence) {
    ASSERT_TRUE(db_->put("idxddl:generation", std::string_view("7")));
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("ddl-fence-commit");
    entity.setField("value", std::string("must-not-commit"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    ASSERT_TRUE(db_->put("idxddl:generation", std::string_view("8")));

    const auto commit = manager_->commitTransaction(id);
    EXPECT_FALSE(commit.ok);
    EXPECT_NE(commit.message.find("DDL generation changed"),
              std::string::npos);
    EXPECT_EQ(
        commit.finalization_outcome,
        TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:ddl-fence-commit"));
}

TEST_F(TransactionFinalizationTest, CanonicalStorageGateRejectsDirectAndBatchBypass) {
    db_->requireCanonicalEntityWAL();

    EXPECT_FALSE(db_->put(
        "rpc:raw:bypass",
        std::string_view("{\"value\":\"must-not-commit\"}")));
    auto batch = db_->createWriteBatch();
    ASSERT_NE(batch, nullptr);
    batch->put(
        "rpc:raw:batch-bypass",
        std::vector<uint8_t>{'x'});
    EXPECT_FALSE(batch->commit());
    EXPECT_FALSE(db_->putBlob(
        "rpc:raw:blob-bypass",
        std::vector<uint8_t>{'x'}));
    auto raw_transaction = db_->beginTransaction();
    ASSERT_NE(raw_transaction, nullptr);
    ASSERT_TRUE(raw_transaction->put(
        "rpc:raw:transaction-bypass",
        std::vector<uint8_t>{'x'}));
    EXPECT_FALSE(raw_transaction->commit());
    raw_transaction->rollback();

    BaseEntity edge("canonical-replication-edge");
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    const auto graph_status = graph_->addEdge(edge);
    EXPECT_FALSE(graph_status.ok);

    EXPECT_FALSE(entityExists("rpc:raw:bypass"));
    EXPECT_FALSE(entityExists("rpc:raw:batch-bypass"));
    EXPECT_FALSE(entityExists("rpc:raw:blob-bypass"));
    EXPECT_FALSE(entityExists("rpc:raw:transaction-bypass"));
    EXPECT_THROW(
        TransactionManager::Transaction(
            99u,
            *db_,
            *secondary_,
            *graph_,
            *vector_,
            IsolationLevel::ReadCommitted),
        std::invalid_argument);
}

TEST_F(TransactionFinalizationTest, ConcurrentCommitAndRollbackHaveOnePublisher) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("single-owner");
    entity.setField("value", std::string("staged"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    std::atomic<bool> start{false};
    TransactionManager::Status commit_status;
    TransactionManager::RollbackOutcome rollback_outcome =
        TransactionManager::RollbackOutcome::NotFound;
    std::thread commit_thread([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        commit_status = manager_->commitTransaction(id);
    });
    std::thread rollback_thread([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        rollback_outcome = manager_->rollbackTransactionOutcome(id);
    });
    start.store(true, std::memory_order_release);
    commit_thread.join();
    rollback_thread.join();

    const auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_committed + stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    EXPECT_TRUE(commit_status.ok ||
                commit_status.finalization_outcome ==
                    TransactionManager::FinalizationOutcome::LostDecision ||
                rollback_outcome ==
                    TransactionManager::RollbackOutcome::RolledBack);

    const auto persisted = db_->get("rel:users:single-owner");
    EXPECT_EQ(persisted && persisted.value().has_value(), commit_status.ok);
    EXPECT_EQ(entityExists("rel:users:single-owner"), commit_status.ok);
    EXPECT_FALSE(manager_->rollbackTransaction(id));
}

TEST_F(TransactionFinalizationTest,
       RollbackOutcomeReportsNotFoundWithoutPopulatingAHandle) {
    constexpr TransactionManager::TransactionId missing = 0xFEDCBA9876543210ULL;
    EXPECT_EQ(manager_->rollbackTransactionOutcome(missing),
              TransactionManager::RollbackOutcome::NotFound);
    EXPECT_EQ(manager_->getTransaction(missing), nullptr);
    EXPECT_EQ(manager_->getStats().active_count, 0u);
    EXPECT_FALSE(manager_->rollbackTransaction(missing));
}

TEST_F(TransactionFinalizationTest,
       PrepareFaultPublishesOnlyTheCommitWinnersAbort) {
    manager_->enableCrashRecovery(
        (test_dir_ / "prepare-fault-winner.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity(
        "users", BaseEntity("prepare-fault-winner")).ok);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Prepare);

    const auto commit = manager_->commitTransaction(id);
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:prepare-fault-winner"));
    EXPECT_EQ(manager_->getStats().total_committed, 0u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
}

TEST_F(TransactionFinalizationTest,
       RollbackFaultIsRetriedWithoutDuplicatePublicationOrCounter) {
    manager_->enableCrashRecovery(
        (test_dir_ / "rollback-fault-retry.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    std::size_t compensation_count = 0;
    txn->getSaga().addStep(
        "rollback-fault-once", [&] { ++compensation_count; });
    ASSERT_TRUE(txn->putEntity(
        "users", BaseEntity("rollback-fault-retry")).ok);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Rollback);

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              0u);

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(compensation_count, 1u);
    EXPECT_FALSE(entityExists("rel:users:rollback-fault-retry"));
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
}

TEST_F(TransactionFinalizationTest,
       RetainedHandleReportsCleanupFailureAfterOwnerDestruction) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity(
        "users", BaseEntity("retained-cleanup-failure")).ok);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Rollback);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Rollback);

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    manager_.reset();

    EXPECT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(txn->commit().finalization_outcome,
              TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown);
}

TEST_F(TransactionFinalizationTest,
       CommitFaultRetainsHandleWithUnknownOutcomeUntilResolution) {
    manager_->enableCrashRecovery(
        (test_dir_ / "commit-fault-unknown.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity(
        "users", BaseEntity("commit-fault-unknown")).ok);
    txn->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Commit);

    const auto commit = manager_->commitTransaction(id);
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_EQ(manager_->getStats().total_committed, 0u);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()
                  ->getMetrics().total_commits_logged,
              0u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              0u);

    EXPECT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::CommitOutcomeUnknown);
    EXPECT_EQ(manager_->getStats().total_committed, 0u);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(txn->commit().finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
}

TEST_F(TransactionFinalizationTest, FenceSerializesCommitRollbackAndRevocation) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fenced-race")).ok);

    std::mutex policy_mutex;
    std::mutex coordination_mutex;
    std::condition_variable cv;
    bool acquired = false;
    bool proceed = false;
    bool revoked = false;
    bool visible_at_revocation = false;
    std::atomic<bool> revoker_started{false};
    std::atomic<bool> aborter_started{false};
    TransactionManager::Status commit;
    TransactionManager::RollbackOutcome rollback;
    std::thread committer([&] {
        commit = manager_->commitTransactionWithFence(id, [&] {
            std::unique_lock<std::mutex> lease(policy_mutex);
            {
                std::unique_lock<std::mutex> lock(coordination_mutex);
                acquired = true;
                cv.notify_all();
                cv.wait(lock, [&] { return proceed; });
            }
            return std::optional<std::tuple<std::unique_lock<std::mutex>>>(
                std::in_place, std::move(lease));
        });
    });
    {
        std::unique_lock<std::mutex> lock(coordination_mutex);
        cv.wait(lock, [&] { return acquired; });
    }
    std::thread revoker([&] {
        revoker_started.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lock(policy_mutex);
        visible_at_revocation = entityExists("rel:users:fenced-race");
        revoked = true;
    });
    std::thread aborter([&] {
        aborter_started.store(true, std::memory_order_release);
        rollback = txn->rollbackOutcome();
    });
    while (!revoker_started.load(std::memory_order_acquire) ||
           !aborter_started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    {
        std::lock_guard<std::mutex> lock(coordination_mutex);
        proceed = true;
    }
    cv.notify_all();
    committer.join();
    aborter.join();
    revoker.join();
    EXPECT_TRUE(commit.ok) << commit.message;
    EXPECT_TRUE(revoked);
    EXPECT_TRUE(visible_at_revocation);
    EXPECT_TRUE(rollback == TransactionManager::RollbackOutcome::CompetingDecision ||
                rollback == TransactionManager::RollbackOutcome::AlreadyCompleted);
    EXPECT_TRUE(entityExists("rel:users:fenced-race"));
    EXPECT_EQ(manager_->getStats().total_committed, 1u);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
}

TEST_F(TransactionFinalizationTest, FenceRejectionAndExceptionConfirmRollback) {
    manager_->enableCrashRecovery((test_dir_ / "fence-aborts.log").string(), false);
    for (bool throws : {false, true}) {
        const auto id = manager_->beginTransaction();
        auto txn = manager_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        const auto key = throws ? "fence-throws" : "fence-denied";
        ASSERT_TRUE(txn->putEntity("users", BaseEntity(key)).ok);
        const auto status = txn->commitWithFence([&]() -> std::optional<int> {
            if (throws) {
                throw std::runtime_error("provider unavailable");
            }
            return std::nullopt;
        });
        EXPECT_FALSE(status.ok);
        EXPECT_EQ(status.finalization_outcome,
                  TransactionManager::FinalizationOutcome::RolledBack);
        if (throws) {
            EXPECT_NE(status.message.find("fence acquisition failed with an exception"),
                      std::string::npos);
            EXPECT_EQ(status.message.find("provider unavailable"), std::string::npos);
        }
        EXPECT_FALSE(entityExists(std::string("rel:users:") + key));
    }
    EXPECT_EQ(manager_->getStats().total_aborted, 2u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged, 2u);
}

TEST_F(TransactionFinalizationTest, FenceRejectionWinsAgainstConcurrentCommit) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fenced-denied-race")).ok);
    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;
    bool proceed = false;
    std::atomic<bool> competitor_started{false};
    TransactionManager::Status rejected;
    TransactionManager::Status competing;
    std::thread fenced([&] {
        rejected = txn->commitWithFence([&]() -> std::optional<int> {
            std::unique_lock<std::mutex> lock(mutex);
            entered = true;
            cv.notify_all();
            cv.wait(lock, [&] { return proceed; });
            return std::nullopt;
        });
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return entered; });
    }
    std::thread plain([&] {
        competitor_started.store(true, std::memory_order_release);
        competing = manager_->commitTransaction(id);
    });
    while (!competitor_started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        proceed = true;
    }
    cv.notify_all();
    fenced.join();
    plain.join();
    EXPECT_EQ(rejected.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(competing.ok);
    EXPECT_EQ(competing.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
    EXPECT_FALSE(entityExists("rel:users:fenced-denied-race"));
    EXPECT_EQ(manager_->getStats().total_committed, 0u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
}

TEST_F(TransactionFinalizationTest, DirectFenceAndRollbackWinner) {
    auto direct = manager_->begin();
    ASSERT_TRUE(direct.putEntity("users", BaseEntity("direct-fence")).ok);
    auto result = direct.commitWithFence([] { return std::optional<int>(1); });
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(entityExists("rel:users:direct-fence"));

    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_EQ(txn->rollbackOutcome(), TransactionManager::RollbackOutcome::RolledBack);
    bool called = false;
    result = manager_->commitTransactionWithFence(id, [&] {
        called = true;
        return std::optional<int>(1);
    });
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(called);
}

TEST_F(TransactionFinalizationTest, TenantBeginPublishesOneRecoveryRecord) {
    const auto wal_path = test_dir_ / "tenant-begin.log";
    manager_->enableCrashRecovery(wal_path.string(), false);
    const auto id = manager_->beginTransaction(
        "tenant-begin", IsolationLevel::READ_COMMITTED);

    const auto* recovery = manager_->getCrashRecoveryManager();
    ASSERT_NE(recovery, nullptr);
    const auto entries = recovery->readAllEntries();
    EXPECT_EQ(std::count_if(entries.begin(), entries.end(),
                            [id](const auto& entry) {
                                return entry.txn_id == id &&
                                    entry.type ==
                                        transaction::CrashRecoveryManager::
                                            EntryType::BEGIN;
                            }),
              1);
    EXPECT_EQ(recovery->getMetrics().total_begins_logged, 1u);
}

TEST_F(TransactionFinalizationTest, FencedCommitRecoveryRetryDoesNotReauthorize) {
    const auto wal = test_dir_ / "fenced-pending.log";
    const auto saved = test_dir_ / "fenced-pending.begin";
    manager_->enableCrashRecovery(wal.string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fenced-pending")).ok);
    std::filesystem::rename(wal, saved);
    ASSERT_TRUE(std::filesystem::create_directory(wal));
    int calls = 0;
    const auto acquire = [&]() -> std::optional<int> {
        return ++calls == 1 ? std::optional<int>(1) : std::nullopt;
    };
    auto first = manager_->commitTransactionWithFence(id, acquire);
    EXPECT_EQ(first.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordPending);
    EXPECT_TRUE(entityExists("rel:users:fenced-pending"));
    std::filesystem::remove(wal);
    std::filesystem::rename(saved, wal);
    auto retry = txn->commitWithFence(acquire);
    EXPECT_FALSE(retry.ok);
    EXPECT_EQ(retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::Committed);
    EXPECT_NE(retry.message.find("did not acquire an authorization fence"),
              std::string::npos);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_commits_logged, 1u);
    EXPECT_EQ(manager_->getStats().total_committed, 1u);
}

TEST_F(TransactionFinalizationTest, FenceRejectionPendingAbortRetriesRollbackOnly) {
    const auto wal = test_dir_ / "fenced-abort-pending.log";
    const auto saved = test_dir_ / "fenced-abort-pending.begin";
    manager_->enableCrashRecovery(wal.string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fenced-abort")).ok);
    std::filesystem::rename(wal, saved);
    ASSERT_TRUE(std::filesystem::create_directory(wal));
    const auto rejected = manager_->commitTransactionWithFence(
        id, []() -> std::optional<int> { throw 42; });
    EXPECT_EQ(rejected.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordPending);
    EXPECT_FALSE(rejected.ok);
    EXPECT_NE(rejected.message.find("fence acquisition failed with an exception"),
              std::string::npos);
    EXPECT_FALSE(entityExists("rel:users:fenced-abort"));
    std::filesystem::remove(wal);
    std::filesystem::rename(saved, wal);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged, 1u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    const auto retry = txn->commitWithFence([] { return std::optional<int>(1); });
    EXPECT_FALSE(retry.ok);
    EXPECT_EQ(retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
}

TEST_F(TransactionFinalizationTest, FencedRetryCannotAuthorizeUnfencedCommit) {
    const auto wal = test_dir_ / "unfenced-commit-pending.log";
    const auto saved = test_dir_ / "unfenced-commit-pending.begin";
    manager_->enableCrashRecovery(wal.string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("unfenced-commit")).ok);
    std::filesystem::rename(wal, saved);
    ASSERT_TRUE(std::filesystem::create_directory(wal));
    const auto first = manager_->commitTransaction(id);
    ASSERT_FALSE(first.ok);
    ASSERT_EQ(first.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordPending);
    EXPECT_TRUE(entityExists("rel:users:unfenced-commit"));
    std::filesystem::remove(wal);
    std::filesystem::rename(saved, wal);

    int calls = 0;
    const auto retry = txn->commitWithFence([&]() -> std::optional<int> {
        ++calls;
        return std::nullopt;
    });
    EXPECT_FALSE(retry.ok);
    EXPECT_EQ(retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::Committed);
    EXPECT_NE(retry.message.find("did not acquire an authorization fence"),
              std::string::npos);
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(manager_->getStats().total_committed, 1u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_commits_logged, 1u);

    auto direct = manager_->begin();
    ASSERT_TRUE(direct.putEntity("users", BaseEntity("unfenced-direct")).ok);
    ASSERT_TRUE(direct.commit().ok);
    const auto direct_retry = direct.commitWithFence([&]() -> std::optional<int> {
        ++calls;
        return 1;
    });
    EXPECT_FALSE(direct_retry.ok);
    EXPECT_EQ(direct_retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::Committed);
    EXPECT_EQ(calls, 0);
}

TEST_F(TransactionFinalizationTest, FenceAcquisitionExceptionSurvivesUnknownAbortRecord) {
    manager_->enableCrashRecovery((test_dir_ / "fence-abort-unknown.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fence-abort-unknown")).ok);
    auto* recovery = manager_->getCrashRecoveryManager();
    ASSERT_EQ(recovery->logCommitResult(id),
              transaction::CrashRecoveryManager::PublicationResult::Published);
    const auto rejected = txn->commitWithFence([]() -> std::optional<int> {
        throw std::runtime_error("private provider detail");
    });
    EXPECT_FALSE(rejected.ok);
    EXPECT_EQ(rejected.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordUnknown);
    EXPECT_NE(rejected.message.find("fence acquisition failed with an exception"),
              std::string::npos);
    EXPECT_EQ(rejected.message.find("private provider detail"), std::string::npos);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RecoveryRecordUnknown);
    EXPECT_EQ(recovery->getMetrics().total_aborts_logged, 0u);
    EXPECT_FALSE(entityExists("rel:users:fence-abort-unknown"));
}

TEST_F(TransactionFinalizationTest, FencedCommitUnknownRecordIsNotRepublished) {
    manager_->enableCrashRecovery((test_dir_ / "fenced-unknown.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("fenced-unknown")).ok);
    auto* recovery = manager_->getCrashRecoveryManager();
    ASSERT_EQ(recovery->logAbortResult(id),
              transaction::CrashRecoveryManager::PublicationResult::Published);
    int calls = 0;
    const auto acquire = [&]() -> std::optional<int> { ++calls; return 1; };
    const auto first = manager_->commitTransactionWithFence(id, acquire);
    EXPECT_EQ(first.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordUnknown);
    const auto retry = manager_->commitTransactionWithFence(id, acquire);
    EXPECT_EQ(retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordUnknown);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(recovery->getMetrics().total_commits_logged, 0u);
    EXPECT_TRUE(entityExists("rel:users:fenced-unknown"));
    EXPECT_EQ(manager_->getStats().active_count, 1u);
}

TEST_F(TransactionFinalizationTest, RocksDbRollbackStatusRejectsInactiveTransaction) {
    auto raw_transaction = db_->beginTransaction();
    ASSERT_NE(raw_transaction, nullptr);
    ASSERT_TRUE(raw_transaction->commit());

    EXPECT_FALSE(raw_transaction->rollbackWithStatus());
    EXPECT_FALSE(manager_->rollbackTransaction(999999));
    EXPECT_EQ(manager_->rollbackTransactionOutcome(999999),
              TransactionManager::RollbackOutcome::NotFound);
}

TEST_F(TransactionFinalizationTest, BeginRejectsUnpublishedRecoveryRecord) {
    const auto wal_directory =
        test_dir_ / "begin-recovery-log-is-a-directory";
    ASSERT_TRUE(std::filesystem::create_directory(wal_directory));

    ASSERT_NO_THROW(manager_->enableCrashRecovery(wal_directory.string(), false));
    EXPECT_THROW(manager_->beginTransaction(), std::runtime_error);
    EXPECT_EQ(manager_->getStats().active_count, 0u);
    EXPECT_EQ(manager_->getStats().total_begun, 0u);
}

TEST_F(TransactionFinalizationTest, RecoveryPublicationRejectsUnknownTransactionAsUncertain) {
    auto wal_directory = test_dir_ / "recovery-open-failure-is-directory";
    ASSERT_TRUE(std::filesystem::create_directory(wal_directory));
    transaction::CrashRecoveryManager recovery(
        wal_directory.string(), false);

    EXPECT_EQ(recovery.logCommitResult(17),
              transaction::CrashRecoveryManager::PublicationResult::UncertainFailure);
    EXPECT_EQ(recovery.logAbortResult(17),
              transaction::CrashRecoveryManager::PublicationResult::UncertainFailure);
    const auto metrics = recovery.getMetrics();
    EXPECT_EQ(metrics.total_commits_logged, 0u);
    EXPECT_EQ(metrics.total_aborts_logged, 0u);
    EXPECT_TRUE(recovery.readAllEntries().empty());
}

TEST_F(TransactionFinalizationTest,
       CommitPublicationOpenFailureRetriesOnlyTheWinningRecord) {
    const auto wal_path = test_dir_ / "commit-publication-recovery.log";
    const auto preserved_path =
        test_dir_ / "commit-publication-recovery.log.begin";
    manager_->enableCrashRecovery(wal_path.string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("commit-publication-retry");
    entity.setField("value", std::string("persisted-once"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    std::filesystem::rename(wal_path, preserved_path);
    ASSERT_TRUE(std::filesystem::create_directory(wal_path));

    const auto first = manager_->commitTransaction(id);
    EXPECT_FALSE(first.ok);
    EXPECT_EQ(first.finalization_outcome,
              TransactionManager::FinalizationOutcome::RecoveryRecordPending);
    EXPECT_TRUE(entityExists("rel:users:commit-publication-retry"));
    EXPECT_TRUE(entityExists("rel:users:commit-publication-retry"));
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_EQ(manager_->getStats().total_committed, 0u);
    EXPECT_EQ(manager_->getStats().active_count, 1u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_commits_logged,
              0u);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CompetingDecision);

    std::filesystem::remove(wal_path);
    std::filesystem::rename(preserved_path, wal_path);

    const auto retry = manager_->commitTransaction(id);
    EXPECT_TRUE(retry.ok) << retry.message << " (outcome="
                          << static_cast<int>(retry.finalization_outcome) << ")";
    EXPECT_EQ(retry.finalization_outcome,
              TransactionManager::FinalizationOutcome::Committed);
    EXPECT_TRUE(entityExists("rel:users:commit-publication-retry"));
    EXPECT_EQ(manager_->getTransaction(id), nullptr);
    EXPECT_EQ(manager_->getStats().total_committed, 1u);
    EXPECT_EQ(manager_->getStats().active_count, 0u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_commits_logged,
              1u);

    const auto entries = manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(entries.begin(), entries.end(),
                            [id](const auto& entry) {
                                return entry.txn_id == id &&
                                    entry.type ==
                                        transaction::CrashRecoveryManager::
                                            EntryType::COMMIT;
                            }),
              1);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
    const auto duplicate = manager_->commitTransaction(id);
    EXPECT_FALSE(duplicate.ok);
    EXPECT_EQ(duplicate.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
}

TEST_F(TransactionFinalizationTest,
       RollbackPublicationOpenFailureRetriesOnlyTheWinningRecord) {
    const auto wal_path = test_dir_ / "rollback-publication-recovery.log";
    const auto preserved_path =
        test_dir_ / "rollback-publication-recovery.log.begin";
    manager_->enableCrashRecovery(wal_path.string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    std::size_t compensation_count = 0;
    txn->getSaga().addStep("publication-retry-once", [&] {
        ++compensation_count;
    });
    BaseEntity entity("rollback-publication-retry");
    entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    std::filesystem::rename(wal_path, preserved_path);
    ASSERT_TRUE(std::filesystem::create_directory(wal_path));

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RecoveryRecordPending);
    EXPECT_FALSE(entityExists("rel:users:rollback-publication-retry"));
    EXPECT_FALSE(entityExists("rel:users:rollback-publication-retry"));
    EXPECT_EQ(compensation_count, 1u);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(manager_->getStats().active_count, 1u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged,
              0u);
    const auto opposite = manager_->commitTransaction(id);
    EXPECT_FALSE(opposite.ok);
    EXPECT_EQ(opposite.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);

    std::filesystem::remove(wal_path);
    std::filesystem::rename(preserved_path, wal_path);

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:rollback-publication-retry"));
    EXPECT_EQ(compensation_count, 1u);
    EXPECT_EQ(manager_->getTransaction(id), nullptr);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getStats().active_count, 0u);
    EXPECT_EQ(manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged,
              1u);

    const auto entries = manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(entries.begin(), entries.end(),
                            [id](const auto& entry) {
                                return entry.txn_id == id &&
                                    entry.type ==
                                        transaction::CrashRecoveryManager::
                                            EntryType::ABORT;
                            }),
              1);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
}

TEST_F(TransactionWalFailureTest, CommitWalFailureIsNotReportedAsSuccess) {
    manager_->enableCrashRecovery((test_dir_ / "recovery.log").string(), false);
    ASSERT_TRUE(primeOutboxSequenceReservation());
    const auto committed_before_failure = manager_->getStats().total_committed;
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    std::size_t compensation_count = 0;
    txn->getSaga().addStep("rollback-cleanup-count", [&] {
        ++compensation_count;
    });
    BaseEntity entity("commit-wal-failure");
    entity.setField("value", std::string("must-not-commit"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    armWalFailure();
    const auto status = manager_->commitTransaction(id);

    EXPECT_TRUE(walFailureTriggered());
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(status.finalization_outcome,
              TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    const auto failed_stats = manager_->getStats();
    EXPECT_EQ(failed_stats.total_committed, committed_before_failure);
    EXPECT_EQ(failed_stats.total_aborted, 0u);
    EXPECT_EQ(failed_stats.active_count, 1u);
    EXPECT_EQ(compensation_count, 0u)
        << "an indeterminate commit must not be compensated";
    EXPECT_EQ(
        manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged,
        0u);

    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    const auto retry_failed_stats = manager_->getStats();
    EXPECT_EQ(retry_failed_stats.total_aborted, 0u);
    EXPECT_EQ(retry_failed_stats.active_count, 1u);

    disarmWalFailure();
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(compensation_count, 0u);
    EXPECT_EQ(manager_->getTransaction(id), txn)
        << "confirmed cleanup does not resolve an indeterminate commit";
    const auto unresolved_stats = manager_->getStats();
    EXPECT_EQ(unresolved_stats.total_committed, committed_before_failure);
    EXPECT_EQ(unresolved_stats.total_aborted, 0u);
    EXPECT_EQ(unresolved_stats.active_count, 1u);
    EXPECT_EQ(
        manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged,
        0u);

    // RocksDB has not confirmed cleanup; retries remain unresolved and publish
    // no terminal outcome.
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    const auto competing_commit = manager_->commitTransaction(id);
    EXPECT_FALSE(competing_commit.ok);
    EXPECT_EQ(competing_commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    manager_->setTransactionTimeout(std::chrono::milliseconds(1));
    EXPECT_EQ(manager_->abortTimedOutTransactions(), 0u);
    EXPECT_EQ(manager_->getTimeoutCount(), 0u);
    EXPECT_EQ(manager_->getTransaction(id), txn);
    EXPECT_EQ(manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(
        manager_->getCrashRecoveryManager()->getMetrics().total_aborts_logged,
        0u);
}

TEST_F(TransactionFinalizationTest, DirectHandleFinalizationUsesManagerPublication) {
    manager_->enableCrashRecovery((test_dir_ / "recovery.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);

    auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    const auto metrics = manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(metrics.total_aborts_logged, 1u);
    EXPECT_EQ(metrics.total_commits_logged, 0u);

    const auto committed_id = manager_->beginTransaction();
    auto committed = manager_->getTransaction(committed_id);
    ASSERT_NE(committed, nullptr);
    ASSERT_TRUE(committed->commit().ok);
    const auto final_stats = manager_->getStats();
    EXPECT_EQ(final_stats.total_committed, 1u);
    EXPECT_EQ(final_stats.total_aborted, 1u);
    const auto final_metrics =
        manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(final_metrics.total_commits_logged, 1u);
    EXPECT_EQ(final_metrics.total_aborts_logged, 1u);
}

TEST_F(TransactionFinalizationTest, RollbackKeepsCompensationFailureDistinct) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    int attempts = 0;
    txn->getSaga().addStep("external-effect-reports-failure", [&]() {
        if (++attempts == 1) {
            throw std::runtime_error("compensation temporarily unavailable");
        }
    });

    EXPECT_EQ(
        txn->rollbackOutcome(),
        TransactionManager::RollbackOutcome::RolledBackCompensationPending);
    EXPECT_FALSE(txn->getSaga().isFullyCompensated());
    EXPECT_EQ(txn->getSaga().compensatedCount(), 0u);
    EXPECT_EQ(txn->getSaga().getMetrics().failed_compensations, 1u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getTransaction(id), nullptr);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_TRUE(txn->getSaga().isFullyCompensated());
    EXPECT_EQ(attempts, 2);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
}

TEST_F(TransactionFinalizationTest, RetainedHandleDoesNotDereferenceDestroyedManager) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    int compensation_count = 0;
    txn->getSaga().addStep("manager-destruction-must-not-run",
                           [&] { ++compensation_count; });

    manager_.reset();

    EXPECT_TRUE(txn->isFinished());
    EXPECT_EQ(compensation_count, 0);
    BaseEntity entity("after-manager-shutdown");
    EXPECT_FALSE(txn->putEntity("users", entity).ok);
    const auto commit = txn->commit();
    EXPECT_FALSE(commit.ok);
    EXPECT_EQ(commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
    EXPECT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::CompetingDecision);
    txn.reset();
}

TEST(TransactionSagaFinalization, DestructorDoesNotRunCompensation) {
    int compensation_count = 0;
    {
        Saga saga;
        saga.addStep("explicit-only", [&] { ++compensation_count; });
    }
    EXPECT_EQ(compensation_count, 0);
}

TEST(TransactionSagaFinalization, RetryCountIsBoundedAndOutcomeIsExplicit) {
    Saga saga;
    int attempts = 0;
    saga.addStep("always-fails", [&] {
        ++attempts;
        throw std::runtime_error("not yet available");
    });

    EXPECT_EQ(
        saga.compensateWithRetry(std::numeric_limits<int>::max(),
                                 std::chrono::milliseconds::zero()),
        Saga::CompensationOutcome::RecoverableFailure);
    EXPECT_EQ(attempts, Saga::kMaxCompensationRetries + 1);
    EXPECT_FALSE(saga.isFullyCompensated());
}

TEST_F(TransactionFinalizationTest, DirectTransactionDestructionHasNoSagaEffects) {
    int compensation_count = 0;
    {
        auto txn = manager_->begin();
        txn.getSaga().addStep("must-not-run-in-dtor",
                              [&] { ++compensation_count; });
    }
    EXPECT_EQ(compensation_count, 0);
}

TEST_F(TransactionFinalizationTest, ManagerDestructionSerializesWithHandleFinalization) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("manager-lifetime-race");
    entity.setField("value", std::string("committed-or-absent"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    std::atomic<bool> start{false};
    TransactionManager::Status result;
    std::thread finalizer([&] {
        start.store(true, std::memory_order_release);
        result = txn->commit();
    });
    while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    manager_.reset();
    finalizer.join();

    EXPECT_TRUE(
        result.ok ||
        result.finalization_outcome ==
            TransactionManager::FinalizationOutcome::LostDecision);
    txn.reset();
    if (!result.ok) {
        EXPECT_FALSE(entityExists("rel:users:manager-lifetime-race"));
    }
}

TEST_F(TransactionFinalizationTest, ManagedTransactionsCannotBeMovedOutOfRegistry) {
    const auto id = manager_->beginTransaction();
    auto managed = manager_->getTransaction(id);
    ASSERT_NE(managed, nullptr);

    EXPECT_THROW(
        {
            auto moved = std::move(*managed);
        },
        std::runtime_error);
    EXPECT_EQ(managed->getId(), id);
    EXPECT_FALSE(managed->isFinished());

    auto direct = manager_->begin();
    EXPECT_THROW(direct = std::move(*managed), std::runtime_error);
    EXPECT_TRUE(manager_->commitTransaction(id).ok);
}

TEST_F(TransactionFinalizationTest, DirectTransactionsMoveIdAndStateTogether) {
    const auto begun_before = manager_->getStats().total_begun;
    auto target = manager_->begin();
    auto source = manager_->begin();
    EXPECT_EQ(manager_->getStats().total_begun, begun_before)
        << "direct begin() must not contaminate managed-session counters";
    const auto source_id = source.getId();
    BaseEntity entity("moved-direct");
    entity.setField("value", std::string("preserved"));
    ASSERT_TRUE(source.putEntity("users", entity).ok);

    target = std::move(source);

    EXPECT_EQ(target.getId(), source_id);
    EXPECT_TRUE(target.commit().ok);
    EXPECT_TRUE(entityExists("rel:users:moved-direct"));
}

TEST_F(TransactionWalFailureTest,
       DirectMovePreservesIndeterminateCommitState) {
    ASSERT_TRUE(primeOutboxSequenceReservation());
    auto source = manager_->begin();
    const auto source_id = source.getId();
    std::size_t compensation_count = 0;
    source.getSaga().addStep("moved-unknown-commit", [&] {
        ++compensation_count;
    });
    BaseEntity entity("moved-unknown-commit");
    entity.setField("value", std::string("unknown"));
    ASSERT_TRUE(source.putEntity("users", entity).ok);

    armWalFailure();
    const auto initial = source.commit();
    ASSERT_FALSE(initial.ok);
    ASSERT_EQ(initial.finalization_outcome,
              TransactionManager::FinalizationOutcome::
                  CleanupFailedOrUnknown);
    ASSERT_TRUE(walFailureTriggered());

    auto moved = std::move(source);
    EXPECT_EQ(moved.getId(), source_id);
    EXPECT_EQ(compensation_count, 0u);
    EXPECT_EQ(moved.rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(compensation_count, 0u);

    disarmWalFailure();
    EXPECT_EQ(moved.rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(compensation_count, 0u);

    auto target = manager_->begin();
    target = std::move(moved);
    EXPECT_EQ(target.getId(), source_id);
    EXPECT_EQ(target.rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(compensation_count, 0u);
}

TEST_F(TransactionWalFailureTest,
       MoveAssignmentRejectsUnresolvedDestinationWithoutMutation) {
    ASSERT_TRUE(primeOutboxSequenceReservation());
    auto destination = manager_->begin();
    const auto destination_id = destination.getId();
    std::size_t destination_compensation_count = 0;
    destination.getSaga().addStep("destination-unknown-commit", [&] {
        ++destination_compensation_count;
    });
    BaseEntity unresolved_entity("unresolved-move-destination");
    unresolved_entity.setField("value", std::string("unknown"));
    ASSERT_TRUE(destination.putEntity("users", unresolved_entity).ok);

    armWalFailure();
    const auto failed_commit = destination.commit();
    ASSERT_FALSE(failed_commit.ok);
    ASSERT_EQ(failed_commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::
                  CleanupFailedOrUnknown);
    ASSERT_TRUE(walFailureTriggered());

    auto source = manager_->begin();
    const auto source_id = source.getId();
    BaseEntity source_entity("move-source-preserved");
    source_entity.setField("value", std::string("preserved"));
    EXPECT_FALSE(source.putEntity("users", source_entity).ok);

    EXPECT_THROW(destination = std::move(source), std::runtime_error);
    EXPECT_EQ(destination.getId(), destination_id);
    EXPECT_EQ(source.getId(), source_id);
    EXPECT_EQ(destination_compensation_count, 0u);
    EXPECT_EQ(destination.rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(destination_compensation_count, 0u);

    disarmWalFailure();
    EXPECT_EQ(destination.rollbackOutcome(),
              TransactionManager::RollbackOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(destination_compensation_count, 0u);
    EXPECT_EQ(source.rollbackOutcome(),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_FALSE(entityExists("rel:users:move-source-preserved"));
}

TEST_F(TransactionFinalizationTest, TimeoutWinnerSerializesAgainstMutation) {
    manager_->setTransactionTimeout(std::chrono::milliseconds(1));
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    BaseEntity entity("timeout-race");
    TransactionManager::Status put_status;
    size_t timed_out = 0;
    std::thread operation([&] { put_status = txn->putEntity("users", entity); });
    std::thread timeout([&] {
        timed_out = manager_->abortTimedOutTransactions();
    });
    operation.join();
    timeout.join();

    EXPECT_FALSE(entityExists("rel:users:timeout-race"));
    EXPECT_EQ(timed_out, 1u);
    EXPECT_EQ(manager_->getTimeoutCount(), 1u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getTransaction(id), nullptr);
}

TEST_F(TransactionFinalizationTest, HttpRollbackReportsUnknownAndConfirmedOutcomes) {
    auto handler = std::make_shared<server::TransactionApiHandler>(
        db_, manager_, nullptr);
    manager_->enableCrashRecovery((test_dir_ / "http-recovery.log").string(), false);

    boost::beast::http::request<boost::beast::http::string_body> request;
    request.version(11);
    request.target("/transaction/rollback");
    request.method(boost::beast::http::verb::post);
    request.body() = R"({"transaction_id":999999})";
    request.prepare_payload();
    auto unknown = handler->handleRollback(request);
    EXPECT_EQ(unknown.result(), boost::beast::http::status::not_found);
    EXPECT_NE(unknown.body().find("not_found"), std::string::npos);

    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("http-rollback");
    entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    BaseEntity rollback_only_entity("http-rollback-lock-check");
    rollback_only_entity.setField("value", std::string("must-remain-absent"));
    ASSERT_TRUE(txn->putEntity("users", rollback_only_entity).ok);
    EXPECT_FALSE(entityExists("rel:users:http-rollback"));
    EXPECT_FALSE(entityExists("rel:users:http-rollback-lock-check"));

    request.body() =
        R"({"transaction_id":)" + std::to_string(id) + R"(})";
    request.prepare_payload();
    auto rolled_back = handler->handleRollback(request);
    EXPECT_EQ(rolled_back.result(), boost::beast::http::status::ok);
    EXPECT_NE(rolled_back.body().find("rolled_back"), std::string::npos);
    EXPECT_FALSE(entityExists("rel:users:http-rollback"));
    EXPECT_FALSE(entityExists("rel:users:http-rollback-lock-check"));

    const auto stats_after_rollback = manager_->getStats();
    ASSERT_EQ(stats_after_rollback.total_aborted, 1u);
    EXPECT_EQ(stats_after_rollback.active_count, 0u);
    const auto recovery_metrics_after_rollback =
        manager_->getCrashRecoveryManager()->getMetrics();
    ASSERT_EQ(recovery_metrics_after_rollback.total_aborts_logged, 1u);
    const auto count_abort_records = [&] {
        const auto entries =
            manager_->getCrashRecoveryManager()->readAllEntries();
        return std::count_if(entries.begin(), entries.end(),
            [id](const auto& entry) {
                return entry.txn_id == id &&
                       entry.type ==
                           transaction::CrashRecoveryManager::EntryType::ABORT;
            });
    };
    ASSERT_EQ(count_abort_records(), 1);

    const auto duplicate_rollback = handler->handleRollback(request);
    EXPECT_EQ(duplicate_rollback.result(), boost::beast::http::status::conflict);
    EXPECT_NE(duplicate_rollback.body().find("already_completed"),
              std::string::npos);
    EXPECT_FALSE(entityExists("rel:users:http-rollback"));
    EXPECT_FALSE(entityExists("rel:users:http-rollback-lock-check"));

    const auto stats_after_duplicate = manager_->getStats();
    EXPECT_EQ(stats_after_duplicate.total_aborted, 1u);
    EXPECT_EQ(stats_after_duplicate.active_count, 0u);
    const auto recovery_metrics_after_duplicate =
        manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(recovery_metrics_after_duplicate.total_aborts_logged, 1u);
    EXPECT_EQ(count_abort_records(), 1);

    const auto followup_id = manager_->beginTransaction();
    auto followup = manager_->getTransaction(followup_id);
    ASSERT_NE(followup, nullptr);
    BaseEntity followup_entity("http-rollback");
    followup_entity.setField("value", std::string("committed-after-rollback"));
    ASSERT_TRUE(followup->putEntity("users", followup_entity).ok);
    ASSERT_TRUE(manager_->commitTransaction(followup_id).ok);

    handler.reset();
    txn.reset();
    followup.reset();
    manager_.reset();
    vector_.reset();
    graph_.reset();
    secondary_.reset();
    db_->close();
    db_.reset();

    RocksDBWrapper::Config config;
    config.db_path = test_dir_.string();
    db_ = std::make_shared<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    EXPECT_FALSE(entityExists("rel:users:http-rollback-lock-check"));
    EXPECT_TRUE(entityExists("rel:users:http-rollback"));
}

TEST_F(TransactionFinalizationTest, HttpAggregateErrorFinalizesThroughManager) {
    auto handler = std::make_shared<server::TransactionApiHandler>(
        db_, manager_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request;
    request.version(11);
    request.target("/transaction");
    request.method(boost::beast::http::verb::post);
    request.body() =
        R"({"operations":[{"type":"unsupported","table":"users","key":"aggregate"}]})";
    request.prepare_payload();

    const auto response = handler->handleTransaction(request);
    EXPECT_EQ(response.result(), boost::beast::http::status::conflict);
    EXPECT_NE(response.body().find(R"("status": "rolled_back")"),
              std::string::npos);
    EXPECT_FALSE(entityExists("rel:users:aggregate"));
    const auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
}

} // namespace
} // namespace themis
