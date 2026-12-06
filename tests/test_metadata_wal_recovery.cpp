// Copyright 2026 ThemisDB
// Licensed under MIT License
// Phase 2.2: Metadata Shard Durability Tests

#include <gtest/gtest.h>
#include "sharding/metadata_shard.h"
#include "sharding/metadata_wal.h"
#include "sharding/metadata_snapshot.h"
#include "sharding/raft_consensus_adapter.h"
#include "storage/wal_storage.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <limits>
#include <thread>

#include "utils/scoped_env_var.h"
#include "utils/test_stability.h"

using namespace themisdb::sharding;

class MetadataWALTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> nonce{0};
        test_dir_ = (std::filesystem::temp_directory_path() /
                     ("metadata_wal_test_" +
                      std::to_string(std::chrono::steady_clock::now()
                                         .time_since_epoch()
                                         .count()) +
                      "_" + std::to_string(nonce.fetch_add(1))))
                        .string();
        std::filesystem::create_directories(test_dir_);
        std::filesystem::create_directories(test_dir_ + "/wal");
        std::filesystem::create_directories(test_dir_ + "/snapshots");
    }
    
    void TearDown() override {
        // Clean up test directory
        if (std::filesystem::exists(test_dir_)) {
            std::filesystem::remove_all(test_dir_);
        }
    }
    
    std::string test_dir_ = {};
};

// Test 1: WAL Infrastructure Initialization
TEST_F(MetadataWALTest, WALInitialization) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    
    MetadataWAL wal(config);
    EXPECT_TRUE(wal.initialize());
    
    // Verify directories created
    EXPECT_TRUE(std::filesystem::exists(config.wal_directory));
    EXPECT_TRUE(std::filesystem::exists(config.snapshot_directory));
}

TEST_F(MetadataWALTest,
       DedicatedInvalidPartitionFailsBeforeIoAndAllowsValidReopen) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/dedicated-invalid-partition";
    config.snapshot_directory =
        test_dir_ + "/dedicated-invalid-partition-snapshots";

    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        EXPECT_THROW(
            wal.logPut(
                static_cast<MetadataPartitionKey>(99),
                "must-not-ack",
                nlohmann::json{{"value", 1}},
                1),
            std::invalid_argument);
        EXPECT_TRUE(wal.readEntries(LSN(0, 0)).empty());

        const auto valid_lsn = wal.logPut(
            MetadataPartitionKey::SCHEMA,
            "valid-after-rejection",
            nlohmann::json{{"value", 2}},
            1);
        EXPECT_EQ(valid_lsn, LSN(1, 1));
    }

    MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().partition, MetadataPartitionKey::SCHEMA);
    EXPECT_EQ(entries.front().key, "valid-after-rejection");
    EXPECT_EQ(entries.front().version, 1u);
}

TEST_F(MetadataWALTest,
       SharedMetadataShardUsesOwnerAndKeepsDedicatedWalAbsent) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-shard";
    const auto physical_directory = base / "physical-owner";
    const auto data_directory = base / "metadata-data";

    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = physical_directory.string();
    shared.streams = {
        {"metadata/shard-0",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-0"}};

    auto owner_result = themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    MetadataShardConfig config;
    config.shard_id = "metadata-shard-0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.enforce_strong_consistency = false;
    config.data_dir = data_directory.string();
    config.shared_wal_owner = owner;
    config.shared_wal_stream_id = "metadata/shard-0";

    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "kept",
            nlohmann::json{{"value", 1}}));
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "deleted",
            nlohmann::json{{"value", 2}}));
        ASSERT_TRUE(shard.remove(
            MetadataPartitionKey::SCHEMA, "deleted"));
        shard.stop();
    }

    EXPECT_FALSE(std::filesystem::exists(data_directory / "wal"));
    EXPECT_TRUE(std::filesystem::exists(data_directory / "snapshots"));
    EXPECT_EQ(owner->lastSequence(), 4u);

    config.shared_wal_owner.reset();
    owner.reset();
    auto reopened_owner =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_owner);
    config.shared_wal_owner = std::move(*reopened_owner);
    MetadataShard recovered(config, nullptr);
    ASSERT_TRUE(recovered.initialize());
    ASSERT_TRUE(recovered.start());
    const auto kept =
        recovered.get(MetadataPartitionKey::SCHEMA, "kept");
    ASSERT_TRUE(kept.has_value());
    EXPECT_EQ(kept->value.at("value"), 1);
    EXPECT_FALSE(
        recovered.get(MetadataPartitionKey::SCHEMA, "deleted").has_value());
}

TEST_F(MetadataWALTest, SharedMetadataConfigAndShardBindingFailClosed) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-config";
    const auto data_directory = base / "data";

    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.streams = {
        {"metadata/shard-0",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-different"}};
    auto owner_result = themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);

    MetadataShardConfig missing_stream;
    missing_stream.shard_id = "metadata-shard-0";
    missing_stream.partitions = {MetadataPartitionKey::SCHEMA};
    missing_stream.enable_persistence = true;
    missing_stream.enforce_strong_consistency = false;
    missing_stream.data_dir = data_directory.string();
    missing_stream.shared_wal_owner = *owner_result;
    MetadataShard without_stream(missing_stream, nullptr);
    EXPECT_FALSE(without_stream.initialize());
    EXPECT_FALSE(
        std::filesystem::exists(data_directory / "wal"));

    MetadataShardConfig disabled_persistence;
    disabled_persistence.shard_id = "metadata-shard-0";
    disabled_persistence.partitions = {MetadataPartitionKey::SCHEMA};
    disabled_persistence.shared_wal_owner = *owner_result;
    disabled_persistence.shared_wal_stream_id = "metadata/shard-0";
    MetadataShard disabled_shared(disabled_persistence, nullptr);
    EXPECT_FALSE(disabled_shared.initialize());

    MetadataShardConfig wrong_shard = missing_stream;
    wrong_shard.shared_wal_stream_id = "metadata/shard-0";
    MetadataShard shard_mismatch(wrong_shard, nullptr);
    EXPECT_FALSE(shard_mismatch.initialize());
    EXPECT_FALSE(
        std::filesystem::exists(data_directory / "wal"));

    themisdb::sharding::MetadataWALConfig ambiguous;
    ambiguous.wal_directory = (base / "dedicated").string();
    ambiguous.snapshot_directory =
        (data_directory / "snapshots-ambiguous").string();
    ambiguous.shared_wal_owner = *owner_result;
    ambiguous.shared_wal_stream_id = "metadata/shard-0";
    ambiguous.shard_id = "metadata-shard-different";
    themisdb::sharding::MetadataWAL wal(ambiguous);
    EXPECT_FALSE(wal.initialize());
    EXPECT_FALSE(std::filesystem::exists(ambiguous.wal_directory));
}

