#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "server/auth_middleware.h"
#include "server/entity_api_handler.h"
#include "sharding/consistent_hash.h"
#include "sharding/redundancy_strategy.h"
#include "sharding/replication_coordinator.h"
#include "sharding/shard_topology.h"
#include "sharding/wal_manager.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>

using namespace themis;
using namespace themis::server;
using namespace themis::sharding;
using json = nlohmann::json;

namespace {

class EntityWriteConcernTest : public ::testing::Test {
protected:
    void SetUp() override {
        database_path_ = std::filesystem::temp_directory_path() /
            ("themis_entity_write_concern_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
        RocksDBWrapper::Config storage_config;
        storage_config.db_path = database_path_.string();
        storage_ = std::make_shared<RocksDBWrapper>(storage_config);
        ASSERT_TRUE(storage_->open());

        secondary_index_ = std::make_shared<SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<VectorIndexManager>(*storage_);
        transaction_manager_ = std::make_shared<TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);
        key_provider_ = std::make_shared<MockKeyProvider>();
        field_encryption_ = std::make_shared<FieldEncryption>(key_provider_);
        auth_ = std::make_shared<AuthMiddleware>();
    }

    void TearDown() override {
        transaction_manager_.reset();
        secondary_index_.reset();
        graph_index_.reset();
        vector_index_.reset();
        storage_.reset();
        std::filesystem::remove_all(database_path_);
    }

    http::request<http::string_body> request(
        const std::string& key,
        const std::string& concern = "") {
        http::request<http::string_body> result;
        result.method(http::verb::put);
        result.target(
            "/entities/" + key +
            (concern.empty() ? "" : "?write_concern=" + concern));
        result.set(http::field::content_type, "application/json");
        result.body() = json{
            {"key", key},
            {"blob", R"({"value":1})"}
        }.dump();
        result.prepare_payload();
        return result;
    }

    std::unique_ptr<EntityApiHandler> handler(
        EntityApiConfig config,
        std::shared_ptr<WALManager> wal = nullptr,
        std::shared_ptr<ReplicationCoordinator> coordinator = nullptr,
        std::shared_ptr<CollectionRedundancyManager> redundancy = nullptr,
        std::shared_ptr<ConsistentHashRing> ring = nullptr,
        std::shared_ptr<ShardTopology> topology = nullptr) {
        config.trusted_single_tenant_mode = true;
        return std::make_unique<EntityApiHandler>(
            storage_, secondary_index_, graph_index_, transaction_manager_,
            field_encryption_, key_provider_, auth_, config, nullptr, nullptr,
            std::move(wal), std::move(coordinator), nullptr,
            std::move(redundancy), std::move(ring), std::move(topology));
    }

    bool entityExists(const std::string& table, const std::string& pk) {
        const auto result =
            storage_->get(KeySchema::makeRelationalKey(table, pk));
        return result && result.value().has_value();
    }

    std::shared_ptr<WALManager> makeWal() {
        WALManagerConfig config;
        config.wal_directory =
            (database_path_ / "entity-replication-wal").string();
        return std::make_shared<WALManager>(config);
    }

    std::pair<std::shared_ptr<WALShipper>,
              std::shared_ptr<ReplicationCoordinator>>
    makeCoordinator(const std::shared_ptr<WALManager>& wal,
                    size_t replica_count = 1) {
        WALShipperConfig config;
        config.primary_id = "primary";
        config.source_epoch = 7;
        auto shipper = std::make_shared<WALShipper>(wal, config);
        for (size_t i = 0; i < replica_count; ++i) {
            const auto id = "replica-" + std::to_string(i + 1);
            shipper->addReplica(id, "https://" + id);
        }
        return {shipper, std::make_shared<ReplicationCoordinator>(shipper)};
    }

