// Test: CDC Consumer Group Semantics and Offset Tracking
// Tests for consumer group management, partition assignment, offset commit/resume

#include <gtest/gtest.h>
#include "cdc/consumer_group.h"
#include "cdc/changefeed.h"
#include "storage/rocksdb_wrapper.h"
#include <filesystem>
#include <future>
#include <memory>
#include <rocksdb/utilities/transaction_db.h>
#include <thread>
#include <vector>
#include <unordered_set>

using namespace themis;
using namespace themis::cdc;

// ============================================================
// Test Fixture
// ============================================================

class ConsumerGroupTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_db_path_ =
            (std::filesystem::temp_directory_path() /
             ("themis_cdc_consumer_group_test-" +
              std::to_string(std::chrono::steady_clock::now()
                                 .time_since_epoch()
                                 .count()))).string();

        RocksDBWrapper::Config config;
        config.db_path            = test_db_path_;
        config.memtable_size_mb   = 64;
        config.block_cache_size_mb = 128;
        config.merge_operator_preset =
            RocksDBWrapper::Config::MergeOperatorPreset::SequenceU64Increment;

        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        auto* raw_db = db_->getDB();
        ASSERT_NE(raw_db, nullptr);

        // Retention disabled for unit tests
        Changefeed::RetentionPolicy ret;
        ret.enabled = false;
        changefeed_ = std::make_unique<Changefeed>(raw_db, nullptr, ret);

        manager_ = std::make_unique<ConsumerGroupManager>(raw_db, nullptr);
    }

    void reopenDatabase() {
        manager_.reset();
        changefeed_.reset();
        ASSERT_TRUE(db_->close());
        db_.reset();

        RocksDBWrapper::Config config;
        config.db_path            = test_db_path_;
        config.memtable_size_mb   = 64;
        config.block_cache_size_mb = 128;
        config.merge_operator_preset =
            RocksDBWrapper::Config::MergeOperatorPreset::SequenceU64Increment;

        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        ASSERT_NE(db_->getDB(), nullptr);

        Changefeed::RetentionPolicy ret;
        ret.enabled = false;
        changefeed_ =
            std::make_unique<Changefeed>(db_->getDB(), nullptr, ret);
        manager_ =
            std::make_unique<ConsumerGroupManager>(db_->getDB(), nullptr);
    }

    void TearDown() override {
        manager_.reset();
        changefeed_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        std::error_code error;
        for (int attempt = 0;
             attempt < 10 &&
             std::filesystem::exists(test_db_path_);
             ++attempt) {
            if (std::filesystem::remove_all(test_db_path_, error) > 0 ||
                !std::filesystem::exists(test_db_path_)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    // Helper: record N events with predictable keys
    void addEvents(int count, const std::string& key_prefix = "key") {
        for (int i = 0; i < count; i++) {
            Changefeed::ChangeEvent ev;
            ev.key   = key_prefix + "_" + std::to_string(i);
            ev.value = "value_" + std::to_string(i);
            ev.type  = Changefeed::ChangeEventType::EVENT_PUT;
            changefeed_->recordEvent(ev);
        }
    }

    void acknowledgeDelivered(const std::string& group_id,
                              const std::string& consumer_id,
                              uint64_t sequence) {
        Changefeed::ChangeEvent event;
        event.sequence = sequence;
        event.key = "key_" + std::to_string(sequence);
        manager_->recordDelivery(group_id, consumer_id, event);
        manager_->acknowledgeEvents(group_id, consumer_id, sequence);
    }

    std::string                          test_db_path_;
    std::unique_ptr<RocksDBWrapper>      db_;
    std::unique_ptr<Changefeed>          changefeed_;
    std::unique_ptr<ConsumerGroupManager> manager_;
};

class MutableWallClockProvider final
    : public themis::utils::IWallClockProvider {
public:
    explicit MutableWallClockProvider(
        std::chrono::system_clock::time_point now)
        : now_(now) {}

    [[nodiscard]] std::chrono::system_clock::time_point now() const override {
        if (invalid_) {
            throw themis::utils::NtpClockUnavailableError(
                "injected synchronized clock unavailable");
        }
        return now_;
    }

    [[nodiscard]] themis::utils::TimeSynchronizationSnapshot
    snapshot() const override {
        return {};
    }

    void invalidate() {
        invalid_ = true;
    }

private:
    std::chrono::system_clock::time_point now_;
    bool invalid_{false};
};

// ============================================================
// Static helpers
// ============================================================

TEST(ConsumerGroupStaticTest, FNV1a32IsStable) {
    // Same input must always produce same hash
    uint32_t h1 = ConsumerGroupManager::fnv1a32("worker-1");
    uint32_t h2 = ConsumerGroupManager::fnv1a32("worker-1");
    EXPECT_EQ(h1, h2);
}

TEST(ConsumerGroupStaticTest, FNV1a32DifferentInputs) {
    uint32_t h1 = ConsumerGroupManager::fnv1a32("worker-1");
    uint32_t h2 = ConsumerGroupManager::fnv1a32("worker-2");
    // Very unlikely (but not impossible) to collide for these inputs
    EXPECT_NE(h1, h2);
}

TEST(ConsumerGroupStaticTest, PartitionForKeyInRange) {
    const uint32_t count = 4;
    for (const std::string& key : {"orders:1", "users:42", "inventory:sku-9918"}) {
        uint32_t p = ConsumerGroupManager::partitionForKey(key, count);
        EXPECT_LT(p, count);
    }
}

TEST(ConsumerGroupStaticTest, PartitionCountOneAlwaysZero) {
    EXPECT_EQ(ConsumerGroupManager::partitionForKey("any-key", 1), 0u);
    EXPECT_EQ(ConsumerGroupManager::partitionForConsumer("any-consumer", 1), 0u);
}

TEST(ConsumerGroupStaticTest, PartitionCountZeroSafe) {
    // Should not crash; returns 0 by convention
    EXPECT_EQ(ConsumerGroupManager::partitionForKey("k", 0), 0u);
    EXPECT_EQ(ConsumerGroupManager::partitionForConsumer("c", 0), 0u);
}

TEST(ConsumerGroupStaticTest, PartitionDistribution) {
    // With enough distinct keys and partition_count=4, each partition
    // should receive at least some keys (basic distribution check).
    const uint32_t count = 4;
    std::unordered_set<uint32_t> seen = {};

    for (int i = 0; i < 100; i++) {
        seen.insert(ConsumerGroupManager::partitionForKey(
            "key:" + std::to_string(i), count));
    }
    EXPECT_GE(seen.size(), 2u); // at least 2 out of 4 partitions used
}

// ============================================================
// Group lifecycle
// ============================================================

TEST_F(ConsumerGroupTest, CreateGroupAndExists) {
    ConsumerGroupConfig cfg;
    cfg.group_id      = "etl-workers";
    cfg.consumer_count = 3;

    ASSERT_FALSE(manager_->groupExists("etl-workers"));
    manager_->createGroup(cfg);
    EXPECT_TRUE(manager_->groupExists("etl-workers"));
}

TEST_F(ConsumerGroupTest, GetGroupConfigRoundTrip) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "analytics";
    cfg.consumer_count = 5;

    manager_->createGroup(cfg);

    ConsumerGroupConfig result = manager_->getGroupConfig("analytics");
    EXPECT_EQ(result.group_id, "analytics");
    EXPECT_EQ(result.consumer_count, 5u);
}

TEST_F(ConsumerGroupTest, CreateGroupInvalidArguments) {
    ConsumerGroupConfig empty_id;
    empty_id.group_id       = "";
    empty_id.consumer_count = 2;
    EXPECT_THROW(manager_->createGroup(empty_id), CDCException);

    ConsumerGroupConfig zero_consumers;
    zero_consumers.group_id       = "g1";
    zero_consumers.consumer_count = 0;
    EXPECT_THROW(manager_->createGroup(zero_consumers), CDCException);
}

TEST_F(ConsumerGroupTest, DeleteGroup) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "to-delete";
    cfg.consumer_count = 1;

    manager_->createGroup(cfg);
    ASSERT_TRUE(manager_->groupExists("to-delete"));

    manager_->deleteGroup("to-delete");
    EXPECT_FALSE(manager_->groupExists("to-delete"));
}