TEST_F(MetadataWALTest,
       SharedMetadataCapacityRejectionIsNotAnAcknowledgedMutation) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-capacity";
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.max_recovery_records = 2;
    shared.streams = {
        {"participant/a",
         std::string(
             themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    {
        themis::sharding::WALManagerConfig participant_config;
        participant_config.shared_owner = owner;
        participant_config.shared_stream_id = "participant/a";
        participant_config.shared_codec_id =
            std::string(
                themis::sharding::kParticipant2PCSharedWALCodec);
        participant_config.shared_shard_id = "replica-a";
        themis::sharding::WALManager participant(
            participant_config,
            themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = nlohmann::json::object();
        ASSERT_EQ(participant.append(entry), LSN(1, 2));
    }

    MetadataShardConfig config;
    config.shard_id = "metadata-shard-a";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.enforce_strong_consistency = false;
    config.data_dir = (base / "metadata-data").string();
    config.shared_wal_owner = owner;
    config.shared_wal_stream_id = "metadata/a";
    MetadataShard shard(config, nullptr);
    ASSERT_TRUE(shard.initialize());
    ASSERT_TRUE(shard.start());
    EXPECT_FALSE(shard.put(
        MetadataPartitionKey::SCHEMA, "not-durable",
        nlohmann::json{{"value", 1}}));
    EXPECT_EQ(owner->lastSequence(), 2u);
    EXPECT_THROW(
        shard.get(MetadataPartitionKey::SCHEMA, "not-durable"),
        std::runtime_error);
}

TEST_F(MetadataWALTest,
       SharedMetadataRejectsAsyncOwnerPolicyWithoutAcknowledging) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-sync";
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.sync_on_write = false;
    shared.streams = {
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);

    MetadataWALConfig config;
    config.snapshot_directory = (base / "snapshots").string();
    config.shared_wal_owner = std::move(*owner_result);
    config.shared_wal_stream_id = "metadata/a";
    config.shard_id = "metadata-shard-a";
    config.sync_on_write = true;
    MetadataWAL wal(config);
    EXPECT_FALSE(wal.initialize());
    EXPECT_THROW(
        wal.logPut(MetadataPartitionKey::SCHEMA, "must-not-ack",
                   nlohmann::json{{"value", 1}}, 1),
        std::runtime_error);
}

TEST_F(MetadataWALTest,
       SharedMetadataCallbackFailurePoisonsParticipantConsumer) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-callback-poison";
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.streams = {
        {"participant/a",
         std::string(
             themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    MetadataWALConfig metadata_config;
    metadata_config.snapshot_directory = (base / "snapshots").string();
    metadata_config.shared_wal_owner = owner;
    metadata_config.shared_wal_stream_id = "metadata/a";
    metadata_config.shard_id = "metadata-shard-a";
    {
        MetadataWAL metadata(metadata_config);
        ASSERT_TRUE(metadata.initialize());
        (void)metadata.logPut(
            MetadataPartitionKey::SCHEMA, "replay-failure",
            nlohmann::json{{"value", 1}}, 1);
    }

    themis::sharding::WALManagerConfig participant_config;
    participant_config.shared_owner = owner;
    participant_config.shared_stream_id = "participant/a";
    participant_config.shared_codec_id =
        std::string(
            themis::sharding::kParticipant2PCSharedWALCodec);
    participant_config.shared_shard_id = "replica-a";
    themis::sharding::WALManager participant(
        participant_config,
        themis::sharding::WALTypeDomain::PARTICIPANT_2PC);

    MetadataWAL rejected_metadata(metadata_config);
    EXPECT_FALSE(rejected_metadata.initialize(
        [](const MetadataWALEntry&) {
            throw std::runtime_error("injected metadata replay failure");
        }));

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.data = nlohmann::json::object();
    EXPECT_THROW(participant.append(entry), std::runtime_error);
    EXPECT_FALSE(participant.hasCompleteRecoveryReplay());
}

TEST_F(MetadataWALTest,
       SharedMetadataSnapshotBoundaryStillBlocksStartupWithoutWalFallback) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-snapshot";
    const auto data_directory = base / "data";
    const auto snapshot_directory = data_directory / "snapshots";
    std::filesystem::create_directories(snapshot_directory);

    MetadataSnapshotManager snapshots(snapshot_directory.string(), 2);
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>>
        storage;
    ASSERT_TRUE(snapshots.createSnapshot(
        "metadata-shard-0", LSN(1, 1), storage).has_value());

    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.streams = {
        {"metadata/shard-0",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-0"}};
    auto owner_result = themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);

    MetadataShardConfig config;
    config.shard_id = "metadata-shard-0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.enforce_strong_consistency = false;
    config.data_dir = data_directory.string();
    config.shared_wal_owner = std::move(*owner_result);
    config.shared_wal_stream_id = "metadata/shard-0";
    MetadataShard shard(config, nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(std::filesystem::exists(data_directory / "wal"));
    EXPECT_FALSE(snapshots.listSnapshots().empty());
}

TEST_F(MetadataWALTest, FailedReinitializationClosesOldWriterAndPreservesSequence) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";

    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        const LSN first =
            wal.logPut(MetadataPartitionKey::SCHEMA, "before",
                       {{"value", 1}}, 1);

        bool callback_started = false;
        EXPECT_FALSE(wal.initialize(
            [&callback_started](const MetadataWALEntry&) {
                callback_started = true;
                throw std::runtime_error("injected replay rejection");
            }));
        EXPECT_TRUE(callback_started);
        EXPECT_THROW(
            wal.logPut(MetadataPartitionKey::SCHEMA, "must-not-write",
                       {{"value", 2}}, 2),
            std::runtime_error);
        EXPECT_THROW(wal.readEntries(LSN(0, 0)), std::runtime_error);

        ASSERT_TRUE(wal.initialize());
        const LSN second =
            wal.logPut(MetadataPartitionKey::SCHEMA, "after",
                       {{"value", 3}}, 1);
        EXPECT_GT(second, first);
    }

    MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].key, "before");
    EXPECT_EQ(entries[1].key, "after");
}

#ifndef _WIN32
// Windows provides ScopedEnvVar and compiles themis_test_flag_once in
// test-enabled library builds, but its _commit-based fsync shim does not yet
// consume THEMIS_TEST_WAL_FSYNC_FAIL_ONCE. Keep this failure injection
// POSIX-only until a Windows-specific injection path is deliberately
// implemented and verified in the storage target.
TEST_F(MetadataWALTest,
       FailedDurabilityConfirmationClosesWriterBeforeReplacement) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    config.sync_on_write = false;

    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        wal.logPut(MetadataPartitionKey::SCHEMA, "durable-prefix",
                   {{"value", 1}}, 1);
        wal.flush();

        {
            themis::test::ScopedEnvVar inject(
                "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
            EXPECT_FALSE(wal.initialize());
        }

        EXPECT_THROW(
            wal.logPut(MetadataPartitionKey::SCHEMA, "must-not-append",
                       {{"value", 2}}, 1),
            std::runtime_error);

        ASSERT_TRUE(wal.initialize());
        const LSN appended =
            wal.logPut(MetadataPartitionKey::SCHEMA, "after-retry",
                       {{"value", 3}}, 1);
        EXPECT_GT(appended, LSN(1, 1));
    }

    MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].key, "durable-prefix");
    EXPECT_EQ(entries[1].key, "after-retry");
}
#endif

