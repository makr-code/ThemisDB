/*
 * ThemisDB | File: test_wal_manager.cpp | Version: 0.0.47
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

/**
 * Unit tests for WAL Manager
 * 
 * Tests write-ahead log functionality for replica synchronization
 */

#include <gtest/gtest.h>
#include "sharding/wal_manager.h"
#include "sharding/wal_shipper.h"
#include "sharding/wal_shipping_state.h"
#include "sharding/wal_transport_detail.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace themis::sharding;

class WALManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce =
            std::chrono::high_resolution_clock::now().time_since_epoch().count();
        const auto base = std::filesystem::temp_directory_path();
        bool created = false;
        for (int attempt = 0; attempt < 100 && !created; ++attempt) {
            const auto candidate = base / ("themis_wal_test_" +
                                           std::to_string(nonce) + "_" +
                                           std::to_string(attempt));
            created = std::filesystem::create_directory(candidate);
            if (created) {
                test_dir_ = candidate.string();
            }
        }
        ASSERT_TRUE(created);
        
        // Configure WAL manager
        config_.wal_directory = test_dir_;
        config_.segment_size = 1024;  // Small for testing
        config_.max_segments = 5;
        config_.sync_on_write = true;
    }
    
    void TearDown() override {
        // Cleanup
        if (!test_dir_.empty()) {
            std::filesystem::remove_all(test_dir_);
        }
    }
    
    WALManagerConfig config_;
    std::string test_dir_;
};

// ============================================================================
// LSN Tests
// ============================================================================

TEST_F(WALManagerTest, LSNComparison) {
    LSN lsn1(0, 0);
    LSN lsn2(0, 100);
    LSN lsn3(1, 0);
    
    EXPECT_TRUE(lsn1 < lsn2);
    EXPECT_TRUE(lsn2 < lsn3);
    EXPECT_TRUE(lsn1 < lsn3);
    
    EXPECT_TRUE(lsn1 == lsn1);
    EXPECT_FALSE(lsn1 == lsn2);
}

TEST_F(WALManagerTest, LSNStringConversion) {
    LSN lsn(5, 1024);
    std::string str = lsn.toString();
    EXPECT_EQ(str, "5/1024");
    
    LSN parsed = LSN::fromString(str);
    EXPECT_EQ(parsed.segment, 5);
    EXPECT_EQ(parsed.offset, 1024);
}

// ============================================================================
// WALEntry Tests
// ============================================================================

TEST_F(WALManagerTest, WALEntrySerialization) {
    WALEntry entry;
    entry.lsn = LSN(1, 100);
    entry.type = WALEntryType::INSERT;
    entry.timestamp = 1234567890;
    entry.transaction_id = "tx_123";
    entry.data = {
        {"table", "users"},
        {"id", 42},
        {"name", "Alice"}
    };
    
    auto bytes = entry.serialize();
    EXPECT_GT(bytes.size(), 0);
    
    auto deserialized = WALEntry::deserialize(bytes);
    EXPECT_EQ(deserialized.lsn.segment, entry.lsn.segment);
    EXPECT_EQ(deserialized.lsn.offset, entry.lsn.offset);
    EXPECT_EQ(deserialized.type, entry.type);
    EXPECT_EQ(deserialized.transaction_id, entry.transaction_id);
    EXPECT_EQ(deserialized.data["table"], "users");
    EXPECT_EQ(deserialized.data["id"], 42);
}

// ============================================================================
// WALManager Basic Tests
// ============================================================================

TEST_F(WALManagerTest, InitialState) {
    WALManager wal(config_);
    
    LSN current = wal.getCurrentLSN();
    EXPECT_EQ(current.segment, 1);
    EXPECT_EQ(current.offset, 1);
    
    auto stats = wal.getStatistics();
    EXPECT_EQ(stats.total_entries, 0);
}

TEST_F(WALManagerTest, AppendEntry) {
    WALManager wal(config_);
    
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    entry.data = {{"key", "value"}};
    
    LSN lsn = wal.append(entry);
    EXPECT_EQ(lsn.segment, 1);
    EXPECT_EQ(lsn.offset, 1);
    
    auto stats = wal.getStatistics();
    EXPECT_EQ(stats.total_entries, 1);
}

TEST_F(WALManagerTest, AppendMultipleEntries) {
    WALManager wal(config_);
    
    for (int i = 0; i < 10; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}};
        
        wal.append(entry);
    }
    
    auto stats = wal.getStatistics();
    EXPECT_EQ(stats.total_entries, 10);
}

TEST_F(WALManagerTest, ReadEntry) {
    WALManager wal(config_);
    
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    entry.data = {{"test", "data"}};
    
    LSN lsn = wal.append(entry);
    wal.flush();
    
    auto read_entry = wal.read(lsn);
    ASSERT_TRUE(read_entry.has_value());
    EXPECT_EQ(read_entry->type, WALEntryType::INSERT);
    EXPECT_EQ(read_entry->data["test"], "data");
}

