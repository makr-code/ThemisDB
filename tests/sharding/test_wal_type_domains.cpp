/**
 * @file test_wal_type_domains.cpp
 * @brief Filesystem restart tests for typed sharding WAL domains.
 */

#include <gtest/gtest.h>

#include "sharding/metadata_wal.h"
#include "sharding/paxos_consensus.h"
#include "sharding/paxos_snapshot.h"
#include "sharding/paxos_wal.h"
#include "sharding/transaction_wal.h"
#include "sharding/wal_manager.h"
#include "storage/wal_storage.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

using themis::sharding::LSN;
using themis::sharding::WALManager;
using themis::sharding::WALManagerConfig;
using themis::sharding::WALEntry;
using themis::sharding::WALEntryType;
using themis::sharding::WALTypeDomain;

std::string uniqueFixturePath(std::string_view name) {
    const auto nonce =
        std::chrono::high_resolution_clock::now().time_since_epoch().count();
    return (fs::temp_directory_path() /
            ("themis_wal_type_domains_" + std::string(name) + "_" +
             std::to_string(nonce)))
        .string();
}

WALManagerConfig managerConfig(const fs::path& directory) {
    WALManagerConfig config;
    config.wal_directory = directory.string();
    config.segment_size = 1024 * 1024;
    config.sync_on_write = true;
    config.reject_incomplete_tail = true;
    return config;
}

void writeRawEntry(const fs::path& directory, WALEntry entry) {
    fs::create_directories(directory);
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.string();
    storage_config.fsync_on_write = true;
    storage_config.reject_incomplete_tail = true;
    auto storage = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(storage);
    const auto payload = entry.serialize();
    const std::string value(payload.begin(), payload.end());
    ASSERT_TRUE((*storage)->appendPut("wal_entry", value));
    ASSERT_TRUE((*storage)->flush());
    storage->reset();
}

WALEntry rawEntry(uint8_t type) {
    WALEntry entry;
    entry.type = static_cast<WALEntryType>(type);
    entry.lsn = LSN(1, 1);
    entry.timestamp = 1;
    entry.transaction_id = "raw-" + std::to_string(type);
    entry.data = nlohmann::json{{"raw_type", type}};
    return entry;
}

class WALTypeDomainTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = uniqueFixturePath("fixture");
        fs::create_directories(root_);
    }

    void TearDown() override {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    fs::path domainPath(std::string_view name) const {
        return root_ / name;
    }

private:
    fs::path root_;
};

TEST_F(WALTypeDomainTest, CanonicalDefaultRemainsRestrictedToOneThroughEight) {
    const auto directory = domainPath("canonical");
    size_t replayed = 0;
    {
        auto config = managerConfig(directory);
        config.recovery_callback = [&replayed](const WALEntry& entry) {
            EXPECT_LE(static_cast<uint8_t>(entry.type), 8);
            ++replayed;
            return true;
        };
        WALManager manager(config);
        for (uint8_t value = 1; value <= 8; ++value) {
            EXPECT_NO_THROW(manager.append(rawEntry(value)));
        }
        EXPECT_THROW(manager.append(rawEntry(110)), std::runtime_error);
        EXPECT_THROW(manager.append(rawEntry(9)), std::runtime_error);
        EXPECT_EQ(manager.getStatistics().total_entries, 8);
        EXPECT_THROW(manager.append(rawEntry(0)), std::runtime_error);
    }

    replayed = 0;
    auto config = managerConfig(directory);
    config.recovery_callback = [&replayed](const WALEntry&) {
        ++replayed;
        return true;
    };
    WALManager reopened(config);
    EXPECT_EQ(replayed, 8);
    EXPECT_EQ(reopened.readRange(LSN(0, 0)).size(), 8);
}

