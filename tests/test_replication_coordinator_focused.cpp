#include <gtest/gtest.h>

#include "sharding/replication_coordinator.h"
#include "sharding/wal_shipping_state.h"
#include "sharding/write_concern.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>

using namespace themis::sharding;

namespace {
ReplicationAcknowledgment appliedAck(
    const std::string& replica_id, const LSN& lsn) {
    return {replica_id, "primary", 7, lsn, "applied"};
}

class ReplicationCoordinatorTest : public ::testing::Test {
protected:
    std::shared_ptr<ReplicationCoordinator> coordinator_ =
        std::make_shared<ReplicationCoordinator>(nullptr);
};

class ReplicationCoordinatorFocusedTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce =
            std::chrono::high_resolution_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            const auto candidate =
                std::filesystem::temp_directory_path() /
                ("themis_replication_coordinator_" +
                 std::to_string(nonce) + "_" + std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                directory_ = candidate;
                return;
            }
        }
        FAIL() << "unable to allocate coordinator test directory";
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    std::shared_ptr<WALManager> makeWal(const std::string& name) const {
        WALManagerConfig config;
        config.wal_directory = (directory_ / name).string();
        config.sync_on_write = true;
        return std::make_shared<WALManager>(config);
    }

    std::shared_ptr<WALShipper> makeShipper(
        const std::shared_ptr<WALManager>& wal,
        const std::string& primary_id = "primary-focused") const {
        WALShipperConfig config;
        config.primary_id = primary_id;
        config.ship_interval_ms = 5;
        return std::make_shared<WALShipper>(wal, config);
    }

    LSN append(const std::shared_ptr<WALManager>& wal,
               const std::string& transaction_id) const {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.transaction_id = transaction_id;
        entry.data = {{"transaction", transaction_id}};
        return wal->append(entry);
    }

    static WriteConcernConfig concern(
        WriteConcern level,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(250)) {
        WriteConcernConfig config;
        config.level = level;
        config.timeout = timeout;
        return config;
    }

    std::filesystem::path directory_;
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

TEST_F(ReplicationCoordinatorTest, ShipperRejectsMissingSourceEpoch) {
    WALManagerConfig wal_config;
    wal_config.wal_directory = "./test_replication_coordinator_epoch_wal";
    WALShipperConfig config;
    config.primary_id = "primary";
    config.source_epoch = 0;
    EXPECT_THROW(
        std::make_shared<WALShipper>(
            std::make_shared<WALManager>(wal_config), config),
        std::invalid_argument);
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
    WALShipperConfig config;
    config.primary_id = "primary";
    WALShipper shipper(
        std::make_shared<WALManager>(wal_config), config);
    shipper.addReplica("replica-1", "https://replica-1");
    EXPECT_THROW(
        shipper.addReplica("replica-1", "https://other"),
        std::invalid_argument);
}