TEST_F(WALManagerTest, ReadRange) {
    WALManager wal(config_);
    
    std::vector<LSN> lsns;
    for (int i = 0; i < 5; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}};
        
        lsns.push_back(wal.append(entry));
    }
    
    wal.flush();
    
    auto entries = wal.readRange(lsns[1], lsns[4]);
    EXPECT_EQ(entries.size(), 3);  // [1, 2, 3]
    EXPECT_EQ(entries[0].data["index"], 1);
    EXPECT_EQ(entries[1].data["index"], 2);
    EXPECT_EQ(entries[2].data["index"], 3);
}

TEST_F(WALManagerTest, ReadAllEntries) {
    WALManager wal(config_);
    
    for (int i = 0; i < 10; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}};
        wal.append(entry);
    }
    
    wal.flush();
    
    LSN start(0, 0);
    auto entries = wal.readRange(start);
    EXPECT_EQ(entries.size(), 10);
}

// ============================================================================
// Segment Rotation Tests
// ============================================================================

TEST_F(WALManagerTest, SegmentRotation) {
    WALManager wal(config_);
    
    // Append entries until segment rotates
    // Each entry is about 50-100 bytes, segment is 1024 bytes
    for (int i = 0; i < 30; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"index", i},
            {"data", std::string(50, 'x')}  // Pad to make entry larger
        };
        wal.append(entry);
    }
    
    auto stats = wal.getStatistics();
    EXPECT_GT(stats.current_lsn.segment, 0);  // Should have rotated
}

// ============================================================================
// Checkpoint Tests
// ============================================================================

TEST_F(WALManagerTest, Checkpoint) {
    WALManager wal(config_);
    
    // Append some entries
    for (int i = 0; i < 5; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}};
        wal.append(entry);
    }
    
    LSN checkpoint_lsn = wal.checkpoint();
    EXPECT_GT(checkpoint_lsn.offset, 0);
    
    // Read checkpoint entry
    auto checkpoint_entry = wal.read(checkpoint_lsn);
    ASSERT_TRUE(checkpoint_entry.has_value());
    EXPECT_EQ(checkpoint_entry->type, WALEntryType::CHECKPOINT);
}

// ============================================================================
// Truncation Tests
// ============================================================================

TEST_F(WALManagerTest, Truncate) {
    WALManager wal(config_);
    
    // Force segment rotation by appending many entries
    for (int i = 0; i < 100; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}, {"pad", std::string(50, 'x')}};
        wal.append(entry);
    }
    
    wal.flush();
    
    auto stats_before = wal.getStatistics();
    EXPECT_GT(stats_before.segments, 1);
    
    const auto before = wal.readCompleteHistory();
    const auto cursor = wal.getCurrentLSN();
    EXPECT_THROW(wal.truncate(LSN(1, 0)), std::runtime_error);
    EXPECT_EQ(wal.getCurrentLSN(), cursor);
    const auto after = wal.readCompleteHistory();
    ASSERT_EQ(after.size(), before.size());
    EXPECT_EQ(after.front().lsn, before.front().lsn);
    EXPECT_EQ(after.back().lsn, before.back().lsn);
}

// ============================================================================
// Persistence Tests
// ============================================================================

TEST_F(WALManagerTest, PersistenceAcrossRestarts) {
    {
        // First instance - write entries
        WALManager wal(config_);
        
        for (int i = 0; i < 10; ++i) {
            WALEntry entry;
            entry.type = WALEntryType::INSERT;
            entry.data = {{"index", i}};
            wal.append(entry);
        }
        
        wal.flush();
        // wal destructor closes files
    }
    
    {
        // Second instance - should load existing WAL
        WALManager wal(config_);
        
        auto stats = wal.getStatistics();
        EXPECT_GT(stats.segments, 0);
        
        // Read entries
        LSN start(0, 0);
        auto entries = wal.readRange(start);
        EXPECT_EQ(entries.size(), 10);
        
        for (size_t i = 0; i < entries.size(); ++i) {
            EXPECT_EQ(entries[i].data["index"], i);
        }
    }
}

// ============================================================================
// Transaction Tests
// ============================================================================

TEST_F(WALManagerTest, DedicatedAppendRejectsRecoveryByteOverflowBeforeIo) {
    WALEntry first;
    first.lsn = LSN(1, 1);
    first.timestamp = 9'999'999'999'999ULL;
    first.type = WALEntryType::INSERT;
    first.data = {
        {"representation", "raw-kv-v1"},
        {"key", "capacity:first"},
        {"value", "bounded"},
    };
    config_.max_recovery_bytes = first.serialize().size();
    {
        WALManager wal(config_);
        EXPECT_EQ(wal.append(first), LSN(1, 1));
        EXPECT_THROW(
            wal.append(first),
            std::runtime_error);
        EXPECT_EQ(wal.readRange(LSN(1, 1)).size(), 1u);
    }

    WALManager reopened(config_);
    const auto recovered = reopened.readRange(LSN(1, 1));
    ASSERT_EQ(recovered.size(), 1u);
    EXPECT_EQ(recovered.front().data, first.data);
}