// Test 2: Log Metadata Operations
TEST_F(MetadataWALTest, LogMetadataOperations) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    
    MetadataWAL wal(config);
    ASSERT_TRUE(wal.initialize());
    
    // Log PUT
    nlohmann::json value = {{"name", "test_table"}, {"columns", 5}};
    LSN lsn1 = wal.logPut(MetadataPartitionKey::SCHEMA, "table1", value, 1);
    EXPECT_GT(lsn1.segment, 0);
    
    // Log UPDATE
    nlohmann::json value2 = {{"name", "test_table_updated"}, {"columns", 6}};
    LSN lsn2 = wal.logUpdate(MetadataPartitionKey::SCHEMA, "table1", value2, 2);
    EXPECT_GT(lsn2.segment, 0);
    
    // Log DELETE
    LSN lsn3 = wal.logDelete(MetadataPartitionKey::SCHEMA, "table1", 2);
    EXPECT_GT(lsn3.segment, 0);
    
    // Verify LSNs are increasing
    EXPECT_TRUE(lsn2 > lsn1);
    EXPECT_TRUE(lsn3 > lsn2);
}

// Test 3: Read WAL Entries
TEST_F(MetadataWALTest, ReadWALEntries) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    
    MetadataWAL wal(config);
    ASSERT_TRUE(wal.initialize());
    
    // Write entries
    nlohmann::json value = {{"name", "test_table"}};
    LSN start_lsn = wal.logPut(MetadataPartitionKey::SCHEMA, "table1", value, 1);
    wal.logUpdate(MetadataPartitionKey::SCHEMA, "table1", value, 2);
    wal.logDelete(MetadataPartitionKey::INDEX, "index1", 1);
    
    wal.flush();  // Ensure written
    
    // Read entries
    auto entries = wal.readEntries(start_lsn);
    EXPECT_GE(entries.size(), 3);  // At least PUT, UPDATE, DELETE
    
    // Verify first entry is PUT
    EXPECT_EQ(entries[0].type, MetadataWALEntryType::PUT);
    EXPECT_EQ(entries[0].partition, MetadataPartitionKey::SCHEMA);
    EXPECT_EQ(entries[0].key, "table1");
}

TEST_F(MetadataWALTest, BoundedReadsRejectEvictionWhileShardReplaysFullWAL) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";

    constexpr size_t kServingCacheEntries = 4;
    config.max_in_memory_entries = kServingCacheEntries;
    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (size_t index = 0; index <= kServingCacheEntries; ++index) {
            const LSN lsn = wal.logPut(
                MetadataPartitionKey::SCHEMA,
                "key-" + std::to_string(index),
                {{"index", index}},
                1);
            EXPECT_GT(lsn.segment, 0);
        }
        wal.logUpdate(MetadataPartitionKey::SCHEMA, "key-0",
                      {{"index", 99999}}, 2);
        wal.logDelete(MetadataPartitionKey::SCHEMA, "key-1", 1);
        wal.flush();
    }

    {
        MetadataWAL reopened(config);
        ASSERT_TRUE(reopened.initialize());
        EXPECT_THROW(reopened.readEntries(LSN(0, 0)), std::runtime_error)
            << "the bounded read API must reject an evicted prefix";
        EXPECT_THROW(reopened.readEntries(LSN(1, 3)), std::runtime_error)
            << "the exact requested LSN is inclusive and was evicted";
        const auto retained =
            reopened.readEntries(LSN(1, 4));
        ASSERT_FALSE(retained.empty());
        EXPECT_EQ(retained.front().lsn, LSN(1, 4));
    }

    MetadataShardConfig shard_config;
    shard_config.shard_id = "test_shard_0";
    shard_config.partitions = {MetadataPartitionKey::SCHEMA};
    shard_config.enable_persistence = true;
    shard_config.enforce_strong_consistency = false;
    shard_config.data_dir = test_dir_;
    shard_config.max_wal_in_memory_entries = kServingCacheEntries;
    MetadataShard shard(shard_config, nullptr);
    ASSERT_TRUE(shard.initialize());
    ASSERT_TRUE(shard.start());
    const auto oldest = shard.get(MetadataPartitionKey::SCHEMA, "key-2");
    ASSERT_TRUE(oldest.has_value());
    EXPECT_EQ(oldest->value["index"], 2);
    const auto updated = shard.get(MetadataPartitionKey::SCHEMA, "key-0");
    ASSERT_TRUE(updated.has_value());
    EXPECT_EQ(updated->value["index"], 99999);
    EXPECT_FALSE(shard.get(MetadataPartitionKey::SCHEMA, "key-1").has_value());
    const auto newest =
        shard.get(MetadataPartitionKey::SCHEMA, "key-4");
    ASSERT_TRUE(newest.has_value());
    EXPECT_EQ(newest->value["index"], 4);
}

TEST_F(MetadataWALTest,
       InclusiveReadRangeSurvivesPhysicalSegmentRotation) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/rotated-wal";
    config.snapshot_directory = test_dir_ + "/rotated-snapshots";
    config.segment_size = 512;

    std::vector<LSN> lsns;
    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (size_t index = 0; index < 30; ++index) {
            lsns.push_back(wal.logPut(
                MetadataPartitionKey::SCHEMA,
                "rotated-" + std::to_string(index),
                nlohmann::json{{"index", index}, {"padding",
                    std::string(128, static_cast<char>('a' + index % 10))}},
                1));
        }
        wal.flush();
    }

    size_t physical_segments = 0;
    for (const auto& entry :
         std::filesystem::directory_iterator(config.wal_directory)) {
        if (entry.is_regular_file() &&
            entry.path().filename().string().starts_with("wal_")) {
            ++physical_segments;
        }
    }
    EXPECT_GT(physical_segments, 1u);

    MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    ASSERT_EQ(lsns.size(), 30u);
    EXPECT_TRUE(std::all_of(
        lsns.begin(), lsns.end(),
        [](const LSN& lsn) { return lsn.segment == 1; }));
    const auto from_anchor = reopened.readEntries(lsns[12]);
    ASSERT_FALSE(from_anchor.empty());
    EXPECT_EQ(from_anchor.front().lsn, lsns[12]);
    EXPECT_EQ(from_anchor.front().key, "rotated-12");
}

