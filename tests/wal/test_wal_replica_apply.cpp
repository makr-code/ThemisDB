#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cdc/cdc_materialized_view.h"
#include "cdc/outbox.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/key_schema.h"
#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "sharding/wal_replica_apply.h"
#include "storage/rocksdb_wrapper.h"

namespace {

using themis::RocksDBWrapper;
using themis::BaseEntity;
using themis::KeySchema;
using themis::GraphIndexManager;
using themis::SecondaryIndexManager;
using themis::sharding::LSN;
using themis::sharding::WALEntry;
using themis::sharding::WALEntryType;
using themis::sharding::WALApplier;
using themis::sharding::WALApplierConfig;
using themis::sharding::WALReplicaRecoveryState;
using themis::sharding::applyReplicaBatchToRocksDB;
using themis::sharding::applyReplicaEntryToRocksDB;
using themis::sharding::kWalReplicaCursorKey;
using themis::sharding::makeProductionReplicaApplyHandler;
using themis::sharding::makeProductionReplicaBatchApplyHandler;
using themis::sharding::recoverWALReplicaStateFromRocksDB;
using themis::sharding::walReplicaMarkerKey;

class WalReplicaApplyTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto unique = std::chrono::high_resolution_clock::now()
                                .time_since_epoch().count();
        const auto base = std::filesystem::temp_directory_path();
        bool created = false;
        for (int attempt = 0; attempt < 100 && !created; ++attempt) {
            const auto candidate = base / ("themis_wal_replica_apply_" +
                                           std::to_string(unique) + "_" +
                                           std::to_string(attempt));
            created = std::filesystem::create_directory(candidate);
            if (created) {
                db_path_ = candidate;
            }
        }
        ASSERT_TRUE(created);
        reopen();
    }

    void TearDown() override {
        db_.reset();
        std::error_code error;
        if (!db_path_.empty()) {
            std::filesystem::remove_all(db_path_, error);
        }
        if (!local_wal_path_.empty()) {
            std::filesystem::remove_all(local_wal_path_, error);
        }
    }

    void reopen() {
        db_.reset();
        RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_wal = true;
        config.enable_blobdb = false;
        config.enable_statistics = false;
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
    }

    [[nodiscard]] bool readValue(
        std::string_view key, std::string& value) const {
        const auto read = db_->get(key);
        if (!read || !read.value()) {
            return false;
        }
        value.assign(
            reinterpret_cast<const char*>(read.value()->data()),
            read.value()->size());
        return true;
    }

    [[nodiscard]] bool valueExists(std::string_view key) const {
        const auto read = db_->get(key);
        if (!read) {
            ADD_FAILURE() << read.error().message();
            return false;
        }
        return read.value().has_value();
    }

    static WALEntry insertEntry(
        const std::string& lsn,
        const std::string& key,
        const std::string& value) {
        WALEntry entry;
        entry.lsn = LSN::fromString(lsn);
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"representation", "raw-kv-v1"},
            {"key", key},
            {"value", value},
        };
        return entry;
    }

    static WALEntry deleteEntry(
        const std::string& lsn,
        const std::string& key) {
        WALEntry entry;
        entry.lsn = LSN::fromString(lsn);
        entry.type = WALEntryType::DELETE;
        entry.data = {
            {"representation", "raw-kv-v1"},
            {"key", key},
        };
        return entry;
    }

    std::filesystem::path db_path_;
    std::filesystem::path local_wal_path_;
    std::shared_ptr<RocksDBWrapper> db_;
};

TEST_F(
    WalReplicaApplyTest,
    ProductionHandlerUsesRocksDBAsSoleReceiverAuthority) {
    local_wal_path_ =
        db_path_.string() + "_separate_local_replica_wal";
    themis::sharding::WALManagerConfig wal_config;
    wal_config.wal_directory = local_wal_path_.string();
    auto local_replica_wal =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("users", "email").ok);

    WALApplierConfig applier_config;
    applier_config.max_apply_retries = 1;
    WALApplier applier(applier_config);
    applier.setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            db_, indexes, std::make_shared<GraphIndexManager>(*db_)));

    WALEntry insert;
    insert.lsn = LSN(1, 1);
    insert.type = WALEntryType::INSERT;
    insert.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "one@example.test"}
        }},
    };
    WALEntry update = insert;
    update.lsn = LSN(1, 2);
    update.type = WALEntryType::UPDATE;
    update.data["entity_version"] = 2u;
    update.data["entity"]["email"] = "two@example.test";

    const auto result =
        applier.applyBatch({insert, update}, "primary-a", 1);
    ASSERT_TRUE(result.success) << nlohmann::json(result.errors).dump();
    EXPECT_EQ(result.entries_applied, 2u);
    EXPECT_EQ(applier.getCurrentLSN(), LSN(1, 2));

    std::string entity;
    ASSERT_TRUE(readValue(
        KeySchema::makeRelationalKey("users", "user-1"), entity));
    EXPECT_EQ(nlohmann::json::parse(entity)["email"], "two@example.test");
    const auto [status, keys] =
        indexes->scanKeysEqual("users", "email", "two@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(keys, (std::vector<std::string>{"user-1"}));

    EXPECT_EQ(local_replica_wal->getCurrentLSN(), LSN(1, 1));
    EXPECT_TRUE(local_replica_wal->readRange(LSN(1, 1)).empty());
}

