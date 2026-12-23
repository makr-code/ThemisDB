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
#include "sharding/distributed_transaction.h"
#include "sharding/wal_manager.h"
#include "storage/wal_storage.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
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
using themis::sharding::WALManagerSharedConfig;
using themis::sharding::WALManagerSharedOwner;
using themis::sharding::WALCapacityReservation;
using themis::sharding::kRaftSharedWALCodec;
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

void appendLittleEndian16(std::string& output, uint16_t value) {
    output.push_back(static_cast<char>(value & 0xff));
    output.push_back(static_cast<char>((value >> 8) & 0xff));
}

void appendLittleEndian32(std::string& output, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        output.push_back(
            static_cast<char>((value >> shift) & 0xff));
    }
}

std::string encodeSharedEnvelope(
    std::string_view stream_id,
    std::string_view codec_id,
    std::string_view shard_id,
    const std::vector<uint8_t>& payload) {
    std::string encoded;
    appendLittleEndian32(encoded, 0x454c5754);
    appendLittleEndian16(encoded, 2);
    appendLittleEndian16(encoded, 0);
    appendLittleEndian32(
        encoded, static_cast<uint32_t>(stream_id.size()));
    appendLittleEndian32(
        encoded, static_cast<uint32_t>(codec_id.size()));
    appendLittleEndian32(
        encoded, static_cast<uint32_t>(shard_id.size()));
    appendLittleEndian32(
        encoded, static_cast<uint32_t>(payload.size()));
    encoded.append(stream_id);
    encoded.append(codec_id);
    encoded.append(shard_id);
    encoded.append(payload.begin(), payload.end());
    return encoded;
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

TEST_F(WALTypeDomainTest,
       DedicatedCursorTracksNextAppendAcrossEmptyAndPopulatedReopens) {
    const auto directory = domainPath("dedicated-next-lsn");
    const auto config = managerConfig(directory);

    {
        WALManager fresh(config);
        EXPECT_EQ(fresh.getCurrentLSN(), LSN(1, 1));
        EXPECT_TRUE(fresh.readRange(LSN(0, 0)).empty());
    }
    {
        WALManager empty_reopened(config);
        EXPECT_EQ(empty_reopened.getCurrentLSN(), LSN(1, 1));
    }

    {
        WALManager populated(config);
        EXPECT_EQ(populated.append(rawEntry(static_cast<uint8_t>(
                      WALEntryType::INSERT))),
                  LSN(1, 1));
        EXPECT_EQ(populated.getCurrentLSN(), LSN(1, 2));
        EXPECT_EQ(populated.readRange(LSN(1, 1),
                                      populated.getCurrentLSN()).size(),
                  1u);
    }

    for (int reopen = 0; reopen < 2; ++reopen) {
        WALManager recovered(config);
        EXPECT_EQ(recovered.getCurrentLSN(), LSN(1, 2));
        const auto entries =
            recovered.readRange(LSN(1, 1), recovered.getCurrentLSN());
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries.front().lsn, LSN(1, 1));
    }
}

TEST_F(WALTypeDomainTest,
       SharedCursorTracksPhysicalNextAppendAcrossRepeatedReopens) {
    const auto directory = domainPath("shared-next-lsn");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {{
        "transaction/a",
        std::string(themis::sharding::kTransactionSharedWALCodec),
        "coordinator-a"}};

    const auto configure = [&shared](const std::shared_ptr<WALManagerSharedOwner>& owner) {
        WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "transaction/a";
        config.shared_codec_id =
            std::string(themis::sharding::kTransactionSharedWALCodec);
        config.shared_shard_id = "coordinator-a";
        config.sync_on_write = shared.sync_on_write;
        config.reject_incomplete_tail = true;
        return config;
    };

    {
        auto opened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(opened);
        {
            WALManager manager(
                configure(*opened), WALTypeDomain::TRANSACTION);
            EXPECT_EQ((*opened)->lastSequence(), 1u);
            EXPECT_EQ(manager.getCurrentLSN(), LSN(1, 2));
            EXPECT_TRUE(manager.readRange(LSN(0, 0)).empty());
        }
    }
    {
        auto reopened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(reopened);
        WALManager manager(
            configure(*reopened), WALTypeDomain::TRANSACTION);
        EXPECT_EQ((*reopened)->lastSequence(), 1u);
        EXPECT_EQ(manager.getCurrentLSN(), LSN(1, 2));
    }

    {
        auto reopened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(reopened);
        WALManager manager(
            configure(*reopened), WALTypeDomain::TRANSACTION);
        WALEntry entry;
        entry.type = static_cast<WALEntryType>(130);
        entry.data = {{"transaction_id", "txn-current"},
                      {"protocol", 2}};
        const auto appended = manager.append(entry);
        EXPECT_EQ(appended, LSN(1, 2));
        EXPECT_EQ((*reopened)->lastSequence(), 2u);
        EXPECT_EQ(manager.getCurrentLSN(), LSN(1, 3));
    }

    for (int reopen = 0; reopen < 2; ++reopen) {
        auto reopened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(reopened);
        WALManager manager(
            configure(*reopened), WALTypeDomain::TRANSACTION);
        EXPECT_EQ((*reopened)->lastSequence(), 2u);
        EXPECT_EQ(manager.getCurrentLSN(), LSN(1, 3));
        const auto entries =
            manager.readRange(LSN(0, 0), manager.getCurrentLSN());
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries.front().lsn, LSN(1, 2));
    }
}