TEST_F(MetadataWALTest,
       SharedMetadataStartupCompletesBeforeCacheEvictionDespiteLsnGap) {
    const auto base =
        std::filesystem::path(test_dir_) / "shared-metadata-eviction";
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (base / "physical-owner").string();
    shared.streams = {
        {"participant/a",
         std::string(
             themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result = themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    {
        themis::sharding::WALManagerConfig participant_config;
        participant_config.shared_owner = owner;
        participant_config.shared_stream_id = "participant/a";
        participant_config.shared_codec_id =
            std::string(
                themis::sharding::kParticipant2PCSharedWALCodec);
        participant_config.shared_shard_id = "replica-a";
        themis::sharding::WALManager participant(
            participant_config,
            themis::sharding::WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = themis::sharding::WALEntryType::COMMIT_TX;
        entry.data = nlohmann::json::object();
        EXPECT_EQ(participant.append(entry), LSN(1, 2));
    }

    MetadataWALConfig config;
    config.snapshot_directory = (base / "snapshots").string();
    config.shared_wal_owner = owner;
    config.shared_wal_stream_id = "metadata/a";
    config.shard_id = "metadata-shard-a";
    config.max_in_memory_entries = 4;
    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (size_t index = 0; index < 5; ++index) {
            (void)wal.logPut(
                MetadataPartitionKey::SCHEMA,
                "key-" + std::to_string(index),
                nlohmann::json{{"index", index}},
                1);
        }
    }

    config.shared_wal_owner.reset();
    owner.reset();
    auto reopened_owner =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_owner);
    config.shared_wal_owner = std::move(*reopened_owner);

    size_t replayed = 0;
    LSN first_replayed;
    MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize(
        [&replayed, &first_replayed](const MetadataWALEntry& entry) {
            if (replayed == 0) {
                first_replayed = entry.lsn;
            }
            ++replayed;
        }));
    EXPECT_EQ(replayed, 5u);
    EXPECT_EQ(first_replayed, LSN(1, 3));
    EXPECT_THROW(reopened.readEntries(LSN(0, 0)), std::runtime_error);
}

// Test 4: Snapshot Creation
TEST_F(MetadataWALTest, SnapshotCreation) {
    MetadataSnapshotManager snapshot_mgr(test_dir_ + "/snapshots", 10);
    
    // Create mock metadata storage
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> storage;
    
    MetadataEntry entry;
    entry.key = "table1";
    entry.value = {{"name", "test_table"}};
    entry.version = 1;
    entry.partition = MetadataPartitionKey::SCHEMA;
    entry.created_at = std::chrono::system_clock::now();
    entry.updated_at = entry.created_at;
    
    storage[MetadataPartitionKey::SCHEMA]["table1"] = entry;
    
    // Create snapshot
    auto snapshot_id = snapshot_mgr.createSnapshot(
        "test_shard_0",
        LSN(1, 100),
        storage
    );
    
    ASSERT_TRUE(snapshot_id.has_value());
    EXPECT_GT(snapshot_id.value(), 0);
    
    // Verify snapshot file exists
    auto snapshots = snapshot_mgr.listSnapshots();
    EXPECT_EQ(snapshots.size(), 1);
    EXPECT_EQ(snapshots[0], snapshot_id.value());
}

// Test 5: Snapshot Loading
TEST_F(MetadataWALTest, SnapshotLoading) {
    MetadataSnapshotManager snapshot_mgr(test_dir_ + "/snapshots", 10);
    
    // Create mock metadata storage
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> storage;
    
    MetadataEntry entry;
    entry.key = "table1";
    entry.value = {{"name", "test_table"}, {"columns", 5}};
    entry.version = 1;
    entry.partition = MetadataPartitionKey::SCHEMA;
    entry.created_at = std::chrono::system_clock::now();
    entry.updated_at = entry.created_at;
    
    storage[MetadataPartitionKey::SCHEMA]["table1"] = entry;
    
    // Create snapshot
    auto snapshot_id = snapshot_mgr.createSnapshot(
        "test_shard_0",
        LSN(1, 100),
        storage
    );
    ASSERT_TRUE(snapshot_id.has_value());
    
    // Load snapshot
    auto loaded_snapshot = snapshot_mgr.loadLatestSnapshot();
    ASSERT_TRUE(loaded_snapshot.has_value());
    
    // Verify snapshot contents
    EXPECT_EQ(loaded_snapshot->snapshot_id, snapshot_id.value());
    EXPECT_EQ(loaded_snapshot->shard_id, "test_shard_0");
    EXPECT_EQ(loaded_snapshot->total_entries, 1);
    
    // Verify data
    auto& partitions = loaded_snapshot->partitions;
    EXPECT_EQ(partitions.size(), 1);
    EXPECT_TRUE(partitions.count(MetadataPartitionKey::SCHEMA) > 0);
    
    auto& schema_entries = partitions[MetadataPartitionKey::SCHEMA];
    EXPECT_EQ(schema_entries.size(), 1);
    EXPECT_TRUE(schema_entries.count("table1") > 0);
    EXPECT_EQ(schema_entries["table1"]["value"]["name"], "test_table");
}

// Test 6: MetadataShard with Persistence
TEST_F(MetadataWALTest, MetadataShardWithPersistence) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {
        MetadataPartitionKey::SCHEMA,
        MetadataPartitionKey::INDEX
    };
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.snapshot_interval = 5;  // Snapshot every 5 operations
    config.enforce_strong_consistency = false;
    
    auto shard = std::make_unique<MetadataShard>(config, nullptr);
    EXPECT_TRUE(shard->initialize());
    EXPECT_TRUE(shard->start());
    
    // Put some entries
    EXPECT_TRUE(shard->put(MetadataPartitionKey::SCHEMA, "table1", {{"name", "t1"}}));
    EXPECT_TRUE(shard->put(MetadataPartitionKey::SCHEMA, "table2", {{"name", "t2"}}));
    EXPECT_TRUE(shard->put(MetadataPartitionKey::INDEX, "index1", {{"name", "i1"}}));
    
    // WALManager defaults to sync_on_write=true: each put() flushes to disk
    // synchronously before returning, so no sleep is needed here.
    // Poll with deadline to confirm files exist (guards against unexpected
    // async-flush configurations in future).
    const std::string wal_dir = test_dir_ + "/wal";
    const bool wal_files_visible = themis::test::poll_until([&] {
        if (!std::filesystem::exists(wal_dir)) {
          return false;
        }
        for (const auto& entry : std::filesystem::directory_iterator(wal_dir)) {
            if (entry.is_regular_file()) {
              return true;
            }
        }
        return false;
    }, std::chrono::seconds(5));

    ASSERT_TRUE(wal_files_visible) << "WAL files should appear within 5 s";
    
    shard->stop();
}