TEST_F(ConsumerGroupTest, DeleteNonExistentGroupIsIdempotent) {
    // Should not throw for groups that don't exist
    EXPECT_NO_THROW(manager_->deleteGroup("non-existent"));
}

TEST_F(ConsumerGroupTest, ListGroups) {
    for (const auto& gid : {"g1", "g2", "g3"}) {
        ConsumerGroupConfig cfg;
        cfg.group_id       = gid;
        cfg.consumer_count = 2;
        manager_->createGroup(cfg);
    }

    std::vector<std::string> groups = manager_->listGroups();
    EXPECT_GE(groups.size(), 3u);

    for (const auto& gid : {"g1", "g2", "g3"}) {
        EXPECT_TRUE(std::find(groups.begin(), groups.end(), gid) != groups.end())
            << "Missing group: " << gid;
    }
}

TEST_F(ConsumerGroupTest, UpdateGroupStartsNewAssignmentGeneration) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "updateable";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    acknowledgeDelivered("updateable", "worker-0", 42);
    ASSERT_EQ(manager_->getCommittedOffset("updateable"), 42u);

    cfg.consumer_count = 4;
    manager_->createGroup(cfg);

    EXPECT_EQ(manager_->getGroupConfig("updateable").consumer_count, 4u);
    EXPECT_GT(manager_->getGroupConfig("updateable").assignment_generation, 1u);
    EXPECT_EQ(manager_->getCommittedOffset("updateable"), 0u);
}

// ============================================================
// Offset tracking
// ============================================================

TEST_F(ConsumerGroupTest, InitialOffsetIsZero) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "new-group";
    cfg.consumer_count = 2;
    manager_->createGroup(cfg);

    EXPECT_EQ(manager_->getCommittedOffset("new-group"), 0u);
}

TEST_F(ConsumerGroupTest, CommitOffsetAdvances) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "offset-test";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    acknowledgeDelivered("offset-test", "worker-0", 10);
    EXPECT_EQ(manager_->getCommittedOffset("offset-test"), 10u);

    acknowledgeDelivered("offset-test", "worker-0", 25);
    EXPECT_EQ(manager_->getCommittedOffset("offset-test"), 25u);
}

TEST_F(ConsumerGroupTest, CommitOffsetDoesNotGoBackward) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "no-backward";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    acknowledgeDelivered("no-backward", "worker-0", 50);
    ASSERT_EQ(manager_->getCommittedOffset("no-backward"), 50u);

    EXPECT_THROW(
        manager_->acknowledgeEvents("no-backward", "worker-0", 20),
        CDCException);
    EXPECT_EQ(manager_->getCommittedOffset("no-backward"), 50u);

    EXPECT_THROW(
        manager_->acknowledgeEvents("no-backward", "worker-0", 50),
        CDCException);
    EXPECT_EQ(manager_->getCommittedOffset("no-backward"), 50u);
}

TEST_F(ConsumerGroupTest, CommitOffsetNonExistentGroupThrows) {
    Changefeed::ChangeEvent event;
    event.sequence = 1;
    event.key = "key";
    EXPECT_THROW(
        manager_->recordDelivery("does-not-exist", "worker-0", event),
        CDCException);
}

TEST_F(ConsumerGroupTest, GetOffsetNonExistentGroupThrows) {
    EXPECT_THROW(manager_->getCommittedOffset("does-not-exist"), CDCException);
}