TEST_F(WALTypeDomainTest,
       SharedShippingWindowProvesLogicalStreamAndRejectsEviction) {
    const auto directory = domainPath("shared-shipping-window");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"transaction/a",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-a"},
        {"transaction/b",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-b"}};

    auto opened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(opened);
    auto owner = std::move(*opened);

    WALManagerConfig first_config;
    first_config.shared_owner = owner;
    first_config.shared_stream_id = "transaction/a";
    first_config.shared_codec_id =
        std::string(themis::sharding::kTransactionSharedWALCodec);
    first_config.shared_shard_id = "coordinator-a";
    first_config.max_in_memory_entries = 2;
    first_config.sync_on_write = shared.sync_on_write;
    WALManager first(first_config, WALTypeDomain::TRANSACTION);

    WALManagerConfig second_config = first_config;
    second_config.shared_stream_id = "transaction/b";
    second_config.shared_shard_id = "coordinator-b";
    WALManager second(second_config, WALTypeDomain::TRANSACTION);

    WALEntry first_entry;
    first_entry.type = static_cast<WALEntryType>(130);
    first_entry.data = {{"transaction_id", "a-1"}, {"protocol", 2}};
    EXPECT_EQ(first.append(first_entry), LSN(1, 2));

    WALEntry other_entry = first_entry;
    other_entry.data["transaction_id"] = "b-1";
    EXPECT_EQ(second.append(other_entry), LSN(1, 3));

    first_entry.data["transaction_id"] = "a-2";
    EXPECT_EQ(first.append(first_entry), LSN(1, 4));

    themis::sharding::WALShippingWindow complete;
    ASSERT_TRUE(first.readShippingWindow(LSN(0, 0), complete));
    ASSERT_EQ(complete.entries.size(), 2u);
    EXPECT_EQ(complete.entries[0].lsn, LSN(1, 2));
    EXPECT_EQ(complete.entries[1].lsn, LSN(1, 4));
    EXPECT_EQ(complete.tail_lsn, LSN(1, 5));

    first_entry.data["transaction_id"] = "a-3";
    EXPECT_EQ(first.append(first_entry), LSN(1, 5));
    themis::sharding::WALShippingWindow incomplete;
    EXPECT_FALSE(first.readShippingWindow(LSN(1, 2), incomplete));
    EXPECT_TRUE(incomplete.entries.empty());
    EXPECT_EQ(incomplete.tail_lsn, LSN(1, 6));
    ASSERT_TRUE(first.readShippingWindow(LSN(1, 3), incomplete));
    ASSERT_EQ(incomplete.entries.size(), 2u);
    EXPECT_EQ(incomplete.entries[0].lsn, LSN(1, 4));
    EXPECT_EQ(incomplete.entries[1].lsn, LSN(1, 5));
    EXPECT_EQ(incomplete.tail_lsn, LSN(1, 6));
}

TEST_F(WALTypeDomainTest,
       SharedShippingWindowSurvivesOtherStreamAppendsAcrossReopen) {
    const auto directory = domainPath("shared-shipping-reopen-suffix");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"transaction/a",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-a"},
        {"transaction/b",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-b"}};

    const auto configure = [&shared](
        const std::shared_ptr<WALManagerSharedOwner>& owner,
        const std::string& stream,
        const std::string& shard) {
        WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = stream;
        config.shared_codec_id =
            std::string(themis::sharding::kTransactionSharedWALCodec);
        config.shared_shard_id = shard;
        config.sync_on_write = shared.sync_on_write;
        config.max_in_memory_entries = 1;
        return config;
    };

    auto first_open = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(first_open);
    {
        auto owner = std::move(*first_open);
        WALManager first(
            configure(owner, "transaction/a", "coordinator-a"),
            WALTypeDomain::TRANSACTION);
        WALManager second(
            configure(owner, "transaction/b", "coordinator-b"),
            WALTypeDomain::TRANSACTION);

        WALEntry entry;
        entry.type = static_cast<WALEntryType>(130);
        entry.data = {{"transaction_id", "a-1"}, {"protocol", 2}};
        EXPECT_EQ(first.append(entry), LSN(1, 2));
        entry.data["transaction_id"] = "b-1";
        EXPECT_EQ(second.append(entry), LSN(1, 3));
        entry.data["transaction_id"] = "a-2";
        EXPECT_EQ(first.append(entry), LSN(1, 4));

        themis::sharding::WALShippingWindow window;
        EXPECT_FALSE(first.readShippingWindow(LSN(1, 2), window));
        ASSERT_TRUE(first.readShippingWindow(LSN(1, 3), window));
        ASSERT_EQ(window.entries.size(), 1u);
        EXPECT_EQ(window.entries.front().lsn, LSN(1, 4));
    }

    auto reopened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened);
    WALManager recovered(
        configure(*reopened, "transaction/a", "coordinator-a"),
        WALTypeDomain::TRANSACTION);
    themis::sharding::WALShippingWindow window;
    EXPECT_FALSE(recovered.readShippingWindow(LSN(1, 2), window));
    EXPECT_TRUE(window.entries.empty());
    ASSERT_TRUE(recovered.readShippingWindow(LSN(1, 3), window));
    ASSERT_EQ(window.entries.size(), 1u);
    EXPECT_EQ(window.entries.front().lsn, LSN(1, 4));
}

TEST_F(WALTypeDomainTest,
       SharedShippingWindowFailsClosedAtTailAfterOwnerPublicationPoison) {
    const auto directory = domainPath("shared-shipping-poisoned-tail");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {{
        "transaction/a",
        std::string(themis::sharding::kTransactionSharedWALCodec),
        "coordinator-a"}};
    auto opened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(opened);
    auto owner = std::move(*opened);

    WALManagerConfig config;
    config.shared_owner = owner;
    config.shared_stream_id = "transaction/a";
    config.shared_codec_id =
        std::string(themis::sharding::kTransactionSharedWALCodec);
    config.shared_shard_id = "coordinator-a";
    config.sync_on_write = shared.sync_on_write;
    WALManager manager(config, WALTypeDomain::TRANSACTION);

#if defined(_WIN32)
    ASSERT_EQ(_putenv_s(
                  "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE",
                  "1"),
              0);
#else
    ASSERT_EQ(setenv(
                  "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE",
                  "1", 1),
              0);
#endif
    WALEntry entry;
    entry.type = static_cast<WALEntryType>(130);
    entry.data = {{"transaction_id", "txn-poison"}, {"protocol", 2}};
    EXPECT_THROW(manager.append(entry), std::runtime_error);

    themis::sharding::WALShippingWindow window;
    const auto tail = manager.getCurrentLSN();
    EXPECT_FALSE(manager.readShippingWindow(tail, window));
    EXPECT_TRUE(window.entries.empty());
    EXPECT_EQ(window.tail_lsn, tail);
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
    for (const uint8_t foreign : {uint8_t{1}, uint8_t{2}, uint8_t{3},
                                  uint8_t{4}, uint8_t{110}, uint8_t{120},
                                  uint8_t{130}}) {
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

TEST_F(WALTypeDomainTest,
       SharedTransactionStreamsPreserveTypesIdentityAndPhysicalSequenceGaps) {
    const auto directory = domainPath("shared-transaction");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"transaction/a",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-a"},
        {"transaction/b",
         std::string(themis::sharding::kTransactionSharedWALCodec),
         "coordinator-b"}};

    sharding::TransactionWALConfig first_config;
    first_config.snapshot_directory =
        (directory / "snapshots-a").string();
    first_config.shared_wal_stream_id = "transaction/a";
    first_config.shared_wal_shard_id = "coordinator-a";
    sharding::TransactionWALConfig second_config;
    second_config.snapshot_directory =
        (directory / "snapshots-b").string();
    second_config.shared_wal_stream_id = "transaction/b";
    second_config.shared_wal_shard_id = "coordinator-b";

    LSN first_lsn;
    {
        auto opened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(opened);
        auto owner = std::move(*opened);
        first_config.shared_wal_owner = owner;
        second_config.shared_wal_owner = owner;
        {
            sharding::TransactionWAL first(first_config);
            sharding::TransactionWAL second(second_config);
            ASSERT_TRUE(first.initialize());
            ASSERT_TRUE(second.initialize());
            EXPECT_TRUE(first.initialize());
            first_lsn = first.logBegin(
                "txn-a", sharding::TransactionProtocol::SAGA, {"worker-a"});
            const auto other_stream_lsn = second.logBegin(
                "txn-b", sharding::TransactionProtocol::SAGA, {"worker-b"});
            EXPECT_EQ(other_stream_lsn.offset, first_lsn.offset + 1);
            first.logPrepare(
                "txn-a", "worker-a", nlohmann::json{{"operation", "apply"}});
            first.logPrepared("txn-a", "worker-a", true, "yes");
            first.logCommit("txn-a", nlohmann::json{{"decision", "commit"}});
            first.logCommitted("txn-a", "worker-a");
            first.logAbort("txn-abort", "timeout");
            first.logAborted("txn-abort", "worker-b");
            first.logCompensate(
                "txn-a", "refund", nlohmann::json{{"amount", 7}});
            EXPECT_EQ(owner->lastSequence(), 10u);
        }
        first_config.shared_wal_owner.reset();
        second_config.shared_wal_owner.reset();
        owner.reset();
    }

    auto reopened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened);
    auto reopened_owner = std::move(*reopened);
    first_config.shared_wal_owner = reopened_owner;
    {
        sharding::TransactionWAL recovered(first_config);
        ASSERT_TRUE(recovered.initialize());
        const auto entries = recovered.readEntries(first_lsn);
        ASSERT_EQ(entries.size(), 8);
        EXPECT_EQ(entries[0].type, sharding::TransactionWALEntryType::BEGIN);
        EXPECT_EQ(entries[0].protocol, sharding::TransactionProtocol::SAGA);
        EXPECT_EQ(entries[1].type, sharding::TransactionWALEntryType::PREPARE);
        EXPECT_EQ(entries[2].type, sharding::TransactionWALEntryType::PREPARED);
        EXPECT_TRUE(entries[2].vote);
        EXPECT_EQ(entries[3].type, sharding::TransactionWALEntryType::COMMIT);
        EXPECT_EQ(entries[4].type, sharding::TransactionWALEntryType::COMMITTED);
        EXPECT_EQ(entries[5].type, sharding::TransactionWALEntryType::ABORT);
        EXPECT_EQ(entries[6].type, sharding::TransactionWALEntryType::ABORTED);
        EXPECT_EQ(entries[7].type, sharding::TransactionWALEntryType::COMPENSATE);
        EXPECT_GT(entries[1].lsn.offset, entries[0].lsn.offset + 1);
        EXPECT_EQ(entries[7].data["amount"], 7);
    }
    first_config.shared_wal_owner.reset();
    reopened_owner.reset();
}

TEST_F(WALTypeDomainTest,
       SharedTransactionReadThrowsAfterOwnerPublicationPoison) {
    const auto directory = domainPath("shared-transaction-poison-read");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {{
        "transaction/a",
        std::string(themis::sharding::kTransactionSharedWALCodec),
        "coordinator-a"}};

    auto opened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(opened);
    auto owner = std::move(*opened);

    sharding::TransactionWALConfig config;
    config.snapshot_directory =
        (directory / "snapshots").string();
    config.shared_wal_owner = owner;
    config.shared_wal_stream_id = "transaction/a";
    config.shared_wal_shard_id = "coordinator-a";
    sharding::TransactionWAL wal(config);
    ASSERT_TRUE(wal.initialize());
    #if defined(_WIN32)
    ASSERT_EQ(_putenv_s(
                  "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE",
                  "1"),
              0);
    #else
    ASSERT_EQ(setenv(
                  "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE",
                  "1", 1),
              0);
    #endif
    EXPECT_THROW(
        (void)wal.logBegin(
            "txn-poison", sharding::TransactionProtocol::SAGA, {"worker-a"}),
        std::runtime_error);

    EXPECT_THROW(
        (void)wal.readEntries(LSN(0, 0)),
        std::runtime_error);
}

TEST_F(WALTypeDomainTest,
       SharedTransactionWALRejectsIncompleteAndMismatchedBindings) {
    const auto directory = domainPath("shared-transaction-binding");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {{
        "transaction/a",
        std::string(themis::sharding::kTransactionSharedWALCodec),
        "coordinator-a"}};
    auto opened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(opened);

    sharding::TransactionWALConfig config;
    config.snapshot_directory = (directory / "snapshots").string();
    config.shared_wal_owner = *opened;
    config.shared_wal_stream_id = "transaction/a";
    sharding::TransactionWAL missing_shard(config);
    EXPECT_FALSE(missing_shard.initialize());

    config.shared_wal_shard_id = "wrong-coordinator";
    sharding::TransactionWAL wrong_shard(config);
    EXPECT_FALSE(wrong_shard.initialize());

    config.shared_wal_shard_id = "coordinator-a";
    config.wal_directory = (directory / "second-wal").string();
    sharding::TransactionWAL conflicting_directory(config);
    EXPECT_FALSE(conflicting_directory.initialize());
    EXPECT_FALSE(fs::exists(config.wal_directory));
}

TEST_F(WALTypeDomainTest,
       SharedTransactionCodecRejectsMalformedAppendAndStrictReopen) {
    const auto directory = domainPath("shared-malformed-transaction");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {{
        "transaction/a",
        std::string(themis::sharding::kTransactionSharedWALCodec),
        "coordinator-a"}};
    {
        auto opened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(opened);
        auto owner = std::move(*opened);
        WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "transaction/a";
        config.shared_codec_id =
            std::string(themis::sharding::kTransactionSharedWALCodec);
        config.shared_shard_id = "coordinator-a";
        WALManager manager(config, WALTypeDomain::TRANSACTION);

        WALEntry malformed;
        malformed.type = static_cast<WALEntryType>(130);
        malformed.data = {{"transaction_id", "bad"}, {"protocol", 99}};
        EXPECT_THROW(manager.append(malformed), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 1u);

        WALEntry valid;
        valid.type = static_cast<WALEntryType>(130);
        valid.data = {{"transaction_id", "good"}, {"protocol", 2}};
        EXPECT_EQ(manager.append(valid), LSN(1, 2));
    }

    const auto invalid_directory =
        domainPath("shared-malformed-transaction-reopen");
    shared.wal_directory = invalid_directory.string();
    {
        auto opened = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(opened);
    }
    WALEntry malformed;
    malformed.type = static_cast<WALEntryType>(130);
    malformed.lsn = LSN(1, 2);
    malformed.timestamp = 1;
    malformed.data = {{"transaction_id", "bad"}, {"protocol", 99}};
    const auto envelope = encodeSharedEnvelope(
        "transaction/a",
        themis::sharding::kTransactionSharedWALCodec,
        "coordinator-a",
        malformed.serialize());

    themis::WALStorage::Config raw_config;
    raw_config.dir = invalid_directory.string();
    raw_config.fsync_on_write = true;
    raw_config.reject_incomplete_tail = true;
    raw_config.max_value_bytes = 1024 * 1024;
    raw_config.max_key_bytes = 4096;
    auto raw = themis::WALStorage::open(raw_config);
    ASSERT_TRUE(raw);
    const auto sequence = (*raw)->appendPut(
        "themis.shared_wal.entry.v2", envelope);
    ASSERT_TRUE(sequence);
    EXPECT_EQ(*sequence, 2u);
    ASSERT_TRUE((*raw)->flush());
    raw->reset();

    EXPECT_FALSE(WALManagerSharedOwner::open(shared));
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

TEST_F(WALTypeDomainTest,
       MetadataFacadeValidatesMalformedPayloadWithoutCallerCallback) {
    const auto base = domainPath("facade-metadata-malformed-payload");
    WALEntry malformed;
    malformed.type = static_cast<WALEntryType>(120);
    malformed.lsn = LSN(1, 1);
    malformed.timestamp = 1;
    malformed.data = {
        {"partition", 0}, {"key", "missing-version"}, {"value", 1}};
    writeRawEntry(base / "wal", malformed);

    themisdb::sharding::MetadataWALConfig config;
    config.wal_directory = (base / "wal").string();
    config.snapshot_directory = (base / "snapshots").string();
    themisdb::sharding::MetadataWAL wal(config);
    EXPECT_FALSE(wal.initialize());
}

TEST_F(WALTypeDomainTest,
       SharedOwnerReopensInterleavedParticipantAndMetadataStreams) {
    const auto directory = domainPath("shared-mixed");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"participant/a",
         std::string(themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"},
        {"coordinator/a",
         std::string(themis::sharding::kCoordinator2PCSharedWALCodec),
         "coordinator-a"}};

    {
        auto owner_result = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);

        WALManagerConfig participant_config;
        participant_config.shared_owner = owner;
        participant_config.shared_stream_id = "participant/a";
        participant_config.shared_codec_id =
            std::string(
                themis::sharding::kParticipant2PCSharedWALCodec);
        participant_config.shared_shard_id = "replica-a";
        WALManager participant(
            participant_config, WALTypeDomain::PARTICIPANT_2PC);

        WALManagerConfig metadata_config;
        metadata_config.shared_owner = owner;
        metadata_config.shared_stream_id = "metadata/a";
        metadata_config.shared_codec_id =
            std::string(themis::sharding::kMetadataSharedWALCodec);
        metadata_config.shared_shard_id = "metadata-shard-a";
        WALManager metadata(
            metadata_config, WALTypeDomain::METADATA);

        WALManagerConfig coordinator_config;
        coordinator_config.shared_owner = owner;
        coordinator_config.shared_stream_id = "coordinator/a";
        coordinator_config.shared_codec_id =
            std::string(themis::sharding::kCoordinator2PCSharedWALCodec);
        coordinator_config.shared_shard_id = "coordinator-a";
        WALManager coordinator(
            coordinator_config, WALTypeDomain::COORDINATOR_2PC);

        WALEntry foreign_participant;
        foreign_participant.type = WALEntryType::COMMIT_TX;
        foreign_participant.data = nlohmann::json::object();
        EXPECT_THROW(
            metadata.append(foreign_participant), std::runtime_error);

        WALEntry participant_entry;
        participant_entry.type = WALEntryType::COMMIT_TX;
        participant_entry.transaction_id = "participant-1";
        participant_entry.data = nlohmann::json::object();
        EXPECT_EQ(participant.append(participant_entry), LSN(1, 2));

        WALEntry metadata_entry;
        metadata_entry.type = static_cast<WALEntryType>(120);
        metadata_entry.data = {
            {"partition", 0}, {"key", "catalog"}, {"value", 7},
            {"version", 1}};
        EXPECT_EQ(metadata.append(metadata_entry), LSN(1, 3));
        EXPECT_THROW(
            participant.append(metadata_entry), std::runtime_error);

        WALEntry coordinator_entry;
        coordinator_entry.type = WALEntryType::BEGIN_TX;
        coordinator_entry.transaction_id = "coordinator-1";
        coordinator_entry.data = {
            {"transaction_id", "coordinator-1"},
            {"coordinator_id", "coordinator-a"},
            {"shards", nlohmann::json::array({"replica-a"})}};
        EXPECT_EQ(coordinator.append(coordinator_entry), LSN(1, 4));
        EXPECT_THROW(
            participant.append(coordinator_entry), std::runtime_error);

        participant_entry.transaction_id = "participant-2";
        EXPECT_EQ(participant.append(participant_entry), LSN(1, 5));
    }

    auto reopened_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    EXPECT_EQ(reopened->lastSequence(), 5u);

    WALManagerConfig participant_config;
    participant_config.shared_owner = reopened;
    participant_config.shared_stream_id = "participant/a";
    participant_config.shared_codec_id =
        std::string(themis::sharding::kParticipant2PCSharedWALCodec);
    participant_config.shared_shard_id = "replica-a";
    WALManager participant(
        participant_config, WALTypeDomain::PARTICIPANT_2PC);

    WALManagerConfig metadata_config;
    metadata_config.shared_owner = reopened;
    metadata_config.shared_stream_id = "metadata/a";
    metadata_config.shared_codec_id =
        std::string(themis::sharding::kMetadataSharedWALCodec);
    metadata_config.shared_shard_id = "metadata-shard-a";
    WALManager metadata(metadata_config, WALTypeDomain::METADATA);

    WALManagerConfig coordinator_config;
    coordinator_config.shared_owner = reopened;
    coordinator_config.shared_stream_id = "coordinator/a";
    coordinator_config.shared_codec_id =
        std::string(themis::sharding::kCoordinator2PCSharedWALCodec);
    coordinator_config.shared_shard_id = "coordinator-a";
    WALManager coordinator(
        coordinator_config, WALTypeDomain::COORDINATOR_2PC);

    EXPECT_EQ(participant.read(LSN(1, 2))->transaction_id, "participant-1");
    EXPECT_FALSE(participant.read(LSN(1, 3)).has_value());
    EXPECT_FALSE(participant.read(LSN(1, 4)).has_value());
    EXPECT_EQ(participant.read(LSN(1, 5))->transaction_id, "participant-2");
    EXPECT_FALSE(metadata.read(LSN(1, 2)).has_value());
    ASSERT_TRUE(metadata.read(LSN(1, 3)).has_value());
    EXPECT_EQ(metadata.read(LSN(1, 3))->data.at("key"), "catalog");
    EXPECT_FALSE(
        metadata.read(LSN(1, 3))->data.contains("shard_id"));
    EXPECT_EQ(
        metadata.readCompleteHistory().front().lsn, LSN(1, 3));
    EXPECT_FALSE(coordinator.read(LSN(1, 3)).has_value());
    ASSERT_TRUE(coordinator.read(LSN(1, 4)).has_value());
    EXPECT_EQ(
        coordinator.read(LSN(1, 4))->data.at("coordinator_id"),
        "coordinator-a");
    EXPECT_FALSE(coordinator.read(LSN(1, 5)).has_value());
}

TEST_F(WALTypeDomainTest, SharedOwnerRejectsMalformedRaftRecordsAndReopens) {
    const auto directory = domainPath("shared-raft");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"raft/a",
         std::string(kRaftSharedWALCodec),
         "raft-group-a"}};

    {
        auto owner_result = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "raft/a";
        config.shared_codec_id = std::string(kRaftSharedWALCodec);
        config.shared_shard_id = "raft-group-a";
        WALManager raft(config, WALTypeDomain::RAFT);

        WALEntry malformed;
        malformed.type = WALEntryType::INSERT;
        malformed.data = {{"record", "H|1|node-a"}};
        EXPECT_THROW(raft.append(malformed), std::runtime_error);

        WALEntry semantically_malformed = malformed;
        semantically_malformed.data = {
            {"representation", "raft-journal-v1"},
            {"record", "H|1|node-a"}};
        EXPECT_THROW(
            raft.append(semantically_malformed), std::runtime_error);

        WALEntry record;
        record.type = WALEntryType::INSERT;
        record.data = {
            {"representation", "raft-journal-v1"},
            {"record", "H|1|6e6f64652d61"}};
        EXPECT_EQ(raft.append(record), LSN(1, 2));
    }

    auto reopened_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_result)
        << (reopened_result ? "" : reopened_result.error().message());
    auto reopened = std::move(*reopened_result);
    EXPECT_EQ(reopened->lastSequence(), 2u);
    WALManagerConfig config;
    config.shared_owner = reopened;
    config.shared_stream_id = "raft/a";
    config.shared_codec_id = std::string(kRaftSharedWALCodec);
    config.shared_shard_id = "raft-group-a";
    size_t recovered = 0;
    config.recovery_callback =
        [&recovered](const WALEntry& entry) {
            ++recovered;
            EXPECT_EQ(
                entry.data.at("record"), "H|1|6e6f64652d61");
            return true;
        };
    WALManager raft(config, WALTypeDomain::RAFT);
    EXPECT_EQ(recovered, 1u);
}