TEST_F(WALTypeDomainTest, ParticipantDomainSurvivesRealCloseAndReopen) {
    const auto directory = domainPath("participant-domain");
    const std::vector<WALEntryType> expected = {
        WALEntryType::PREPARE_TX,
        WALEntryType::CHECKPOINT,
        WALEntryType::COMMIT_INTENT,
        WALEntryType::COMMIT_TX,
        WALEntryType::ABORT_TX};
    {
        WALManager manager(
            managerConfig(directory), WALTypeDomain::PARTICIPANT_2PC);
        for (const auto type : expected) {
            EXPECT_NO_THROW(manager.append(rawEntry(
                static_cast<uint8_t>(type))));
        }
    }

    std::vector<WALEntryType> replayed;
    auto config = managerConfig(directory);
    config.recovery_callback = [&replayed](const WALEntry& entry) {
        replayed.push_back(entry.type);
        return true;
    };
    WALManager reopened(config, WALTypeDomain::PARTICIPANT_2PC);
    EXPECT_EQ(replayed, expected);
    const auto entries = reopened.readRange(LSN(0, 0));
    ASSERT_EQ(entries.size(), expected.size());
    for (size_t index = 0; index < entries.size(); ++index) {
        EXPECT_EQ(entries[index].type, expected[index]);
    }
}

TEST_F(WALTypeDomainTest, ParticipantDomainRejectsSemanticallyForeignWrites) {
    WALManager manager(
        managerConfig(domainPath("participant-foreign")),
        WALTypeDomain::PARTICIPANT_2PC);
    for (const uint8_t foreign : {1, 2, 3, 4, 110, 120, 130}) {
        EXPECT_THROW(manager.append(rawEntry(foreign)), std::runtime_error);
    }
}

TEST_F(WALTypeDomainTest, ParticipantAndCanonicalRejectEachOthersExclusiveRecords) {
    const auto participant_directory = domainPath("participant-only-intent");
    {
        WALManager participant(
            managerConfig(participant_directory),
            WALTypeDomain::PARTICIPANT_2PC);
        participant.append(rawEntry(
            static_cast<uint8_t>(WALEntryType::COMMIT_INTENT)));
    }
    EXPECT_THROW(
        { (void)WALManager(managerConfig(participant_directory)); },
        std::runtime_error);

    const auto canonical_directory = domainPath("canonical-not-participant");
    {
        WALManager canonical(managerConfig(canonical_directory));
        canonical.append(rawEntry(
            static_cast<uint8_t>(WALEntryType::INSERT)));
    }
    EXPECT_THROW(
        { (void)WALManager(
              managerConfig(canonical_directory),
              WALTypeDomain::PARTICIPANT_2PC); },
        std::runtime_error);
}

TEST_F(WALTypeDomainTest, ParticipantDomainAcceptsOlderValidParticipantHistory) {
    const auto directory = domainPath("participant-legacy-history");
    {
        WALManager historical_canonical(managerConfig(directory));
        historical_canonical.append(rawEntry(
            static_cast<uint8_t>(WALEntryType::PREPARE_TX)));
        historical_canonical.append(rawEntry(
            static_cast<uint8_t>(WALEntryType::CHECKPOINT)));
        historical_canonical.append(rawEntry(
            static_cast<uint8_t>(WALEntryType::COMMIT_TX)));
    }

    size_t callback_count = 0;
    auto config = managerConfig(directory);
    config.recovery_callback = [&callback_count](const WALEntry&) {
        ++callback_count;
        return true;
    };
    WALManager participant(config, WALTypeDomain::PARTICIPANT_2PC);
    EXPECT_EQ(callback_count, 3u);
    const auto entries = participant.readRange(LSN(0, 0));
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].type, WALEntryType::PREPARE_TX);
    EXPECT_EQ(entries[1].type, WALEntryType::CHECKPOINT);
    EXPECT_EQ(entries[2].type, WALEntryType::COMMIT_TX);
}