TEST_F(ConsumerGroupTest, GroupInfoReturnsConfigAndOffset) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "info-test";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    acknowledgeDelivered("info-test", "worker-0", 77);

    ConsumerGroupInfo info = manager_->getGroupInfo("info-test");
    EXPECT_EQ(info.config.group_id, "info-test");
    EXPECT_EQ(info.config.consumer_count, 1u);
    EXPECT_EQ(info.committed_sequence, 77u);
}

TEST_F(ConsumerGroupTest,
       LegacyOffsetMigratesToEveryPartitionAtomicallyAndSurvivesRestart) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "legacy-migration";
    cfg.consumer_count = 2;
    manager_->createGroup(cfg);
    cfg.consumer_count = 3;
    manager_->createGroup(cfg);
    const auto generation =
        manager_->getGroupConfig("legacy-migration").assignment_generation;
    ASSERT_GT(generation, 1u);

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    ASSERT_TRUE(db_->getDB()->Put(
        write_opts, "cdc_group:legacy-migration:offset", "37").ok());

    EXPECT_EQ(manager_->getCommittedOffset("legacy-migration"), 37u);

    rocksdb::ReadOptions read_opts;
    std::string value;
    EXPECT_TRUE(db_->getDB()->Get(
        read_opts, "cdc_group:legacy-migration:offset", &value).IsNotFound());
    for (uint32_t partition = 0; partition < cfg.consumer_count; ++partition) {
        value.clear();
        const auto key = "cdc_group:legacy-migration:offset:" +
                         std::to_string(generation) + ":" +
                         std::to_string(partition);
        ASSERT_TRUE(db_->getDB()->Get(read_opts, key, &value).ok());
        EXPECT_EQ(value, "37");
    }

    reopenDatabase();
    EXPECT_EQ(manager_->getCommittedOffset("legacy-migration"), 37u);
}

TEST_F(ConsumerGroupTest, MalformedLegacyOffsetFailsClosedWithoutMutation) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "legacy-malformed";
    cfg.consumer_count = 2;
    manager_->createGroup(cfg);

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    ASSERT_TRUE(db_->getDB()->Put(
        write_opts, "cdc_group:legacy-malformed:offset",
        "12-not-a-decimal").ok());

    EXPECT_THROW(
        manager_->getCommittedOffset("legacy-malformed"), CDCException);

    rocksdb::ReadOptions read_opts;
    std::string value;
    ASSERT_TRUE(db_->getDB()->Get(
        read_opts, "cdc_group:legacy-malformed:offset", &value).ok());
    EXPECT_EQ(value, "12-not-a-decimal");
    for (uint32_t partition = 0; partition < cfg.consumer_count; ++partition) {
        const auto key = "cdc_group:legacy-malformed:offset:1:" +
                         std::to_string(partition);
        EXPECT_TRUE(
            db_->getDB()->Get(read_opts, key, &value).IsNotFound());
    }
}

// ============================================================
// Partition assignment
// ============================================================

TEST_F(ConsumerGroupTest, ConsumerPartitionInRange) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "part-test";
    cfg.consumer_count = 4;
    manager_->createGroup(cfg);

    for (const std::string& cid : {"worker-0", "worker-1", "worker-2", "worker-3"}) {
        uint32_t p = manager_->getConsumerPartition("part-test", cid);
        EXPECT_LT(p, 4u) << "Partition out of range for " << cid;
    }
}

TEST_F(ConsumerGroupTest, ConsumerPartitionIsStable) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "stable-part";
    cfg.consumer_count = 3;
    manager_->createGroup(cfg);

    uint32_t p1 = manager_->getConsumerPartition("stable-part", "worker-7");
    uint32_t p2 = manager_->getConsumerPartition("stable-part", "worker-7");
    EXPECT_EQ(p1, p2);
}

TEST_F(ConsumerGroupTest, ConsumerHandlesKeyConsistency) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "consistency";
    cfg.consumer_count = 3;
    manager_->createGroup(cfg);

    // Consumer IDs must be chosen so that each one hashes to a distinct
    // partition (0, 1, 2).  Verified: node-0→1, node-1→0, node-2→2.
    std::vector<std::string> consumers = {"node-0", "node-1", "node-2"};
    for (int k = 0; k < 20; k++) {
        std::string key = "doc:" + std::to_string(k);
        int handlers = 0;
        for (const auto& cid : consumers) {
            if (manager_->consumerHandlesKey("consistency", cid, key)) {
                handlers++;
            }
        }
        EXPECT_EQ(handlers, 1) << "Key '" << key << "' is not owned by exactly one consumer";
    }
}

TEST_F(ConsumerGroupTest, GetPartitionForKeyIsConsistent) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "key-part";
    cfg.consumer_count = 4;
    manager_->createGroup(cfg);

    std::string key = "orders:123";
    uint32_t p1 = manager_->getPartitionForKey("key-part", key);
    uint32_t p2 = manager_->getPartitionForKey("key-part", key);
    EXPECT_EQ(p1, p2);
    EXPECT_LT(p1, 4u);
}

TEST_F(ConsumerGroupTest, PartitionOwnerCollisionAcrossManagersIsRejected) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "owner-collision";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto second_manager =
        std::make_unique<ConsumerGroupManager>(db_->getDB(), nullptr);

    Changefeed::ChangeEvent event;
    event.sequence = 7;
    event.key = "collision-key";
    std::promise<void> start;
    auto gate = start.get_future().share();
    auto attempt = [gate, &event](ConsumerGroupManager* candidate,
                                  const char* consumer_id) {
        gate.wait();
        try {
            candidate->recordDelivery(
                "owner-collision", consumer_id, event);
            return true;
        } catch (const CDCException&) {
            return false;
        }
    };
    auto first = std::async(
        std::launch::async, attempt, manager_.get(), "worker-a");
    auto second = std::async(
        std::launch::async, attempt, second_manager.get(), "worker-b");
    start.set_value();
    const bool first_claimed = first.get();
    const bool second_claimed = second.get();
    EXPECT_NE(first_claimed, second_claimed);

    rocksdb::ReadOptions read_opts;
    std::string owner;
    ASSERT_TRUE(db_->getDB()->Get(
        read_opts, "cdc_group:owner-collision:owner:1:0", &owner).ok());
    const auto lease = nlohmann::json::parse(owner);
    EXPECT_EQ(
        lease.at("consumer_id").get<std::string>(),
        first_claimed ? "worker-a" : "worker-b");
    EXPECT_GT(lease.at("epoch").get<uint64_t>(), 0u);
    EXPECT_FALSE(lease.at("instance_id").get<std::string>().empty());
}