TEST_F(
    WALTypeDomainTest,
    ProductionOwnerCanInterleaveCanonicalAndRaftStreams) {
    WALManagerSharedConfig shared;
    shared.wal_directory =
        domainPath("production-canonical-raft").string();
    shared.streams = {
        {"canonical/entity-graph",
         std::string(
             themis::sharding::kCanonicalEntitySharedWALCodec),
         "shard-0"},
        {"raft/lora/shard-0",
         std::string(kRaftSharedWALCodec),
         "shard-0"}};
    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig canonical_config;
    canonical_config.shared_owner = owner;
    canonical_config.shared_stream_id = "canonical/entity-graph";
    canonical_config.shared_codec_id =
        std::string(
            themis::sharding::kCanonicalEntitySharedWALCodec);
    canonical_config.shared_shard_id = "shard-0";
    WALManager canonical(canonical_config, WALTypeDomain::CANONICAL);

    WALManagerConfig raft_config;
    raft_config.shared_owner = owner;
    raft_config.shared_stream_id = "raft/lora/shard-0";
    raft_config.shared_codec_id = std::string(kRaftSharedWALCodec);
    raft_config.shared_shard_id = "shard-0";
    WALManager raft(raft_config, WALTypeDomain::RAFT);

    WALEntry entity;
    entity.type = WALEntryType::INSERT;
    entity.transaction_id =
        "entity-wal-outbox/v1/production-owner";
    entity.data = {
        {"representation", "raw-kv-v1"},
        {"key", "production:key"},
        {"value", "one"}};
    const auto entity_lsn = canonical.appendIdempotent(entity);
    EXPECT_EQ(canonical.appendIdempotent(entity), entity_lsn);
    EXPECT_TRUE(canonical.verifyIdempotentPublication(
        entity, entity_lsn));

    WALEntry raft_record;
    raft_record.type = WALEntryType::INSERT;
    raft_record.data = {
        {"representation", "raft-journal-v1"},
        {"record", "H|1|6e6f64652d61"}};
    (void)raft.append(raft_record);
    EXPECT_EQ(canonical.getStatistics().total_entries, 1u);
    EXPECT_EQ(raft.getStatistics().total_entries, 1u);
}