TEST_F(
    WalReplicaApplyTest,
    GraphV1BatchAppliesDataIndexCDCMarkerAndReopensIdempotently) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    auto graph = std::make_shared<GraphIndexManager>(*db_);

    WALApplierConfig config;
    config.max_apply_retries = 1;
    WALApplier applier(config);
    applier.setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(db_, indexes, graph));
    applier.setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes, graph));

    WALEntry node;
    node.lsn = LSN(1, 1);
    node.type = WALEntryType::INSERT;
    node.transaction_id = "graph-node";
    node.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "node"},
        {"object_id", "alice"},
        {"entity", {
            {"id", "alice"},
            {"name", "Alice"}
        }},
        {"batch_id", "graph-batch-1"},
        {"batch_index", 0u},
        {"batch_size", 2u},
    };
    WALEntry edge;
    edge.lsn = LSN(1, 2);
    edge.type = WALEntryType::INSERT;
    edge.transaction_id = "graph-edge";
    edge.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "edge"},
        {"object_id", "follows-1"},
        {"entity", {
            {"id", "follows-1"},
            {"_from", "alice"},
            {"_to", "bob"},
            {"weight", 1.0}
        }},
        {"batch_id", "graph-batch-1"},
        {"batch_index", 1u},
        {"batch_size", 2u},
    };

    const auto applied = applier.applyBatch(
        {node, edge}, "primary-graph", 7);
    ASSERT_TRUE(applied.success)
        << nlohmann::json(applied.errors).dump();
    EXPECT_EQ(applied.entries_applied, 2u);
    EXPECT_EQ(applied.last_applied_lsn, LSN(1, 2));

    EXPECT_TRUE(valueExists("node:alice"));
    EXPECT_TRUE(valueExists("edge:follows-1"));
    EXPECT_TRUE(valueExists("graph:out:alice:follows-1"));
    EXPECT_TRUE(valueExists("graph:in:bob:follows-1"));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 2u);

    const auto replay = applier.applyBatch(
        {node, edge}, "primary-graph", 7);
    ASSERT_TRUE(replay.success)
        << nlohmann::json(replay.errors).dump();
    size_t cdc_after_replay = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_after_replay](std::string_view, std::string_view) {
            ++cdc_after_replay;
            return true;
        }));
    EXPECT_EQ(cdc_after_replay, 2u);

    applier.setSourceAwareApplyHandler({});
    applier.setSourceAwareBatchApplyHandler({});
    graph.reset();
    indexes.reset();
    reopen();
    auto reopened_indexes =
        std::make_shared<SecondaryIndexManager>(*db_);
    auto reopened_graph =
        std::make_shared<GraphIndexManager>(*db_);
    WALReplicaRecoveryState recovered;
    std::string recovery_error;
    ASSERT_TRUE(recoverWALReplicaStateFromRocksDB(
        *db_, recovered, recovery_error))
        << recovery_error;
    EXPECT_EQ(recovered.source_id, "primary-graph");
    EXPECT_EQ(recovered.source_epoch, 7u);
    EXPECT_EQ(recovered.current_lsn, LSN(1, 2));

    WALApplier recovered_applier(config);
    ASSERT_TRUE(recovered_applier.initializeState(
        recovered.source_id,
        recovered.source_epoch,
        recovered.current_lsn));
    recovered_applier.setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            db_, reopened_indexes, reopened_graph));
    recovered_applier.setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, reopened_indexes, reopened_graph));
    const auto reopen_replay = recovered_applier.applyBatch(
        {node, edge}, "primary-graph", 7);
    ASSERT_TRUE(reopen_replay.success)
        << nlohmann::json(reopen_replay.errors).dump();
    EXPECT_TRUE(valueExists("edge:follows-1"));
}

TEST_F(
    WalReplicaApplyTest,
    ReplicaGraphCDCEnvelopeMatchesCanonicalTransactionContract) {
    GraphIndexManager graph(*db_);

    WALEntry insert;
    insert.lsn = LSN(1, 1);
    insert.type = WALEntryType::INSERT;
    insert.transaction_id = "graph-contract-insert";
    insert.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "node"},
        {"object_id", "cdc-node"},
        {"entity", {
            {"id", "cdc-node"},
            {"version", 1}
        }},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insert, "primary-graph", 1, graph));

    WALEntry update = insert;
    update.lsn = LSN(1, 2);
    update.type = WALEntryType::UPDATE;
    update.transaction_id = "graph-contract-update";
    update.data["entity"]["version"] = 2;
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, update, "primary-graph", 1, graph));

    WALEntry remove = update;
    remove.lsn = LSN(1, 3);
    remove.type = WALEntryType::DELETE;
    remove.transaction_id = "graph-contract-delete";
    remove.data.erase("entity");
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-graph", 1, graph));

    std::vector<nlohmann::json> records;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&records](std::string_view, std::string_view value) {
            records.push_back(
                nlohmann::json::parse(value.begin(), value.end()));
            return true;
        }));
    ASSERT_EQ(records.size(), 3u);

    const std::string collection = "graph-v1/default/nodes";
    const std::string key = collection + ":cdc-node";
    for (const auto& record : records) {
        EXPECT_EQ(record.at("collection"), collection);
        EXPECT_EQ(record.at("key"), key);
        EXPECT_EQ(record.at("metadata").at("collection"), collection);
        EXPECT_EQ(record.at("metadata").at("pk"), "cdc-node");
        EXPECT_EQ(record.at("metadata").at("wal_source_id"), "primary-graph");
        EXPECT_EQ(record.at("metadata").at("wal_source_epoch"), 1u);
    }

    EXPECT_EQ(records[0].at("event_type"), "PUT");
    EXPECT_FALSE(records[0].contains("before_snapshot"));
    EXPECT_EQ(
        records[0].at("metadata").at("cdc_operation"),
        "INSERT");
    EXPECT_EQ(
        nlohmann::json::parse(
            records[0].at("after_snapshot").get<std::string>())
            .at("version"),
        1);

    EXPECT_EQ(records[1].at("event_type"), "PUT");
    EXPECT_EQ(
        records[1].at("metadata").at("cdc_operation"),
        "UPDATE");
    ASSERT_TRUE(records[1].contains("before_snapshot"));
    ASSERT_TRUE(records[1].contains("after_snapshot"));
    EXPECT_EQ(
        nlohmann::json::parse(
            records[1].at("before_snapshot").get<std::string>())
            .at("version"),
        1);
    EXPECT_EQ(
        nlohmann::json::parse(
            records[1].at("after_snapshot").get<std::string>())
            .at("version"),
        2);

    EXPECT_EQ(records[2].at("event_type"), "DELETE");
    EXPECT_TRUE(records[2].at("value").is_null());
    EXPECT_EQ(
        records[2].at("metadata").at("cdc_operation"),
        "DELETE");
    ASSERT_TRUE(records[2].contains("before_snapshot"));
    EXPECT_FALSE(records[2].contains("after_snapshot"));
    EXPECT_EQ(
        nlohmann::json::parse(
            records[2].at("before_snapshot").get<std::string>())
            .at("version"),
        2);
}