TEST_F(WALManagerTest, TransactionEntries) {
    WALManager wal(config_);
    
    std::string tx_id = "tx_12345";
    
    // BEGIN
    WALEntry begin_entry;
    begin_entry.type = WALEntryType::BEGIN_TX;
    begin_entry.transaction_id = tx_id;
    begin_entry.data = {{"isolation", "READ_COMMITTED"}};
    wal.append(begin_entry);
    
    // INSERT
    WALEntry insert_entry;
    insert_entry.type = WALEntryType::INSERT;
    insert_entry.transaction_id = tx_id;
    insert_entry.data = {{"table", "users"}, {"id", 1}};
    wal.append(insert_entry);
    
    // COMMIT
    WALEntry commit_entry;
    commit_entry.type = WALEntryType::COMMIT_TX;
    commit_entry.transaction_id = tx_id;
    wal.append(commit_entry);
    
    wal.flush();
    
    LSN start(0, 0);
    auto entries = wal.readRange(start);
    EXPECT_EQ(entries.size(), 3);
    EXPECT_EQ(entries[0].type, WALEntryType::BEGIN_TX);
    EXPECT_EQ(entries[1].type, WALEntryType::INSERT);
    EXPECT_EQ(entries[2].type, WALEntryType::COMMIT_TX);
    
    for (const auto& entry : entries) {
        EXPECT_EQ(entry.transaction_id, tx_id);
    }
}

// ============================================================================
// Edge Cases
// ============================================================================

TEST_F(WALManagerTest, EmptyDirectory) {
    // Should handle empty WAL directory
    WALManager wal(config_);
    
    auto stats = wal.getStatistics();
    EXPECT_EQ(stats.total_entries, 0);
    EXPECT_EQ(stats.current_lsn.segment, 1);
    EXPECT_EQ(stats.current_lsn.offset, 1);
}

TEST_F(WALManagerTest, ShippingWindowReadsEvictedDedicatedPrefixFromDisk) {
    config_.max_in_memory_entries = 1;
    WALManager wal(config_);
    for (int index = 0; index < 3; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", index}};
        wal.append(entry);
    }

    WALShippingWindow window;
    EXPECT_TRUE(wal.readShippingWindow(LSN(0, 1), window));
    ASSERT_EQ(window.entries.size(), 1u);
    EXPECT_EQ(window.entries[0].lsn, LSN(1, 1));
    EXPECT_EQ(window.tail_lsn, LSN(1, 4));
}

TEST_F(WALManagerTest, ShippingWindowAcceptsNonEvictedEmptyWAL) {
    config_.max_in_memory_entries = 0;
    WALManager wal(config_);

    WALShippingWindow window;
    EXPECT_TRUE(wal.readShippingWindow(LSN(0, 0), window));
    EXPECT_TRUE(window.entries.empty());
    EXPECT_EQ(window.tail_lsn, LSN(1, 1));
}

TEST_F(WALManagerTest, ShippingWindowRejectsCompletelyEvictedCache) {
    config_.max_in_memory_entries = 0;
    WALManager wal(config_);
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    wal.append(entry);

    WALShippingWindow window;
    EXPECT_FALSE(wal.readShippingWindow(LSN(0, 0), window));
    EXPECT_TRUE(window.entries.empty());
    EXPECT_EQ(window.tail_lsn, LSN(1, 2));
}

TEST_F(WALManagerTest, ShippingWindowResumesDiskBackedEvictedPrefixes) {
    config_.max_in_memory_entries = 2;
    WALManager wal(config_);
    for (int index = 0; index < 4; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", index}};
        wal.append(entry);
    }

    WALShippingWindow window;
    ASSERT_TRUE(wal.readShippingWindow(LSN(1, 1), window));
    ASSERT_EQ(window.entries.size(), 2u);
    EXPECT_EQ(window.entries[0].lsn, LSN(1, 1));
    EXPECT_EQ(window.entries[1].lsn, LSN(1, 2));
    ASSERT_TRUE(wal.readShippingWindow(LSN(1, 2), window));
    ASSERT_EQ(window.entries.size(), 2u);
    EXPECT_EQ(window.entries[0].lsn, LSN(1, 2));
    EXPECT_EQ(window.entries[1].lsn, LSN(1, 3));
    ASSERT_TRUE(wal.readShippingWindow(LSN(1, 3), window));
    ASSERT_EQ(window.entries.size(), 2u);
    EXPECT_EQ(window.entries[0].lsn, LSN(1, 3));
    EXPECT_EQ(window.entries[1].lsn, LSN(1, 4));
}