TEST_F(
    WALTypeDomainTest,
    ProductionHttpCoordinatorUsesSharedOwnerWithoutDedicatedWal) {
    WALManagerSharedConfig shared;
    shared.wal_directory =
        domainPath("production-http-coordinator").string();
    shared.streams = {
        {"coordinator/distributed-http",
         std::string(
             themis::sharding::
                 kDistributedCoordinatorSharedWALCodec),
         "shard-0"}};
    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    themis::sharding::DistributedTransactionCoordinator::Config config;
    config.enable_recovery_log = true;
    config.wal_directory.clear();
    config.shared_wal_owner = owner;
    config.shared_wal_stream_id =
        "coordinator/distributed-http";
    config.shared_wal_shard_id = "shard-0";
    auto truetime =
        std::make_shared<themis::sharding::TrueTime>(
            themis::sharding::TrueTime::Config{});
    themis::sharding::DistributedTransactionCoordinator coordinator(
        truetime, config);
    const auto transaction_id =
        coordinator.beginTransaction({"shard-0"});
    ASSERT_FALSE(transaction_id.empty());
    EXPECT_TRUE(coordinator.addOperation(
        transaction_id,
        "shard-0",
        {{"op", "put"}, {"key", "k"}, {"value", "v"}}));
    EXPECT_EQ(owner->lastSequence(), 3u);
    EXPECT_EQ(
        coordinator.recoveryBackendName(), "WAL");
}