TEST_F(ConsumerGroupTest, PartitionOwnerLockFailureDoesNotFallBack) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "owner-lock";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    rocksdb::WriteOptions write_opts;
    std::unique_ptr<rocksdb::Transaction> holder(
        db_->getDB()->BeginTransaction(write_opts));
    ASSERT_NE(holder, nullptr);
    rocksdb::ReadOptions read_opts;
    std::string ignored;
    const auto lock_status = holder->GetForUpdate(
        read_opts, "cdc_group:owner-lock:owner:1:0", &ignored,
        /*exclusive=*/true);
    ASSERT_TRUE(lock_status.IsNotFound()) << lock_status.ToString();

    Changefeed::ChangeEvent event;
    event.sequence = 9;
    event.key = "lock-key";
    EXPECT_THROW(
        manager_->recordDelivery("owner-lock", "worker-a", event),
        CDCException);

    std::string owner;
    EXPECT_TRUE(db_->getDB()->Get(
        read_opts, "cdc_group:owner-lock:owner:1:0", &owner).IsNotFound());
    ASSERT_TRUE(holder->Rollback().ok());
}

TEST_F(ConsumerGroupTest, PartitionOwnerClaimSurvivesRocksDbRestart) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "owner-restart";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    Changefeed::ChangeEvent event;
    event.sequence = 11;
    event.key = "restart-key";
    manager_->recordDelivery("owner-restart", "worker-a", event);

    reopenDatabase();
    EXPECT_NO_THROW(manager_->recordDelivery(
        "owner-restart", "worker-a", event));
    EXPECT_THROW(
        manager_->recordDelivery("owner-restart", "worker-b", event),
        CDCException);
}

TEST_F(ConsumerGroupTest,
       OverlappingManagersRejectStaleAckAfterHigherConcurrentAck) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "overlapping-stale-ack";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto second_manager =
        std::make_unique<ConsumerGroupManager>(db_->getDB(), nullptr);

    Changefeed::ChangeEvent lower_event;
    lower_event.sequence = 10;
    lower_event.key = "lower-key";
    Changefeed::ChangeEvent higher_event;
    higher_event.sequence = 20;
    higher_event.key = "higher-key";
    manager_->recordDelivery(
        "overlapping-stale-ack", "worker-0", lower_event);
    second_manager->recordDelivery(
        "overlapping-stale-ack", "worker-0", higher_event);

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    std::unique_ptr<rocksdb::Transaction> offset_blocker(
        db_->getDB()->BeginTransaction(write_opts));
    ASSERT_NE(offset_blocker, nullptr);
    rocksdb::ReadOptions read_opts;
    std::string ignored;
    const auto offset_lock_status = offset_blocker->GetForUpdate(
        read_opts, "cdc_group:overlapping-stale-ack:offset:1:0",
        &ignored, /*exclusive=*/true);
    ASSERT_TRUE(offset_lock_status.IsNotFound())
        << offset_lock_status.ToString();

    auto acknowledge = [](ConsumerGroupManager* candidate,
                          uint64_t sequence) {
        try {
            candidate->acknowledgeEvents(
                "overlapping-stale-ack", "worker-0", sequence);
            return true;
        } catch (const CDCException&) {
            return false;
        }
    };
    auto higher_ack = std::async(
        std::launch::async, acknowledge, second_manager.get(), 20);

    bool higher_ack_holds_owner = false;
    for (int attempt = 0; attempt < 2000; ++attempt) {
        std::unique_ptr<rocksdb::Transaction> probe(
            db_->getDB()->BeginTransaction(write_opts));
        ASSERT_NE(probe, nullptr);
        probe->SetLockTimeout(1);
        const auto owner_status = probe->GetForUpdate(
            read_opts, "cdc_group:overlapping-stale-ack:owner:1:0",
            &ignored, /*exclusive=*/true);
        if (owner_status.IsBusy() || owner_status.IsTimedOut()) {
            higher_ack_holds_owner = true;
            break;
        }
        ASSERT_TRUE(owner_status.ok()) << owner_status.ToString();
        ASSERT_TRUE(probe->Rollback().ok());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(higher_ack_holds_owner);

    auto lower_ack = std::async(
        std::launch::async,
        [acknowledge, this] {
            return acknowledge(manager_.get(), 10);
        });
    ASSERT_TRUE(offset_blocker->Rollback().ok());

    EXPECT_TRUE(higher_ack.get());
    EXPECT_FALSE(lower_ack.get());
    EXPECT_EQ(
        manager_->getCommittedOffset("overlapping-stale-ack", "worker-0"),
        20u);
    EXPECT_EQ(
        manager_->getInFlightCount("overlapping-stale-ack", "worker-0"), 0u);
    EXPECT_EQ(
        second_manager->getInFlightCount(
            "overlapping-stale-ack", "worker-0"),
        0u);
}