// Test 7: Recovery from WAL
TEST_F(MetadataWALTest, RecoveryFromWAL) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.snapshot_interval = 10;
    config.enforce_strong_consistency = false;
    
    // Phase 1: Create shard and add data
    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        EXPECT_TRUE(shard->initialize());
        EXPECT_TRUE(shard->start());
        
        // Add entries
        shard->put(MetadataPartitionKey::SCHEMA, "table1", {{"name", "t1"}});
        shard->put(MetadataPartitionKey::SCHEMA, "table2", {{"name", "t2"}});
        shard->put(MetadataPartitionKey::SCHEMA, "table3", {{"name", "t3"}});
        
        shard->stop();
    }
    
    // Phase 2: Create new shard and verify recovery
    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        EXPECT_TRUE(shard->initialize());  // Should recover here
        EXPECT_TRUE(shard->start());
        
        // Verify data was recovered
        auto entry1 = shard->get(MetadataPartitionKey::SCHEMA, "table1");
        ASSERT_TRUE(entry1.has_value());
        EXPECT_EQ(entry1->value["name"], "t1");
        
        auto entry2 = shard->get(MetadataPartitionKey::SCHEMA, "table2");
        ASSERT_TRUE(entry2.has_value());
        EXPECT_EQ(entry2->value["name"], "t2");
        
        auto entry3 = shard->get(MetadataPartitionKey::SCHEMA, "table3");
        ASSERT_TRUE(entry3.has_value());
        EXPECT_EQ(entry3->value["name"], "t3");
        
        shard->stop();
    }
}

// Test 8: Snapshot Threshold
TEST_F(MetadataWALTest, SnapshotThreshold) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    config.snapshot_interval = 5;  // Snapshot every 5 operations
    
    MetadataWAL wal(config);
    ASSERT_TRUE(wal.initialize());
    
    // Test threshold detection
    EXPECT_FALSE(wal.shouldCreateSnapshot(0));
    EXPECT_FALSE(wal.shouldCreateSnapshot(4));
    EXPECT_TRUE(wal.shouldCreateSnapshot(5));
    EXPECT_TRUE(wal.shouldCreateSnapshot(10));
}

// Test 9: Multiple Snapshots and Cleanup
TEST_F(MetadataWALTest, SnapshotCleanup) {
    MetadataSnapshotManager snapshot_mgr(test_dir_ + "/snapshots", 3);  // Keep only 3
    
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> storage;
    
    // Create 5 snapshots
    for (int i = 1; i <= 5; ++i) {
        // Spin until the system_clock millisecond advances so that each
        // snapshot receives a unique timestamp-based ID.  This replaces a
        // blind sleep_for(10ms) which was a timing race on loaded CI agents.
        themis::test::wait_for_clock_advance_ms();
        
        auto snapshot_id = snapshot_mgr.createSnapshot(
            "test_shard_0",
            LSN(1, i * 100),
            storage
        );
        ASSERT_TRUE(snapshot_id.has_value());
    }
    
    // Should only have 3 snapshots (old ones cleaned up)
    auto snapshots = snapshot_mgr.listSnapshots();
    EXPECT_LE(snapshots.size(), 3);
}

// Test 10: WAL Entry Serialization
TEST_F(MetadataWALTest, WALEntrySerialization) {
    MetadataWALEntry entry;
    entry.type = MetadataWALEntryType::PUT;
    entry.partition = MetadataPartitionKey::SCHEMA;
    entry.key = "table1";
    entry.value = {{"name", "test_table"}};
    entry.version = 42;
    entry.timestamp = 1234567890;
    
    // Convert to WAL entry
    WALEntry wal_entry = entry.toWALEntry();
    
    // Verify conversion
    EXPECT_EQ(wal_entry.timestamp, entry.timestamp);
    EXPECT_TRUE(wal_entry.data.contains("partition"));
    EXPECT_EQ(wal_entry.data["partition"].get<int>(), static_cast<int>(MetadataPartitionKey::SCHEMA));
    EXPECT_EQ(wal_entry.data["key"].get<std::string>(), "table1");
    EXPECT_EQ(wal_entry.data["version"].get<uint64_t>(), 42);
    
    // Convert back
    MetadataWALEntry restored = MetadataWALEntry::fromWALEntry(wal_entry);
    
    // Verify restoration
    EXPECT_EQ(restored.type, entry.type);
    EXPECT_EQ(restored.partition, entry.partition);
    EXPECT_EQ(restored.key, entry.key);
    EXPECT_EQ(restored.version, entry.version);
}

// Test 11: Snapshot Checksum Verification
TEST_F(MetadataWALTest, SnapshotChecksumVerification) {
    MetadataSnapshot snapshot;
    snapshot.snapshot_id = 123;
    snapshot.last_applied_lsn = LSN(1, 100);
    snapshot.shard_id = "test_shard";
    snapshot.timestamp = 1234567890;
    snapshot.total_entries = 0;
    
    // Calculate checksum
    std::string checksum1 = snapshot.calculateChecksum();
    EXPECT_FALSE(checksum1.empty());
    EXPECT_EQ(checksum1.length(), 64);  // SHA-256 hex = 64 chars
    
    // Same data should produce same checksum
    std::string checksum2 = snapshot.calculateChecksum();
    EXPECT_EQ(checksum1, checksum2);
    
    // Set checksum and verify
    snapshot.checksum = checksum1;
    EXPECT_TRUE(snapshot.verifyChecksum());
    
    // Tamper with data
    snapshot.total_entries = 999;
    EXPECT_FALSE(snapshot.verifyChecksum());
}

// Test 12: Delete Operations in Recovery
TEST_F(MetadataWALTest, DeleteOperationsInRecovery) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.snapshot_interval = 10;
    config.enforce_strong_consistency = false;
    
    // Phase 1: Create, add, delete data
    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        EXPECT_TRUE(shard->initialize());
        EXPECT_TRUE(shard->start());
        
        // Add entries
        shard->put(MetadataPartitionKey::SCHEMA, "table1", {{"name", "t1"}});
        shard->put(MetadataPartitionKey::SCHEMA, "table2", {{"name", "t2"}});
        shard->put(MetadataPartitionKey::SCHEMA, "table3", {{"name", "t3"}});
        
        // Delete one
        shard->remove(MetadataPartitionKey::SCHEMA, "table2");
        
        // put() and remove() both call logPut/logDelete which use WALManager
        // with sync_on_write=true by default — writes are flushed synchronously.
        // No sleep is needed before stop().
        shard->stop();
    }
    
    // Phase 2: Recover and verify deletion
    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        EXPECT_TRUE(shard->initialize());
        EXPECT_TRUE(shard->start());
        
        // table1 and table3 should exist
        EXPECT_TRUE(shard->get(MetadataPartitionKey::SCHEMA, "table1").has_value());
        EXPECT_TRUE(shard->get(MetadataPartitionKey::SCHEMA, "table3").has_value());
        
        // table2 should NOT exist (was deleted)
        EXPECT_FALSE(shard->get(MetadataPartitionKey::SCHEMA, "table2").has_value());
        
        shard->stop();
    }
}