TEST_F(WALTypeDomainTest, PaxosAllTypesSurviveRealCloseAndReopenWithFields) {
    const auto directory = domainPath("paxos") / "wal";
    themis::sharding::PaxosWALConfig config;
    config.wal_directory = directory.string();
    config.snapshot_directory = (domainPath("paxos") / "snapshots").string();
    config.sync_on_write = true;

    std::vector<themis::sharding::PaxosWALEntryType> expected_types = {
        themis::sharding::PaxosWALEntryType::PREPARE,
        themis::sharding::PaxosWALEntryType::PROMISE,
        themis::sharding::PaxosWALEntryType::ACCEPT,
        themis::sharding::PaxosWALEntryType::ACCEPTED,
        themis::sharding::PaxosWALEntryType::COMMIT,
        themis::sharding::PaxosWALEntryType::SNAPSHOT,
        themis::sharding::PaxosWALEntryType::CONFIG_CHANGE,
    };

    LSN first;
    {
        themis::sharding::PaxosWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (size_t index = 0; index < expected_types.size(); ++index) {
            themis::sharding::PaxosWALEntry entry;
            entry.type = expected_types[index];
            entry.slot = index + 10;
            entry.round = index + 20;
            entry.node_id = "paxos-node-" + std::to_string(index);
            entry.data = nlohmann::json{{"index", index}};
            const LSN lsn = wal.logEntry(entry);
            if (index == 0) {
                first = lsn;
            }
        }
        wal.flush();
    }

    themis::sharding::PaxosWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(first);
    ASSERT_EQ(entries.size(), expected_types.size());
    for (size_t index = 0; index < entries.size(); ++index) {
        EXPECT_EQ(entries[index].type, expected_types[index]);
        EXPECT_EQ(entries[index].slot, index + 10);
        EXPECT_EQ(entries[index].round, index + 20);
        EXPECT_EQ(entries[index].node_id, "paxos-node-" + std::to_string(index));
        EXPECT_EQ(entries[index].data["index"], index);
    }
}

TEST_F(WALTypeDomainTest, PaxosCompactFailsClosedWithoutInstalledSnapshotProtocol) {
    const auto directory = domainPath("paxos-compact") / "wal";
    themis::sharding::PaxosWALConfig config;
    config.wal_directory = directory.string();
    config.snapshot_directory =
        (domainPath("paxos-compact") / "snapshots").string();
    config.segment_size = 512;
    config.sync_on_write = true;

    LSN compacted_lsn;
    {
        themis::sharding::PaxosWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (uint64_t index = 0; index < 20; ++index) {
            compacted_lsn = wal.logPrepare(
                index + 1, index + 2,
                "paxos-node-" + std::to_string(index));
        }
        EXPECT_FALSE(wal.compact(compacted_lsn, "snapshot-node"));
        wal.flush();
    }

    themis::sharding::PaxosWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 20u);
    EXPECT_TRUE(std::none_of(
        entries.begin(), entries.end(), [](const auto& entry) {
            return entry.type ==
                   themis::sharding::PaxosWALEntryType::SNAPSHOT;
        }));
}

TEST_F(WALTypeDomainTest,
       PaxosCompactDoesNotDeleteWalWhenSnapshotFileIsLaterCorrupted) {
    const auto base = domainPath("paxos-snapshot-corruption");
    themis::sharding::PaxosWALConfig config;
    config.wal_directory = (base / "wal").string();
    config.snapshot_directory = (base / "snapshots").string();
    config.segment_size = 128;
    config.sync_on_write = true;

    LSN tail_lsn;
    {
        themis::sharding::PaxosWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        for (uint64_t index = 0; index < 20; ++index) {
            tail_lsn = wal.logAccepted(
                index + 1, index + 1, "node-" + std::to_string(index));
        }

        themis::sharding::PaxosSnapshotManager snapshots(
            config.snapshot_directory);
        const auto snapshot_id = snapshots.createSnapshot(
            "node", tail_lsn, 20, 20, {}, {});
        ASSERT_TRUE(snapshot_id);
        auto loaded = snapshots.loadSnapshot(*snapshot_id);
        ASSERT_TRUE(loaded);
        EXPECT_EQ(loaded->last_applied_lsn, tail_lsn);

        std::ofstream corrupt(
            snapshots.getSnapshotPath(*snapshot_id),
            std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(corrupt.is_open());
        corrupt << "broken";
        corrupt.close();

        EXPECT_FALSE(wal.compact(tail_lsn, "node"));
    }

    themis::sharding::PaxosWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 20u)
        << "WAL deletion must not depend on a standalone snapshot file that "
           "startup cannot later verify as installed";
    for (size_t index = 0; index < entries.size(); ++index) {
        EXPECT_EQ(entries[index].slot, index + 1);
        EXPECT_EQ(entries[index].node_id,
                  "node-" + std::to_string(index));
    }
}