TEST_F(WALManagerTest, DiskServingDoesNotSplitEvictedEntityBatch) {
    config_.max_in_memory_entries = 1;
    config_.max_in_memory_bytes = 1;
    WALManager wal(config_);
    for (uint64_t index = 0; index < 2; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"representation", "entity-v1"},
            {"collection", "disk_batch"},
            {"primary_key", "key-" + std::to_string(index)},
            {"entity_version", 1u},
            {"entity", {
                {"primary_key", "key-" + std::to_string(index)},
                {"value", index}
            }},
            {"batch_id", "disk-batch"},
            {"batch_index", index},
            {"batch_size", 2u},
        };
        wal.append(entry);
    }

    WALShippingWindow window;
    ASSERT_TRUE(wal.readShippingWindow(LSN(1, 1), window));
    ASSERT_EQ(window.entries.size(), 2u);
    EXPECT_EQ(window.entries.front().lsn, LSN(1, 1));
    EXPECT_EQ(window.entries.back().lsn, LSN(1, 2));
    EXPECT_EQ(window.entries.back().data.at("batch_id"), "disk-batch");
}

TEST_F(WALManagerTest, DiskServingDoesNotSplitEvictedGraphBatch) {
    config_.max_in_memory_entries = 1;
    config_.max_in_memory_bytes = 1;
    WALManager wal(config_);
    for (uint64_t index = 0; index < 2; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {
            {"representation", "graph-v1"},
            {"graph_id", "default"},
            {"object_type", "edge"},
            {"object_id", "edge-" + std::to_string(index)},
            {"entity", {
                {"id", "edge-" + std::to_string(index)},
                {"_from", "from-" + std::to_string(index)},
                {"_to", "to-" + std::to_string(index)}
            }},
            {"batch_id", "disk-graph-batch"},
            {"batch_index", index},
            {"batch_size", 2u},
        };
        wal.append(entry);
    }

    WALShippingWindow window;
    ASSERT_TRUE(wal.readShippingWindow(LSN(1, 1), window));
    ASSERT_EQ(window.entries.size(), 2u);
    EXPECT_EQ(window.entries.front().lsn, LSN(1, 1));
    EXPECT_EQ(window.entries.back().lsn, LSN(1, 2));
    EXPECT_EQ(
        window.entries.back().data.at("batch_id"),
        "disk-graph-batch");
}

TEST_F(WALManagerTest, CompletelyEvictedDedicatedPrefixCanResumeAfterAck) {
    config_.max_in_memory_entries = 0;
    WALManager wal(config_);
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    wal.append(entry);

    WALShippingWindow window;
    EXPECT_FALSE(wal.readShippingWindow(LSN(1, 1), window));
    EXPECT_TRUE(wal.readShippingWindow(LSN(1, 2), window));
    EXPECT_TRUE(window.entries.empty());
    EXPECT_EQ(window.tail_lsn, LSN(1, 2));
}

TEST_F(WALManagerTest, ShipperUsesDiskSuffixAfterCacheEvictionWithoutConfirming) {
    config_.max_in_memory_entries = 1;
    auto wal = std::make_shared<WALManager>(config_);
    for (int index = 0; index < 3; ++index) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", index}};
        wal->append(entry);
    }

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary";
    shipper_config.ship_interval_ms = 5;
    WALShipper shipper(wal, shipper_config);
    shipper.addReplica("replica", "https://unreachable.invalid");
    std::string readiness_error;
    EXPECT_FALSE(shipper.verifyReplicaReadiness(readiness_error));
    EXPECT_NE(readiness_error.find("mTLS"), std::string::npos);
    shipper.start();

    for (int attempt = 0;
         attempt < 1000 && shipper.getStatistics().failed_ships == 0;
         ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shipper.stop();

    const auto replicas = shipper.getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_FALSE(replicas.front().is_healthy);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(0, 0));
    EXPECT_NE(
        replicas.front().last_error.find("transport request"),
              std::string::npos);
    EXPECT_EQ(shipper.getStatistics().total_entries_shipped, 0u);
    EXPECT_GT(shipper.getStatistics().failed_ships, 0u);
}

TEST_F(WALManagerTest, ShipperAcceptsNonEvictedEmptyWALWithoutAck) {
    config_.max_in_memory_entries = 0;
    auto wal = std::make_shared<WALManager>(config_);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary";
    shipper_config.ship_interval_ms = 5;
    WALShipper shipper(wal, shipper_config);
    shipper.addReplica("replica", "https://unreachable.invalid");
    shipper.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    shipper.stop();

    const auto replicas = shipper.getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_FALSE(replicas.front().is_healthy);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(0, 0));
    EXPECT_TRUE(replicas.front().last_error.empty());
    EXPECT_EQ(shipper.getStatistics().failed_ships, 0u);
    EXPECT_EQ(shipper.getStatistics().total_entries_shipped, 0u);
}