TEST_F(ConsumerGroupTest, SameConsumerOverlappingManagerFencesStaleOwner) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "same-consumer-fence";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto replacement =
        std::make_unique<ConsumerGroupManager>(db_->getDB(), nullptr);

    addEvents(2, "fenced");
    const auto events = changefeed_->listEvents({});
    ASSERT_EQ(events.size(), 2u);
    manager_->recordDelivery(cfg.group_id, "worker-0", events[0]);

    replacement->recordDelivery(cfg.group_id, "worker-0", events[1]);
    EXPECT_THROW(
        manager_->acknowledgeEvents(
            cfg.group_id, "worker-0", events[0].sequence),
        CDCException);

    EXPECT_EQ(
        replacement->getInFlightCount(cfg.group_id, "worker-0"), 2u);
    EXPECT_NO_THROW(replacement->acknowledgeEvents(
        cfg.group_id, "worker-0", events[1].sequence));
    EXPECT_EQ(
        manager_->getCommittedOffset(cfg.group_id, "worker-0"),
        events[1].sequence);
}

TEST_F(ConsumerGroupTest, ExpiredLeaseCanMoveToAnotherConsumer) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "expired-owner-lease";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto short_lease =
        std::make_unique<ConsumerGroupManager>(
            db_->getDB(), nullptr, std::chrono::seconds(30));
    auto contender =
        std::make_unique<ConsumerGroupManager>(
            db_->getDB(), nullptr, std::chrono::seconds(30));

    Changefeed::ChangeEvent event;
    event.sequence = 31;
    event.key = "lease-expiry-key";
    ASSERT_NO_THROW(
        short_lease->recordDelivery(cfg.group_id, "worker-a", event));
    EXPECT_THROW(
        contender->recordDelivery(cfg.group_id, "worker-b", event),
        CDCException);

    std::string persisted_owner;
    const auto owner_key =
        "cdc_group:" + cfg.group_id + ":owner:1:0";
    ASSERT_TRUE(db_->getDB()->Get(
        rocksdb::ReadOptions{}, owner_key, &persisted_owner).ok());
    auto expired_lease = nlohmann::json::parse(persisted_owner);
    expired_lease["expires_at_ms"] =
        1u;
    ASSERT_TRUE(db_->getDB()->Put(
        rocksdb::WriteOptions{},
        owner_key,
        expired_lease.dump()).ok());
    EXPECT_NO_THROW(
        contender->recordDelivery(cfg.group_id, "worker-b", event));
    EXPECT_THROW(
        short_lease->acknowledgeEvents(
            cfg.group_id, "worker-a", event.sequence),
        CDCException);
    EXPECT_NO_THROW(
        contender->acknowledgeEvents(
            cfg.group_id, "worker-b", event.sequence));
}

TEST_F(ConsumerGroupTest, ExpiredLeaseRenewsForPendingAcknowledgement) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "expired-owner-renewal";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto short_lease =
        std::make_unique<ConsumerGroupManager>(
            db_->getDB(), nullptr, std::chrono::seconds(30));

    Changefeed::ChangeEvent event;
    event.sequence = 37;
    event.key = "lease-renewal-key";
    ASSERT_NO_THROW(
        short_lease->recordDelivery(cfg.group_id, "worker-a", event));

    std::string persisted_owner;
    const auto owner_key =
        "cdc_group:" + cfg.group_id + ":owner:1:0";
    ASSERT_TRUE(db_->getDB()->Get(
        rocksdb::ReadOptions{}, owner_key, &persisted_owner).ok());
    auto expired_lease = nlohmann::json::parse(persisted_owner);
    expired_lease["expires_at_ms"] =
        1u;
    ASSERT_TRUE(db_->getDB()->Put(
        rocksdb::WriteOptions{},
        owner_key,
        expired_lease.dump()).ok());
    EXPECT_NO_THROW(
        short_lease->acknowledgeEvents(
            cfg.group_id, "worker-a", event.sequence));
    EXPECT_EQ(
        manager_->getCommittedOffset(cfg.group_id, "worker-a"),
        event.sequence);
}