TEST_F(WALTypeDomainTest,
       PaxosCompactRejectsPostSnapshotTailAcrossRotationAndRestart) {
    const auto directory = domainPath("paxos-compact-nontail") / "wal";
    themis::sharding::PaxosWALConfig config;
    config.wal_directory = directory.string();
    config.snapshot_directory =
        (domainPath("paxos-compact-nontail") / "snapshots").string();
    config.segment_size = 128;
    config.sync_on_write = true;

    LSN snapshot_lsn;
    {
        themis::sharding::PaxosWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        snapshot_lsn = wal.logPrepare(1, 1, "snapshot-node");
        for (uint64_t index = 0; index < 30; ++index) {
            wal.logAccepted(index + 2, index + 2,
                            "post-snapshot-" + std::to_string(index));
        }
        wal.flush();

        const auto segment_count = std::distance(
            fs::directory_iterator(directory),
            fs::directory_iterator());
        ASSERT_GT(segment_count, 1)
            << "fixture must cross a physical segment boundary";

        EXPECT_FALSE(wal.compact(snapshot_lsn, "snapshot-node"));
        EXPECT_EQ(
            wal.readEntries(LSN(0, 0)).size(),
            31u)
            << "a rejected compaction must not add a marker or evict entries";
    }

    themis::sharding::PaxosWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(LSN(0, 0));
    ASSERT_EQ(entries.size(), 31u);
    EXPECT_EQ(entries.front().lsn, snapshot_lsn);
    EXPECT_EQ(entries.front().type,
              themis::sharding::PaxosWALEntryType::PREPARE);
    for (size_t index = 1; index < entries.size(); ++index) {
        EXPECT_EQ(entries[index].type,
                  themis::sharding::PaxosWALEntryType::ACCEPTED);
        EXPECT_EQ(entries[index].node_id,
                  "post-snapshot-" + std::to_string(index - 1));
    }
}

TEST_F(WALTypeDomainTest, ManagerRejectsNonTailDestructiveTruncate) {
    const auto directory = domainPath("non-tail-truncate");
    auto config = managerConfig(directory);
    config.segment_size = 128;

    LSN first;
    {
        WALManager manager(config);
        first = manager.append(rawEntry(1));
        for (size_t index = 0; index < 30; ++index) {
            manager.append(rawEntry(1));
        }
        EXPECT_THROW(manager.truncate(first), std::runtime_error);
        EXPECT_EQ(manager.readRange(LSN(0, 0)).size(), 31u);
        EXPECT_THROW(manager.truncate(manager.getCurrentLSN()),
                     std::runtime_error)
            << "even a current-tail cutoff lacks a durable snapshot anchor";
    }

    WALManager reopened(config);
    EXPECT_EQ(reopened.readRange(LSN(0, 0)).size(), 31u);
}

TEST_F(WALTypeDomainTest, ManagerReportsFailedPhysicalTruncate) {
    const auto directory = domainPath("failed-physical-truncate");
    auto config = managerConfig(directory);
    config.sync_on_write = false;
    {
        WALManager manager(config);
        manager.append(rawEntry(1));
        ASSERT_TRUE(manager.flushDurable());
    }

    const auto first_segment =
        directory / themis::WALStorage::segmentName(1);
    config.segment_size = fs::file_size(first_segment);
    ASSERT_TRUE(fs::create_directory(
        directory / themis::WALStorage::segmentName(2)));

    WALManager manager(config);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay());
    EXPECT_THROW(manager.truncate(manager.getCurrentLSN()),
                 std::runtime_error);
    EXPECT_TRUE(manager.hasCompleteRecoveryReplay())
        << "fail-closed truncation must not alter recovery integrity";
    EXPECT_TRUE(manager.flushDurable());
}

TEST_F(WALTypeDomainTest, MetadataAllTypesSurviveRealCloseAndReopenWithFields) {
    const auto base = domainPath("metadata");
    themisdb::sharding::MetadataWALConfig config;
    config.wal_directory = (base / "wal").string();
    config.snapshot_directory = (base / "snapshots").string();
    config.sync_on_write = true;

    LSN first;
    {
        themisdb::sharding::MetadataWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        first = wal.logPut(
            themisdb::sharding::MetadataPartitionKey::SCHEMA,
            "table", nlohmann::json{{"columns", 2}}, 1);
        wal.logUpdate(
            themisdb::sharding::MetadataPartitionKey::SCHEMA,
            "table", nlohmann::json{{"columns", 3}}, 2);
        wal.logDelete(
            themisdb::sharding::MetadataPartitionKey::INDEX,
            "table_idx", 3);
        wal.flush();
    }

    themisdb::sharding::MetadataWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(first);
    ASSERT_EQ(entries.size(), 3);
    EXPECT_EQ(entries[0].type, themisdb::sharding::MetadataWALEntryType::PUT);
    EXPECT_EQ(entries[0].partition,
              themisdb::sharding::MetadataPartitionKey::SCHEMA);
    EXPECT_EQ(entries[0].key, "table");
    EXPECT_EQ(entries[0].value["columns"], 2);
    EXPECT_EQ(entries[1].type, themisdb::sharding::MetadataWALEntryType::UPDATE);
    EXPECT_EQ(entries[1].version, 2);
    EXPECT_EQ(entries[2].type,
              themisdb::sharding::MetadataWALEntryType::DELETE_OP);
    EXPECT_EQ(entries[2].partition,
              themisdb::sharding::MetadataPartitionKey::INDEX);
    EXPECT_EQ(entries[2].value, nullptr);
}