TEST_F(WALManagerTest, ShipperPersistsAndRecoversExactAckCursor) {
    {
        auto wal = std::make_shared<WALManager>(config_);
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        wal->append(entry);
        const auto acknowledged = wal->append(entry);

        themis::sharding::detail::WALShippingStateStore state_store(
            wal->getWalDirectory(), "primary-a", 1);
        ReplicaInfo replica;
        replica.replica_id = "replica-a";
        replica.endpoint = "https://replica.invalid";
        std::string error;
        ASSERT_TRUE(themis::sharding::detail::commitShippingConfirmation(
            state_store, replica, acknowledged, error)) << error;
        EXPECT_EQ(replica.last_confirmed_lsn, acknowledged);

        std::ifstream state_file(state_store.stateFilePath("replica-a"));
        ASSERT_TRUE(state_file.is_open());
        const auto state = nlohmann::json::parse(state_file);
        EXPECT_EQ(state.at("version"), 3);
        EXPECT_EQ(state.at("primary_id"), "primary-a");
        EXPECT_EQ(state.at("source_epoch"), 1u);
        EXPECT_EQ(state.at("replica_id"), "replica-a");
        EXPECT_EQ(state.at("endpoint"), "https://replica.invalid");
        EXPECT_EQ(state.at("lsn").at("segment"), acknowledged.segment);
        EXPECT_EQ(state.at("lsn").at("offset"), acknowledged.offset);
    }

    auto reopened_wal = std::make_shared<WALManager>(config_);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-a";
    WALShipper reopened_shipper(reopened_wal, shipper_config);
    reopened_shipper.addReplica("replica-a", "https://replica.invalid");

    const auto replicas = reopened_shipper.getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_FALSE(replicas.front().is_healthy);
    EXPECT_FALSE(replicas.front().shipping_blocked);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(1, 2));
}

TEST_F(WALManagerTest, MalformedShippingStateRegistersUnhealthyAndHalts) {
    auto wal = std::make_shared<WALManager>(config_);
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    wal->append(entry);

    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-a", 1);
    ASSERT_TRUE(std::filesystem::create_directories(state_store.directory()));
    {
        std::ofstream state_file(state_store.stateFilePath("replica-a"),
                                 std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(state_file.is_open());
        state_file << R"({"version":)";
    }

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-a";
    shipper_config.ship_interval_ms = 5;
    WALShipper shipper(wal, shipper_config);
    shipper.addReplica("replica-a", "https://unreachable.invalid");
    shipper.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    shipper.stop();

    const auto replicas = shipper.getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_FALSE(replicas.front().is_healthy);
    EXPECT_TRUE(replicas.front().shipping_blocked);
    EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(0, 0));
    EXPECT_NE(replicas.front().last_error.find("Cannot recover"),
              std::string::npos);
    EXPECT_EQ(shipper.getStatistics().failed_ships, 0u);
    EXPECT_EQ(shipper.getStatistics().total_entries_shipped, 0u);
}

TEST_F(WALManagerTest, ShippingStateRejectsMismatchedSourceAndReplica) {
    auto wal = std::make_shared<WALManager>(config_);
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    wal->append(entry);

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-a";
    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), shipper_config.primary_id, 1);
    ASSERT_TRUE(std::filesystem::create_directories(state_store.directory()));

    const auto path = state_store.stateFilePath("replica-a");
    for (const auto& mismatch : {
             nlohmann::json{{"version", 3},
                            {"primary_id", "primary-other"},
                            {"source_epoch", 1},
                            {"replica_id", "replica-a"},
                            {"endpoint", "https://replica.invalid"},
                            {"lsn", {{"segment", 1}, {"offset", 1}}}},
             nlohmann::json{{"version", 3},
                            {"primary_id", "primary-a"},
                            {"source_epoch", 1},
                            {"replica_id", "replica-other"},
                            {"endpoint", "https://replica.invalid"},
                            {"lsn", {{"segment", 1}, {"offset", 1}}}},
             nlohmann::json{{"version", 3},
                            {"primary_id", "primary-a"},
                            {"source_epoch", 1},
                            {"replica_id", "replica-a"},
                            {"endpoint", "https://other.invalid"},
                            {"lsn", {{"segment", 1}, {"offset", 1}}}},
             nlohmann::json{{"version", 3},
                            {"primary_id", "primary-a"},
                            {"source_epoch", 2},
                            {"replica_id", "replica-a"},
                            {"endpoint", "https://replica.invalid"},
                            {"lsn", {{"segment", 1}, {"offset", 1}}}}}) {
        {
            std::ofstream state_file(path, std::ios::binary | std::ios::trunc);
            ASSERT_TRUE(state_file.is_open());
            state_file << mismatch.dump();
        }

        WALShipper shipper(wal, shipper_config);
        shipper.addReplica("replica-a", "https://replica.invalid");
        const auto replicas = shipper.getReplicaInfo();
        ASSERT_EQ(replicas.size(), 1u);
        EXPECT_TRUE(replicas.front().shipping_blocked);
        EXPECT_FALSE(replicas.front().is_healthy);
        EXPECT_EQ(replicas.front().last_confirmed_lsn, LSN(0, 0));
        EXPECT_NE(replicas.front().last_error.find("identity"),
                  std::string::npos);
    }
}