TEST_F(
    WalReplicaApplyTest,
    GraphDeleteAbsentCommitsStateWithoutCDCForSingleAndBatchPaths) {
    GraphIndexManager graph(*db_);

    WALEntry single;
    single.lsn = LSN(1, 1);
    single.type = WALEntryType::DELETE;
    single.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "node"},
        {"object_id", "absent-single-node"},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, single, "primary-graph", 7, graph));

    WALEntry batch_node = single;
    batch_node.lsn = LSN(1, 2);
    batch_node.data["object_id"] = "absent-batch-node";
    batch_node.data["batch_id"] = "absent-graph-deletes";
    batch_node.data["batch_index"] = 0u;
    batch_node.data["batch_size"] = 2u;

    WALEntry batch_edge = single;
    batch_edge.lsn = LSN(1, 3);
    batch_edge.data["object_type"] = "edge";
    batch_edge.data["object_id"] = "absent-batch-edge";
    batch_edge.data["batch_id"] = "absent-graph-deletes";
    batch_edge.data["batch_index"] = 1u;
    batch_edge.data["batch_size"] = 2u;

    ASSERT_TRUE(applyReplicaBatchToRocksDB(
        *db_, {batch_node, batch_edge},
        "primary-graph", 7, graph));
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, single, "primary-graph", 7, graph));
    ASSERT_TRUE(applyReplicaBatchToRocksDB(
        *db_, {batch_node, batch_edge},
        "primary-graph", 7, graph));

    std::string value;
    const auto check_marker =
        [this, &value](const WALEntry& entry) {
            ASSERT_TRUE(readValue(
                walReplicaMarkerKey("primary-graph", entry.lsn),
                value));
            const auto marker = nlohmann::json::parse(value);
            EXPECT_EQ(marker.at("version"), 2u);
            EXPECT_EQ(marker.at("source_id"), "primary-graph");
            EXPECT_EQ(marker.at("source_epoch"), 7u);
            EXPECT_EQ(marker.at("lsn"), entry.lsn.toString());
        };
    check_marker(single);
    check_marker(batch_node);
    check_marker(batch_edge);

    ASSERT_TRUE(readValue(
        std::string(kWalReplicaCursorKey), value));
    const auto cursor = nlohmann::json::parse(value);
    EXPECT_EQ(cursor.at("version"), 2u);
    EXPECT_EQ(cursor.at("source_id"), "primary-graph");
    EXPECT_EQ(cursor.at("source_epoch"), 7u);
    EXPECT_EQ(cursor.at("lsn"), "1/3");

    EXPECT_FALSE(valueExists("node:absent-single-node"));
    EXPECT_FALSE(valueExists("node:absent-batch-node"));
    EXPECT_FALSE(valueExists("edge:absent-batch-edge"));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 0u);
}

TEST_F(
    WalReplicaApplyTest,
    GraphV1WholeBatchRollbackOnSecondIndexFailure) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    auto graph = std::make_shared<GraphIndexManager>(*db_);
    WALApplierConfig config;
    config.max_apply_retries = 1;
    WALApplier applier(config);
    applier.setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes, graph));

    WALEntry node;
    node.lsn = LSN(1, 1);
    node.type = WALEntryType::INSERT;
    node.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "node"},
        {"object_id", "must-rollback"},
        {"entity", {{"id", "must-rollback"}}},
        {"batch_id", "graph-rollback"},
        {"batch_index", 0u},
        {"batch_size", 2u},
    };
    WALEntry invalid_edge;
    invalid_edge.lsn = LSN(1, 2);
    invalid_edge.type = WALEntryType::INSERT;
    invalid_edge.data = {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "edge"},
        {"object_id", "broken-edge"},
        {"entity", {
            {"id", "broken-edge"},
            {"_from", "must-rollback"}
        }},
        {"batch_id", "graph-rollback"},
        {"batch_index", 1u},
        {"batch_size", 2u},
    };

    const auto result = applier.applyBatch(
        {node, invalid_edge}, "primary-graph", 1);
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(valueExists("node:must-rollback"));
    EXPECT_FALSE(valueExists("edge:broken-edge"));
    EXPECT_FALSE(valueExists(
        std::string(kWalReplicaCursorKey)));
}

TEST_F(WalReplicaApplyTest, RejectsUnconfiguredAndStaleSourceEpochs) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("users", "email").ok);

    WALApplierConfig config;
    config.max_apply_retries = 1;
    config.expected_source_id = "primary-a";
    config.expected_source_epoch = 7;
    WALApplier applier(config);
    applier.setSourceAwareApplyHandler(
        makeProductionReplicaApplyHandler(
            db_, indexes, std::make_shared<GraphIndexManager>(*db_)));

    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "epoch-user"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "epoch-user"},
            {"email", "epoch@example.test"}
        }},
    };

    const auto stale = applier.applyBatch(
        {entry}, "primary-a", 6);
    EXPECT_FALSE(stale.success);
    EXPECT_TRUE(stale.errors.front().find("epoch") != std::string::npos);
    EXPECT_FALSE(valueExists(
        KeySchema::makeRelationalKey("users", "epoch-user")));

    const auto foreign = applier.applyBatch(
        {entry}, "primary-b", 7);
    EXPECT_FALSE(foreign.success);

    const auto current = applier.applyBatch(
        {entry}, "primary-a", 7);
    ASSERT_TRUE(current.success)
        << nlohmann::json(current.errors).dump();
    EXPECT_EQ(applier.getSourceEpoch(), 7u);

    const auto retry = applier.applyBatch(
        {entry}, "primary-a", 7);
    ASSERT_TRUE(retry.success)
        << nlohmann::json(retry.errors).dump();

    std::string cursor;
    ASSERT_TRUE(readValue(
        std::string(kWalReplicaCursorKey), cursor));
    EXPECT_EQ(
        nlohmann::json::parse(cursor).at("source_epoch"),
        7u);
}