TEST_F(ConsumerGroupTest, BoundedClockSkewCannotBypassFencing) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "bounded-clock-skew";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    const auto base = std::chrono::system_clock::now();
    const auto base_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            base.time_since_epoch()).count();
    auto owner_clock =
        std::make_shared<std::atomic<int64_t>>(base_ms);
    auto contender_clock =
        std::make_shared<std::atomic<int64_t>>(base_ms);
    const auto lease_duration = std::chrono::seconds(30);
    const auto owner_provider =
        ConsumerGroupManager::WallClockProvider{
            [owner_clock] {
                return std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(owner_clock->load()));
            }};
    const auto contender_provider =
        ConsumerGroupManager::WallClockProvider{
            [contender_clock] {
                return std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(contender_clock->load()));
            }};
    auto owner = std::make_unique<ConsumerGroupManager>(
        db_->getDB(), nullptr, lease_duration, owner_provider);
    auto contender = std::make_unique<ConsumerGroupManager>(
        db_->getDB(), nullptr, lease_duration, contender_provider);

    Changefeed::ChangeEvent event;
    event.sequence = 43;
    event.key = "bounded-clock-skew-key";
    ASSERT_NO_THROW(owner->recordDelivery(
        cfg.group_id, "worker-a", event));

    contender_clock->store(base_ms + 29'000);
    EXPECT_THROW(
        contender->recordDelivery(
            cfg.group_id, "worker-b", event),
        CDCException);

    contender_clock->store(base_ms + 30'001);
    EXPECT_NO_THROW(
        contender->recordDelivery(
            cfg.group_id, "worker-b", event));
    EXPECT_THROW(
        owner->acknowledgeEvents(
            cfg.group_id, "worker-a", event.sequence),
        CDCException);
    EXPECT_NO_THROW(
        contender->acknowledgeEvents(
            cfg.group_id, "worker-b", event.sequence));
}

TEST_F(ConsumerGroupTest, InjectedClockAllowsOwnedLeaseRenewal) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "injected-clock-renewal";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    const auto base = std::chrono::system_clock::now();
    const auto base_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            base.time_since_epoch()).count();
    auto clock = std::make_shared<std::atomic<int64_t>>(base_ms);
    auto owner = std::make_unique<ConsumerGroupManager>(
        db_->getDB(),
        nullptr,
        std::chrono::seconds(30),
        ConsumerGroupManager::WallClockProvider{
            [clock] {
                return std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(clock->load()));
            }});

    Changefeed::ChangeEvent event;
    event.sequence = 47;
    event.key = "injected-clock-renewal-key";
    ASSERT_NO_THROW(owner->recordDelivery(
        cfg.group_id, "worker-a", event));
    clock->store(base_ms + 30'001);
    EXPECT_NO_THROW(owner->acknowledgeEvents(
        cfg.group_id, "worker-a", event.sequence));

    std::string persisted_owner;
    ASSERT_TRUE(db_->getDB()->Get(
        rocksdb::ReadOptions{},
        "cdc_group:injected-clock-renewal:owner:1:0",
        &persisted_owner).ok());
    const auto lease = nlohmann::json::parse(persisted_owner);
    EXPECT_GT(
        lease.at("expires_at_ms").get<uint64_t>(),
        static_cast<uint64_t>(base_ms + 60'000));
}

TEST_F(ConsumerGroupTest, HostClockProviderFailureIsFailClosed) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "host-clock-provider";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    auto clock = std::make_shared<MutableWallClockProvider>(
        std::chrono::system_clock::now());
    auto owner = std::make_unique<ConsumerGroupManager>(
        db_->getDB(), nullptr, std::chrono::seconds(30), clock);

    clock->invalidate();
    Changefeed::ChangeEvent event;
    event.sequence = 53;
    event.key = "host-clock-provider-key";
    EXPECT_THROW(
        owner->recordDelivery(cfg.group_id, "worker-a", event),
        themis::utils::NtpClockUnavailableError);
}

TEST_F(ConsumerGroupTest, IdempotentCreatePreservesActiveFence) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "idempotent-owner";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    Changefeed::ChangeEvent event;
    event.sequence = 41;
    event.key = "idempotent-owner-key";
    ASSERT_NO_THROW(
        manager_->recordDelivery(cfg.group_id, "worker-a", event));

    EXPECT_NO_THROW(manager_->createGroup(cfg));
    EXPECT_NO_THROW(
        manager_->acknowledgeEvents(
            cfg.group_id, "worker-a", event.sequence));
}

TEST_F(ConsumerGroupTest, ParseableLegacyOwnerValuesMigrateOnClaim) {
    const std::vector<std::string> legacy_values{
        "123", "true", "null", "[]", "{}"};

    for (size_t index = 0; index < legacy_values.size(); ++index) {
        ConsumerGroupConfig cfg;
        cfg.group_id = "legacy-json-owner-" + std::to_string(index);
        cfg.consumer_count = 1;
        manager_->createGroup(cfg);

        const auto owner_key =
            "cdc_group:" + cfg.group_id + ":owner:1:0";
        ASSERT_TRUE(db_->getDB()->Put(
            rocksdb::WriteOptions{}, owner_key, legacy_values[index]).ok());

        Changefeed::ChangeEvent event;
        event.sequence = 101 + index;
        event.key = "legacy-owner-" + std::to_string(index);
        EXPECT_NO_THROW(
            manager_->recordDelivery(
                cfg.group_id, legacy_values[index], event));

        std::string persisted;
        ASSERT_TRUE(db_->getDB()->Get(
            rocksdb::ReadOptions{}, owner_key, &persisted).ok());
        const auto lease = nlohmann::json::parse(persisted);
        EXPECT_EQ(
            lease.at("consumer_id").get<std::string>(),
            legacy_values[index]);
        EXPECT_GT(lease.at("epoch").get<uint64_t>(), 0u);
        EXPECT_FALSE(
            lease.at("instance_id").get<std::string>().empty());
    }
}

TEST_F(ConsumerGroupTest, InFlightRecoverySurvivesRocksDbRestart) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "inflight-restart";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);
    addEvents(3, "restart-inflight");

    const auto delivered = manager_->fetchEventsAtLeastOnce(
        cfg.group_id, "worker-0", *changefeed_, 10, 60000);
    ASSERT_EQ(delivered.size(), 3u);

    reopenDatabase();
    EXPECT_EQ(manager_->getInFlightCount(cfg.group_id, "worker-0"), 3u);
    EXPECT_EQ(
        manager_->getInFlightStats(
            cfg.group_id, "worker-0", 0).oldest_inflight_sequence,
        delivered.front().sequence);

    const auto recovered = manager_->fetchEventsAtLeastOnce(
        cfg.group_id, "worker-0", *changefeed_, 10, 0);
    EXPECT_TRUE(recovered.empty());
    manager_->recordDelivery(
        cfg.group_id, "worker-0", delivered.back());
    EXPECT_NO_THROW(manager_->acknowledgeEvents(
        cfg.group_id, "worker-0", delivered.back().sequence));
    EXPECT_EQ(manager_->getInFlightCount(cfg.group_id, "worker-0"), 0u);
}

// ============================================================
// Event fetching
// ============================================================

TEST_F(ConsumerGroupTest, FetchEventsReturnsOnlyConsumersPartition) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "fetch-test";
    cfg.consumer_count = 3;
    manager_->createGroup(cfg);

    // Insert 30 events with distinct keys
    addEvents(30, "item");

    std::string consumer = "worker-1";
    auto events = manager_->fetchEvents("fetch-test", consumer, *changefeed_, 100);

    // Verify every returned event belongs to worker-1's partition
    uint32_t worker_partition = ConsumerGroupManager::partitionForConsumer(consumer, 3);
    for (const auto& ev : events) {
        uint32_t key_partition = ConsumerGroupManager::partitionForKey(ev.key, 3);
        EXPECT_EQ(key_partition, worker_partition)
            << "Event key '" << ev.key << "' should not be delivered to this consumer";
    }
}