TEST_F(MetadataWALTest, MetadataShardCloseAndReopenRecoversRealMetadataApi) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.snapshot_interval = 100000;
    config.enforce_strong_consistency = false;

    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        ASSERT_TRUE(shard->initialize());
        ASSERT_TRUE(shard->start());
        ASSERT_TRUE(shard->put(
            MetadataPartitionKey::SCHEMA, "table-durable",
            {{"columns", 7}, {"owner", "catalog"}}));
    }

    {
        auto shard = std::make_unique<MetadataShard>(config, nullptr);
        ASSERT_TRUE(shard->initialize());
        ASSERT_TRUE(shard->start());
        const auto entry =
            shard->get(MetadataPartitionKey::SCHEMA, "table-durable");
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->value["columns"], 7);
        EXPECT_EQ(entry->value["owner"], "catalog");
    }
}

TEST_F(MetadataWALTest, RepeatedPutsPreserveVersionAcrossRestarts) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.enforce_strong_consistency = false;

    for (uint64_t version = 1; version <= 3; ++version) {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        if (version > 1) {
            const auto recovered = shard.get(MetadataPartitionKey::SCHEMA, "key");
            ASSERT_TRUE(recovered.has_value());
            EXPECT_EQ(recovered->version, version - 1);
        }
        ASSERT_TRUE(shard.put(MetadataPartitionKey::SCHEMA, "key",
                              {{"value", version}}));
        const auto written = shard.get(MetadataPartitionKey::SCHEMA, "key");
        ASSERT_TRUE(written.has_value());
        EXPECT_EQ(written->version, version);
    }

    MetadataShard reopened(config, nullptr);
    ASSERT_TRUE(reopened.initialize());
    const auto recovered = reopened.get(MetadataPartitionKey::SCHEMA, "key");
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->version, 3u);
    EXPECT_EQ(recovered->value["value"], 3);
}

TEST_F(MetadataWALTest, ExhaustedVersionRejectsPutWithoutAppending) {
    MetadataWALConfig wal_config;
    wal_config.wal_directory = test_dir_ + "/wal";
    wal_config.snapshot_directory = test_dir_ + "/snapshots";
    {
        MetadataWAL wal(wal_config);
        ASSERT_TRUE(wal.initialize());
        wal.logPut(MetadataPartitionKey::SCHEMA, "key", {{"value", 1}},
                   std::numeric_limits<uint64_t>::max());
    }

    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = test_dir_;
    config.enforce_strong_consistency = false;
    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_FALSE(shard.put(MetadataPartitionKey::SCHEMA, "key", {{"value", 2}}));
    }

    MetadataWAL reopened(wal_config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().version, std::numeric_limits<uint64_t>::max());
    EXPECT_EQ(entries.front().value["value"], 1);
}

TEST_F(MetadataWALTest, PersistenceDisabledRemainsExplicitlyVolatile) {
    const auto volatile_dir =
        (std::filesystem::path(test_dir_) / "must-not-be-created").string();
    MetadataShardConfig config;
    config.shard_id = "volatile";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = false;
    config.data_dir = volatile_dir;
    config.enforce_strong_consistency = false;

    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "temporary", {{"value", 1}}));
        EXPECT_TRUE(shard.get(
            MetadataPartitionKey::SCHEMA, "temporary").has_value());
    }
    EXPECT_FALSE(std::filesystem::exists(volatile_dir));

    MetadataShard reopened(config, nullptr);
    ASSERT_TRUE(reopened.initialize());
    EXPECT_FALSE(reopened.get(
        MetadataPartitionKey::SCHEMA, "temporary").has_value());
}