TEST_F(WalReplicaApplyTest, DataIdentityAndCursorSurviveRestartTogether) {
    const auto entry = insertEntry("1/1", "replica:key", "v1");
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1));

    reopen();

    std::string value;
    std::string marker;
    std::string cursor;
    EXPECT_TRUE(readValue("replica:key", value));
    EXPECT_EQ(value, "\"v1\"");
    ASSERT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", entry.lsn), marker));
    const auto marker_json = nlohmann::json::parse(marker);
    EXPECT_EQ(marker_json["version"], 2u);
    EXPECT_EQ(marker_json["source_epoch"], 1u);
    EXPECT_EQ(marker_json["source_id"], "primary-a");
    EXPECT_EQ(marker_json["lsn"], "1/1");
    EXPECT_EQ(
        marker_json["type"],
        static_cast<uint64_t>(WALEntryType::INSERT));
    EXPECT_EQ(marker_json["data"], entry.data);
    ASSERT_TRUE(readValue(std::string(kWalReplicaCursorKey), cursor));
    const auto cursor_json = nlohmann::json::parse(cursor);
    EXPECT_EQ(cursor_json["source_id"], "primary-a");
    EXPECT_EQ(cursor_json["lsn"], "1/1");
}

TEST_F(WalReplicaApplyTest, EntityDataIndexesMarkerAndCursorCommitTogether) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);

    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "one@example.test"}
        }},
    };

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1, indexes));
    const auto [status, keys] =
        indexes.scanKeysEqual("users", "email", "one@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(keys, (std::vector<std::string>{"user-1"}));
    std::string value;
    ASSERT_TRUE(readValue(
        themis::KeySchema::makeRelationalKey("users", "user-1"), value));
    ASSERT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", entry.lsn), value));
    ASSERT_TRUE(readValue(std::string(kWalReplicaCursorKey), value));

    std::string raw_version;
    ASSERT_TRUE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "user-1"),
        raw_version));
    const auto decoded_version =
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(
                raw_version.begin(), raw_version.end()));
    ASSERT_TRUE(decoded_version.has_value());
    EXPECT_EQ(*decoded_version, 1u);

    std::vector<nlohmann::json> cdc_records;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view value) {
            cdc_records.push_back(
                nlohmann::json::parse(value.begin(), value.end()));
            return true;
        }));
    ASSERT_EQ(cdc_records.size(), 1u);
    EXPECT_EQ(cdc_records.front().at("event_type"), "PUT");
    EXPECT_EQ(cdc_records.front().at("collection"), "users");
    EXPECT_EQ(cdc_records.front().at("key"), "users:user-1");
    EXPECT_EQ(
        cdc_records.front().at("metadata").at("wal_source_id"),
        "primary-a");
    EXPECT_EQ(
        cdc_records.front().at("metadata").at("wal_source_epoch"),
        1u);

    reopen();
    SecondaryIndexManager reopened_indexes(*db_);
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1, reopened_indexes));
    std::string reopened_version;
    ASSERT_TRUE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "user-1"),
        reopened_version));
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(
                reopened_version.begin(), reopened_version.end())),
        std::optional<uint64_t>(1u));
    const auto [duplicate_status, duplicate_keys] =
        reopened_indexes.scanKeysEqual(
            "users", "email", "one@example.test");
    ASSERT_TRUE(duplicate_status.ok);
    EXPECT_EQ(duplicate_keys, (std::vector<std::string>{"user-1"}));
    cdc_records.clear();
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view value) {
            cdc_records.push_back(
                nlohmann::json::parse(value.begin(), value.end()));
            return true;
        }));
    EXPECT_EQ(cdc_records.size(), 1u);
}

TEST_F(WalReplicaApplyTest, EntityDeleteRemovesDataAndIndexWithMarkerAndCursor) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);

    WALEntry insert;
    insert.lsn = LSN(1, 1);
    insert.type = WALEntryType::INSERT;
    insert.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "one@example.test"}
        }},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insert, "primary-a", 1, indexes));

    WALEntry remove;
    remove.lsn = LSN(1, 2);
    remove.type = WALEntryType::DELETE;
    remove.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 2u},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, indexes));

    std::string value;
    EXPECT_FALSE(readValue(
        KeySchema::makeRelationalKey("users", "user-1"), value));
    const auto [status, keys] =
        indexes.scanKeysEqual("users", "email", "one@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_TRUE(keys.empty());
    ASSERT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", remove.lsn), value));
    ASSERT_TRUE(readValue(std::string(kWalReplicaCursorKey), value));
    const auto cursor = nlohmann::json::parse(value);
    EXPECT_EQ(cursor["source_id"], "primary-a");
    EXPECT_EQ(cursor["lsn"], "1/2");
    std::string raw_version;
    ASSERT_TRUE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "user-1"),
        raw_version));
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(
                raw_version.begin(), raw_version.end())),
        std::optional<uint64_t>(2u));

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, indexes));
    EXPECT_TRUE(indexes.scanKeysEqual(
        "users", "email", "one@example.test").second.empty());
}

TEST_F(WalReplicaApplyTest, EntityDeleteAbsentPersistsAndReplaysZeroVersion) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);

    WALEntry remove;
    remove.lsn = LSN(1, 1);
    remove.type = WALEntryType::DELETE;
    remove.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "never-existed"},
        {"entity_version", 0u},
    };

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, indexes));
    reopen();
    std::string value;
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "never-existed"),
        value));
    ASSERT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", remove.lsn), value));

    SecondaryIndexManager reopened_indexes(*db_);
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, reopened_indexes));
    EXPECT_FALSE(readValue(
        KeySchema::makeRelationalKey("users", "never-existed"), value));
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "never-existed"),
        value));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 0u);
}

TEST_F(WalReplicaApplyTest, EntityV1RequiresExactUnsignedEntityVersion) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "one@example.test"}
        }},
    };
    std::string error;
    EXPECT_FALSE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error));

    entry.data["entity_version"] = int64_t{-1};
    EXPECT_FALSE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error));

    entry.data["entity_version"] = 0u;
    EXPECT_FALSE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error));

    entry.data["entity_version"] = 1u;
    EXPECT_TRUE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error)) << error;

    entry.type = WALEntryType::DELETE;
    entry.data.erase("entity");
    entry.data["entity_version"] = 0u;
    EXPECT_TRUE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error)) << error;
    entry.data.erase("entity_version");
    EXPECT_FALSE(themis::sharding::validateWalReplicaApplyEntry(
        entry, error));

    WALEntry raw = insertEntry("1/1", "raw:unchanged", "value");
    EXPECT_TRUE(themis::sharding::validateWalReplicaApplyEntry(
        raw, error)) << error;
}