TEST_F(
    WALTypeDomainTest,
    SharedCapacityReservationPreventsCompetingAdmissionUntilPublication) {
    WALManagerSharedConfig shared;
    shared.wal_directory =
        domainPath("production-capacity-reservation").string();
    shared.max_recovery_records = 2;
    shared.max_recovery_bytes = 1024 * 1024;
    shared.streams = {
        {"canonical/a",
         std::string(
             themis::sharding::kCanonicalEntitySharedWALCodec),
         "shard-a"}};
    auto opened = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(opened);
    auto owner = std::move(*opened);
    WALManagerConfig config;
    config.shared_owner = owner;
    config.shared_stream_id = "canonical/a";
    config.shared_codec_id =
        std::string(
            themis::sharding::kCanonicalEntitySharedWALCodec);
    config.shared_shard_id = "shard-a";
    WALManager manager(config, WALTypeDomain::CANONICAL);

    WALCapacityReservation reservation;
    std::string error;
    ASSERT_TRUE(manager.reserveAppendCapacity(
        1, 512, reservation, error)) << error;
    WALCapacityReservation competing;
    EXPECT_FALSE(manager.reserveAppendCapacity(
        1, 512, competing, error));
    const std::array<uint64_t, 1> reserved_operation_ids{77u};
    ASSERT_TRUE(reservation.bindOperationIds(
        reserved_operation_ids, error)) << error;

    WALEntry unrelated_entry;
    unrelated_entry.type = WALEntryType::INSERT;
    unrelated_entry.transaction_id = "entity-wal-outbox/v1/78";
    unrelated_entry.data = {
        {"representation", "raw-kv-v1"},
        {"key", "reserved:key"},
        {"value", "value"}};
    EXPECT_THROW(
        manager.appendIdempotent(unrelated_entry), std::runtime_error);
    EXPECT_THROW(
        manager.appendIdempotent(
            unrelated_entry, &reservation),
        std::runtime_error);

    WALEntry entry = unrelated_entry;
    entry.transaction_id = "entity-wal-outbox/v1/77";
    EXPECT_EQ(
        manager.appendIdempotent(entry, &reservation),
        LSN(1, 2));
    EXPECT_TRUE(manager.verifyIdempotentPublication(
        entry, LSN(1, 2)));
    EXPECT_FALSE(manager.reserveAppendCapacity(
        1, 1, competing, error));
}