TEST_F(WALManagerTest, ShippingConfirmationWriteFailureDoesNotAdvanceCursor) {
    auto wal = std::make_shared<WALManager>(config_);
    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-a", 1);
    {
        std::ofstream blocked_path(
            state_store.directory(), std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(blocked_path.is_open());
        blocked_path << "not a directory";
    }

    ReplicaInfo replica;
    replica.replica_id = "replica-a";
    replica.endpoint = "https://replica.invalid";
    replica.last_confirmed_lsn = LSN(0, 0);
    std::string error;
    EXPECT_FALSE(themis::sharding::detail::commitShippingConfirmation(
        state_store, replica, LSN(1, 1), error));
    EXPECT_EQ(replica.last_confirmed_lsn, LSN(0, 0));
    EXPECT_FALSE(error.empty());
}

TEST_F(WALManagerTest, ShipperRejectsEmptyAndDuplicateReplicaIdentities) {
    auto wal = std::make_shared<WALManager>(config_);

    WALShipperConfig missing_primary;
    EXPECT_THROW(
        WALShipper(wal, missing_primary),
        std::invalid_argument);

    WALShipperConfig valid;
    valid.primary_id = "primary-a";
    WALShipper shipper(wal, valid);
    EXPECT_THROW(
        shipper.addReplica("", "https://replica.invalid"),
        std::invalid_argument);
    EXPECT_THROW(
        shipper.addReplica("replica-empty-endpoint", ""),
        std::invalid_argument);
    shipper.addReplica("replica-a", "https://replica.invalid");
    EXPECT_THROW(
        shipper.addReplica("replica-a", "https://other.invalid"),
        std::invalid_argument);
}

TEST_F(WALManagerTest, ShippingStateKeySeparatesAmbiguousIdentityPairs) {
    auto wal = std::make_shared<WALManager>(config_);
    themis::sharding::detail::WALShippingStateStore first(
        wal->getWalDirectory(), "a", 1);
    themis::sharding::detail::WALShippingStateStore second(
        wal->getWalDirectory(), "a__b", 1);

    EXPECT_NE(first.stateFilePath("b__c"), second.stateFilePath("c"));
}

TEST_F(WALManagerTest, RemovingReplicaDoesNotDeletePersistedShippingState) {
    auto wal = std::make_shared<WALManager>(config_);
    WALEntry entry;
    entry.type = WALEntryType::INSERT;
    const auto acknowledged = wal->append(entry);

    themis::sharding::detail::WALShippingStateStore state_store(
        wal->getWalDirectory(), "primary-a", 1);
    std::string error;
    ASSERT_TRUE(state_store.persist(
        "replica-a", "https://replica.invalid", acknowledged, error)) << error;

    WALShipperConfig config;
    config.primary_id = "primary-a";
    WALShipper shipper(wal, config);
    shipper.addReplica("replica-a", "https://replica.invalid");
    shipper.removeReplica("replica-a");

    EXPECT_TRUE(std::filesystem::exists(
        state_store.stateFilePath("replica-a")));

    shipper.addReplica("replica-a", "https://replacement.invalid");
    const auto replicas = shipper.getReplicaInfo();
    ASSERT_EQ(replicas.size(), 1u);
    EXPECT_TRUE(replicas.front().shipping_blocked);
    EXPECT_FALSE(replicas.front().is_healthy);
    EXPECT_NE(replicas.front().last_error.find("endpoint"), std::string::npos);
}

TEST_F(WALManagerTest, ShipperRejectsSharedWALNetworkTransport) {
    WALManagerSharedConfig shared;
    shared.wal_directory =
        (std::filesystem::path(test_dir_) / "shared-owner").string();
    shared.streams = {{
        "transaction/shipper-gate",
        std::string(kTransactionSharedWALCodec),
        "coordinator-a"}};
    auto owner = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner);

    WALManagerConfig shared_manager_config;
    shared_manager_config.shared_owner = *owner;
    shared_manager_config.shared_stream_id = "transaction/shipper-gate";
    shared_manager_config.shared_codec_id =
        std::string(kTransactionSharedWALCodec);
    shared_manager_config.shared_shard_id = "coordinator-a";
    shared_manager_config.sync_on_write = shared.sync_on_write;
    auto shared_manager = std::make_shared<WALManager>(
        shared_manager_config, WALTypeDomain::TRANSACTION);

    WALShipperConfig shipper_config;
    shipper_config.primary_id = "shared-primary";
    try {
        WALShipper unsupported(shared_manager, shipper_config);
        static_cast<void>(unsupported);
        FAIL() << "shared WAL shipping must be rejected";
    } catch (const std::invalid_argument& error) {
        EXPECT_NE(
            std::string(error.what()).find(
                "shared WAL network transport unsupported"),
            std::string::npos);
    }
}