TEST_F(WalReplicaApplyTest, EntityUpdateAppliesEntityAndIndexSemantics) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);

    WALEntry insert;
    insert.lsn = LSN(1, 1);
    insert.type = WALEntryType::INSERT;
    insert.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "old@example.test"}
        }},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insert, "primary-a", 1, indexes));

    WALEntry update = insert;
    update.lsn = LSN(1, 2);
    update.type = WALEntryType::UPDATE;
    update.data["entity_version"] = 2u;
    update.data["entity"]["email"] = "new@example.test";
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, update, "primary-a", 1, indexes));

    EXPECT_TRUE(indexes.scanKeysEqual(
        "users", "email", "old@example.test").second.empty());
    EXPECT_EQ(
        indexes.scanKeysEqual(
            "users", "email", "new@example.test").second,
        (std::vector<std::string>{"user-1"}));
}

TEST_F(
    WalReplicaApplyTest,
    EntityUpdateAndDeletePublishCanonicalJsonPreimagesForMaterializedViews) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);
    const auto binary_preimage =
        BaseEntity::fromFields(
            "user-1",
            {
                {"email", "old@example.test"},
                {"primary_key", "user-1"},
                {"score", int64_t{7}},
            });
    ASSERT_TRUE(indexes.put("users", binary_preimage).ok);

    WALEntry update;
    update.lsn = LSN(1, 1);
    update.type = WALEntryType::UPDATE;
    update.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 2u},
        {"entity", {
            {"primary_key", "user-1"},
            {"email", "new@example.test"},
            {"score", 9}
        }},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, update, "primary-a", 1, indexes));

    WALEntry remove;
    remove.lsn = LSN(1, 2);
    remove.type = WALEntryType::DELETE;
    remove.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 3u},
    };
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, indexes));

    std::vector<nlohmann::json> persisted_records;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&persisted_records](
            std::string_view, std::string_view value) {
            persisted_records.push_back(
                nlohmann::json::parse(value.begin(), value.end()));
            return true;
        }));
    ASSERT_EQ(persisted_records.size(), 2u);

    const auto update_record =
        themis::cdc::OutboxRecord::fromJson(persisted_records[0]);
    const auto delete_record =
        themis::cdc::OutboxRecord::fromJson(persisted_records[1]);
    ASSERT_TRUE(update_record.before_snapshot);
    EXPECT_EQ(
        *update_record.before_snapshot,
        binary_preimage.toJson());
    EXPECT_EQ(
        nlohmann::json::parse(*update_record.before_snapshot),
        nlohmann::json::parse(binary_preimage.toJson()));
    ASSERT_TRUE(delete_record.before_snapshot);
    EXPECT_EQ(
        *delete_record.before_snapshot,
        update.data.at("entity").dump());
    EXPECT_EQ(
        nlohmann::json::parse(*delete_record.before_snapshot),
        update.data.at("entity"));

    themis::cdc::CDCMaterializedViewOptions options;
    options.state_store_id = "wal-replica-materialized-contract";
    themis::cdc::CDCMaterializedViewMaintainer maintainer(
        *db_, std::move(options));
    for (size_t index = 0;
         index < persisted_records.size();
         ++index) {
        const auto record =
            themis::cdc::OutboxRecord::fromJson(
                persisted_records[index]);
        themis::Changefeed::ChangeEvent event;
        event.sequence = static_cast<uint64_t>(index + 1);
        event.type = record.event_type;
        event.key = record.key;
        event.value = record.value;
        event.timestamp_ms = record.created_at_ms;
        event.metadata = record.metadata;
        event.metadata["collection"] = record.collection;
        event.metadata["_cdc_outbox_sequence"] =
            record.outbox_sequence;
        event.metadata["_cdc_outbox_envelope_id"] =
            record.envelope_id;
        event.before_snapshot = record.before_snapshot;
        event.after_snapshot = record.after_snapshot;
        const auto applied = maintainer.applyEvent(event);
        EXPECT_TRUE(applied.succeeded()) << applied.message;
    }
    EXPECT_EQ(maintainer.lastAppliedSequence(), 2u);
}

TEST_F(WalReplicaApplyTest, EntityDeleteFailureLeavesDataIndexAndStateUntouched) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email").ok);
    ASSERT_TRUE(indexes.put(
        "users",
        BaseEntity::fromFields(
            "user-1", {{"email", "one@example.test"}})).ok);
    const std::string relational_key =
        KeySchema::makeRelationalKey("users", "user-1");
    ASSERT_TRUE(db_->put(relational_key, "{not-json"));

    WALEntry remove;
    remove.lsn = LSN(1, 1);
    remove.type = WALEntryType::DELETE;
    remove.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "user-1"},
        {"entity_version", 1u},
    };
    EXPECT_FALSE(applyReplicaEntryToRocksDB(
        *db_, remove, "primary-a", 1, indexes));

    std::string value;
    ASSERT_TRUE(readValue(relational_key, value));
    EXPECT_EQ(value, "{not-json");
    const auto [status, keys] =
        indexes.scanKeysEqual("users", "email", "one@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(keys, (std::vector<std::string>{"user-1"}));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-a", remove.lsn), value));
    EXPECT_FALSE(readValue(std::string(kWalReplicaCursorKey), value));
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "user-1"),
        value));
    size_t cdc_records = 0;
    ASSERT_TRUE(db_->scanPrefix(
        "cdc_outbox:",
        [&cdc_records](std::string_view, std::string_view) {
            ++cdc_records;
            return true;
        }));
    EXPECT_EQ(cdc_records, 0u);
}

TEST_F(WalReplicaApplyTest, EntityIndexFailureRollsBackDataMarkerAndCursor) {
    SecondaryIndexManager indexes(*db_);
    ASSERT_TRUE(indexes.createIndex("users", "email", true).ok);
    ASSERT_TRUE(indexes.put(
        "users",
        BaseEntity::fromFields(
            "existing", {{"email", "taken@example.test"}})).ok);

    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "new-user"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "new-user"},
            {"email", "taken@example.test"}
        }},
    };

    EXPECT_FALSE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1, indexes));
    std::string value;
    EXPECT_FALSE(readValue(
        KeySchema::makeRelationalKey("users", "new-user"), value));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-a", entry.lsn), value));
    EXPECT_FALSE(readValue(std::string(kWalReplicaCursorKey), value));
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "new-user"),
        value));
    const auto [status, keys] =
        indexes.scanKeysEqual(
            "users", "email", "taken@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(keys, (std::vector<std::string>{"existing"}));
}