TEST_F(ConsumerGroupTest, FetchEventsAllConsumersReceiveAllEvents) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "coverage-test";
    cfg.consumer_count = 3;
    manager_->createGroup(cfg);

    addEvents(30, "doc");

    // Consumer IDs must map to distinct partitions so all 30 events are
    // covered with no gaps.  Verified: node-0→1, node-1→0, node-2→2.
    std::unordered_set<uint64_t> all_seen = {};

    for (const auto& cid : {"node-0", "node-1", "node-2"}) {
        auto evs = manager_->fetchEvents("coverage-test", cid, *changefeed_, 200);
        for (const auto& ev : evs) {
            all_seen.insert(ev.sequence);
        }
    }

    // All 30 events must be visible across the three consumers
    EXPECT_EQ(all_seen.size(), 30u);
}

TEST_F(ConsumerGroupTest, FetchEventsRespectsCommittedOffset) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "resume-test";
    cfg.consumer_count = 1;  // single consumer = all events
    manager_->createGroup(cfg);

    // Record 10 events and commit after sequence 5
    addEvents(10, "seq");

    // Find the sequence of the 5th event
    Changefeed::ListOptions opts;
    opts.limit = 5;
    auto first_five = changefeed_->listEvents(opts);
    ASSERT_EQ(first_five.size(), 5u);
    uint64_t mid_seq = first_five.back().sequence;

    manager_->recordDelivery("resume-test", "worker-0",
                             first_five.back());
    manager_->acknowledgeEvents("resume-test", "worker-0", mid_seq);

    // fetchEvents should only see events *after* mid_seq
    auto remaining = manager_->fetchEvents("resume-test", "worker-0", *changefeed_, 100);

    for (const auto& ev : remaining) {
        EXPECT_GT(ev.sequence, mid_seq)
            << "Received already-committed event seq=" << ev.sequence;
    }
    EXPECT_EQ(remaining.size(), 5u);
}

TEST_F(ConsumerGroupTest, FetchEventsEmptyChangefeed) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "empty-test";
    cfg.consumer_count = 2;
    manager_->createGroup(cfg);

    auto events = manager_->fetchEvents("empty-test", "worker-0", *changefeed_, 100);
    EXPECT_TRUE(events.empty());
}

TEST_F(ConsumerGroupTest, FetchEventsNonExistentGroupThrows) {
    EXPECT_THROW(
        manager_->fetchEvents("no-such-group", "w0", *changefeed_, 10),
        CDCException);
}

// ============================================================
// At-least-once delivery: fetchEventsAtLeastOnce
// ============================================================

TEST_F(ConsumerGroupTest, AtLeastOnce_InitialFetchTracksInFlight) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-inflight";
    cfg.consumer_count = 1;  // single partition: all events go to worker-0
    manager_->createGroup(cfg);

    addEvents(5, "item");

    EXPECT_EQ(manager_->getInFlightCount("alo-inflight", "worker-0"), 0u);

    auto events = manager_->fetchEventsAtLeastOnce(
        "alo-inflight", "worker-0", *changefeed_, 10, 30000);

    EXPECT_EQ(events.size(), 5u);
    EXPECT_EQ(manager_->getInFlightCount("alo-inflight", "worker-0"), 5u);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_AcknowledgeClearsInFlightAndAdvancesOffset) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-ack";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(5, "doc");

    auto events = manager_->fetchEventsAtLeastOnce(
        "alo-ack", "worker-0", *changefeed_, 10, 30000);
    ASSERT_EQ(events.size(), 5u);

    uint64_t last_seq = events.back().sequence;
    manager_->acknowledgeEvents("alo-ack", "worker-0", last_seq);

    EXPECT_EQ(manager_->getInFlightCount("alo-ack", "worker-0"), 0u);
    EXPECT_EQ(manager_->getCommittedOffset("alo-ack"), last_seq);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_AcknowledgePartialBatch) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-partial";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(6, "p");

    auto events = manager_->fetchEventsAtLeastOnce(
        "alo-partial", "worker-0", *changefeed_, 10, 30000);
    ASSERT_EQ(events.size(), 6u);

    // Ack first 3 events
    uint64_t mid_seq = events[2].sequence;
    manager_->acknowledgeEvents("alo-partial", "worker-0", mid_seq);

    // 3 events should remain in-flight
    EXPECT_EQ(manager_->getInFlightCount("alo-partial", "worker-0"), 3u);
    EXPECT_EQ(manager_->getCommittedOffset("alo-partial"), mid_seq);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_RedeliveryOnTimeout) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-redeliver";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(3, "r");

    // Fetch with a 1 ms ack timeout so events expire immediately
    auto first = manager_->fetchEventsAtLeastOnce(
        "alo-redeliver", "worker-0", *changefeed_, 10, 1 /*ack_timeout_ms*/);
    ASSERT_EQ(first.size(), 3u);

    // Sleep to ensure the timeout has elapsed
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    // Second fetch should redeliver the same events
    auto second = manager_->fetchEventsAtLeastOnce(
        "alo-redeliver", "worker-0", *changefeed_, 10, 1 /*ack_timeout_ms*/);
    ASSERT_EQ(second.size(), 3u);

    // Redelivered sequences must match the originals
    std::vector<uint64_t> first_seqs, second_seqs;
    for (const auto& ev : first) {
      first_seqs.push_back(ev.sequence);
    }
    for (const auto& ev : second) {
      second_seqs.push_back(ev.sequence);
    }
    std::sort(first_seqs.begin(),  first_seqs.end());
    std::sort(second_seqs.begin(), second_seqs.end());
    EXPECT_EQ(first_seqs, second_seqs);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_NoRedeliveryBeforeTimeout) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-no-redeliver";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(3, "nr");

    // Long timeout — events should not be redelivered
    auto first = manager_->fetchEventsAtLeastOnce(
        "alo-no-redeliver", "worker-0", *changefeed_, 10, 60000);
    ASSERT_EQ(first.size(), 3u);

    // Immediate second fetch should return zero new events and zero redeliveries
    auto second = manager_->fetchEventsAtLeastOnce(
        "alo-no-redeliver", "worker-0", *changefeed_, 10, 60000);
    EXPECT_TRUE(second.empty());
}