    std::filesystem::path database_path_;
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<GraphIndexManager> graph_index_;
    std::shared_ptr<VectorIndexManager> vector_index_;
    std::shared_ptr<TransactionManager> transaction_manager_;
    std::shared_ptr<FieldEncryption> field_encryption_;
    std::shared_ptr<KeyProvider> key_provider_;
    std::shared_ptr<AuthMiddleware> auth_;
};

TEST_F(EntityWriteConcernTest, OneDoesNotRequireReplicationAndCommits) {
    auto entity_handler = handler(EntityApiConfig{});

    const auto response =
        entity_handler->handlePut(request("users:one", "ONE"));

    EXPECT_EQ(response.result(), http::status::created);
    EXPECT_TRUE(entityExists("users", "one"));
}

TEST_F(EntityWriteConcernTest, InvalidConcernIsRejectedBeforeMutation) {
    auto entity_handler = handler(EntityApiConfig{});

    const auto response =
        entity_handler->handlePut(request("users:invalid", "EVENTUALLY"));

    EXPECT_EQ(response.result(), http::status::bad_request);
    EXPECT_FALSE(entityExists("users", "invalid"));
}

TEST_F(EntityWriteConcernTest, MissingReplicationDependenciesRejectBeforeMutation) {
    EntityApiConfig config;
    config.feature_replication = true;
    auto entity_handler = handler(config);

    const auto response =
        entity_handler->handlePut(request("users:missing", "MAJORITY"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    EXPECT_FALSE(entityExists("users", "missing"));
}

TEST_F(EntityWriteConcernTest, DisabledCoordinatorRejectsBeforeMutation) {
    auto wal = makeWal();
    auto [shipper, coordinator] = makeCoordinator(wal);
    (void)shipper;
    coordinator->setEnabled(false);
    EntityApiConfig config;
    config.feature_replication = true;
    auto entity_handler = handler(config, wal, coordinator);

    const auto response =
        entity_handler->handlePut(request("users:disabled", "MAJORITY"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    EXPECT_FALSE(entityExists("users", "disabled"));
}

TEST_F(EntityWriteConcernTest, MissingReplicaAckTimesOutWithoutClaimingSuccess) {
    auto wal = makeWal();
    auto [shipper, coordinator] = makeCoordinator(wal);
    (void)shipper;
    EntityApiConfig config;
    config.feature_replication = true;
    config.write_concern_timeout = std::chrono::milliseconds(20);
    auto entity_handler = handler(config, wal, coordinator);

    const auto response =
        entity_handler->handlePut(request("users:timeout", "MAJORITY"));

    EXPECT_EQ(response.result(), http::status::gateway_timeout);
    const auto body = json::parse(response.body());
    EXPECT_FALSE(body.at("success").get<bool>());
    EXPECT_TRUE(body.at("primary_committed").get<bool>());
    EXPECT_FALSE(body.at("retry_safe").get<bool>());
    EXPECT_EQ(body.at("outcome"), "locally_committed_indeterminate");
    EXPECT_TRUE(entityExists("users", "timeout"));
}

TEST_F(EntityWriteConcernTest, VerifiedReplicaAckAllowsSuccess) {
    auto wal = makeWal();
    auto [shipper, coordinator] = makeCoordinator(wal);
    (void)shipper;
    EntityApiConfig config;
    config.feature_replication = true;
    config.write_concern_timeout = std::chrono::milliseconds(500);
    auto entity_handler = handler(config, wal, coordinator);

    auto response_future = std::async(std::launch::async, [&] {
        return entity_handler->handlePut(
            request("users:acknowledged", "MAJORITY"));
    });

    std::optional<LSN> lsn;
    for (int attempt = 0; attempt < 100 && !lsn; ++attempt) {
        const auto entries = wal->readRange(wal->getOldestLSN());
        if (!entries.empty()) {
            lsn = entries.front().lsn;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    ASSERT_TRUE(lsn.has_value());
    coordinator->recordAcknowledgment(
        ReplicationAcknowledgment{
            "replica-1", "primary", 7, *lsn, "applied"});

    const auto response = response_future.get();
    EXPECT_EQ(response.result(), http::status::created);
    EXPECT_TRUE(json::parse(response.body()).at("success").get<bool>());
    EXPECT_TRUE(entityExists("users", "acknowledged"));
}

TEST_F(EntityWriteConcernTest, AllRequiresEveryConfiguredReplicaAck) {
    auto wal = makeWal();
    auto [shipper, coordinator] = makeCoordinator(wal, 2);
    (void)shipper;
    EntityApiConfig config;
    config.feature_replication = true;
    config.write_concern_timeout = std::chrono::milliseconds(500);
    auto entity_handler = handler(config, wal, coordinator);

    auto response_future = std::async(std::launch::async, [&] {
        return entity_handler->handlePut(request("users:all", "ALL"));
    });

    std::optional<LSN> lsn;
    for (int attempt = 0; attempt < 100 && !lsn; ++attempt) {
        const auto entries = wal->readRange(wal->getOldestLSN());
        if (!entries.empty()) {
            lsn = entries.front().lsn;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    ASSERT_TRUE(lsn.has_value());
    coordinator->recordAcknowledgment(
        ReplicationAcknowledgment{
            "replica-1", "primary", 7, *lsn, "applied"});
    EXPECT_EQ(response_future.wait_for(std::chrono::milliseconds(50)),
              std::future_status::timeout)
        << "ALL returned success before the final configured replica ACK";
    coordinator->recordAcknowledgment(
        ReplicationAcknowledgment{
            "replica-2", "primary", 7, *lsn, "applied"});

    const auto response = response_future.get();
    EXPECT_EQ(response.result(), http::status::created);
    EXPECT_TRUE(json::parse(response.body()).at("success").get<bool>());
    EXPECT_TRUE(entityExists("users", "all"));
}

TEST_F(EntityWriteConcernTest, RaidConcernFailureHasNoBestEffortFallback) {
    auto redundancy = std::make_shared<CollectionRedundancyManager>();
    RedundancyConfig raid_config;
    raid_config.mode = RedundancyMode::MIRROR;
    raid_config.replication_factor = 1;
    raid_config.write_concern = WriteConcern::MAJORITY;
    redundancy->setCollectionConfig("users", raid_config);
    auto ring = std::make_shared<ConsistentHashRing>(10);
    ring->addNode("shard-1");
    auto topology = std::make_shared<ShardTopology>();

    EntityApiConfig config;
    config.feature_raid = true;
    auto entity_handler =
        handler(config, nullptr, nullptr, redundancy, ring, topology);

    const auto response =
        entity_handler->handlePut(request("users:raid-failed"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("primary_committed").get<bool>());
    EXPECT_FALSE(body.at("success").get<bool>());
    EXPECT_TRUE(entityExists("users", "raid-failed"));
}

} // namespace