TEST_F(
    WalReplicaApplyTest,
    CompleteEntityBatchFailureRollsBackFirstDataIndexMarkerAndCursor) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("users", "email", true).ok);
    ASSERT_TRUE(indexes->put(
        "users",
        BaseEntity::fromFields(
            "existing", {{"email", "taken@example.test"}})).ok);

    WALEntry first;
    first.lsn = LSN(1, 1);
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "batch-first"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "batch-first"},
            {"email", "free@example.test"}
        }},
        {"batch_id", "transaction-41"},
        {"batch_index", 0u},
        {"batch_size", 2u},
    };
    WALEntry second;
    second.lsn = LSN(1, 2);
    second.type = WALEntryType::INSERT;
    second.data = {
        {"representation", "entity-v1"},
        {"collection", "users"},
        {"primary_key", "batch-second"},
        {"entity_version", 1u},
        {"entity", {
            {"primary_key", "batch-second"},
            {"email", "taken@example.test"}
        }},
        {"batch_id", "transaction-41"},
        {"batch_index", 1u},
        {"batch_size", 2u},
    };

    WALApplierConfig config;
    config.replica_id = "batch-test";
    config.max_apply_retries = 1;
    WALApplier applier(config);
    applier.setSourceAwareBatchApplyHandler(
        makeProductionReplicaBatchApplyHandler(
            db_, indexes, std::make_shared<GraphIndexManager>(*db_)));

    const auto result = applier.applyBatch(
        {first, second}, "primary-batch", 1);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.entries_applied, 0u);
    EXPECT_EQ(applier.getCurrentLSN(), LSN(0, 0));

    std::string value;
    EXPECT_FALSE(readValue(
        KeySchema::makeRelationalKey("users", "batch-first"), value));
    EXPECT_FALSE(readValue(
        KeySchema::makeRelationalKey("users", "batch-second"), value));
    EXPECT_TRUE(indexes->scanKeysEqual(
        "users", "email", "free@example.test").second.empty());
    EXPECT_EQ(
        indexes->scanKeysEqual(
            "users", "email", "taken@example.test").second,
        (std::vector<std::string>{"existing"}));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-batch", first.lsn), value));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-batch", second.lsn), value));
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "batch-first"),
        value));
    EXPECT_FALSE(readValue(
        themis::storage::makeEntityOCCVersionKey(
            "users", "batch-second"),
        value));
    EXPECT_FALSE(readValue(
        std::string(kWalReplicaCursorKey), value));
}

TEST_F(
    WalReplicaApplyTest,
    CompleteEntityBatchCommitsAndReplaysExactly) {
    auto indexes = std::make_shared<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(indexes->createIndex("users", "email").ok);

    std::vector<WALEntry> entries;
    for (size_t index = 0; index < 2; ++index) {
        WALEntry entry;
        entry.lsn = LSN(1, index + 1);
        entry.type = WALEntryType::INSERT;
        const std::string pk =
            "batch-" + std::to_string(index + 1);
        entry.data = {
            {"representation", "entity-v1"},
            {"collection", "users"},
            {"primary_key", pk},
            {"entity_version", 1u},
            {"entity", {
                {"primary_key", pk},
                {"email", pk + "@example.test"}
            }},
            {"batch_id", "transaction-42"},
            {"batch_index", index},
            {"batch_size", 2u},
        };
        entries.push_back(std::move(entry));
    }

    EXPECT_TRUE(applyReplicaBatchToRocksDB(
        *db_, entries, "primary-batch", 1, *indexes));
    EXPECT_TRUE(applyReplicaBatchToRocksDB(
        *db_, entries, "primary-batch", 1, *indexes));

    for (const auto& entry : entries) {
        const auto pk =
            entry.data.at("primary_key").get<std::string>();
        std::string value;
        EXPECT_TRUE(readValue(
            KeySchema::makeRelationalKey("users", pk), value));
        EXPECT_TRUE(readValue(
            walReplicaMarkerKey("primary-batch", entry.lsn), value));
        std::string raw_version;
        ASSERT_TRUE(readValue(
            themis::storage::makeEntityOCCVersionKey(
                "users", pk),
            raw_version));
        EXPECT_EQ(
            themis::storage::decodeEntityOCCVersion(
                std::vector<uint8_t>(
                    raw_version.begin(), raw_version.end())),
            std::optional<uint64_t>(1u));
    }
    std::string cursor;
    ASSERT_TRUE(readValue(std::string(kWalReplicaCursorKey), cursor));
    EXPECT_EQ(nlohmann::json::parse(cursor).at("lsn"), "1/2");
    EXPECT_EQ(
        indexes->scanKeysEqual(
            "users", "email", "batch-1@example.test").second,
        (std::vector<std::string>{"batch-1"}));
}

TEST_F(WalReplicaApplyTest, EmptyDatabaseRecoversAsUnboundZeroCursor) {
    WALReplicaRecoveryState state;
    std::string error;
    ASSERT_TRUE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error)) << error;
    EXPECT_FALSE(state.has_progress);
    EXPECT_TRUE(state.source_id.empty());
    EXPECT_EQ(state.current_lsn, LSN(0, 0));

    WALApplier applier(WALApplierConfig{});
    EXPECT_TRUE(applier.initializeState(
        state.source_id, state.source_epoch, state.current_lsn));
    EXPECT_TRUE(applier.getSourceId().empty());
    EXPECT_EQ(applier.getCurrentLSN(), LSN(0, 0));
}

TEST_F(WalReplicaApplyTest, TwoSourcesAtSameLSNCannotOverwriteEachOther) {
    const auto first =
        insertEntry("1/1", "replica:shared", "from-primary-a");
    const auto second =
        insertEntry("1/1", "replica:shared", "from-primary-b");

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, first, "primary-a", 1));
    EXPECT_FALSE(applyReplicaEntryToRocksDB(
        *db_, second, "primary-b", 1));

    std::string value;
    std::string marker;
    ASSERT_TRUE(readValue("replica:shared", value));
    EXPECT_EQ(value, "\"from-primary-a\"");
    EXPECT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", first.lsn), marker));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-b", second.lsn), marker));
}