TEST_F(WALTypeDomainTest, TransactionAllTypesSurviveRealCloseAndReopenWithFields) {
    const auto base = domainPath("transaction");
    sharding::TransactionWALConfig config;
    config.wal_directory = (base / "wal").string();
    config.snapshot_directory = (base / "snapshots").string();
    config.sync_on_write = true;

    LSN first;
    {
        sharding::TransactionWAL wal(config);
        ASSERT_TRUE(wal.initialize());
        first = wal.logBegin(
            "txn-1", sharding::TransactionProtocol::SAGA, {"worker-a"});
        wal.logPrepare("txn-1", "worker-a", nlohmann::json{{"operation", "apply"}});
        wal.logPrepared("txn-1", "worker-a", true, "yes");
        wal.logCommit("txn-1", nlohmann::json{{"decision", "commit"}});
        wal.logCommitted("txn-1", "worker-a");
        wal.logAbort("txn-abort", "timeout");
        wal.logAborted("txn-abort", "worker-b");
        wal.logCompensate(
            "txn-1", "refund", nlohmann::json{{"amount", 7}});
    }

    sharding::TransactionWAL reopened(config);
    ASSERT_TRUE(reopened.initialize());
    const auto entries = reopened.readEntries(first);
    ASSERT_EQ(entries.size(), 8);
    EXPECT_EQ(entries[0].type, sharding::TransactionWALEntryType::BEGIN);
    EXPECT_EQ(entries[0].protocol, sharding::TransactionProtocol::SAGA);
    EXPECT_EQ(entries[0].participants, (std::vector<std::string>{"worker-a"}));
    EXPECT_EQ(entries[1].type, sharding::TransactionWALEntryType::PREPARE);
    EXPECT_EQ(entries[1].participant_id, "worker-a");
    EXPECT_EQ(entries[2].type, sharding::TransactionWALEntryType::PREPARED);
    EXPECT_TRUE(entries[2].vote);
    EXPECT_EQ(entries[3].type, sharding::TransactionWALEntryType::COMMIT);
    EXPECT_EQ(entries[4].type, sharding::TransactionWALEntryType::COMMITTED);
    EXPECT_EQ(entries[5].type, sharding::TransactionWALEntryType::ABORT);
    EXPECT_EQ(entries[5].reason, "timeout");
    EXPECT_EQ(entries[6].type, sharding::TransactionWALEntryType::ABORTED);
    EXPECT_EQ(entries[7].type, sharding::TransactionWALEntryType::COMPENSATE);
    EXPECT_EQ(entries[7].data["amount"], 7);
}

TEST_F(WALTypeDomainTest, CustomDomainsRejectForeignUnknownWritesAndCanonicalCheckpoint) {
    struct Case {
        const char* name;
        WALTypeDomain domain;
        uint8_t valid;
        uint8_t foreign;
    };
    const std::vector<Case> cases = {
        {"paxos", WALTypeDomain::PAXOS, 110, 120},
        {"metadata", WALTypeDomain::METADATA, 120, 130},
        {"transaction", WALTypeDomain::TRANSACTION, 130, 110},
    };

    for (const auto& item : cases) {
        SCOPED_TRACE(item.name);
        WALManager manager(
            managerConfig(domainPath(std::string("write-") + item.name)),
            item.domain);
        EXPECT_NO_THROW(manager.append(rawEntry(item.valid)));
        EXPECT_THROW(manager.append(rawEntry(item.foreign)), std::runtime_error);
        EXPECT_THROW(manager.append(rawEntry(109)), std::runtime_error);
        EXPECT_THROW(manager.append(rawEntry(255)), std::runtime_error);
        EXPECT_THROW(manager.append(rawEntry(7)), std::runtime_error);
        EXPECT_THROW(manager.checkpoint(), std::runtime_error);
        EXPECT_EQ(manager.getStatistics().total_entries, 1);
    }
}

