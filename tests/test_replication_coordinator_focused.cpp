#include <gtest/gtest.h>
#include "sharding/replication_coordinator.h"
#include "sharding/write_concern.h"
#include <memory>
#include <chrono>
#include <future>
#include <thread>

using namespace themis::sharding;

namespace {
ReplicationAcknowledgment appliedAck(
    const std::string& replica_id, const LSN& lsn) {
    return {replica_id, "primary", 7, lsn, "applied"};
}
} // namespace

// ============================================================================
// QW-28: ReplicationCoordinator Fail-Closed Guard Tests
// ============================================================================

class ReplicationCoordinatorTest : public ::testing::Test {
protected:
    std::shared_ptr<ReplicationCoordinator> coordinator_;

    void SetUp() override {
        // Create a coordinator with nullptr shipper (minimal setup for fail-closed testing)
        // The recordAcknowledgment() guard should reject empty replica_id before using shipper
        coordinator_ = std::make_shared<ReplicationCoordinator>(nullptr);
    }
};

TEST_F(ReplicationCoordinatorTest, RecordAcknowledgmentFailsClosedForEmptyReplicaId) {
    // Fail-closed: reject empty replica_id immediately
    LSN lsn(1, 100);  // segment=1, offset=100
    
    // Should not crash or process empty replica_id (fail-closed guard)
    // This should be handled silently by the guard
    coordinator_->recordAcknowledgment(
        ReplicationAcknowledgment{"", "primary", 7, lsn, "applied"});
    
    // Verify no exception was thrown (the guard prevents processing)
    // Test passes if no crash or assertion failure occurs
}

TEST_F(ReplicationCoordinatorTest, RecordAcknowledgmentAcceptsValidReplicaId) {
    // Positive case: valid non-empty replica_id should be processed
    LSN lsn(1, 100);
    
    // Should accept non-empty replica_id
    coordinator_->recordAcknowledgment(appliedAck("replica_001", lsn));
    
    // Test passes if no crash occurs (acknowledgment may or may not be recorded
    // depending on shipper state, but guard should not reject it)
}

TEST_F(ReplicationCoordinatorTest, StrongerConcernFailsClosedWithoutShipper) {
    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;

    const auto result = coordinator_->waitForReplication(LSN(1, 10), concern);

    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 1U);
    EXPECT_NE(result.error_message.find("Replication unavailable"), std::string::npos);
}

TEST_F(ReplicationCoordinatorTest, MalformedWriteConcernIsRejected) {
    EXPECT_EQ(parseWriteConcern("eventually"), WriteConcern::INVALID);
}

class ReplicationCoordinatorQuorumTest : public ::testing::Test {
protected:
    void SetUp() override {
        WALManagerConfig wal_config;
        wal_config.wal_directory = "./test_replication_coordinator_ack_wal";
        auto wal = std::make_shared<WALManager>(wal_config);

        WALShipperConfig shipper_config;
        shipper_config.primary_id = "primary";
        shipper_config.source_epoch = 7;
        shipper_ = std::make_shared<WALShipper>(wal, shipper_config);
        shipper_->addReplica("replica-1", "https://replica-1");
        shipper_->addReplica("replica-2", "https://replica-2");
        coordinator_ = std::make_shared<ReplicationCoordinator>(shipper_);
    }

    std::shared_ptr<WALShipper> shipper_;
    std::shared_ptr<ReplicationCoordinator> coordinator_;
};

TEST_F(ReplicationCoordinatorQuorumTest, DuplicateAndUnknownAcksCannotFabricateAll) {
    const LSN lsn(1, 20);
    WriteConcernConfig concern;
    concern.level = WriteConcern::ALL;
    concern.timeout = std::chrono::milliseconds(250);

    auto wait = std::async(std::launch::async, [&] {
        return coordinator_->waitForReplication(lsn, concern);
    });

    coordinator_->recordAcknowledgment(appliedAck("replica-unknown", lsn));
    coordinator_->recordAcknowledgment(appliedAck("replica-1", lsn));
    coordinator_->recordAcknowledgment(appliedAck("replica-1", lsn));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(wait.wait_for(std::chrono::milliseconds(0)), std::future_status::timeout);

    const auto result = wait.get();
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 2U);
    EXPECT_EQ(result.replicas_required, 3U);
}

TEST_F(ReplicationCoordinatorQuorumTest, DistinctConfiguredReplicasSatisfyAll) {
    const LSN lsn(1, 21);
    WriteConcernConfig concern;
    concern.level = WriteConcern::ALL;
    concern.timeout = std::chrono::milliseconds(250);

    auto wait = std::async(std::launch::async, [&] {
        return coordinator_->waitForReplication(lsn, concern);
    });

    coordinator_->recordAcknowledgment(appliedAck("replica-1", lsn));
    coordinator_->recordAcknowledgment(appliedAck("replica-2", lsn));

    const auto result = wait.get();
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 3U);
    EXPECT_EQ(result.replicas_required, 3U);
}