TEST_F(MetadataWALTest, EnabledPersistenceRejectsUnusableDataPath) {
    const auto blocker = std::filesystem::path(test_dir_) / "not-a-directory";
    {
        std::ofstream file(blocker, std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file << "keep";
    }

    MetadataShardConfig config;
    config.shard_id = "invalid-path";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = blocker.string();
    config.enforce_strong_consistency = false;

    MetadataShard shard(config, nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_FALSE(shard.put(
        MetadataPartitionKey::SCHEMA, "must-not-write", {{"value", 1}}));
    EXPECT_THROW(shard.get(
        MetadataPartitionKey::SCHEMA, "must-not-write"), std::runtime_error);
    EXPECT_TRUE(std::filesystem::is_regular_file(blocker));
}

TEST_F(MetadataWALTest, OccupiedWALPathFailsClosedWithoutDeletingIt) {
    const auto data_dir =
        std::filesystem::path(test_dir_) / "occupied-wal-data";
    std::filesystem::create_directories(data_dir);
    const auto wal_path = data_dir / "wal";
    {
        std::ofstream file(wal_path, std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file << "existing non-WAL payload";
    }

    MetadataShardConfig config;
    config.shard_id = "occupied-wal";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = data_dir.string();
    config.enforce_strong_consistency = false;

    MetadataShard shard(config, nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_FALSE(shard.put(
        MetadataPartitionKey::SCHEMA, "blocked", {{"value", 1}}));
    EXPECT_THROW(shard.get(
        MetadataPartitionKey::SCHEMA, "blocked"), std::runtime_error);
    ASSERT_TRUE(std::filesystem::is_regular_file(wal_path));
    std::ifstream file(wal_path, std::ios::binary);
    std::string contents((std::istreambuf_iterator<char>(file)),
                         std::istreambuf_iterator<char>());
    EXPECT_EQ(contents, "existing non-WAL payload");
}

namespace {

void writeRawWAL(const std::filesystem::path& directory,
                 themis::sharding::WALEntry entry) {
    themis::WALStorage::Config config;
    config.dir = directory.string();
    config.fsync_on_write = true;
    config.reject_incomplete_tail = true;
    auto storage = themis::WALStorage::open(config);
    ASSERT_TRUE(storage);
    const auto payload = entry.serialize();
    ASSERT_TRUE((*storage)->appendPut(
        "wal_entry", std::string(payload.begin(), payload.end())));
    ASSERT_TRUE((*storage)->flush());
}

std::vector<std::filesystem::path> regularFiles(
    const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(directory)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    return files;
}

MetadataShardConfig persistentShardConfig(const std::string& directory) {
    MetadataShardConfig config;
    config.shard_id = "test_shard_0";
    config.partitions = {MetadataPartitionKey::SCHEMA};
    config.enable_persistence = true;
    config.data_dir = directory;
    config.enforce_strong_consistency = false;
    return config;
}

} // namespace

TEST_F(MetadataWALTest, ForeignWALDomainFailsClosedAndKeepsExistingFiles) {
    themis::sharding::WALEntry foreign;
    foreign.type = themis::sharding::WALEntryType::INSERT;
    foreign.timestamp = 1;
    foreign.lsn = LSN(1, 1);
    foreign.data = {{"foreign", true}};
    const auto wal_dir = std::filesystem::path(test_dir_) / "wal";
    writeRawWAL(wal_dir, foreign);
    const auto files_before = regularFiles(wal_dir);
    ASSERT_FALSE(files_before.empty());

    std::vector<std::uintmax_t> sizes_before;
    for (const auto& file : files_before) {
        sizes_before.push_back(std::filesystem::file_size(file));
    }

    MetadataShard shard(persistentShardConfig(test_dir_), nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_FALSE(shard.put(
        MetadataPartitionKey::SCHEMA, "blocked", {{"value", 1}}));
    EXPECT_THROW(shard.get(
        MetadataPartitionKey::SCHEMA, "blocked"), std::runtime_error);

    const auto files_after = regularFiles(wal_dir);
    ASSERT_EQ(files_after.size(), files_before.size());
    for (size_t index = 0; index < files_before.size(); ++index) {
        EXPECT_EQ(std::filesystem::file_size(files_before[index]),
                  sizes_before[index]);
    }
}

TEST_F(MetadataWALTest, PhysicalDeleteRecordFailsMetadataRecovery) {
    themis::WALStorage::Config storage_config;
    storage_config.dir = (std::filesystem::path(test_dir_) / "wal").string();
    storage_config.fsync_on_write = true;
    {
        auto storage = themis::WALStorage::open(storage_config);
        ASSERT_TRUE(storage);
        ASSERT_TRUE((*storage)->appendDelete("foreign"));
        ASSERT_TRUE((*storage)->flush());
    }

    MetadataShard shard(persistentShardConfig(test_dir_), nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_THROW(shard.get(MetadataPartitionKey::SCHEMA, "foreign"),
                 std::runtime_error);
}

TEST_F(MetadataWALTest, MalformedMetadataReplayFailsClosed) {
    themis::sharding::WALEntry malformed;
    malformed.type = static_cast<themis::sharding::WALEntryType>(120);
    malformed.timestamp = 1;
    malformed.lsn = LSN(1, 1);
    malformed.data = {{"foreign_shape", true}};
    writeRawWAL(std::filesystem::path(test_dir_) / "wal", malformed);

    MetadataShard shard(persistentShardConfig(test_dir_), nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_FALSE(shard.put(
        MetadataPartitionKey::SCHEMA, "blocked", {{"value", 1}}));
    EXPECT_THROW(shard.get(
        MetadataPartitionKey::SCHEMA, "blocked"), std::runtime_error);
}

TEST_F(MetadataWALTest, MalformedSuffixDoesNotPublishReplayedPrefix) {
    MetadataWALConfig config;
    config.wal_directory = test_dir_ + "/wal";
    config.snapshot_directory = test_dir_ + "/snapshots";
    {
        MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        wal.logPut(MetadataPartitionKey::SCHEMA, "prefix", {{"value", 1}}, 1);
        wal.flush();
    }

    themis::sharding::WALEntry malformed;
    malformed.type = static_cast<themis::sharding::WALEntryType>(120);
    malformed.timestamp = 1;
    malformed.lsn = LSN(1, 2);
    malformed.data = {{"foreign_shape", true}};
    writeRawWAL(config.wal_directory, malformed);

    MetadataShard shard(persistentShardConfig(test_dir_), nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_THROW(shard.get(MetadataPartitionKey::SCHEMA, "prefix"),
                 std::runtime_error);
}

TEST_F(MetadataWALTest, ExistingSnapshotBlocksRecoveryAndPreservesFiles) {
    const auto config = persistentShardConfig(test_dir_);
    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "preserved", {{"value", 42}}));
        const auto entry = shard.get(MetadataPartitionKey::SCHEMA, "preserved");
        ASSERT_TRUE(entry.has_value());
        std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> state;
        state[MetadataPartitionKey::SCHEMA][entry->key] = *entry;
        MetadataSnapshotManager snapshots(test_dir_ + "/snapshots", 10);
        ASSERT_TRUE(snapshots.createSnapshot(config.shard_id, LSN(0, 0), state));
    }

    auto files = regularFiles(std::filesystem::path(test_dir_) / "wal");
    const auto snapshots =
        regularFiles(std::filesystem::path(test_dir_) / "snapshots");
    ASSERT_FALSE(files.empty());
    ASSERT_EQ(snapshots.size(), 1u);
    files.insert(files.end(), snapshots.begin(), snapshots.end());
    std::vector<std::string> original;
    for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        ASSERT_TRUE(input.is_open());
        original.emplace_back(std::istreambuf_iterator<char>(input),
                              std::istreambuf_iterator<char>());
    }

    {
        MetadataShard shard(config, nullptr);
        EXPECT_FALSE(shard.initialize());
        EXPECT_FALSE(shard.start());
        EXPECT_THROW(shard.get(MetadataPartitionKey::SCHEMA, "preserved"),
                     std::runtime_error);
    }

    for (size_t i = 0; i < files.size(); ++i) {
        std::ifstream input(files[i], std::ios::binary);
        ASSERT_TRUE(input.is_open());
        const std::string after((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
        EXPECT_EQ(after, original[i]) << files[i].string();
    }

}

TEST_F(MetadataWALTest, PlausibleSnapshotCannotCoverEvictedWALPrefix) {
    MetadataWALConfig wal_config;
    wal_config.wal_directory = test_dir_ + "/wal";
    wal_config.snapshot_directory = test_dir_ + "/snapshots";
    wal_config.max_in_memory_entries = 4;
    {
        MetadataWAL wal(wal_config);
        ASSERT_TRUE(wal.initialize());
        for (size_t i = 0; i < 5; ++i) {
            wal.logPut(MetadataPartitionKey::SCHEMA, "key",
                       {{"value", i}}, 1);
        }
        wal.flush();
    }

    {
        size_t replayed = 0;
        MetadataWAL reopened(wal_config);
        ASSERT_TRUE(reopened.initialize(
            [&replayed](const MetadataWALEntry&) { ++replayed; }));
        EXPECT_EQ(replayed, 5u);
        EXPECT_THROW(reopened.readEntries(LSN(0, 0)), std::runtime_error);
        const auto retained = reopened.readEntries(LSN(1, 2));
        ASSERT_FALSE(retained.empty());
        EXPECT_EQ(retained.front().lsn, LSN(1, 2));
    }

    MetadataEntry entry;
    entry.key = "key";
    entry.partition = MetadataPartitionKey::SCHEMA;
    entry.value = {{"value", "not-from-wal"}};
    entry.version = 1;
    entry.created_at = std::chrono::system_clock::now();
    entry.updated_at = entry.created_at;
    std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> state;
    state[MetadataPartitionKey::SCHEMA][entry.key] = entry;
    MetadataSnapshotManager snapshots(wal_config.snapshot_directory, 10);
    ASSERT_TRUE(snapshots.createSnapshot("test_shard_0", LSN(1, 4), state));

    auto shard_config = persistentShardConfig(test_dir_);
    shard_config.max_wal_in_memory_entries = 4;
    MetadataShard shard(shard_config, nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_THROW(shard.get(MetadataPartitionKey::SCHEMA, "key"),
                 std::runtime_error);
}

TEST_F(MetadataWALTest, CorruptSnapshotFailsRecoveryWithoutDeletingWAL) {
    const auto config = persistentShardConfig(test_dir_);
    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "preserved", {{"value", 42}}));
        const auto entry = shard.get(MetadataPartitionKey::SCHEMA, "preserved");
        ASSERT_TRUE(entry.has_value());
        std::map<MetadataPartitionKey, std::map<std::string, MetadataEntry>> state;
        state[MetadataPartitionKey::SCHEMA][entry->key] = *entry;
        MetadataSnapshotManager snapshots(test_dir_ + "/snapshots", 10);
        ASSERT_TRUE(snapshots.createSnapshot(config.shard_id, LSN(0, 0), state));
    }

    const auto wal_files_before =
        regularFiles(std::filesystem::path(test_dir_) / "wal");
    ASSERT_FALSE(wal_files_before.empty());
    auto snapshots = regularFiles(
        std::filesystem::path(test_dir_) / "snapshots");
    ASSERT_FALSE(snapshots.empty());
    {
        std::ofstream corrupt(snapshots.front(), std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(corrupt.is_open());
        corrupt << "not-json";
    }

    MetadataShard shard(config, nullptr);
    EXPECT_FALSE(shard.initialize());
    EXPECT_FALSE(shard.start());
    EXPECT_THROW(shard.get(
        MetadataPartitionKey::SCHEMA, "preserved"), std::runtime_error);
    EXPECT_EQ(regularFiles(std::filesystem::path(test_dir_) / "wal").size(),
              wal_files_before.size());
}

TEST_F(MetadataWALTest, DisabledSnapshotCreationKeepsRestartAvailable) {
    auto config = persistentShardConfig(test_dir_);
    config.snapshot_interval = 1;
    {
        MetadataShard shard(config, nullptr);
        ASSERT_TRUE(shard.initialize());
        ASSERT_TRUE(shard.start());
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "updated", {{"value", 1}}));
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "updated", {{"value", 2}}));
        ASSERT_TRUE(shard.put(
            MetadataPartitionKey::SCHEMA, "deleted", {{"value", 3}}));
        ASSERT_TRUE(shard.remove(MetadataPartitionKey::SCHEMA, "deleted"));
        EXPECT_FALSE(shard.createPeriodicSnapshot());
        EXPECT_TRUE(regularFiles(std::filesystem::path(test_dir_) / "snapshots")
                        .empty());
    }

    MetadataShard reopened(config, nullptr);
    ASSERT_TRUE(reopened.initialize());
    ASSERT_TRUE(reopened.start());
    const auto updated = reopened.get(MetadataPartitionKey::SCHEMA, "updated");
    ASSERT_TRUE(updated.has_value());
    EXPECT_EQ(updated->value["value"], 2);
    EXPECT_FALSE(reopened.get(MetadataPartitionKey::SCHEMA, "deleted").has_value());
}

TEST_F(MetadataWALTest, PersistentConsensusFailsClosedBeforeOpeningExistingWAL) {
    auto config = persistentShardConfig(test_dir_);
    config.enforce_strong_consistency = true;
    MetadataWALConfig wal_config;
    wal_config.wal_directory = test_dir_ + "/wal";
    wal_config.snapshot_directory = test_dir_ + "/snapshots";
    {
        MetadataWAL wal(wal_config);
        ASSERT_TRUE(wal.initialize());
        wal.logPut(MetadataPartitionKey::SCHEMA, "unproven", {{"value", 42}}, 1);
        wal.flush();
    }

    const auto files = regularFiles(wal_config.wal_directory);
    ASSERT_FALSE(files.empty());
    std::vector<std::string> original;
    for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        ASSERT_TRUE(input.is_open());
        original.emplace_back(std::istreambuf_iterator<char>(input),
                              std::istreambuf_iterator<char>());
    }

    auto consensus = std::make_shared<RaftConsensusAdapter>(ConsensusConfig{});
    for (int attempt = 0; attempt < 2; ++attempt) {
        MetadataShard shard(config, consensus);
        EXPECT_FALSE(shard.initialize());
        EXPECT_FALSE(shard.start());
        EXPECT_FALSE(shard.put(
            MetadataPartitionKey::SCHEMA, "rejected", {{"value", 42}}));
        EXPECT_THROW(shard.get(MetadataPartitionKey::SCHEMA, "unproven"),
                     std::runtime_error);
    }

    for (size_t i = 0; i < files.size(); ++i) {
        std::ifstream input(files[i], std::ios::binary);
        ASSERT_TRUE(input.is_open());
        const std::string after((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
        EXPECT_EQ(after, original[i]) << files[i].string();
    }
    auto empty_config = config;
    empty_config.data_dir = test_dir_ + "/new-empty";
    MetadataShard empty_shard(empty_config, consensus);
    EXPECT_FALSE(empty_shard.initialize());
    EXPECT_FALSE(empty_shard.start());
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(empty_config.data_dir) / "wal"));

    MetadataShard missing_consensus(empty_config, nullptr);
    EXPECT_FALSE(missing_consensus.initialize());
    EXPECT_FALSE(missing_consensus.start());
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(empty_config.data_dir) / "wal"));
}

TEST_F(MetadataWALTest, VolatileConsensusInitializationRemainsAvailable) {
    auto config = persistentShardConfig(test_dir_);
    config.enable_persistence = false;
    config.enforce_strong_consistency = true;
    auto consensus = std::make_shared<RaftConsensusAdapter>(ConsensusConfig{});
    MetadataShard shard(config, consensus);
    EXPECT_TRUE(shard.initialize());
    EXPECT_TRUE(shard.start());
}