TEST_F(WALTypeDomainTest, RestartRejectsForeignAndUnknownBeforeRecoveryCallback) {
    struct ReplayCase {
        const char* name;
        WALTypeDomain domain;
        uint8_t rejected;
    };
    const std::vector<ReplayCase> cases = {
        {"paxos-foreign", WALTypeDomain::PAXOS, 120},
        {"paxos-unknown", WALTypeDomain::PAXOS, 117},
        {"metadata-foreign", WALTypeDomain::METADATA, 130},
        {"metadata-unknown", WALTypeDomain::METADATA, 123},
        {"transaction-foreign", WALTypeDomain::TRANSACTION, 110},
        {"transaction-unknown", WALTypeDomain::TRANSACTION, 138},
        {"canonical-foreign", WALTypeDomain::CANONICAL, 120},
        {"canonical-unknown", WALTypeDomain::CANONICAL, 9},
        {"participant-foreign", WALTypeDomain::PARTICIPANT_2PC, 4},
        {"participant-foreign-domain", WALTypeDomain::PARTICIPANT_2PC, 110},
    };

    for (const auto& item : cases) {
        SCOPED_TRACE(item.name);
        const auto directory = domainPath(item.name);
        writeRawEntry(directory, rawEntry(item.rejected));
        size_t callback_count = 0;
        auto config = managerConfig(directory);
        config.recovery_callback = [&callback_count](const WALEntry&) {
            ++callback_count;
            return true;
        };
        EXPECT_THROW(
            { (void)WALManager(config, item.domain); },
            std::runtime_error);
        EXPECT_EQ(callback_count, 0);
    }
}

TEST_F(WALTypeDomainTest, DomainFacadesFailClosedOnForeignRestart) {
    {
        const auto base = domainPath("facade-paxos");
        writeRawEntry(base / "wal", rawEntry(120));
        themis::sharding::PaxosWALConfig config;
        config.wal_directory = (base / "wal").string();
        config.snapshot_directory = (base / "snapshots").string();
        themis::sharding::PaxosWAL wal(config);
        EXPECT_FALSE(wal.initialize());
    }
    {
        const auto base = domainPath("facade-metadata");
        writeRawEntry(base / "wal", rawEntry(130));
        themisdb::sharding::MetadataWALConfig config;
        config.wal_directory = (base / "wal").string();
        config.snapshot_directory = (base / "snapshots").string();
        themisdb::sharding::MetadataWAL wal(config);
        EXPECT_FALSE(wal.initialize());
    }
    {
        const auto base = domainPath("facade-transaction");
        writeRawEntry(base / "wal", rawEntry(110));
        sharding::TransactionWALConfig config;
        config.wal_directory = (base / "wal").string();
        config.snapshot_directory = (base / "snapshots").string();
        sharding::TransactionWAL wal(config);
        EXPECT_FALSE(wal.initialize());
    }
}

TEST(WALTypeDomainSerialization, LegacyAndExplicitDeserializeStayDistinct) {
    const auto canonical = rawEntry(8).serialize();
    EXPECT_NO_THROW(WALEntry::deserialize(canonical));

    const auto paxos = rawEntry(110).serialize();
    EXPECT_THROW(WALEntry::deserialize(paxos), std::runtime_error);
    EXPECT_NO_THROW(
        WALEntry::deserialize(paxos, WALTypeDomain::PAXOS));
    EXPECT_THROW(
        WALEntry::deserialize(paxos, WALTypeDomain::METADATA),
        std::runtime_error);
    EXPECT_THROW(
        WALEntry::deserialize(
            canonical, static_cast<WALTypeDomain>(255)),
        std::invalid_argument);
    const auto intent = rawEntry(9).serialize();
    EXPECT_THROW(WALEntry::deserialize(intent), std::runtime_error);
    EXPECT_NO_THROW(WALEntry::deserialize(
        intent, WALTypeDomain::PARTICIPANT_2PC));
}

} // namespace