TEST_F(ReplicationCoordinatorQuorumTest, AckBeforeRegistrationIsNotLost) {
    const LSN lsn(1, 22);
    coordinator_->recordAcknowledgment(appliedAck("replica-1", lsn));

    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::milliseconds(50);

    const auto result = coordinator_->waitForReplication(lsn, concern);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 2U);
}

TEST_F(ReplicationCoordinatorQuorumTest, UnverifiedOutcomeAndStaleEpochAreRejected) {
    const LSN lsn(1, 24);
    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    concern.timeout = std::chrono::milliseconds(30);

    auto wait = std::async(std::launch::async, [&] {
        return coordinator_->waitForReplication(lsn, concern);
    });
    coordinator_->recordAcknowledgment(
        ReplicationAcknowledgment{"replica-1", "primary", 6, lsn, "applied"});
    coordinator_->recordAcknowledgment(
        ReplicationAcknowledgment{"replica-1", "primary", 7, lsn, "accepted"});

    const auto result = wait.get();
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 1U);
}

TEST_F(ReplicationCoordinatorTest, StrongerConcernFailsClosedWithoutSourceEpoch) {
    WALManagerConfig wal_config;
    wal_config.wal_directory = "./test_replication_coordinator_epoch_wal";
    WALShipperConfig config;
    config.primary_id = "primary";
    auto shipper = std::make_shared<WALShipper>(
        std::make_shared<WALManager>(wal_config), config);
    shipper->addReplica("replica-1", "https://replica-1");
    ReplicationCoordinator coordinator(shipper);

    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    const auto result = coordinator.waitForReplication(LSN(1, 26), concern);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("source identity"), std::string::npos);
}

TEST_F(ReplicationCoordinatorQuorumTest, ConcurrentDuplicateAcksCountReplicaOnce) {
    const LSN lsn(1, 25);
    WriteConcernConfig concern;
    concern.level = WriteConcern::ALL;
    concern.timeout = std::chrono::milliseconds(100);

    auto wait = std::async(std::launch::async, [&] {
        return coordinator_->waitForReplication(lsn, concern);
    });
    std::vector<std::thread> ack_threads;
    for (int i = 0; i < 16; ++i) {
        ack_threads.emplace_back([&] {
            coordinator_->recordAcknowledgment(appliedAck("replica-1", lsn));
        });
    }
    for (auto& thread : ack_threads) {
        thread.join();
    }

    const auto result = wait.get();
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 2U);
}

TEST(WALShipperAcknowledgmentValidation, RejectsIncompleteOrMismatchedEvidence) {
    const LSN lsn(4, 9);
    nlohmann::json body = {
        {"success", true},
        {"replica_id", "replica-1"},
        {"primary_id", "primary"},
        {"source_epoch", 7},
        {"outcome", "applied"},
        {"last_applied_lsn", lsn.toString()}};

    EXPECT_TRUE(WALShipper::parseAcknowledgment(
        body, "replica-1", "primary", 7, lsn).has_value());

    body.erase("replica_id");
    EXPECT_FALSE(WALShipper::parseAcknowledgment(
        body, "replica-1", "primary", 7, lsn).has_value());
}

TEST(WALShipperAcknowledgmentValidation, RejectsDuplicateReplicaIdentity) {
    WALManagerConfig wal_config;
    wal_config.wal_directory = "./test_replication_coordinator_duplicate_wal";
    WALShipper shipper(
        std::make_shared<WALManager>(wal_config), WALShipperConfig{});
    shipper.addReplica("replica-1", "https://replica-1");
    EXPECT_THROW(
        shipper.addReplica("replica-1", "https://other"),
        std::invalid_argument);
}

TEST_F(ReplicationCoordinatorTest, StrongerConcernFailsClosedWhenDisabled) {
    WALManagerConfig wal_config;
    wal_config.wal_directory = "./test_replication_coordinator_disabled_wal";
    auto shipper = std::make_shared<WALShipper>(
        std::make_shared<WALManager>(wal_config), WALShipperConfig{});
    shipper->addReplica("replica-1", "https://replica-1");
    ReplicationCoordinator coordinator(shipper);
    coordinator.setEnabled(false);

    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    const auto result = coordinator.waitForReplication(LSN(1, 23), concern);

    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("Replication unavailable"), std::string::npos);
}