TEST_F(WALManagerTest, SnapshotTransferFailsClosedWithoutApplyProtocol) {
    auto wal = std::make_shared<WALManager>(config_);
    WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-a";
    WALShipper shipper(wal, shipper_config);
    shipper.addReplica("replica-a", "https://replica.invalid");

    const auto result = shipper.sendSnapshot("replica-a", {});
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.chunks_sent, 0u);
    EXPECT_EQ(result.bytes_sent, 0u);
    EXPECT_NE(
        result.error_message.find("snapshot network transport unsupported"),
        std::string::npos);

    const auto statistics = shipper.getStatistics();
    EXPECT_EQ(statistics.total_snapshot_chunks_sent, 0u);
    EXPECT_EQ(statistics.total_snapshot_bytes_sent, 0u);
}

TEST_F(WALManagerTest, WALTransportRequestSerializesObjectNotJSONString) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.timestamp = 7;
    entry.transaction_id = "txn";
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "replica:key"},
        {"value", "v1"},
    };

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-a", 1,
        WALShipperConfig::CompressionType::None,
        3,
        request, error)) << error;
    ASSERT_TRUE(request.is_object());
    EXPECT_EQ(request["compression"], "none");
    const auto parsed_wire = nlohmann::json::parse(request.dump());
    ASSERT_TRUE(parsed_wire.is_object());
    EXPECT_TRUE(parsed_wire.contains("entries"));
    ASSERT_TRUE(parsed_wire["entries"].is_array());
    EXPECT_EQ(parsed_wire["entries"][0]["lsn"], "1/1");
}

TEST_F(WALManagerTest, WALTransportRequestRoundTripsZstdJsonWire) {
    const nlohmann::json binary =
        nlohmann::json::binary(std::vector<uint8_t>{1, 2, 3, 4});
    const auto reparsed = nlohmann::json::parse(binary.dump());
    EXPECT_FALSE(reparsed.is_binary());
    EXPECT_TRUE(reparsed.is_object());

    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "replica:zstd"},
        {"value", std::string(2048, 'x')},
    };

    nlohmann::json request;
    request = nlohmann::json{{"stale", true}};
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-a", 1,
        WALShipperConfig::CompressionType::Zstd,
        3,
        request, error)) << error;
    EXPECT_EQ(request["compression"], "zstd");
    ASSERT_TRUE(request["entries_compressed"].is_array());

    const auto wire = nlohmann::json::parse(request.dump());
    nlohmann::json decoded;
    ASSERT_TRUE(themis::sharding::detail::decodeTransportEntries(
        wire, 4096, decoded, error)) << error;
    ASSERT_TRUE(decoded.is_array());
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded[0]["lsn"], "1/1");
    EXPECT_EQ(decoded[0]["data"]["value"], entry.data["value"]);
}

TEST_F(WALManagerTest, WALTransportRequestResetsOutputForEmptyBatch) {
    nlohmann::json request{{"stale", true}};
    std::string error;
    EXPECT_FALSE(themis::sharding::detail::buildTransportRequest(
        {}, "primary-a", 1, WALShipperConfig::CompressionType::None,
        3,
        request, error));
    EXPECT_TRUE(request.is_null());
    EXPECT_FALSE(error.empty());
}

TEST_F(WALManagerTest, WALTransportRequestRoundTripsLz4JsonWire) {
    WALEntry entry;
    entry.lsn = LSN(1, 2);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "replica:lz4"},
        {"value", std::string(2048, 'y')},
    };

    nlohmann::json request;
    std::string error;
    const bool built = themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-a", 1,
        WALShipperConfig::CompressionType::LZ4,
        3,
        request, error);
    if (!built) {
        EXPECT_TRUE(request.is_null());
        EXPECT_NE(error.find("not compiled"), std::string::npos);
        return;
    }

    EXPECT_EQ(request["compression"], "lz4");

    nlohmann::json decoded;
    ASSERT_TRUE(themis::sharding::detail::decodeTransportEntries(
        nlohmann::json::parse(request.dump()), 4096, decoded, error)) << error;
    ASSERT_TRUE(decoded.is_array());
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded[0]["lsn"], "1/2");
    EXPECT_EQ(decoded[0]["data"]["value"], entry.data["value"]);
}