TEST_F(WalReplicaApplyTest, ExactDuplicateIsAppliedOnlyOnce) {
    const auto entry =
        insertEntry("1/1", "replica:duplicate", "same-payload");
    int append_count = 0;

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1,
        [&append_count] { ++append_count; }));
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, entry, "primary-a", 1,
        [&append_count] { ++append_count; }));

    EXPECT_EQ(append_count, 1);
    std::string value;
    ASSERT_TRUE(readValue("replica:duplicate", value));
    EXPECT_EQ(value, "\"same-payload\"");
}

TEST_F(WalReplicaApplyTest, RawKvUpdateUsesPutSemantics) {
    const auto insert =
        insertEntry("1/1", "replica:update", "old");
    auto update =
        insertEntry("1/2", "replica:update", "new");
    update.type = WALEntryType::UPDATE;

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insert, "primary-a", 1));
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, update, "primary-a", 1));

    std::string value;
    ASSERT_TRUE(readValue("replica:update", value));
    EXPECT_EQ(value, "\"new\"");
    ASSERT_TRUE(readValue(
        walReplicaMarkerKey("primary-a", update.lsn), value));
}

TEST_F(WalReplicaApplyTest, ConflictingPayloadAndTypeAreRejected) {
    const auto first =
        insertEntry("1/1", "replica:conflict", "first");
    auto payload_conflict =
        insertEntry("1/1", "replica:conflict", "second");
    auto type_conflict = first;
    type_conflict.type = WALEntryType::UPDATE;
    int append_count = 0;

    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, first, "primary-a", 1,
        [&append_count] { ++append_count; }));
    EXPECT_FALSE(applyReplicaEntryToRocksDB(
        *db_, payload_conflict, "primary-a", 1,
        [&append_count] { ++append_count; }));
    EXPECT_FALSE(applyReplicaEntryToRocksDB(
        *db_, type_conflict, "primary-a", 1,
        [&append_count] { ++append_count; }));

    EXPECT_EQ(append_count, 1);
    std::string value;
    ASSERT_TRUE(readValue("replica:conflict", value));
    EXPECT_EQ(value, "\"first\"");
}

TEST_F(WalReplicaApplyTest, RecoveryRestoresSourceAndCursorForNextLSN) {
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insertEntry("1/1", "replica:first", "one"), "primary-a", 1));

    reopen();

    WALReplicaRecoveryState state;
    std::string error;
    ASSERT_TRUE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error)) << error;
    EXPECT_TRUE(state.has_progress);
    EXPECT_EQ(state.source_id, "primary-a");
    EXPECT_EQ(state.current_lsn, LSN(1, 1));

    WALApplierConfig config;
    config.replica_id = "recovered";
    config.max_apply_retries = 1;
    WALApplier applier(config);
    ASSERT_TRUE(applier.initializeState(
        state.source_id, state.source_epoch, state.current_lsn));
    applier.setSourceAwareApplyHandler(
        [this](
            const WALEntry& entry,
            std::string_view source_id,
            uint64_t source_epoch) {
            return applyReplicaEntryToRocksDB(
                *db_, entry, source_id, source_epoch);
        });

    const auto result = applier.applyBatch(
        {insertEntry("1/2", "replica:second", "two")},
        "primary-a", 1);
    ASSERT_TRUE(result.success) << nlohmann::json(result.errors).dump();
    EXPECT_EQ(applier.getCurrentLSN(), LSN(1, 2));
    EXPECT_EQ(applier.getSourceId(), "primary-a");

    std::string value;
    ASSERT_TRUE(readValue("replica:second", value));
    EXPECT_EQ(value, "\"two\"");
}

TEST_F(WalReplicaApplyTest, ApplierRejectsChangedSourceWithoutMutation) {
    WALApplierConfig config;
    config.replica_id = "single-source";
    config.max_apply_retries = 1;
    WALApplier applier(config);
    applier.setSourceAwareApplyHandler(
        [this](
            const WALEntry& entry,
            std::string_view source_id,
            uint64_t source_epoch) {
            return applyReplicaEntryToRocksDB(
                *db_, entry, source_id, source_epoch);
        });

    ASSERT_TRUE(applier.applyBatch(
        {insertEntry("1/1", "replica:bound", "a")}, "primary-a", 1).success);
    const auto changed = applier.applyBatch(
        {insertEntry("1/2", "replica:forbidden", "b")}, "primary-b", 1);
    EXPECT_FALSE(changed.success);
    EXPECT_EQ(applier.getCurrentLSN(), LSN(1, 1));
    EXPECT_EQ(applier.getSourceId(), "primary-a");

    std::string value;
    EXPECT_FALSE(readValue("replica:forbidden", value));
}

TEST_F(WalReplicaApplyTest, FailedInitialApplyDoesNotBindSource) {
    WALApplier applier(WALApplierConfig{.max_apply_retries = 1});
    applier.setSourceAwareApplyHandler(
        [](const WALEntry&, std::string_view, uint64_t) { return false; });

    const auto failed = applier.applyBatch(
        {insertEntry("1/1", "replica:initial-failure", "first")},
        "primary-a", 1);
    EXPECT_FALSE(failed.success);
    EXPECT_TRUE(applier.getSourceId().empty());
    EXPECT_EQ(applier.getCurrentLSN(), LSN(0, 0));

    applier.setSourceAwareApplyHandler(
        [this](
            const WALEntry& entry,
            std::string_view source_id,
            uint64_t source_epoch) {
            return applyReplicaEntryToRocksDB(
                *db_, entry, source_id, source_epoch);
        });
    ASSERT_TRUE(applier.applyBatch(
        {insertEntry("1/1", "replica:retry-other-source", "second")},
        "primary-b", 1).success);
    EXPECT_EQ(applier.getSourceId(), "primary-b");
}