TEST_F(WALTypeDomainTest,
       SharedManifestRejectsCodecDomainConfusionEvenForEmptyStreams) {
    WALManagerSharedConfig shared;
    shared.wal_directory = domainPath("shared-empty").string();
    shared.streams = {
        {"metadata/empty",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-empty"}};
    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig wrong;
    wrong.shared_owner = owner;
    wrong.shared_stream_id = "metadata/empty";
    wrong.shared_codec_id =
        std::string(themis::sharding::kMetadataSharedWALCodec);
    wrong.shared_shard_id = "metadata-shard-empty";
    EXPECT_THROW(
        (void)WALManager(wrong, WALTypeDomain::PARTICIPANT_2PC),
        std::invalid_argument);
    EXPECT_NO_THROW(
        (void)WALManager(wrong, WALTypeDomain::METADATA));

    auto mismatched_codec = wrong;
    mismatched_codec.shared_codec_id =
        std::string(themis::sharding::kParticipant2PCSharedWALCodec);
    EXPECT_THROW(
        (void)WALManager(mismatched_codec, WALTypeDomain::METADATA),
        std::invalid_argument);
}

TEST_F(WALTypeDomainTest,
       SharedMetadataRejectsInvalidCodecPayloadBeforePhysicalAppend) {
    WALManagerSharedConfig shared;
    shared.wal_directory = domainPath("shared-invalid-metadata").string();
    shared.streams = {
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig config;
    config.shared_owner = owner;
    config.shared_stream_id = "metadata/a";
    config.shared_codec_id =
        std::string(themis::sharding::kMetadataSharedWALCodec);
    config.shared_shard_id = "metadata-shard-a";
    WALManager metadata(config, WALTypeDomain::METADATA);

    std::vector<nlohmann::json> invalid_payloads = {
        nlohmann::json::array(),
        {{"key", "k"}, {"value", 1}, {"version", 1}},
        {{"partition", 0}, {"value", 1}, {"version", 1}},
        {{"partition", 0}, {"key", "k"}, {"version", 1}},
        {{"partition", 0}, {"key", "k"}, {"value", 1}},
        {{"partition", -1}, {"key", "k"}, {"value", 1}, {"version", 1}},
        {{"partition", 6}, {"key", "k"}, {"value", 1}, {"version", 1}},
        {{"partition", 0.5}, {"key", "k"}, {"value", 1}, {"version", 1}},
        {{"partition", 0}, {"key", 7}, {"value", 1}, {"version", 1}},
        {{"partition", 0}, {"key", "k"}, {"value", 1}, {"version", -1}},
        {{"partition", 0}, {"key", "k"}, {"value", 1}, {"version", 1.5}}};

    for (const auto& payload : invalid_payloads) {
        WALEntry entry;
        entry.type = static_cast<WALEntryType>(120);
        entry.data = payload;
        EXPECT_THROW(metadata.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 1u);
        EXPECT_TRUE(metadata.hasCompleteRecoveryReplay());
    }

    WALEntry compatible;
    compatible.type = static_cast<WALEntryType>(120);
    compatible.data = {
        {"partition", 0},
        {"key", "valid"},
        {"value", nlohmann::json{{"state", true}}},
        {"version", 1},
        {"historical_extra", "preserve-compatible"}};
    EXPECT_EQ(metadata.append(compatible), LSN(1, 2));
    EXPECT_TRUE(metadata.hasCompleteRecoveryReplay());
    ASSERT_TRUE(metadata.read(LSN(1, 2)).has_value());
    EXPECT_EQ(
        metadata.read(LSN(1, 2))->data.at("historical_extra"),
        "preserve-compatible");
}

TEST_F(WALTypeDomainTest,
       SharedMetadataOwnerRejectsMalformedPayloadDuringStrictReopen) {
    const auto directory = domainPath("shared-malformed-metadata-reopen");
    WALManagerSharedConfig shared;
    shared.wal_directory = directory.string();
    shared.streams = {
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    {
        auto owner_result = WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
    }

    WALEntry malformed;
    malformed.type = static_cast<WALEntryType>(120);
    malformed.lsn = LSN(1, 2);
    malformed.timestamp = 1;
    malformed.data = {
        {"partition", 99}, {"key", "malformed"}, {"value", 1},
        {"version", 1}};
    const auto payload = malformed.serialize();
    const auto envelope = encodeSharedEnvelope(
        "metadata/a",
        themis::sharding::kMetadataSharedWALCodec,
        "metadata-shard-a",
        payload);

    themis::WALStorage::Config raw_config;
    raw_config.dir = directory.string();
    raw_config.fsync_on_write = true;
    raw_config.reject_incomplete_tail = true;
    raw_config.max_value_bytes = 1024 * 1024;
    raw_config.max_key_bytes = 4096;
    auto raw = themis::WALStorage::open(raw_config);
    ASSERT_TRUE(raw);
    const auto sequence = (*raw)->appendPut(
        "themis.shared_wal.entry.v2", envelope);
    ASSERT_TRUE(sequence);
    EXPECT_EQ(*sequence, 2u);
    ASSERT_TRUE((*raw)->flush());
    raw->reset();

    EXPECT_FALSE(WALManagerSharedOwner::open(shared));
}

TEST_F(WALTypeDomainTest,
       MetadataConsumerRecoveryFailurePoisonsOtherDomainConsumer) {
    WALManagerSharedConfig shared;
    shared.wal_directory = domainPath("shared-poison").string();
    shared.streams = {
        {"participant/a",
         std::string(themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};

    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig metadata_config;
    metadata_config.shared_owner = owner;
    metadata_config.shared_stream_id = "metadata/a";
    metadata_config.shared_codec_id =
        std::string(themis::sharding::kMetadataSharedWALCodec);
    metadata_config.shared_shard_id = "metadata-shard-a";
    {
        WALManager metadata(metadata_config, WALTypeDomain::METADATA);
        WALEntry entry;
        entry.type = static_cast<WALEntryType>(120);
        entry.data = {
            {"partition", 0}, {"key", "recover"}, {"value", true},
            {"version", 1}};
        (void)metadata.append(entry);
    }

    WALManagerConfig participant_config;
    participant_config.shared_owner = owner;
    participant_config.shared_stream_id = "participant/a";
    participant_config.shared_codec_id =
        std::string(themis::sharding::kParticipant2PCSharedWALCodec);
    participant_config.shared_shard_id = "replica-a";
    WALManager participant(
        participant_config, WALTypeDomain::PARTICIPANT_2PC);

    metadata_config.recovery_callback =
        [](const WALEntry&) { return false; };
    EXPECT_THROW(
        (void)WALManager(metadata_config, WALTypeDomain::METADATA),
        std::runtime_error);

    WALEntry participant_entry;
    participant_entry.type = WALEntryType::COMMIT_TX;
    participant_entry.data = nlohmann::json::object();
    EXPECT_THROW(participant.append(participant_entry), std::runtime_error);
    EXPECT_FALSE(participant.hasCompleteRecoveryReplay());
}

TEST_F(WALTypeDomainTest,
       SharedCapacityRejectionDoesNotPoisonDurabilityState) {
    WALManagerSharedConfig shared;
    shared.wal_directory = domainPath("shared-capacity").string();
    shared.max_recovery_records = 2;
    shared.streams = {
        {"participant/a",
         std::string(themis::sharding::kParticipant2PCSharedWALCodec),
         "replica-a"},
        {"metadata/a",
         std::string(themis::sharding::kMetadataSharedWALCodec),
         "metadata-shard-a"}};
    auto owner_result = WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig participant_config;
    participant_config.shared_owner = owner;
    participant_config.shared_stream_id = "participant/a";
    participant_config.shared_codec_id =
        std::string(themis::sharding::kParticipant2PCSharedWALCodec);
    participant_config.shared_shard_id = "replica-a";
    WALManager participant(
        participant_config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry participant_entry;
    participant_entry.type = WALEntryType::COMMIT_TX;
    participant_entry.data = nlohmann::json::object();
    EXPECT_EQ(participant.append(participant_entry), LSN(1, 2));

    WALManagerConfig metadata_config;
    metadata_config.shared_owner = owner;
    metadata_config.shared_stream_id = "metadata/a";
    metadata_config.shared_codec_id =
        std::string(themis::sharding::kMetadataSharedWALCodec);
    metadata_config.shared_shard_id = "metadata-shard-a";
    WALManager metadata(metadata_config, WALTypeDomain::METADATA);
    WALEntry metadata_entry;
    metadata_entry.type = static_cast<WALEntryType>(120);
    metadata_entry.data = {
        {"partition", 0}, {"key", "rejected"}, {"value", 1},
        {"version", 1}};
    EXPECT_THROW(metadata.append(metadata_entry), std::runtime_error);
    EXPECT_TRUE(metadata.hasCompleteRecoveryReplay());
    EXPECT_TRUE(participant.hasCompleteRecoveryReplay());
    EXPECT_TRUE(participant.read(LSN(1, 2)).has_value());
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