TEST_F(WALManagerTest, WALTransportAckRequiresExactAppliedBatch) {
    WALEntry first;
    first.lsn = LSN(1, 1);
    first.type = WALEntryType::INSERT;
    WALEntry second = first;
    second.lsn = LSN(1, 2);
    const std::vector<WALEntry> entries = {first, second};
    std::string error;

    EXPECT_TRUE(themis::sharding::detail::validateTransportAcknowledgement(
        R"({"success":true,"entries_applied":2,"last_applied_lsn":"1/2"})",
        entries, error)) << error;

    for (const std::string_view invalid : {
             R"(null)",
             R"([])",
             R"({"success":1,"entries_applied":2,"last_applied_lsn":"1/2"})",
             R"({"success":false,"entries_applied":2,"last_applied_lsn":"1/2"})",
             R"({"success":true,"entries_applied":1,"last_applied_lsn":"1/1"})",
             R"({"success":true,"entries_applied":3,"last_applied_lsn":"1/2"})",
             R"({"success":true,"entries_applied":2.0,"last_applied_lsn":"1/2"})",
             R"({"success":true,"entries_applied":2,"last_applied_lsn":"1/1"})",
             R"({"success":true,"entries_applied":2})",
             R"({"success":true,"last_applied_lsn":"1/2"})"}) {
        EXPECT_FALSE(themis::sharding::detail::validateTransportAcknowledgement(
            invalid, entries, error))
            << invalid;
        EXPECT_FALSE(error.empty());
    }

    EXPECT_FALSE(themis::sharding::detail::validateTransportAcknowledgement(
        "not-json", entries, error));
}

TEST_F(WALManagerTest, WALTransportRejectsAmbiguousOrOversizedCompressedWire) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "replica:compressed"},
        {"value", std::string(2048, 'x')},
    };

    nlohmann::json request;
    std::string error;
    ASSERT_TRUE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-a", 1,
        WALShipperConfig::CompressionType::Zstd,
        3,
        request, error)) << error;

    auto ambiguous = request;
    ambiguous["entries"] = nlohmann::json::array();
    nlohmann::json decoded;
    EXPECT_FALSE(themis::sharding::detail::decodeTransportEntries(
        ambiguous, 4096, decoded, error));
    EXPECT_TRUE(decoded.is_null());
    EXPECT_NE(error.find("exactly one"), std::string::npos);

    EXPECT_FALSE(themis::sharding::detail::decodeTransportEntries(
        request, 32, decoded, error));
    EXPECT_TRUE(decoded.is_null());
    EXPECT_NE(error.find("size limit"), std::string::npos);

    auto corrupt = request;
    corrupt["entries_compressed"][0] = 256;
    EXPECT_FALSE(themis::sharding::detail::decodeTransportEntries(
        corrupt, 4096, decoded, error));
    EXPECT_NE(error.find("non-byte"), std::string::npos);
}

TEST_F(WALManagerTest, WALTransportRequestRejectsInvalidUtf8WithoutAck) {
    WALEntry entry;
    entry.lsn = LSN(1, 1);
    entry.type = WALEntryType::INSERT;
    entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "replica:invalid-utf8"},
        {"value", std::string(1, static_cast<char>(0xff))},
    };

    nlohmann::json request;
    std::string error;
    EXPECT_FALSE(themis::sharding::detail::buildTransportRequest(
        {entry}, "primary-a", 1,
        WALShipperConfig::CompressionType::None,
        3,
        request, error));
    EXPECT_NE(error.find("serialization failed"), std::string::npos);
    EXPECT_TRUE(request.is_null());

    size_t serialized_size = 99;
    EXPECT_FALSE(themis::sharding::detail::transportEntrySize(
        entry, serialized_size, error));
    EXPECT_EQ(serialized_size, 0u);
    EXPECT_FALSE(error.empty());
}

TEST_F(WALManagerTest, ReadNonExistentEntry) {
    WALManager wal(config_);
    
    LSN lsn(999, 999);
    auto entry = wal.read(lsn);
    EXPECT_FALSE(entry.has_value());
}

TEST_F(WALManagerTest, FlushEmptyBuffer) {
    WALManager wal(config_);
    
    // Should not crash
    wal.flush();
    wal.flush();
}

TEST_F(WALManagerTest, MaxSegmentsDoesNotDiscardUncheckpointedHistory) {
    config_.max_segments = 3;
    WALManager wal(config_);
    
    // Force creation of many segments
    for (int i = 0; i < 200; ++i) {
        WALEntry entry;
        entry.type = WALEntryType::INSERT;
        entry.data = {{"index", i}, {"pad", std::string(100, 'x')}};
        wal.append(entry);
    }
    
    wal.flush();
    
    auto stats = wal.getStatistics();
    EXPECT_GT(stats.segments, config_.max_segments);
    EXPECT_EQ(wal.readCompleteHistory().size(), 200u);
}