TEST_F(WalReplicaApplyTest, CorruptCursorFailsRecoveryInsteadOfResetting) {
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, insertEntry("1/1", "replica:corrupt", "value"),
        "primary-a", 1));
    ASSERT_TRUE(db_->put(std::string(kWalReplicaCursorKey), "not-json"));

    WALReplicaRecoveryState state;
    std::string error;
    EXPECT_FALSE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(state.has_progress);
    EXPECT_TRUE(state.source_id.empty());
    EXPECT_EQ(state.current_lsn, LSN(0, 0));
}

TEST_F(WalReplicaApplyTest, ClosedDatabaseRecoveryFailsClosed) {
    db_->close();

    WALReplicaRecoveryState state;
    std::string error;
    EXPECT_FALSE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(state.has_progress);
}

TEST_F(WalReplicaApplyTest, MultiplePersistedMarkerSourcesFailRecovery) {
    const auto first =
        insertEntry("1/1", "replica:one-source", "one");
    ASSERT_TRUE(applyReplicaEntryToRocksDB(
        *db_, first, "primary-a", 1));
    const nlohmann::json foreign_marker = {
        {"version", 2},
        {"source_epoch", 1},
        {"source_id", "primary-b"},
        {"lsn", "1/1"},
        {"type", static_cast<uint64_t>(WALEntryType::INSERT)},
        {"data", first.data},
    };
    ASSERT_TRUE(db_->put(
        walReplicaMarkerKey("primary-b", LSN(1, 1)),
        foreign_marker.dump()));

    WALReplicaRecoveryState state;
    std::string error;
    EXPECT_FALSE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error));
    EXPECT_NE(error.find("multiple"), std::string::npos);
}

TEST_F(WalReplicaApplyTest, LegacyMarkersFailWithoutMigration) {
    ASSERT_TRUE(db_->put(
        "replica_applied/1/1", R"({"key":"legacy"})"));

    WALReplicaRecoveryState state;
    std::string error;
    EXPECT_FALSE(recoverWALReplicaStateFromRocksDB(
        *db_, state, error));
    EXPECT_NE(error.find("unsupported"), std::string::npos);
}

TEST_F(WalReplicaApplyTest, ReservedPrefixesRejectBeforeAppend) {
    const std::vector<std::string> reserved_keys = {
        std::string(kWalReplicaCursorKey),
        walReplicaMarkerKey("primary-a", LSN(1, 1)),
        "replica_applied/user-key",
    };
    int append_count = 0;
    for (const auto& reserved_key : reserved_keys) {
        ASSERT_TRUE(db_->put(reserved_key, "existing-data"));
        const auto entry = insertEntry("1/1", reserved_key, "replacement");
        EXPECT_FALSE(applyReplicaEntryToRocksDB(
            *db_, entry, "primary-a", 1,
            [&append_count] { ++append_count; }));
        std::string value;
        ASSERT_TRUE(readValue(reserved_key, value));
        EXPECT_EQ(value, "existing-data");
    }
    EXPECT_EQ(append_count, 0);
}

TEST_F(
    WalReplicaApplyTest,
    UnsupportedControlTypesNeverCreateMarkerOrCursor) {
    for (const auto type : {
             WALEntryType::BEGIN_TX,
             WALEntryType::COMMIT_TX,
             WALEntryType::ABORT_TX,
             WALEntryType::CHECKPOINT,
             WALEntryType::PREPARE_TX,
             WALEntryType::COMMIT_INTENT}) {
        auto entry = insertEntry(
            "1/1", "replica:control:blocked", "payload");
        entry.type = type;
        int append_count = 0;
        EXPECT_FALSE(applyReplicaEntryToRocksDB(
            *db_, entry, "primary-a", 1,
            [&append_count] { ++append_count; }));
        EXPECT_EQ(append_count, 0);

        std::string stored;
        EXPECT_FALSE(readValue("replica:control:blocked", stored));
        EXPECT_FALSE(readValue(
            walReplicaMarkerKey("primary-a", entry.lsn), stored));
        EXPECT_FALSE(readValue(
            std::string(kWalReplicaCursorKey), stored));
    }
}

TEST_F(
    WalReplicaApplyTest,
    UnsupportedGraphRepresentationNeverCreatesReceiverState) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "graph-v1"},
        {"collection", "nodes"},
        {"primary_key", "graph-1"},
        {"entity", {{"kind", "node"}}},
    };
    WALApplierConfig config;
    config.replica_id = "test";
    config.max_apply_retries = 1;
    WALApplier applier(config);
    int handler_calls = 0;
    applier.setSourceAwareApplyHandler(
        [this, &handler_calls](
            const WALEntry& received,
            std::string_view source_id,
            uint64_t source_epoch) {
            ++handler_calls;
            return applyReplicaEntryToRocksDB(
                *db_, received, source_id, source_epoch);
        });

    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto result = applier.applyBatch(
            {entry}, "primary-a", 1);
        EXPECT_FALSE(result.success);
        EXPECT_EQ(result.entries_applied, 0u);
        EXPECT_FALSE(result.errors.empty());
    }

    EXPECT_EQ(handler_calls, 0);
    std::string stored;
    EXPECT_FALSE(readValue(
        themis::KeySchema::makeRelationalKey("nodes", "graph-1"),
        stored));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-a", entry.lsn), stored));
    EXPECT_FALSE(readValue(std::string(kWalReplicaCursorKey), stored));
}

TEST_F(WalReplicaApplyTest, ClosedDatabaseLeavesNoDataMarkerOrCursor) {
    const auto entry =
        insertEntry("1/1", "replica:failed", "value");
    WALApplierConfig config;
    config.replica_id = "test";
    config.max_apply_retries = 1;
    WALApplier applier(config);
    applier.setSourceAwareApplyHandler(
        [this](
            const WALEntry& received,
            std::string_view source_id,
            uint64_t source_epoch) {
            return applyReplicaEntryToRocksDB(
                *db_, received, source_id, source_epoch,
                [this] { db_->close(); });
        });

    const auto result = applier.applyBatch(
        {entry}, "primary-a", 1);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.entries_applied, 0u);

    reopen();
    std::string value;
    EXPECT_FALSE(readValue("replica:failed", value));
    EXPECT_FALSE(readValue(
        walReplicaMarkerKey("primary-a", entry.lsn), value));
    EXPECT_FALSE(readValue(std::string(kWalReplicaCursorKey), value));
}

}  // namespace