TEST_F(ConsumerGroupTest, AtLeastOnce_AcknowledgedEventsNotRedelivered) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-no-redel-acked";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(3, "ack");

    // Fetch with 1 ms timeout
    auto events = manager_->fetchEventsAtLeastOnce(
        "alo-no-redel-acked", "worker-0", *changefeed_, 10, 1);
    ASSERT_EQ(events.size(), 3u);

    // Acknowledge all events
    manager_->acknowledgeEvents("alo-no-redel-acked", "worker-0",
                                 events.back().sequence);

    // Wait for timeout
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    // No redelivery expected since all events were acknowledged
    auto recheck = manager_->fetchEventsAtLeastOnce(
        "alo-no-redel-acked", "worker-0", *changefeed_, 10, 1);
    EXPECT_TRUE(recheck.empty());
}

TEST_F(ConsumerGroupTest, AtLeastOnce_GetInFlightStats) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-stats";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(4, "s");

    manager_->fetchEventsAtLeastOnce("alo-stats", "worker-0", *changefeed_, 10, 1);

    // Sleep so all in-flight events become overdue
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    InFlightStats stats = manager_->getInFlightStats("alo-stats", "worker-0", 1);
    EXPECT_EQ(stats.group_id, "alo-stats");
    EXPECT_EQ(stats.consumer_id, "worker-0");
    EXPECT_EQ(stats.inflight_count, 4u);
    EXPECT_EQ(stats.overdue_count, 4u);
    EXPECT_GT(stats.oldest_inflight_sequence, 0u);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_NonExistentGroupThrows) {
    EXPECT_THROW(
        manager_->fetchEventsAtLeastOnce("ghost", "w0", *changefeed_, 10),
        CDCException);
    EXPECT_THROW(
        manager_->acknowledgeEvents("ghost", "w0", 1),
        CDCException);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_EmptyConsumerIdThrows) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-empty-consumer";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    EXPECT_THROW(
        manager_->fetchEventsAtLeastOnce("alo-empty-consumer", "", *changefeed_, 10),
        CDCException);
    EXPECT_THROW(
        manager_->acknowledgeEvents("alo-empty-consumer", "", 1),
        CDCException);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_DeleteGroupClearsInflightState) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-delete-group";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(3, "dg");

    // Fetch so there is in-flight state
    manager_->fetchEventsAtLeastOnce("alo-delete-group", "worker-0", *changefeed_, 10);
    ASSERT_EQ(manager_->getInFlightCount("alo-delete-group", "worker-0"), 3u);

    // Delete group: in-flight state must be cleared
    manager_->deleteGroup("alo-delete-group");
    EXPECT_EQ(manager_->getInFlightCount("alo-delete-group", "worker-0"), 0u);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_AcknowledgeDoesNotGoBackward) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "alo-no-backward";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(5, "nb");

    auto events = manager_->fetchEventsAtLeastOnce(
        "alo-no-backward", "worker-0", *changefeed_, 10, 30000);
    ASSERT_GE(events.size(), 5u);

    uint64_t last_seq = events.back().sequence;
    manager_->acknowledgeEvents("alo-no-backward", "worker-0", last_seq);
    ASSERT_EQ(manager_->getCommittedOffset("alo-no-backward"), last_seq);

    // A sequence that is no longer in flight cannot be acknowledged.
    EXPECT_THROW(
        manager_->acknowledgeEvents("alo-no-backward", "worker-0", 1),
        CDCException);
    EXPECT_EQ(manager_->getCommittedOffset("alo-no-backward"), last_seq);
}

TEST_F(ConsumerGroupTest, AtLeastOnce_CorruptRedeliveryFailsClosed) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "alo-corrupt-redelivery";
    cfg.consumer_count = 1;
    manager_->createGroup(cfg);

    addEvents(1, "redelivery");
    const auto events = manager_->fetchEventsAtLeastOnce(
        cfg.group_id, "worker-0", *changefeed_, 10, 1);
    ASSERT_EQ(events.size(), 1u);
    ASSERT_TRUE(db_->getDB()->Put(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000001",
        "{corrupt").ok());
    std::this_thread::sleep_for(std::chrono::milliseconds(2));

    EXPECT_THROW(
        manager_->fetchEventsAtLeastOnce(
            cfg.group_id, "worker-0", *changefeed_, 10, 1),
        std::runtime_error);
}

// ============================================================
// JSON serialisation helpers
// ============================================================

TEST(ConsumerGroupConfigTest, JsonRoundTrip) {
    ConsumerGroupConfig cfg;
    cfg.group_id       = "json-test";
    cfg.consumer_count = 7;

    nlohmann::json j = cfg.toJson();
    ConsumerGroupConfig cfg2 = ConsumerGroupConfig::fromJson(j);

    EXPECT_EQ(cfg2.group_id, "json-test");
    EXPECT_EQ(cfg2.consumer_count, 7u);
}

TEST(ConsumerGroupInfoTest, JsonContainsExpectedFields) {
    ConsumerGroupInfo info;
    info.config.group_id       = "info-json";
    info.config.consumer_count = 2;
    info.committed_sequence    = 99;

    nlohmann::json j = info.toJson();
    EXPECT_TRUE(j.contains("config"));
    EXPECT_TRUE(j.contains("committed_sequence"));
    EXPECT_EQ(j["committed_sequence"].get<uint64_t>(), 99u);
}