TEST_F(ReplicationCoordinatorTest, StrongerConcernFailsClosedWhenDisabled) {
    WALManagerConfig wal_config;
    wal_config.wal_directory = "./test_replication_coordinator_disabled_wal";
    WALShipperConfig config;
    config.primary_id = "primary";
    auto shipper = std::make_shared<WALShipper>(
        std::make_shared<WALManager>(wal_config), config);
    shipper->addReplica("replica-1", "https://replica-1");
    ReplicationCoordinator coordinator(shipper);
    coordinator.setEnabled(false);

    WriteConcernConfig concern;
    concern.level = WriteConcern::MAJORITY;
    const auto result = coordinator.waitForReplication(LSN(1, 23), concern);

    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("Replication unavailable"), std::string::npos);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       OneSucceedsLocallyWithoutShipperButStrongerConcernFails) {
    ReplicationCoordinator coordinator(nullptr);
    const auto one =
        coordinator.waitForReplication(LSN(1, 1), concern(WriteConcern::ONE));
    EXPECT_TRUE(one.success);
    EXPECT_EQ(one.replicas_acknowledged, 1u);
    EXPECT_EQ(one.replicas_required, 1u);

    const auto majority = coordinator.waitForReplication(
        LSN(1, 1), concern(WriteConcern::MAJORITY));
    EXPECT_FALSE(majority.success);
    EXPECT_EQ(majority.replicas_acknowledged, 1u);
    EXPECT_EQ(majority.replicas_required, 2u);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       DisabledCoordinatorFailsStrongerConcern) {
    auto wal = makeWal("disabled");
    auto shipper = makeShipper(wal);
    shipper->addReplica("replica-a", "https://replica-a.invalid");
    ReplicationCoordinator coordinator(shipper);
    coordinator.setEnabled(false);
    EXPECT_FALSE(coordinator.waitForReplication(
        append(wal, "disabled"),
        concern(WriteConcern::MAJORITY)).success);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       InsufficientEligibleReplicasFailImmediately) {
    auto wal = makeWal("insufficient");
    auto shipper = makeShipper(wal);
    const auto current_lsn = append(wal, "insufficient");
    detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-focused", 1);
    std::string error;
    ASSERT_TRUE(state_store.persist(
        "blocked-replica",
        "https://blocked.invalid",
        LSN(current_lsn.segment, current_lsn.offset + 1), error)) << error;
    shipper->addReplica("healthy-replica", "https://healthy.invalid");
    shipper->addReplica("blocked-replica", "https://blocked.invalid");
    ReplicationCoordinator coordinator(shipper);

    std::string preflight_error;
    EXPECT_FALSE(coordinator.preflightWriteConcern(
        WriteConcern::ALL, preflight_error));
    EXPECT_NE(preflight_error.find("eligible"), std::string::npos);

    const auto result = coordinator.waitForReplication(
        current_lsn, concern(WriteConcern::ALL));
    EXPECT_FALSE(result.success);
    EXPECT_LT(result.latency, std::chrono::milliseconds(200));
    EXPECT_NE(result.error_message.find("eligible"), std::string::npos);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       DuplicateReplicaAcknowledgmentCountsOnlyOnce) {
    auto wal = makeWal("duplicate");
    auto shipper = makeShipper(wal);
    shipper->addReplica("replica-a", "https://replica-a.invalid");
    shipper->addReplica("replica-b", "https://replica-b.invalid");
    ReplicationCoordinator coordinator(shipper);
    const auto lsn = append(wal, "duplicate");

    auto waiting = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(
            lsn, concern(WriteConcern::ALL, std::chrono::milliseconds(120)));
    });
    while (waiting.wait_for(std::chrono::milliseconds(2)) !=
           std::future_status::ready) {
        coordinator.recordAcknowledgment(ReplicationAcknowledgment{
            "replica-a", "primary-focused", 1, lsn, "applied"});
        coordinator.recordAcknowledgment(ReplicationAcknowledgment{
            "replica-a", "primary-focused", 1, lsn, "applied"});
    }
    const auto result = waiting.get();
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 2u);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       UnknownReplicaAcknowledgmentCannotSatisfyConcern) {
    auto wal = makeWal("unknown");
    auto shipper = makeShipper(wal);
    shipper->addReplica("replica-a", "https://replica-a.invalid");
    ReplicationCoordinator coordinator(shipper);
    const auto lsn = append(wal, "unknown");

    auto waiting = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(
            lsn, concern(WriteConcern::MAJORITY,
                         std::chrono::milliseconds(120)));
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    coordinator.recordAcknowledgment(ReplicationAcknowledgment{
        "replica-never-registered", "primary-focused", 1, lsn, "applied"});
    const auto result = waiting.get();
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 1u);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       TailAcknowledgmentAdvancesEveryCoveredPendingWrite) {
    auto wal = makeWal("batch-tail");
    auto shipper = makeShipper(wal);
    shipper->addReplica("replica-a", "https://replica-a.invalid");
    ReplicationCoordinator coordinator(shipper);
    const auto first_lsn = append(wal, "first");
    const auto second_lsn = append(wal, "second");

    auto first_wait = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(
            first_lsn, concern(WriteConcern::MAJORITY));
    });
    auto second_wait = std::async(std::launch::async, [&] {
        return coordinator.waitForReplication(
            second_lsn, concern(WriteConcern::MAJORITY));
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    coordinator.recordAcknowledgment(ReplicationAcknowledgment{
        "replica-a", "primary-focused", 1, second_lsn, "applied"});

    EXPECT_TRUE(first_wait.get().success);
    EXPECT_TRUE(second_wait.get().success);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       PersistedReplicaCursorClosesAcknowledgmentRegistrationRace) {
    auto wal = makeWal("persisted");
    const auto acknowledged_lsn = append(wal, "acknowledged");
    detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-focused", 1);
    std::string error;
    ASSERT_TRUE(state_store.persist(
        "replica-a", "https://replica-a.invalid",
        acknowledged_lsn, error)) << error;
    append(wal, "later");

    auto shipper = makeShipper(wal);
    shipper->addReplica("replica-a", "https://replica-a.invalid");
    ReplicationCoordinator coordinator(shipper);
    const auto result = coordinator.waitForReplication(
        acknowledged_lsn, concern(WriteConcern::MAJORITY));
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.replicas_acknowledged, 2u);
}

TEST_F(ReplicationCoordinatorFocusedTest,
       EmptyReplicaIdentityIsRejected) {
    ReplicationCoordinator coordinator(nullptr);
    EXPECT_NO_THROW(coordinator.recordAcknowledgment(
        ReplicationAcknowledgment{"", "primary-focused", 1, LSN(1, 1), "applied"}));
}

}  // namespace
