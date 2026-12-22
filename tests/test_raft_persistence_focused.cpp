#include "sharding/raft_consensus.h"
#include "sharding/wal_manager.h"
#if defined(THEMIS_TEST_HAS_SHARD_GRPC)
#include "sharding/shard_rpc_client.h"
#include "sharding/shard_rpc_server.h"
#include "test_crypto_material_utils.h"
#include <boost/asio.hpp>
#endif
#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

using namespace themisdb::sharding;

namespace {
std::string encodeRaftJournalField(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(hex[byte >> 4]);
        encoded.push_back(hex[byte & 0x0f]);
    }
    return encoded;
}

static_assert(std::is_same_v<decltype(std::declval<RaftState&>().getLog()),
                             const RaftLog&>);

class RaftPersistenceTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        directory_ = std::filesystem::temp_directory_path() /
                     ("themis_raft_persistence_" + std::to_string(nonce));
        std::filesystem::create_directories(directory_);
        journal_path_ = directory_ / "node.wal";
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    std::filesystem::path directory_;
    std::filesystem::path journal_path_;
};

AppendEntriesResponse acknowledgeAppendEntries(const AppendEntriesRequest& request) {
    const auto match_index = request.entries.empty()
        ? request.prev_log_index
        : request.entries.back().index;
    return AppendEntriesResponse{request.term, true, match_index};
}

TEST_F(RaftPersistenceTest, InvalidInitialMembershipFailsBeforeOpeningJournal) {
    const std::vector<std::pair<std::string, std::vector<std::string>>> invalid = {
        {"", {"node1"}},
        {"node1", {}},
        {"node1", {"node1", ""}},
        {"node1", {"node1", "node2", "node2"}},
        {"node1", {"node2", "node3"}},
    };

    for (size_t i = 0; i < invalid.size(); ++i) {
        SCOPED_TRACE(i);
        RaftConfig config;
        config.node_id = invalid[i].first;
        config.cluster_members = invalid[i].second;
        const auto journal_dir = directory_ / ("invalid-" + std::to_string(i));
        config.persistence_path = (journal_dir / "node.wal").string();
        EXPECT_THROW((void)RaftState(config), std::invalid_argument);
        EXPECT_FALSE(std::filesystem::exists(journal_dir));
    }

    RaftConsensus::Config consensus_config;
    consensus_config.raft_config.node_id = "outsider";
    consensus_config.raft_config.cluster_members = {"node1"};
    consensus_config.raft_config.persistence_path = journal_path_.string();
    EXPECT_THROW((void)RaftConsensus(consensus_config), std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(journal_path_.string() + ".lock"));
}

TEST_F(RaftPersistenceTest, ValidInitialMembershipPreservesVotersAndQuorum) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node2", "node1", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState state(config);
    EXPECT_EQ(state.getClusterMembers(), config.cluster_members);
    EXPECT_EQ(state.getQuorumSize(), 2u);
    state.startElection();
    EXPECT_TRUE(state.isCandidate());
    state.receiveVote("node2", true, state.getCurrentTerm());
    EXPECT_TRUE(state.isLeader());
}

TEST_F(RaftPersistenceTest, LogAndCommitIndexRecoverAfterReopen) {
    {
        RaftLog log(journal_path_.string());
        ASSERT_EQ(log.append(LogEntry{2, 1, "first", 11}), 1u);
        ASSERT_EQ(log.append(LogEntry{2, 2, "second|with-delimiter", 12}), 2u);
        log.setCommitIndex(1);
    }

    RaftLog recovered(journal_path_.string());
    ASSERT_TRUE(recovered.isPersistenceHealthy());
    EXPECT_EQ(recovered.getCommitIndex(), 1u);
    EXPECT_EQ(recovered.getLastLogIndex(), 2u);
    const auto first = recovered.getEntry(1);
    const auto second = recovered.getEntry(2);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(first->command, "first");
    EXPECT_EQ(second->command, "second|with-delimiter");
}

TEST_F(
    RaftPersistenceTest,
    SharedWalRecoversRaftLogHardStateAndLogicalCompaction) {
    const auto shared_directory =
        (directory_ / "shared-raft-wal").string();
    const std::string binding(64, 'd');
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = shared_directory;
    shared.sync_on_write = true;
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};

    {
        auto owner_result =
            themis::sharding::WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        RaftLog log(
            owner, "raft/group-a", "group-a", binding, true);
        log.persistHardState(2, "node-a");
        ASSERT_EQ(log.append(LogEntry{2, 1, "command-1"}), 1u);
        ASSERT_EQ(log.append(LogEntry{2, 2, "command-2"}), 2u);
        log.setCommitIndex(2);
        log.compactUpTo(1, 2);
        EXPECT_EQ(log.getSnapshotIndex(), 1u);
        EXPECT_EQ(log.getSnapshotTerm(), 2u);
    }

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    RaftLog recovered(
        reopened, "raft/group-a", "group-a", binding, false);
    EXPECT_EQ(recovered.getHardState(),
              (std::pair<uint64_t, std::string>{2, "node-a"}));
    EXPECT_EQ(recovered.getCommitIndex(), 2u);
    EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 2u);
    EXPECT_FALSE(recovered.getEntry(1).has_value());
    const auto second = recovered.getEntry(2);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->term, 2u);
    EXPECT_EQ(second->command, "command-2");
}

TEST_F(
    RaftPersistenceTest,
    SharedWalRejectsDedicatedJournalPathAtConstruction) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (directory_ / "dual-raft-wal").string();
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    EXPECT_THROW(
        (void)RaftLog(
            (directory_ / "separate.wal").string(),
            *owner_result,
            "raft/group-a",
            "group-a"),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftLog(
            std::string{},
            std::shared_ptr<themis::sharding::WALManagerSharedOwner>{},
            "raft/group-a",
            "group-a"),
        std::invalid_argument);
}

TEST_F(
    RaftPersistenceTest,
    SharedWalRejectsCheckpointThatRegressesHardState) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory =
        (directory_ / "regressing-raft-checkpoint").string();
    shared.sync_on_write = true;
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    {
        auto owner = *owner_result;
        themis::sharding::WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "raft/group-a";
        config.shared_codec_id =
            std::string(themis::sharding::kRaftSharedWALCodec);
        config.shared_shard_id = "group-a";
        themis::sharding::WALManager wal(
            config, themis::sharding::WALTypeDomain::RAFT);

        themis::sharding::WALEntry hard_state;
        hard_state.type = themis::sharding::WALEntryType::INSERT;
        hard_state.data = {
            {"representation", "raft-journal-v1"},
            {"record", "H|2|node-a"}};
        (void)wal.append(hard_state);

        const nlohmann::json checkpoint = {
            {"codec", "themis.raft-checkpoint/v1"},
            {"commit_index", 0u},
            {"snapshot_index", 0u},
            {"snapshot_term", 0u},
            {"hard_state_present", true},
            {"hard_state_term", 1u},
            {"hard_state_vote", "node-a"},
            {"authoritative_snapshot", false},
            {"entries", nlohmann::json::array()}};
        themis::sharding::WALEntry regressing;
        regressing.type = themis::sharding::WALEntryType::INSERT;
        regressing.data = {
            {"representation", "raft-journal-v1"},
            {"record",
             "J|" + encodeRaftJournalField(
                        checkpoint.dump())}};
        (void)wal.append(regressing);
    }
    (*owner_result).reset();

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    EXPECT_FALSE(reopened_result);
}

TEST_F(RaftPersistenceTest, RaftStateUsesSharedWalJournalExclusively) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory = (directory_ / "raft-state-shared").string();
    shared.sync_on_write = true;
    shared.streams = {
        {"raft/node-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "node-a"}};
    const std::string binding(64, 'e');

    {
        auto owner_result =
            themis::sharding::WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
        RaftConfig config;
        config.node_id = "node-a";
        config.cluster_members = {"node-a"};
        config.shared_wal_owner = std::move(*owner_result);
        config.shared_wal_stream_id = "raft/node-a";
        config.shared_wal_shard_id = "node-a";
        config.journal_genesis_binding = binding;
        config.allow_journal_genesis_bootstrap = true;
        RaftState state(config);
        state.startElection();
        EXPECT_TRUE(state.isLeader());
        EXPECT_EQ(state.getLog().getHardState().first, 1u);
    }

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_result);
    RaftConfig recovered_config;
    recovered_config.node_id = "node-a";
    recovered_config.cluster_members = {"node-a"};
    recovered_config.shared_wal_owner = std::move(*reopened_result);
    recovered_config.shared_wal_stream_id = "raft/node-a";
    recovered_config.shared_wal_shard_id = "node-a";
    recovered_config.journal_genesis_binding = binding;
    RaftState recovered(recovered_config);
    EXPECT_EQ(recovered.getCurrentTerm(), 1u);
    EXPECT_FALSE(recovered.isLeader());
}

TEST_F(
    RaftPersistenceTest,
    SharedWalAuthoritativeSnapshotAheadOfLocalLogReopens) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory =
        (directory_ / "raft-authoritative-snapshot").string();
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};

    {
        auto owner_result =
            themis::sharding::WALManagerSharedOwner::open(shared);
        ASSERT_TRUE(owner_result);
        RaftConfig config;
        config.node_id = "node-a";
        config.cluster_members = {"node-a", "node-b"};
        config.shared_wal_owner = std::move(*owner_result);
        config.shared_wal_stream_id = "raft/group-a";
        config.shared_wal_shard_id = "group-a";
        RaftState state(config);
        AppendEntriesRequest request;
        request.term = 4;
        request.leader_id = "node-b";
        request.entries = {
            LogEntry{2, 1, "committed"},
            LogEntry{4, 2, "uncommitted"}};
        request.leader_commit = 1;
        ASSERT_TRUE(state.handleAppendEntries(request).success);
        ASSERT_TRUE(state.installSnapshotFromLeader(
            "node-b", 4, 5, 3));
        EXPECT_EQ(state.getLog().getCommitIndex(), 5u);
        EXPECT_EQ(state.getLog().getSnapshotIndex(), 5u);
        EXPECT_EQ(state.getLog().getSnapshotTerm(), 3u);
    }

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(reopened_result);
    RaftConfig recovered_config;
    recovered_config.node_id = "node-a";
    recovered_config.cluster_members = {"node-a", "node-b"};
    recovered_config.shared_wal_owner = std::move(*reopened_result);
    recovered_config.shared_wal_stream_id = "raft/group-a";
    recovered_config.shared_wal_shard_id = "group-a";
    RaftState recovered(recovered_config);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 5u);
    EXPECT_EQ(recovered.getLog().getSnapshotIndex(), 5u);
    EXPECT_EQ(recovered.getLog().getHardState().first, 4u);
    EXPECT_FALSE(recovered.getLog().getEntry(1).has_value());
}

TEST_F(
    RaftPersistenceTest,
    SharedWalRejectsCheckpointThatDropsRetainedSuffix) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory =
        (directory_ / "raft-dropped-suffix").string();
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    {
        auto owner = *owner_result;
        themis::sharding::WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "raft/group-a";
        config.shared_codec_id =
            std::string(themis::sharding::kRaftSharedWALCodec);
        config.shared_shard_id = "group-a";
        themis::sharding::WALManager wal(
            config, themis::sharding::WALTypeDomain::RAFT);
        for (uint64_t index = 1; index <= 3; ++index) {
            themis::sharding::WALEntry entry;
            entry.type = themis::sharding::WALEntryType::INSERT;
            entry.data = {
                {"representation", "raft-journal-v1"},
                {"record",
                 "E|2|" + std::to_string(index) +
                     "|10|" +
                     encodeRaftJournalField(
                         "command-" + std::to_string(index))}};
            (void)wal.append(entry);
        }
        const nlohmann::json checkpoint = {
            {"codec", "themis.raft-checkpoint/v1"},
            {"commit_index", 0u},
            {"snapshot_index", 0u},
            {"snapshot_term", 0u},
            {"hard_state_present", true},
            {"hard_state_term", 4u},
            {"hard_state_vote", "node-a"},
            {"authoritative_snapshot", false},
            {"entries", nlohmann::json::array()}};
        themis::sharding::WALEntry truncate;
        truncate.type = themis::sharding::WALEntryType::INSERT;
        truncate.data = {
            {"representation", "raft-journal-v1"},
            {"record",
             "J|" + encodeRaftJournalField(checkpoint.dump())}};
        (void)wal.append(truncate);
    }
    (*owner_result).reset();

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    EXPECT_FALSE(reopened_result);
}

TEST_F(
    RaftPersistenceTest,
    SharedWalRejectsOrphanedAuthoritativeCheckpointMarker) {
    themis::sharding::WALManagerSharedConfig shared;
    shared.wal_directory =
        (directory_ / "raft-orphan-authority").string();
    shared.streams = {
        {"raft/group-a",
         std::string(themis::sharding::kRaftSharedWALCodec),
         "group-a"}};
    auto owner_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    ASSERT_TRUE(owner_result);
    {
        auto owner = *owner_result;
        themis::sharding::WALManagerConfig config;
        config.shared_owner = owner;
        config.shared_stream_id = "raft/group-a";
        config.shared_codec_id =
            std::string(themis::sharding::kRaftSharedWALCodec);
        config.shared_shard_id = "group-a";
        themis::sharding::WALManager wal(
            config, themis::sharding::WALTypeDomain::RAFT);
        themis::sharding::WALEntry entry;
        entry.type = themis::sharding::WALEntryType::INSERT;
        entry.data = {
            {"representation", "raft-journal-v1"},
            {"record", "E|2|1|10|" + encodeRaftJournalField("one")}};
        (void)wal.append(entry);
        const nlohmann::json checkpoint = {
            {"codec", "themis.raft-checkpoint/v1"},
            {"commit_index", 0u},
            {"snapshot_index", 0u},
            {"snapshot_term", 0u},
            {"hard_state_present", true},
            {"hard_state_term", 4u},
            {"hard_state_vote", "node-a"},
            {"authoritative_snapshot", true},
            {"entries", nlohmann::json::array()}};
        themis::sharding::WALEntry orphan;
        orphan.type = themis::sharding::WALEntryType::INSERT;
        orphan.data = {
            {"representation", "raft-journal-v1"},
            {"record",
             "J|" + encodeRaftJournalField(checkpoint.dump())}};
        (void)wal.append(orphan);
    }
    (*owner_result).reset();

    auto reopened_result =
        themis::sharding::WALManagerSharedOwner::open(shared);
    EXPECT_FALSE(reopened_result);
}

TEST_F(RaftPersistenceTest, GenesisBindingRequiresExplicitBootstrapAndRejectsLegacyJournal) {
    const std::string binding(64, 'a');
    const auto missing_path = (directory_ / "missing-genesis.wal").string();
    EXPECT_THROW(
        (void)RaftLog(std::string{}, binding),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftLog(missing_path, std::nullopt, true),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftLog(missing_path, std::string("not-a-digest"), true),
        std::invalid_argument);
    EXPECT_THROW((void)RaftLog(missing_path, binding), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(missing_path));

    const auto empty_path = (directory_ / "empty-genesis.wal").string();
    {
        std::ofstream empty_journal(empty_path, std::ios::binary);
        ASSERT_TRUE(empty_journal);
    }
    EXPECT_THROW(
        (void)RaftLog(empty_path, binding, true),
        std::runtime_error);
    EXPECT_EQ(std::filesystem::file_size(empty_path), 0u);

    {
        RaftLog legacy(journal_path_.string());
        legacy.append(LogEntry{1, 1, "legacy"});
    }
    EXPECT_THROW(
        (void)RaftLog(journal_path_.string(), binding, true),
        std::runtime_error);

    const auto bootstrap_path = (directory_ / "bootstrapped.wal").string();
    {
        RaftLog bootstrapped(bootstrap_path, binding, true);
        EXPECT_TRUE(bootstrapped.isPersistenceHealthy());
    }

    std::ifstream journal(bootstrap_path, std::ios::binary);
    ASSERT_TRUE(journal);
    std::string first_record;
    ASSERT_TRUE(std::getline(journal, first_record));
    EXPECT_TRUE(first_record.starts_with("G|" + binding + "|"));

    EXPECT_THROW((void)RaftLog(bootstrap_path), std::runtime_error);
    EXPECT_THROW(
        (void)RaftLog(bootstrap_path, std::string(64, 'b')),
        std::runtime_error);
    EXPECT_NO_THROW((void)RaftLog(bootstrap_path, binding));
}

TEST_F(RaftPersistenceTest, GenesisBindingSurvivesCompactionAndSnapshotInstall) {
    const std::string binding(64, 'c');
    const auto compacted_path = (directory_ / "compacted-genesis.wal").string();
    {
        RaftLog log(compacted_path, binding, true);
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "committed"}), 1u);
        log.setCommitIndex(1);
        log.compactUpTo(1, 1);
    }
    {
        RaftLog recovered(compacted_path, binding);
        EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
    }

    RaftConfig snapshot_config;
    snapshot_config.node_id = "node2";
    snapshot_config.cluster_members = {"node1", "node2", "node3"};
    snapshot_config.persistence_path =
        (directory_ / "snapshot-genesis.wal").string();
    snapshot_config.journal_genesis_binding = binding;
    snapshot_config.allow_journal_genesis_bootstrap = true;
    {
        RaftState state(snapshot_config);
        AppendEntriesRequest request;
        request.term = 1;
        request.leader_id = "node1";
        request.entries.push_back(LogEntry{1, 1, "committed"});
        request.leader_commit = 1;
        ASSERT_TRUE(state.handleAppendEntries(request).success);
        ASSERT_TRUE(state.installSnapshotFromLeader("node1", 1, 1, 1));
    }
    {
        snapshot_config.allow_journal_genesis_bootstrap = false;
        RaftState recovered(snapshot_config);
        EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
        EXPECT_EQ(recovered.getLog().getHardState().first, 1u);
    }
}

TEST_F(RaftPersistenceTest, HardStateRecoversBeforeVoteDecisions) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();
    {
        RaftState state(config);
        state.becomeCandidate();
        ASSERT_EQ(state.getCurrentTerm(), 1u);
        ASSERT_EQ(state.getVotedFor(), "node1");
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 1u);
    EXPECT_EQ(recovered.getVotedFor(), "node1");

    VoteRequest conflicting_vote;
    conflicting_vote.term = 1;
    conflicting_vote.candidate_id = "node2";
    const auto response = recovered.handleVoteRequest(conflicting_vote);
    EXPECT_FALSE(response.vote_granted);
    EXPECT_EQ(recovered.getVotedFor(), "node1");
}

TEST_F(RaftPersistenceTest, RecoveryRejectsLogOrSnapshotAheadOfHardState) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};

    for (const bool snapshot : {false, true}) {
        SCOPED_TRACE(snapshot);
        config.persistence_path = (directory_ /
            (snapshot ? "snapshot-ahead.wal" : "log-ahead.wal")).string();
        {
            RaftLog log(config.persistence_path);
            log.persistHardState(1, {});
            log.append(LogEntry{2, 1, "ahead"});
            if (snapshot) {
                log.setCommitIndex(1);
                log.compactUpTo(1, 2);
            }
        }
        EXPECT_THROW((void)RaftState(config), std::runtime_error);
        RaftLog unchanged(config.persistence_path);
        EXPECT_EQ(unchanged.getHardState().first, 1u);
        EXPECT_EQ(unchanged.getLastLogTerm(), 2u);
    }
}

TEST_F(RaftPersistenceTest, RecoveryRejectsZeroTermVoteButAcceptsOlderLogTerm) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = (directory_ / "zero-vote.wal").string();
    {
        RaftLog log(config.persistence_path);
        log.persistHardState(0, "node2");
    }
    EXPECT_THROW((void)RaftState(config), std::runtime_error);

    config.persistence_path = (directory_ / "zero-log-term.wal").string();
    {
        RaftLog log(config.persistence_path);
        log.persistHardState(1, {});
        log.append(LogEntry{0, 1, "invalid"});
    }
    EXPECT_THROW((void)RaftState(config), std::runtime_error);

    config.persistence_path = (directory_ / "valid-recovery.wal").string();
    {
        RaftLog log(config.persistence_path);
        log.persistHardState(3, "node2");
        log.append(LogEntry{2, 1, "older"});
        log.setCommitIndex(1);
    }
    RaftState recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 3u);
    EXPECT_EQ(recovered.getVotedFor(), "node2");
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 1u);
}

TEST_F(RaftPersistenceTest, RecoveryRejectsInvalidRetainedTermSequences) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    const std::vector<std::vector<uint64_t>> invalid_terms = {
        {0, 2},
        {3, 2},
        {1, 4, 3},
    };
    for (size_t i = 0; i < invalid_terms.size(); ++i) {
        SCOPED_TRACE(i);
        config.persistence_path = (directory_ / ("invalid-retained-" + std::to_string(i))).string();
        {
            RaftLog log(config.persistence_path);
            log.persistHardState(3, {});
            for (size_t j = 0; j < invalid_terms[i].size(); ++j) {
                log.append(LogEntry{invalid_terms[i][j], j + 1, "entry"});
            }
        }
        EXPECT_THROW((void)RaftState(config), std::runtime_error);
        RaftLog unchanged(config.persistence_path);
        EXPECT_EQ(unchanged.size(), invalid_terms[i].size());
    }
}

TEST_F(RaftPersistenceTest, RecoveryChecksSnapshotAgainstRetainedEntries) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    for (const bool compact : {false, true}) {
        SCOPED_TRACE(compact);
        config.persistence_path = (directory_ /
            (compact ? "compacted-snapshot.wal" : "retained-snapshot.wal")).string();
        {
            RaftLog log(config.persistence_path);
            log.persistHardState(3, {});
            log.append(LogEntry{3, 1, "snapshot"});
            log.setCommitIndex(1);
            if (compact) {
                log.compactUpTo(1, 3);
            } else {
                log.setSnapshotMeta(1, 3);
            }
            log.append(LogEntry{2, 2, "invalid-suffix"});
            log.append(LogEntry{3, 3, "valid-tail"});
        }
        EXPECT_THROW((void)RaftState(config), std::runtime_error);
    }
}

TEST_F(RaftPersistenceTest, RecoveryAcceptsValidRetainedTermsAfterTruncationAndSnapshot) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    for (const bool compact : {false, true}) {
        SCOPED_TRACE(compact);
        config.persistence_path = (directory_ /
            (compact ? "valid-compacted.wal" : "valid-retained.wal")).string();
        {
            RaftLog log(config.persistence_path);
            log.persistHardState(4, {});
            log.append(LogEntry{1, 1, "first"});
            log.append(LogEntry{3, 2, "discarded"});
            log.truncateFrom(2);
            log.append(LogEntry{2, 2, "replacement"});
            log.setCommitIndex(2);
            if (compact) {
                log.compactUpTo(2, 2);
            } else {
                log.setSnapshotMeta(2, 2);
            }
            log.append(LogEntry{2, 3, "same-term"});
            log.append(LogEntry{3, 4, "later-term"});
        }
        RaftState recovered(config);
        EXPECT_EQ(recovered.getCurrentTerm(), 4u);
        EXPECT_EQ(recovered.getLog().getSnapshotIndex(), 2u);
        EXPECT_EQ(recovered.getLog().getLastLogIndex(), 4u);
    }
}

TEST_F(RaftPersistenceTest, SuccessfulSingleNodeProposalRecoversCommittedAfterRestart) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1"};
    config.raft_config.persistence_path = journal_path_.string();

    {
        RaftConsensus consensus(config);
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.becomeLeader();
        EXPECT_TRUE(consensus.propose("durable-operation").get());
    }

    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 1u);
    EXPECT_EQ(recovered.getRaftState().getLog().getCommitIndex(), 1u);
    const auto entry = recovered.getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->command, "durable-operation");
}

TEST_F(RaftPersistenceTest, SingleNodeElectionPromotesTheSelfVoteToLeader) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1"};
    config.persistence_path = journal_path_.string();

    RaftState state(config);
    state.startElection();

    EXPECT_TRUE(state.isLeader());
    EXPECT_EQ(state.getLeaderId(), "node1");
}

TEST_F(RaftPersistenceTest, DirectMembershipReplacementCannotChangeElectionQuorum) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState state(config);
    state.becomeCandidate();
    ASSERT_TRUE(state.isCandidate());
    ASSERT_EQ(state.getQuorumSize(), 2u);
    const auto term = state.getCurrentTerm();
    const auto last_index = state.getLog().getLastLogIndex();
    const auto commit_index = state.getLog().getCommitIndex();

    EXPECT_THROW(state.setClusterMembers({"node1"}), std::logic_error);
    EXPECT_EQ(state.getClusterMembers(), config.cluster_members);
    EXPECT_EQ(state.getQuorumSize(), 2u);
    state.becomeLeader();
    EXPECT_TRUE(state.isCandidate());

    EXPECT_THROW(state.setClusterMembers({"node1", "node2", "node3", "node4"}),
                 std::logic_error);
    EXPECT_THROW(state.setClusterMembers({}), std::logic_error);
    EXPECT_THROW(state.setClusterMembers(config.cluster_members), std::logic_error);
    EXPECT_EQ(state.getClusterMembers(), config.cluster_members);
    EXPECT_EQ(state.getQuorumSize(), 2u);
    EXPECT_EQ(state.getCurrentTerm(), term);
    EXPECT_EQ(state.getLog().getLastLogIndex(), last_index);
    EXPECT_EQ(state.getLog().getCommitIndex(), commit_index);

    state.receiveVote("node2", true, state.getCurrentTerm());
    EXPECT_TRUE(state.isLeader());
}

TEST_F(RaftPersistenceTest, ElectionCountsOnlyDistinctConfiguredPeerVotes) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3", "node4", "node5"};
    config.persistence_path = journal_path_.string();

    RaftState state(config);
    state.becomeCandidate();
    ASSERT_EQ(state.getVotesReceived(), 1u);
    state.receiveVote("", true, state.getCurrentTerm());
    state.receiveVote("outsider", true, state.getCurrentTerm());
    state.receiveVote("node1", false, state.getCurrentTerm());
    EXPECT_EQ(state.getVotesReceived(), 1u);
    EXPECT_TRUE(state.isCandidate());
    state.receiveVote("node2", true, state.getCurrentTerm());
    state.receiveVote("node2", true, state.getCurrentTerm());
    EXPECT_EQ(state.getVotesReceived(), 2u);
    EXPECT_TRUE(state.isCandidate());
    state.receiveVote("node3", true, state.getCurrentTerm());
    EXPECT_TRUE(state.isLeader());
}

TEST_F(RaftPersistenceTest, PriorElectionVoteCannotElectNewCandidate) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState state(config);
    state.becomeCandidate();
    const auto old_term = state.getCurrentTerm();
    state.becomeCandidate();
    const auto new_term = state.getCurrentTerm();
    ASSERT_GT(new_term, old_term);

    state.receiveVote("node2", true, old_term);
    EXPECT_TRUE(state.isCandidate());
    EXPECT_EQ(state.getVotesReceived(), 1u);
    state.receiveVote("node2", true, new_term + 1);
    EXPECT_TRUE(state.isCandidate());
    state.receiveVote("node2", true, new_term);
    EXPECT_TRUE(state.isLeader());
}

TEST_F(RaftPersistenceTest, StaleFollowerTransitionDoesNotDeposeLeader) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1"};
    config.persistence_path = journal_path_.string();
    RaftState state(config);
    state.becomeCandidate();
    ASSERT_TRUE(state.isLeader());
    const auto term = state.getCurrentTerm();

    state.becomeFollower(term - 1);
    EXPECT_TRUE(state.isLeader());
    EXPECT_EQ(state.getCurrentTerm(), term);
    state.becomeFollower(term);
    EXPECT_TRUE(state.isFollower());
}

TEST_F(RaftPersistenceTest, HeartbeatRequiresCurrentRemoteMember) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    {
        RaftConsensus consensus(config);
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());
        const auto term = state.getCurrentTerm();
        Heartbeat heartbeat{};
        heartbeat.leader_id = "outsider";
        heartbeat.term = term + 10;
        consensus.receiveHeartbeat(heartbeat);
        EXPECT_TRUE(state.isLeader());
        EXPECT_EQ(state.getCurrentTerm(), term);

        heartbeat.leader_id = "node1";
        heartbeat.term = term + 1;
        consensus.receiveHeartbeat(heartbeat);
        EXPECT_TRUE(state.isLeader());
        EXPECT_EQ(state.getCurrentTerm(), term);

        heartbeat.leader_id = "node2";
        heartbeat.term = term - 1;
        consensus.receiveHeartbeat(heartbeat);
        EXPECT_TRUE(state.isLeader());
        EXPECT_EQ(state.getCurrentTerm(), term);

        heartbeat.term = term + 1;
        consensus.receiveHeartbeat(heartbeat);
        EXPECT_TRUE(state.isFollower());
        EXPECT_EQ(state.getCurrentTerm(), term + 1);
        EXPECT_EQ(state.getLeaderId(), "node2");
    }
    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
}

TEST_F(RaftPersistenceTest, HeartbeatRejectsVolatileMultiNodeState) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    RaftConsensus consensus(config);
    Heartbeat heartbeat{};
    heartbeat.leader_id = "node2";
    heartbeat.term = 1;
    consensus.receiveHeartbeat(heartbeat);
    EXPECT_EQ(consensus.getCurrentTerm(), 0u);
    EXPECT_TRUE(consensus.getRaftState().isFollower());
    EXPECT_TRUE(consensus.getLeaderId().empty());
}

TEST_F(RaftPersistenceTest, HeartbeatRejectsZeroTermBeforeLeaderDiscovery) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    RaftConsensus consensus(config);
    Heartbeat heartbeat{};
    heartbeat.leader_id = "node2";
    heartbeat.term = 0;
    consensus.receiveHeartbeat(heartbeat);
    EXPECT_TRUE(consensus.getLeaderId().empty());
    EXPECT_EQ(consensus.getCurrentTerm(), 0u);
}

TEST_F(RaftPersistenceTest, VoteRejectsZeroTermLocalCandidateAndMalformedLogAnchor) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();
    {
        RaftState state(config);
        VoteRequest vote{};
        vote.candidate_id = "node2";
        EXPECT_FALSE(state.handleVoteRequest(vote).vote_granted);
        EXPECT_TRUE(state.getVotedFor().empty());

        vote.candidate_id = "node1";
        vote.term = 9;
        EXPECT_FALSE(state.handleVoteRequest(vote).vote_granted);
        EXPECT_EQ(state.getCurrentTerm(), 0u);

        vote.candidate_id = "node2";
        vote.term = 2;
        vote.last_log_index = 1;
        vote.last_log_term = 0;
        EXPECT_FALSE(state.handleVoteRequest(vote).vote_granted);
        EXPECT_EQ(state.getCurrentTerm(), 2u);
        EXPECT_TRUE(state.getVotedFor().empty());

        vote.last_log_index = 0;
        vote.last_log_term = 1;
        EXPECT_FALSE(state.handleVoteRequest(vote).vote_granted);
        vote.last_log_term = 0;
        EXPECT_TRUE(state.handleVoteRequest(vote).vote_granted);
    }
    RaftState recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
    EXPECT_EQ(recovered.getVotedFor(), "node2");
}

TEST_F(RaftPersistenceTest, AppendEntriesRejectsZeroTermLocalLeaderAndZeroTermEntries) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();
    {
        RaftState state(config);
        AppendEntriesRequest append;
        append.leader_id = "node2";
        append.entries = {LogEntry{0, 1, "invalid"}};
        append.leader_commit = 1;
        EXPECT_FALSE(state.handleAppendEntries(append).success);
        EXPECT_EQ(state.getLog().getLastLogIndex(), 0u);

        append.leader_id = "node1";
        append.term = 9;
        append.entries = {LogEntry{9, 1, "local"}};
        EXPECT_FALSE(state.handleAppendEntries(append).success);
        EXPECT_EQ(state.getCurrentTerm(), 0u);

        append.leader_id = "node2";
        append.term = 2;
        append.prev_log_index = 1;
        append.prev_log_term = 0;
        append.entries.clear();
        EXPECT_FALSE(state.handleAppendEntries(append).success);
        EXPECT_EQ(state.getCurrentTerm(), 2u);
        append.prev_log_index = 0;
        append.entries = {LogEntry{0, 1, "zero-term"}};
        EXPECT_FALSE(state.handleAppendEntries(append).success);
        EXPECT_EQ(state.getCurrentTerm(), 2u);
        EXPECT_EQ(state.getLog().getLastLogIndex(), 0u);
        EXPECT_EQ(state.getLog().getCommitIndex(), 0u);

        append.entries = {LogEntry{1, 1, "valid"}};
        EXPECT_TRUE(state.handleAppendEntries(append).success);
        EXPECT_EQ(state.getLog().getCommitIndex(), 1u);
    }
    RaftState recovered(config);
    ASSERT_TRUE(recovered.getLog().getEntry(1).has_value());
    EXPECT_EQ(recovered.getLog().getEntry(1)->command, "valid");
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 1u);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
}

TEST_F(RaftPersistenceTest, HigherTermResponseRejectsVolatileMultiNodeState) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    RaftConsensus consensus(config);

    consensus.receiveAppendEntriesResponse("node2", AppendEntriesResponse{1, false, 0});
    EXPECT_EQ(consensus.getCurrentTerm(), 0u);
    EXPECT_TRUE(consensus.getRaftState().isFollower());
    EXPECT_TRUE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, HeartbeatCannotClearCommittedApplyFailure) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback(
        [](const std::string&, const AppendEntriesRequest& request) {
            return acknowledgeAppendEntries(request);
        });
    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected apply failure";
            return false;
        });
    EXPECT_FALSE(consensus.proposeWithIndex("committed").has_value());
    ASSERT_EQ(state.getLog().getCommitIndex(), 1u);
    ASSERT_TRUE(consensus.isReadOnly());
    EXPECT_FALSE(state.isLeader());
    EXPECT_THROW(state.setSnapshotMeta(1, 1), std::runtime_error);
    EXPECT_THROW(state.compactLogForSnapshot(1, 1), std::runtime_error);
    EXPECT_EQ(state.getSnapshotIndex(), 0u);
    EXPECT_TRUE(state.getLog().getEntry(1).has_value());

    Heartbeat heartbeat{};
    heartbeat.leader_id = "node2";
    heartbeat.term = state.getCurrentTerm() + 1;
    consensus.receiveHeartbeat(heartbeat);
    EXPECT_EQ(state.getLeaderId(), "node2");
    EXPECT_TRUE(consensus.isReadOnly());

    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string&) { return true; });
    EXPECT_THROW(state.becomeCandidate(), std::runtime_error);
    VoteRequest vote{};
    vote.candidate_id = "node3";
    vote.term = state.getCurrentTerm() + 1;
    vote.last_log_index = 1;
    vote.last_log_term = 1;
    const auto vote_response = state.handleVoteRequest(vote);
    EXPECT_FALSE(vote_response.vote_granted);
    EXPECT_EQ(vote_response.term, vote.term);
    AppendEntriesRequest request{};
    request.term = vote.term;
    request.leader_id = "node3";
    request.prev_log_index = 1;
    request.prev_log_term = 1;
    request.leader_commit = 1;
    EXPECT_FALSE(state.handleAppendEntries(request).success);
    EXPECT_FALSE(consensus.proposeWithIndex("must-not-append").has_value());
    EXPECT_EQ(state.getLog().getLastLogIndex(), 1u);
}

TEST_F(RaftPersistenceTest, FailedSnapshotCompactionPreservesInstalledPayload) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback(
        [](const std::string&, const AppendEntriesRequest& request) {
            return acknowledgeAppendEntries(request);
        });
    ASSERT_TRUE(consensus.proposeWithIndex("first").has_value());
    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory_ / "snapshot-guard").string();
    RaftSnapshotManager snapshots(snapshot_config);
    ASSERT_TRUE(snapshots.createAndInstall(state, 1, 1, {'o', 'l', 'd'}));
    const auto original = snapshots.loadSnapshot(1);
    ASSERT_TRUE(original.has_value());

    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected apply failure";
            return false;
        });
    EXPECT_FALSE(consensus.proposeWithIndex("second").has_value());
    ASSERT_TRUE(consensus.isReadOnly());
    EXPECT_FALSE(snapshots.createAndInstall(state, 1, 1, {'n', 'e', 'w'}));
    const auto after_failure = snapshots.loadSnapshot(1);
    ASSERT_TRUE(after_failure.has_value());
    EXPECT_EQ(after_failure->checksum, original->checksum);
    EXPECT_EQ(state.getSnapshotIndex(), 1u);
}

#if defined(THEMIS_TEST_HAS_SHARD_GRPC)
TEST_F(RaftPersistenceTest, SnapshotTransportRejectsMismatchedSourceTermBeforeRpc) {
    const auto material =
        themis::tests::generateSelfSignedPemMaterial("7E570010", "localhost");
    const auto cert_path = directory_ / "client-cert.pem";
    const auto key_path = directory_ / "client-key.pem";
    {
        std::ofstream cert(cert_path, std::ios::binary);
        std::ofstream key(key_path, std::ios::binary);
        cert << material.certificate_pem;
        key << material.private_key_pem;
        ASSERT_TRUE(cert.good());
        ASSERT_TRUE(key.good());
    }

    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory_ / "source").string();
    RaftSnapshotManager snapshots(snapshot_config);
    RaftLog log(journal_path_.string());
    log.append(LogEntry{1, 1, "committed", 1});
    log.setCommitIndex(1);
    ASSERT_TRUE(snapshots.createAndInstall(log, 1, 1, {'s'}));

    themis::sharding::ShardRPCClient::Config client_config;
    client_config.endpoint = "127.0.0.1:1";
    client_config.tls_cert_path = cert_path.string();
    client_config.tls_key_path = key_path.string();
    client_config.tls_ca_cert_path = cert_path.string();
    client_config.local_node_id = "node1";
    client_config.expected_peer_node_id = "node2";
    client_config.expected_peer_identity_property = "x509_subject_alternative_name";
    client_config.expected_peer_identity_value = "localhost";
    themis::sharding::ShardRPCClient client(client_config);
    try {
        (void)client.installRaftSnapshot("group", "node2", snapshots, 2, 1, 2, 1000);
        FAIL() << "snapshot with a different source term was accepted";
    } catch (const std::runtime_error& error) {
        EXPECT_STREQ(error.what(), "Raft snapshot source is missing or has invalid metadata");
    }
}

TEST_F(RaftPersistenceTest, SnapshotTransportTermMismatchDoesNotChangeFollower) {
    const auto server_pem =
        themis::tests::generateSelfSignedPemMaterial("7E570011", "localhost", {"localhost"});
    const auto client_pem =
        themis::tests::generateSelfSignedPemMaterial("7E570012", "node1.test", {"node1.test"});
    const auto write_pem = [this](const std::string& name, const std::string& content) {
        const auto path = directory_ / name;
        std::ofstream out(path, std::ios::binary);
        out << content;
        if (!out.good()) {
            throw std::runtime_error("cannot write test certificate");
        }
        return path.string();
    };
    RaftConsensus::Config config;
    config.raft_config.node_id = "node2";
    config.raft_config.cluster_members = {"node1", "node2"};
    config.raft_config.persistence_path = (directory_ / "receiver.wal").string();
    auto receiver = std::make_shared<RaftConsensus>(config);
    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "target").string();
    auto target = std::make_shared<RaftSnapshotManager>(target_config);
    std::atomic<int> installs{0};
    boost::asio::io_context io;
    boost::asio::ip::tcp::acceptor port(io, {boost::asio::ip::tcp::v4(), 0});
    const auto server_port = port.local_endpoint().port();
    port.close();
    themis::sharding::ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + std::to_string(server_port);
    server_config.tls_cert_path = write_pem("server.pem", server_pem.certificate_pem);
    server_config.tls_key_path = write_pem("server-key.pem", server_pem.private_key_pem);
    server_config.tls_ca_cert_path = write_pem("client-ca.pem", client_pem.certificate_pem);
    server_config.raft_identity_bindings = {
        {"x509_subject_alternative_name", "node1.test", "node1"}
    };
    server_config.raft_group_resolver = [receiver](const std::string& group) {
        return group == "group" ? receiver : nullptr;
    };
    server_config.raft_snapshot_manager_resolver = [target](const std::string& group) {
        return group == "group" ? target : nullptr;
    };
    server_config.raft_snapshot_install_handler =
        [&installs](RaftConsensus& consensus, RaftSnapshotManager&,
                    const std::string& leader, uint64_t term,
                    const RaftSnapshot& snapshot) {
            ++installs;
            return consensus.getRaftState().installSnapshotFromLeader(
                leader, term, snapshot.snapshot_index, snapshot.snapshot_term);
        };
    themis::sharding::ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());
    themis::sharding::ShardRPCClient::Config client_config;
    client_config.endpoint = server_config.listen_address;
    client_config.tls_cert_path = write_pem("client.pem", client_pem.certificate_pem);
    client_config.tls_key_path = write_pem("client-key.pem", client_pem.private_key_pem);
    client_config.tls_ca_cert_path = write_pem("server-ca.pem", server_pem.certificate_pem);
    client_config.local_node_id = "node1";
    client_config.expected_peer_node_id = "node2";
    client_config.expected_peer_identity_property = "x509_subject_alternative_name";
    client_config.expected_peer_identity_value = "localhost";
    themis::sharding::ShardRPCClient client(client_config);
    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "source").string();
    RaftSnapshotManager source(source_config);
    RaftLog log(journal_path_.string());
    log.append(LogEntry{1, 1, "committed", 1});
    log.setCommitIndex(1);
    ASSERT_TRUE(source.createAndInstall(log, 1, 1, {'s'}));
    try {
        (void)client.installRaftSnapshot("group", "node2", source, 2, 1, 2, 5000);
        FAIL() << "mismatched snapshot term was accepted";
    } catch (const std::runtime_error& error) {
        EXPECT_STREQ(error.what(), "Raft snapshot source is missing or has invalid metadata");
    }
    EXPECT_EQ(installs.load(), 0);
    EXPECT_EQ(receiver->getCurrentTerm(), 0u);
    EXPECT_EQ(receiver->getRaftState().getSnapshotIndex(), 0u);
    EXPECT_FALSE(target->loadSnapshot(1).has_value());
    const auto result = client.installRaftSnapshot("group", "node2", source, 1, 1, 1, 5000);
    EXPECT_TRUE(result.installed);
    EXPECT_EQ(installs.load(), 1);
    EXPECT_EQ(receiver->getCurrentTerm(), 1u);
    EXPECT_EQ(receiver->getRaftState().getSnapshotIndex(), 1u);
    EXPECT_TRUE(target->loadSnapshot(1).has_value());
}

TEST_F(RaftPersistenceTest, SnapshotTransportFailedInstallerLeavesFollowerStateUnchanged) {
    const auto server_pem =
        themis::tests::generateSelfSignedPemMaterial("7E570013", "localhost", {"localhost"});
    const auto client_pem =
        themis::tests::generateSelfSignedPemMaterial("7E570014", "node1.test", {"node1.test"});
    const auto write_pem = [this](const std::string& name, const std::string& content) {
        const auto path = directory_ / name;
        std::ofstream out(path, std::ios::binary);
        out << content;
        if (!out.good()) {
            throw std::runtime_error("cannot write test certificate");
        }
        return path.string();
    };

    RaftConsensus::Config config;
    config.raft_config.node_id = "node2";
    config.raft_config.cluster_members = {"node1", "node2"};
    config.raft_config.persistence_path = (directory_ / "receiver-failed-install.wal").string();
    auto receiver = std::make_shared<RaftConsensus>(config);
    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "target-failed-install").string();
    auto target = std::make_shared<RaftSnapshotManager>(target_config);
    std::atomic<int> installs{0};
    boost::asio::io_context io;
    boost::asio::ip::tcp::acceptor port(io, {boost::asio::ip::tcp::v4(), 0});
    const auto server_port = port.local_endpoint().port();
    port.close();
    themis::sharding::ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + std::to_string(server_port);
    server_config.tls_cert_path = write_pem("server-failed-install.pem", server_pem.certificate_pem);
    server_config.tls_key_path = write_pem("server-failed-install-key.pem", server_pem.private_key_pem);
    server_config.tls_ca_cert_path = write_pem("client-failed-install-ca.pem", client_pem.certificate_pem);
    server_config.raft_identity_bindings = {
        {"x509_subject_alternative_name", "node1.test", "node1"}
    };
    server_config.raft_group_resolver = [receiver](const std::string& group) {
        return group == "group" ? receiver : nullptr;
    };
    server_config.raft_snapshot_manager_resolver = [target](const std::string& group) {
        return group == "group" ? target : nullptr;
    };
    server_config.raft_snapshot_install_handler =
        [&installs](RaftConsensus&, RaftSnapshotManager&, const std::string&,
                    uint64_t, const RaftSnapshot&) {
            ++installs;
            return false;
        };
    themis::sharding::ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());

    themis::sharding::ShardRPCClient::Config client_config;
    client_config.endpoint = server_config.listen_address;
    client_config.tls_cert_path = write_pem("client-failed-install.pem", client_pem.certificate_pem);
    client_config.tls_key_path = write_pem("client-failed-install-key.pem", client_pem.private_key_pem);
    client_config.tls_ca_cert_path = write_pem("server-failed-install-ca.pem", server_pem.certificate_pem);
    client_config.local_node_id = "node1";
    client_config.expected_peer_node_id = "node2";
    client_config.expected_peer_identity_property = "x509_subject_alternative_name";
    client_config.expected_peer_identity_value = "localhost";
    themis::sharding::ShardRPCClient client(client_config);

    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "source-failed-install").string();
    RaftSnapshotManager source(source_config);
    RaftLog log(journal_path_.string());
    log.append(LogEntry{1, 1, "committed", 1});
    log.setCommitIndex(1);
    ASSERT_TRUE(source.createAndInstall(log, 1, 1, {'s'}));

    EXPECT_THROW(
        (void)client.installRaftSnapshot("group", "node2", source, 1, 1, 1, 5000),
        std::runtime_error);
    EXPECT_EQ(installs.load(), 1);
    EXPECT_EQ(receiver->getCurrentTerm(), 0u);
    EXPECT_EQ(receiver->getRaftState().getSnapshotIndex(), 0u);
}
#endif

TEST_F(RaftPersistenceTest, PartitionChecksCannotClearCommittedApplyException) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1"};
    config.raft_config.persistence_path = journal_path_.string();
    config.partition_detection_interval = std::chrono::milliseconds(10);
    RaftConsensus consensus(config);
    consensus.getRaftState().becomeCandidate();
    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string&) -> bool {
            throw std::runtime_error("injected apply failure");
        });
    EXPECT_FALSE(consensus.proposeWithIndex("committed").has_value());
    ASSERT_TRUE(consensus.isReadOnly());

    consensus.start();
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(3);
    while (consensus.getPartitionStatus().detected_at ==
               std::chrono::steady_clock::time_point{} &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto first_check = consensus.getPartitionStatus().detected_at;
    while (consensus.getPartitionStatus().detected_at == first_check &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    consensus.stop();
    ASSERT_NE(first_check, std::chrono::steady_clock::time_point{});
    EXPECT_NE(consensus.getPartitionStatus().detected_at, first_check);
    EXPECT_TRUE(consensus.isReadOnly());
    EXPECT_FALSE(consensus.proposeWithIndex("must-not-append").has_value());
    EXPECT_EQ(consensus.getRaftState().getLog().getLastLogIndex(), 1u);
    consensus.start();
    consensus.stop();
    EXPECT_TRUE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, PartitionReadOnlyStillClearsAfterQuorumRecovery) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.election_timeout_min_ms = 10000;
    config.raft_config.election_timeout_max_ms = 10000;
    config.partition_detection_interval = std::chrono::milliseconds(10);
    config.max_consecutive_failures = 1;
    RaftConsensus consensus(config);
    consensus.receiveAppendEntriesResponse("node2", AppendEntriesResponse{0, false, 0});
    consensus.receiveAppendEntriesResponse("node3", AppendEntriesResponse{0, false, 0});
    consensus.start();
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(3);
    while (!consensus.isReadOnly() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool partition_read_only = consensus.isReadOnly();
    consensus.receiveAppendEntriesResponse("node2", AppendEntriesResponse{0, true, 0});
    while (consensus.isReadOnly() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    consensus.stop();
    EXPECT_TRUE(partition_read_only);
    EXPECT_FALSE(consensus.isReadOnly());
    EXPECT_TRUE(consensus.getPartitionStatus().has_quorum);
}

TEST_F(RaftPersistenceTest, NonVotersAndTrackedSelfCannotRestorePartitionQuorum) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.election_timeout_min_ms = 10000;
    config.raft_config.election_timeout_max_ms = 10000;
    config.partition_detection_interval = std::chrono::milliseconds(10);
    config.max_consecutive_failures = 1;
    RaftConsensus consensus(config);
    auto peer_config = config.raft_config;
    peer_config.node_id = "node2";
    peer_config.persistence_path = (directory_ / "node2.wal").string();
    RaftState peer(peer_config);
    auto& local = consensus.getRaftState();
    local.startElection();
    const VoteRequest request{"node1", local.getCurrentTerm(), 0, 0};
    const auto vote = peer.handleVoteRequest(request);
    ASSERT_TRUE(vote.vote_granted);
    ASSERT_EQ(vote.term, request.term);
    local.receiveVote(vote.voter_id, vote.vote_granted, request.term);
    ASSERT_TRUE(consensus.isLeader());
    std::atomic<int> proposal_calls{0};
    consensus.setReplicationCallback([&](const std::string&, const AppendEntriesRequest& append) {
        if (!append.entries.empty()) {
            ++proposal_calls;
        }
        return AppendEntriesResponse{append.term, false, 0};
    });
    consensus.receiveAppendEntriesResponse(
        "node2", AppendEntriesResponse{local.getCurrentTerm(), false, 0});
    consensus.addReplicaNode("node1");  // Tracking self must not count it twice.
    consensus.addReplicaNode("outsider");
    consensus.addReplicaNode("outsider");
    EXPECT_FALSE(consensus.hasQuorum());

    consensus.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((consensus.getPartitionStatus().detected_at ==
                std::chrono::steady_clock::time_point{} ||
            !consensus.isReadOnly()) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto status = consensus.getPartitionStatus();
    const bool read_only = consensus.isReadOnly();
    const auto before_index = local.getLog().getLastLogIndex();
    const bool minority_write = consensus.proposeWithIndex("must-not-append").has_value();
    const auto after_index = local.getLog().getLastLogIndex();
    consensus.stop();
    EXPECT_NE(status.detected_at, std::chrono::steady_clock::time_point{});
    EXPECT_FALSE(status.has_quorum);
    EXPECT_TRUE(status.is_partitioned);
    EXPECT_TRUE(status.reachable_nodes.empty());
    EXPECT_EQ(status.unreachable_nodes, (std::vector<std::string>{"node2"}));
    EXPECT_EQ(status.partition_id, "node1");
    EXPECT_TRUE(read_only);
    EXPECT_FALSE(minority_write);
    EXPECT_EQ(before_index, after_index);
    EXPECT_EQ(proposal_calls.load(), 0);
}

TEST_F(RaftPersistenceTest, MissingVotersAreUnreachableUntilTrackedVoterRecovers) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node3", "node1", "node2"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.election_timeout_min_ms = 10000;
    config.raft_config.election_timeout_max_ms = 10000;
    config.partition_detection_interval = std::chrono::milliseconds(10);
    config.max_consecutive_failures = 1;
    RaftConsensus consensus(config);
    consensus.removeReplicaNode("node2");
    consensus.removeReplicaNode("node3");
    consensus.addReplicaNode("outsider");
    EXPECT_FALSE(consensus.hasQuorum());

    consensus.start();
    const auto first_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((consensus.getPartitionStatus().detected_at ==
                std::chrono::steady_clock::time_point{} ||
            !consensus.isReadOnly()) &&
           std::chrono::steady_clock::now() < first_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto minority = consensus.getPartitionStatus();
    const bool minority_read_only = consensus.isReadOnly();
    consensus.addReplicaNode("node2");
    consensus.receiveAppendEntriesResponse("node2", AppendEntriesResponse{0, true, 0});
    const auto recovery_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((!consensus.getPartitionStatus().has_quorum || consensus.isReadOnly()) &&
           std::chrono::steady_clock::now() < recovery_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto recovered = consensus.getPartitionStatus();
    const bool has_quorum = consensus.hasQuorum();
    const bool recovered_read_only = consensus.isReadOnly();
    consensus.stop();
    EXPECT_NE(minority.detected_at, std::chrono::steady_clock::time_point{});
    EXPECT_FALSE(minority.has_quorum);
    EXPECT_TRUE(minority.is_partitioned);
    EXPECT_TRUE(minority.reachable_nodes.empty());
    EXPECT_EQ(minority.unreachable_nodes, (std::vector<std::string>{"node2", "node3"}));
    EXPECT_TRUE(minority_read_only);
    EXPECT_TRUE(has_quorum);
    EXPECT_TRUE(recovered.has_quorum);
    EXPECT_FALSE(recovered.is_partitioned);
    EXPECT_EQ(recovered.reachable_nodes, (std::vector<std::string>{"node2"}));
    EXPECT_EQ(recovered.unreachable_nodes, (std::vector<std::string>{"node3"}));
    EXPECT_FALSE(recovered_read_only);
}

TEST_F(RaftPersistenceTest, ConcurrentNonVoterTrackingCannotProduceQuorum) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2"};
    config.raft_config.persistence_path = journal_path_.string();
    config.max_consecutive_failures = 1;
    RaftConsensus consensus(config);
    consensus.receiveAppendEntriesResponse("node2", AppendEntriesResponse{0, false, 0});

    std::atomic<bool> ready{false};
    std::atomic<bool> proceed{false};
    std::thread writer([&] {
        consensus.addReplicaNode("outsider");
        consensus.addReplicaNode("node1");
        ready.store(true);
        while (!proceed.load()) {
            std::this_thread::yield();
        }
        for (int i = 0; i < 2000; ++i) {
            consensus.addReplicaNode("outsider");
            consensus.addReplicaNode("node1");
            consensus.removeReplicaNode("outsider");
            consensus.removeReplicaNode("node1");
        }
    });
    while (!ready.load()) {
        std::this_thread::yield();
    }
    bool false_quorum = consensus.hasQuorum();
    proceed.store(true);
    for (int i = 0; i < 4000; ++i) {
        false_quorum = false_quorum || consensus.hasQuorum();
    }
    writer.join();
    EXPECT_FALSE(false_quorum);
    EXPECT_FALSE(consensus.hasQuorum());
}

TEST_F(RaftPersistenceTest, InFlightProposalCannotCommitAfterApplyFailure) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());

    std::promise<void> apply_entered;
    auto apply_ready = apply_entered.get_future();
    std::promise<void> allow_apply_failure;
    auto apply_release = allow_apply_failure.get_future().share();
    std::promise<void> replication_entered;
    auto replication_ready = replication_entered.get_future();
    std::promise<void> allow_replication;
    auto replication_release = allow_replication.get_future().share();
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string& error) {
            apply_entered.set_value();
            apply_release.wait();
            error = "injected apply failure";
            return false;
        });
    consensus.setReplicationCallback(
        [&](const std::string&, const AppendEntriesRequest& request) {
            if (!request.entries.empty() &&
                request.entries.back().command == "second") {
                replication_entered.set_value();
                replication_release.wait();
            }
            return acknowledgeAppendEntries(request);
        });

    auto first = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("first");
    });
    const auto apply_status = apply_ready.wait_for(std::chrono::seconds(3));
    if (apply_status != std::future_status::ready) {
        allow_apply_failure.set_value();
        allow_replication.set_value();
        first.wait();
        FAIL() << "first committed apply did not start";
    }

    auto second = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("second");
    });
    const auto replication_status =
        replication_ready.wait_for(std::chrono::seconds(3));
    allow_apply_failure.set_value();
    const auto first_result = first.get();
    allow_replication.set_value();
    const auto second_result = second.get();
    ASSERT_EQ(replication_status, std::future_status::ready);
    EXPECT_FALSE(first_result.has_value());
    EXPECT_FALSE(second_result.has_value());
    EXPECT_TRUE(consensus.isReadOnly());
    EXPECT_EQ(state.getLog().getLastLogIndex(), 2u);
    EXPECT_EQ(state.getLog().getCommitIndex(), 1u);
}

TEST_F(RaftPersistenceTest, InFlightAppliedProposalIsNotReportedAfterFailure) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    consensus.getRaftState().becomeCandidate();

    std::promise<void> first_entered;
    auto first_ready = first_entered.get_future();
    std::promise<void> second_entered;
    auto second_ready = second_entered.get_future();
    std::promise<void> fail_first;
    auto first_release = fail_first.get_future().share();
    std::promise<void> finish_second;
    auto second_release = finish_second.get_future().share();
    std::atomic<int> apply_count{0};
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string& error) {
            if (apply_count.fetch_add(1) == 0) {
                first_entered.set_value();
                first_release.wait();
                error = "injected apply failure";
                return false;
            }
            second_entered.set_value();
            second_release.wait();
            return true;
        });
    auto first = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("first");
    });
    const auto first_status = first_ready.wait_for(std::chrono::seconds(3));
    if (first_status != std::future_status::ready) {
        fail_first.set_value();
        finish_second.set_value();
        first.wait();
        FAIL() << "first committed apply did not start";
    }

    auto second = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("second");
    });
    const auto second_status = second_ready.wait_for(std::chrono::seconds(3));
    fail_first.set_value();
    const auto first_result = first.get();
    finish_second.set_value();
    const auto second_result = second.get();
    ASSERT_EQ(second_status, std::future_status::ready);
    EXPECT_FALSE(first_result.has_value());
    EXPECT_FALSE(second_result.has_value());
    EXPECT_TRUE(consensus.isReadOnly());
    EXPECT_EQ(consensus.getRaftState().getLog().getCommitIndex(), 2u);
}

TEST_F(RaftPersistenceTest, LeaderFailureFencesConcurrentFollowerApplyAck) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback(
        [](const std::string&, const AppendEntriesRequest& request) {
            return acknowledgeAppendEntries(request);
        });

    std::promise<void> leader_entered;
    auto leader_ready = leader_entered.get_future();
    std::promise<void> follower_entered;
    auto follower_ready = follower_entered.get_future();
    std::promise<void> fail_leader;
    auto leader_release = fail_leader.get_future().share();
    std::promise<void> finish_follower;
    auto follower_release = finish_follower.get_future().share();
    std::atomic<int> apply_count{0};
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string& error) {
            if (apply_count.fetch_add(1) == 0) {
                leader_entered.set_value();
                leader_release.wait();
                error = "injected leader apply failure";
                return false;
            }
            follower_entered.set_value();
            follower_release.wait();
            return true;
        });
    auto leader_proposal = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("committed");
    });
    const auto leader_status = leader_ready.wait_for(std::chrono::seconds(3));
    if (leader_status != std::future_status::ready) {
        fail_leader.set_value();
        finish_follower.set_value();
        leader_proposal.wait();
        FAIL() << "leader apply did not start";
    }

    AppendEntriesRequest request{};
    request.term = 2;
    request.leader_id = "node2";
    request.prev_log_index = 1;
    request.prev_log_term = 1;
    request.leader_commit = 1;
    auto follower_request = std::async(std::launch::async, [&] {
        return state.handleAppendEntries(request);
    });
    const auto follower_status = follower_ready.wait_for(std::chrono::seconds(3));
    fail_leader.set_value();
    const auto leader_result = leader_proposal.get();
    finish_follower.set_value();
    const auto follower_result = follower_request.get();
    ASSERT_EQ(follower_status, std::future_status::ready);
    EXPECT_FALSE(leader_result.has_value());
    EXPECT_FALSE(follower_result.success);
    EXPECT_TRUE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, FollowerApplyFailureBlocksVotesElectionsAndFurtherAcks) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected follower apply failure";
            return false;
        });
    AppendEntriesRequest request{};
    request.term = 1;
    request.leader_id = "node2";
    request.entries.emplace_back(1, 1, "committed");
    request.leader_commit = 1;
    auto& state = consensus.getRaftState();
    EXPECT_FALSE(state.handleAppendEntries(request).success);
    ASSERT_EQ(state.getLog().getCommitIndex(), 1u);
    EXPECT_TRUE(consensus.isReadOnly());

    VoteRequest vote{};
    vote.candidate_id = "node3";
    vote.term = 2;
    vote.last_log_index = 1;
    vote.last_log_term = 1;
    const auto response = state.handleVoteRequest(vote);
    EXPECT_FALSE(response.vote_granted);
    EXPECT_EQ(response.term, 2u);
    EXPECT_THROW(state.becomeCandidate(), std::runtime_error);
    consensus.setCommittedEntriesCallback(
        [](const RaftLog&, std::string&) { return true; });
    request.term = 2;
    EXPECT_FALSE(state.handleAppendEntries(request).success);
    EXPECT_TRUE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, ConcurrentFollowerAckWaitsForPriorApplyFailure) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    std::promise<void> first_entered;
    auto first_ready = first_entered.get_future();
    std::promise<void> release_failure;
    auto failure_ready = release_failure.get_future().share();
    std::atomic<int> apply_count{0};
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string& error) {
            if (apply_count.fetch_add(1) == 0) {
                first_entered.set_value();
                failure_ready.wait();
                error = "injected follower apply failure";
                return false;
            }
            return true;
        });
    AppendEntriesRequest request{};
    request.term = 1;
    request.leader_id = "node2";
    request.entries.emplace_back(1, 1, "committed");
    request.leader_commit = 1;
    auto& state = consensus.getRaftState();
    auto first = std::async(std::launch::async, [&] {
        return state.handleAppendEntries(request);
    });
    const auto first_status = first_ready.wait_for(std::chrono::seconds(3));
    if (first_status != std::future_status::ready) {
        release_failure.set_value();
        first.wait();
        FAIL() << "first follower apply did not start";
    }

    auto second = std::async(std::launch::async, [&] {
        return state.handleAppendEntries(request);
    });
    const auto before_failure = second.wait_for(std::chrono::milliseconds(100));
    release_failure.set_value();
    const auto first_result = first.get();
    const auto second_result = second.get();
    EXPECT_EQ(before_failure, std::future_status::timeout);
    EXPECT_FALSE(first_result.success);
    EXPECT_FALSE(second_result.success);
    EXPECT_EQ(apply_count.load(), 1);
    EXPECT_TRUE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, PendingFollowerApplyDefersVotesAndElections) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.enable_partition_detection = false;
    RaftConsensus consensus(config);
    std::promise<void> apply_entered;
    auto apply_ready = apply_entered.get_future();
    std::promise<void> release_apply;
    auto release = release_apply.get_future().share();
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string&) {
            apply_entered.set_value();
            release.wait();
            return true;
        });
    AppendEntriesRequest request{};
    request.term = 1;
    request.leader_id = "node2";
    request.entries.emplace_back(1, 1, "committed");
    request.leader_commit = 1;
    auto& state = consensus.getRaftState();
    auto pending = std::async(std::launch::async, [&] {
        return state.handleAppendEntries(request);
    });
    const auto status = apply_ready.wait_for(std::chrono::seconds(3));
    if (status != std::future_status::ready) {
        release_apply.set_value();
        pending.wait();
        FAIL() << "follower apply did not start";
    }

    VoteRequest vote{};
    vote.candidate_id = "node3";
    vote.term = 2;
    vote.last_log_index = 1;
    vote.last_log_term = 1;
    const auto refused = state.handleVoteRequest(vote);
    const bool read_only_during_apply = consensus.isReadOnly();
    EXPECT_THROW(state.setSnapshotMeta(1, 1), std::runtime_error);
    EXPECT_THROW(state.compactLogForSnapshot(1, 1), std::runtime_error);
    EXPECT_EQ(state.getSnapshotIndex(), 0u);
    EXPECT_TRUE(state.getLog().getEntry(1).has_value());
    state.becomeCandidate();
    const auto deferred_term = state.getCurrentTerm();
    release_apply.set_value();
    const auto appended = pending.get();
    const auto granted = state.handleVoteRequest(vote);
    EXPECT_TRUE(read_only_during_apply);
    EXPECT_FALSE(refused.vote_granted);
    EXPECT_EQ(refused.term, 2u);
    EXPECT_EQ(deferred_term, 2u);
    EXPECT_TRUE(appended.success);
    EXPECT_EQ(appended.term, 2u);
    EXPECT_TRUE(granted.vote_granted);
    EXPECT_FALSE(consensus.isReadOnly());
}

TEST_F(RaftPersistenceTest, DelayedVoteResponseStillAdoptsNewerPeerTerm) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.election_timeout_min_ms = 500;
    config.raft_config.election_timeout_max_ms = 500;
    config.enable_partition_detection = false;

    {
        RaftConsensus consensus(config);
        std::promise<void> response_ready;
        auto ready = response_ready.get_future();
        std::atomic<bool> first{true};
        consensus.setVoteRequestCallback(
            [&](const std::string& peer, const VoteRequest&) {
                if (first.exchange(false)) {
                    consensus.getRaftState().becomeCandidate();
                    response_ready.set_value();
                    return VoteResponse{peer, 5, false, {}};
                }
                return VoteResponse{peer, 0, false, {}};
            });
        consensus.start();
        const auto ready_status = ready.wait_for(std::chrono::seconds(3));
        if (ready_status == std::future_status::ready) {
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(250);
            while (consensus.getCurrentTerm() < 5 &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        consensus.stop();
        ASSERT_EQ(ready_status, std::future_status::ready);
        EXPECT_EQ(consensus.getCurrentTerm(), 5u);
        EXPECT_TRUE(consensus.getRaftState().isFollower());
    }
    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 5u);
}

TEST_F(RaftPersistenceTest, ProposalIndexMatchesPersistedEntry) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1"};
    config.raft_config.persistence_path = journal_path_.string();

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.becomeLeader();

    const auto first = consensus.proposeWithIndex("first");
    const auto second = consensus.proposeWithIndex("second");
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*first, 1u);
    EXPECT_EQ(*second, 2u);
    const auto first_entry = state.getLog().getEntry(*first);
    const auto second_entry = state.getLog().getEntry(*second);
    ASSERT_TRUE(first_entry.has_value());
    ASSERT_TRUE(second_entry.has_value());
    EXPECT_EQ(first_entry->command, "first");
    EXPECT_EQ(second_entry->command, "second");
}

TEST_F(RaftPersistenceTest, HigherTermAppendEntriesResponseStepsDownAndPersists) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    {
        RaftConsensus consensus(config);
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());

        consensus.receiveAppendEntriesResponse(
            "unknown-peer", AppendEntriesResponse{9, false, 0});
        EXPECT_EQ(consensus.getCurrentTerm(), 1u);
        EXPECT_TRUE(consensus.isLeader());

        consensus.addReplicaNode("unknown-peer");
        consensus.receiveAppendEntriesResponse(
            "unknown-peer", AppendEntriesResponse{9, false, 0});
        EXPECT_EQ(consensus.getCurrentTerm(), 1u);
        EXPECT_TRUE(consensus.isLeader());

        consensus.receiveAppendEntriesResponse(
            "node2", AppendEntriesResponse{2, false, 0});
        EXPECT_EQ(consensus.getCurrentTerm(), 2u);
        EXPECT_FALSE(consensus.isLeader());
    }

    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
    EXPECT_FALSE(recovered.isLeader());
}

TEST_F(RaftPersistenceTest, HigherTermHeartbeatResponseStopsFurtherPeerSends) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.election_timeout_min_ms = 10000;
    config.raft_config.election_timeout_max_ms = 10000;
    config.raft_config.heartbeat_interval_ms = 10;
    config.enable_partition_detection = false;

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());

    std::promise<void> heartbeat_received;
    auto received = heartbeat_received.get_future();
    std::atomic<int> heartbeat_calls{0};
    consensus.setHeartbeatCallback(
        [&](const std::string& peer, const Heartbeat& heartbeat) {
            if (heartbeat_calls.fetch_add(1) == 0) {
                consensus.receiveAppendEntriesResponse(
                    peer, AppendEntriesResponse{heartbeat.term + 1, false, 0});
                heartbeat_received.set_value();
            }
            return false;
        });

    consensus.start();
    ASSERT_EQ(received.wait_for(std::chrono::seconds(2)),
              std::future_status::ready);
    consensus.stop();

    EXPECT_EQ(consensus.getCurrentTerm(), 2u);
    EXPECT_FALSE(consensus.isLeader());
    EXPECT_EQ(heartbeat_calls.load(), 1);
}

TEST_F(RaftPersistenceTest, DelayedAppendEntriesAckDoesNotRegressReplicaProgress) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());

    consensus.receiveAppendEntriesResponse(
        "node2", AppendEntriesResponse{1, true, 7});
    consensus.receiveAppendEntriesResponse(
        "node2", AppendEntriesResponse{1, true, 5});
    consensus.receiveAppendEntriesResponse(
        "node2", AppendEntriesResponse{0, true, 99});

    const auto replicas = consensus.getReplicaStates();
    const auto node2 = std::find_if(
        replicas.begin(), replicas.end(),
        [](const ReplicaState& replica) { return replica.node_id == "node2"; });
    ASSERT_NE(node2, replicas.end());
    EXPECT_EQ(node2->match_index, 7u);
    EXPECT_EQ(node2->next_index, 8u);
}

TEST_F(RaftPersistenceTest, ProposalIndexIsAbsentWithoutQuorum) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    {
        RaftConsensus consensus(config);
        EXPECT_FALSE(consensus.proposeWithIndex("not-leader").has_value());
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());

        EXPECT_FALSE(consensus.proposeWithIndex("no-transport").has_value());
        EXPECT_FALSE(state.getLog().getEntry(1).has_value());
        consensus.setReplicationCallback([](const std::string&,
                                            const AppendEntriesRequest& request) {
            return AppendEntriesResponse{request.term, false, 0};
        });
        EXPECT_FALSE(consensus.proposeWithIndex("unreplicated").has_value());
        EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
        ASSERT_TRUE(state.getLog().getEntry(1).has_value());
    }

    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getRaftState().getLog().getCommitIndex(), 0u);
    const auto entry = recovered.getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->command, "unreplicated");
    auto& recovered_state = recovered.getRaftState();
    recovered_state.becomeCandidate();
    recovered_state.receiveVote("node2", true, recovered_state.getCurrentTerm());
    ASSERT_TRUE(recovered_state.isLeader());
    recovered.setReplicationCallback([](const std::string&,
                                         const AppendEntriesRequest& request) {
        return AppendEntriesResponse{request.term, false, 0};
    });
    EXPECT_FALSE(recovered.proposeWithIndex("after-restart").has_value());
    const auto second = recovered_state.getLog().getEntry(2);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->command, "after-restart");
    EXPECT_EQ(recovered_state.getLog().getCommitIndex(), 0u);
}

TEST_F(RaftPersistenceTest, MultiNodeElectionRejectsVolatileStateBeforeReplication) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    EXPECT_THROW(state.becomeCandidate(), std::runtime_error);
    EXPECT_THROW(state.startElection(), std::runtime_error);
    state.receiveVote("node2", true, state.getCurrentTerm());
    EXPECT_TRUE(state.isFollower());
    EXPECT_EQ(state.getCurrentTerm(), 0u);
    EXPECT_TRUE(state.getVotedFor().empty());

    int replication_calls = 0;
    consensus.setReplicationCallback([&](const std::string&,
                                        const AppendEntriesRequest& request) {
        ++replication_calls;
        return acknowledgeAppendEntries(request);
    });

    EXPECT_FALSE(consensus.proposeWithIndex("volatile-leader").has_value());
    EXPECT_EQ(replication_calls, 0);
    EXPECT_EQ(state.getLog().getLastLogIndex(), 0u);
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
}

TEST_F(RaftPersistenceTest, ProposalRejectsAckThatDoesNotMatchTheRequestedPrefix) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback([](const std::string&,
                                        const AppendEntriesRequest& request) {
        return AppendEntriesResponse{request.term, true, request.prev_log_index};
    });

    EXPECT_FALSE(consensus.proposeWithIndex("missing-match-index").has_value());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
    EXPECT_TRUE(state.getLog().getEntry(1).has_value());
}

TEST_F(RaftPersistenceTest, OverstatedBatchAckCannotCommitUnsentProposal) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    constexpr auto prefix_count = RaftAppendEntriesLimits::max_payload_bytes /
                                  RaftAppendEntriesLimits::max_command_bytes;
    static_assert(prefix_count < RaftAppendEntriesLimits::max_entries_per_rpc);

    // A leader with an uncommitted retained prefix needs more than one RPC
    // before an initially empty voter can receive the new proposal.
    {
        RaftLog log(journal_path_.string());
        log.persistHardState(1, {});
        const std::string command(RaftAppendEntriesLimits::max_command_bytes, 'x');
        for (size_t i = 1; i <= prefix_count; ++i) {
            ASSERT_EQ(log.append(LogEntry{1, i, command}), i);
        }
    }

    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    RaftState follower(follower_config);
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.startElection();
    const VoteRequest vote_request{"node1", state.getCurrentTerm(),
                                   state.getLog().getLastLogIndex(),
                                   state.getLog().getLastLogTerm()};
    const auto vote = follower.handleVoteRequest(vote_request);
    ASSERT_TRUE(vote.vote_granted);
    state.receiveVote(vote.voter_id, vote.vote_granted, vote.term);
    ASSERT_TRUE(state.isLeader());

    bool overstate_first_ack = true;
    size_t follower_calls = 0;
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        if (node != "node2") {
            return AppendEntriesResponse{request.term, false, 0};
        }
        ++follower_calls;
        auto response = follower.handleAppendEntries(request);
        EXPECT_TRUE(response.success);
        if (overstate_first_ack) {
            overstate_first_ack = false;
            EXPECT_EQ(request.entries.size(), prefix_count);
            EXPECT_EQ(response.match_index, prefix_count);
            EXPECT_FALSE(follower.getLog().getEntry(prefix_count + 1).has_value());
            // Corrupt only the returned ACK after a real durable follower append.
            response.match_index = prefix_count + 1;
        }
        return response;
    });

    EXPECT_FALSE(consensus.proposeWithIndex("not-yet-sent").has_value());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), prefix_count);
    EXPECT_FALSE(follower.getLog().getEntry(prefix_count + 1).has_value());

    // A subsequent real prefix ACK from the same voter does form a quorum.
    const auto next = consensus.proposeWithIndex("genuine-quorum");
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(*next, prefix_count + 2);
    EXPECT_EQ(state.getLog().getCommitIndex(), prefix_count + 2);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), prefix_count + 2);
    EXPECT_EQ(follower_calls, 2u);
    const auto replicated = follower.getLog().getEntry(prefix_count + 1);
    ASSERT_TRUE(replicated.has_value());
    EXPECT_EQ(replicated->command, "not-yet-sent");
}

TEST_F(RaftPersistenceTest, EmptyHeartbeatAckDoesNotAdvanceBeyondItsAnchor) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    config.raft_config.heartbeat_interval_ms = 10;
    config.raft_config.election_timeout_min_ms = 10000;
    config.raft_config.election_timeout_max_ms = 10000;
    config.enable_partition_detection = false;

    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    RaftState follower(follower_config);
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.startElection();
    const auto vote = follower.handleVoteRequest(
        VoteRequest{"node1", state.getCurrentTerm(), 0, 0});
    ASSERT_TRUE(vote.vote_granted);
    state.receiveVote(vote.voter_id, vote.vote_granted, vote.term);
    ASSERT_TRUE(state.isLeader());

    std::promise<void> heartbeat_seen;
    auto heartbeat_ready = heartbeat_seen.get_future();
    std::atomic<bool> reported{false};
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        if (node != "node2") {
            return AppendEntriesResponse{request.term, false, 0};
        }
        auto response = follower.handleAppendEntries(request);
        if (request.entries.empty()) {
            EXPECT_EQ(request.prev_log_index, 1u);
            EXPECT_TRUE(response.success);
            response.match_index = 999;
            if (!reported.exchange(true)) {
                heartbeat_seen.set_value();
            }
        }
        return response;
    });
    ASSERT_EQ(consensus.proposeWithIndex("entry"), std::optional<uint64_t>{1});
    consensus.start();
    const auto status = heartbeat_ready.wait_for(std::chrono::seconds(5));
    consensus.stop();
    ASSERT_EQ(status, std::future_status::ready);
    const auto replicas = consensus.getReplicaStates();
    const auto node2 = std::find_if(
        replicas.begin(), replicas.end(),
        [](const ReplicaState& replica) { return replica.node_id == "node2"; });
    ASSERT_NE(node2, replicas.end());
    EXPECT_EQ(node2->match_index, 1u);
    EXPECT_EQ(node2->next_index, 2u);
}

TEST_F(RaftPersistenceTest, NegativePrefixHintStillRepairsFollowerConflict) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    {
        RaftLog leader_log(journal_path_.string());
        leader_log.persistHardState(2, {});
        leader_log.append(LogEntry{1, 1, "common"});
        leader_log.append(LogEntry{2, 2, "leader"});
    }
    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    {
        RaftLog follower_log(follower_config.persistence_path);
        follower_log.persistHardState(1, {});
        follower_log.append(LogEntry{1, 1, "common"});
        follower_log.append(LogEntry{1, 2, "conflict"});
    }
    RaftState follower(follower_config);
    RaftConfig voter_config = config.raft_config;
    voter_config.node_id = "node3";
    voter_config.persistence_path = (directory_ / "voter.wal").string();
    RaftState voter(voter_config);
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.startElection();
    const auto vote = voter.handleVoteRequest(VoteRequest{
        "node1", state.getCurrentTerm(), state.getLog().getLastLogIndex(),
        state.getLog().getLastLogTerm()});
    ASSERT_TRUE(vote.vote_granted);
    state.receiveVote(vote.voter_id, vote.vote_granted, vote.term);
    ASSERT_TRUE(state.isLeader());

    // Simulate previously tracked progress which no longer matches this follower.
    consensus.receiveAppendEntriesResponse(
        "node2", AppendEntriesResponse{state.getCurrentTerm(), true, 2});
    size_t calls = 0;
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        if (node != "node2") {
            return AppendEntriesResponse{request.term, false, 0};
        }
        ++calls;
        const auto response = follower.handleAppendEntries(request);
        if (calls == 1) {
            EXPECT_EQ(request.prev_log_index, 2u);
            EXPECT_FALSE(response.success);
        } else {
            EXPECT_EQ(request.prev_log_index, 1u);
            EXPECT_TRUE(response.success);
        }
        return response;
    });
    EXPECT_FALSE(consensus.proposeWithIndex("first").has_value());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
    ASSERT_EQ(consensus.proposeWithIndex("second"), std::optional<uint64_t>{4});
    EXPECT_EQ(calls, 2u);
    ASSERT_TRUE(follower.getLog().getEntry(2).has_value());
    EXPECT_EQ(follower.getLog().getEntry(2)->command, "leader");
    EXPECT_EQ(state.getLog().getCommitIndex(), 4u);
}

TEST_F(RaftPersistenceTest, SnapshotCatchUpStillReplicatesFollowingEntry) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    RaftState follower(follower_config);
    RaftConfig lagging_config = config.raft_config;
    lagging_config.node_id = "node3";
    lagging_config.persistence_path = (directory_ / "lagging.wal").string();
    RaftState lagging(lagging_config);
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.startElection();
    const auto vote = follower.handleVoteRequest(
        VoteRequest{"node1", state.getCurrentTerm(), 0, 0});
    ASSERT_TRUE(vote.vote_granted);
    state.receiveVote(vote.voter_id, vote.vote_granted, vote.term);
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        return node == "node2" ? follower.handleAppendEntries(request)
                                : AppendEntriesResponse{request.term, false, 0};
    });
    ASSERT_EQ(consensus.proposeWithIndex("before-snapshot"), std::optional<uint64_t>{1});
    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory_ / "snapshots").string();
    RaftSnapshotManager snapshots(snapshot_config);
    ASSERT_TRUE(snapshots.createAndInstall(state, 1, state.getCurrentTerm(), {}));

    int installs = 0;
    consensus.setSnapshotInstallCallback(
        [&](const std::string& node, uint64_t term, uint64_t index, uint64_t snapshot_term) {
            EXPECT_EQ(node, "node3");
            ++installs;
            const bool installed =
                lagging.installSnapshotFromLeader("node1", term, index, snapshot_term);
            return AppendEntriesResponse{term, installed, index};
        });
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        return node == "node3" ? lagging.handleAppendEntries(request)
                                : AppendEntriesResponse{request.term, false, 0};
    });
    ASSERT_EQ(consensus.proposeWithIndex("after-snapshot"), std::optional<uint64_t>{2});
    EXPECT_EQ(installs, 1);
    EXPECT_EQ(lagging.getSnapshotIndex(), 1u);
    ASSERT_TRUE(lagging.getLog().getEntry(2).has_value());
    EXPECT_EQ(lagging.getLog().getEntry(2)->command, "after-snapshot");
    EXPECT_EQ(state.getLog().getCommitIndex(), 2u);
}

TEST_F(RaftPersistenceTest, ProposalCannotCommitAfterLeaderStepsDown) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    {
        RaftConsensus consensus(config);
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());
        consensus.setReplicationCallback([&](const std::string&,
                                              const AppendEntriesRequest& request) {
            return AppendEntriesResponse{request.term + 1, false, 0};
        });

        EXPECT_FALSE(consensus.proposeWithIndex("old-leader").has_value());
        EXPECT_FALSE(state.isLeader());
        EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
    }

    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
    EXPECT_EQ(recovered.getRaftState().getLog().getCommitIndex(), 0u);
}

TEST_F(RaftPersistenceTest, SuccessfulAppendWithHigherResponseTermFencesLeader) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    RaftState follower(follower_config);
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.startElection();
    const auto vote = follower.handleVoteRequest(
        VoteRequest{"node1", state.getCurrentTerm(), 0, 0});
    ASSERT_TRUE(vote.vote_granted);
    state.receiveVote(vote.voter_id, vote.vote_granted, vote.term);
    ASSERT_TRUE(state.isLeader());
    const auto old_term = state.getCurrentTerm();
    follower.setCommittedEntriesCallback([&](const RaftLog&, std::string&) {
        follower.becomeFollower(old_term + 1);
        return true;
    });
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        if (node != "node2") {
            return AppendEntriesResponse{request.term, false, 0};
        }
        const auto response = follower.handleAppendEntries(request);
        EXPECT_TRUE(response.success);
        EXPECT_EQ(response.term, old_term + 1);
        return response;
    });
    EXPECT_FALSE(consensus.proposeWithIndex("higher-term").has_value());
    EXPECT_EQ(state.getCurrentTerm(), old_term + 1);
    EXPECT_FALSE(state.isLeader());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
}

TEST_F(RaftPersistenceTest, SameTermStepDownAlsoFencesProposal) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();
    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());
    consensus.setReplicationCallback([&](const std::string&,
                                          const AppendEntriesRequest& request) {
        state.becomeFollower(request.term);
        return acknowledgeAppendEntries(request);
    });

    EXPECT_FALSE(consensus.proposeWithIndex("former-leader").has_value());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
}

TEST_F(RaftPersistenceTest, ConcurrentProposalsReturnTheirOwnIndices) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    RaftConsensus consensus(config);
    auto& state = consensus.getRaftState();
    state.becomeCandidate();
    state.receiveVote("node2", true, state.getCurrentTerm());
    ASSERT_TRUE(state.isLeader());

    RaftConfig follower_config = config.raft_config;
    follower_config.node_id = "node2";
    follower_config.persistence_path = (directory_ / "follower.wal").string();
    RaftState follower(follower_config);

    std::promise<void> first_in_callback;
    auto entered = first_in_callback.get_future();
    std::promise<void> release_first;
    auto released = release_first.get_future();
    consensus.setReplicationCallback([&](const std::string& node,
                                          const AppendEntriesRequest& request) {
        if (node != "node2") {
            return AppendEntriesResponse{request.term, false, 0};
        }
        if (request.entries.back().command == "first") {
            first_in_callback.set_value();
            released.wait();
        }
        return follower.handleAppendEntries(request);
    });

    auto first = std::async(std::launch::async, [&] {
        return consensus.proposeWithIndex("first");
    });
    const auto entered_status = entered.wait_for(std::chrono::seconds(5));
    if (entered_status != std::future_status::ready) {
        release_first.set_value();
        FAIL() << "first proposal did not enter the callback";
    }
    const auto second_while_first_is_uncommitted = consensus.proposeWithIndex("second");
    release_first.set_value();
    const auto first_index = first.get();
    ASSERT_TRUE(first_index.has_value());
    ASSERT_TRUE(second_while_first_is_uncommitted.has_value());
    EXPECT_EQ(*first_index, 1u);
    EXPECT_EQ(*second_while_first_is_uncommitted, 2u);
    EXPECT_EQ(state.getLog().getCommitIndex(), 2u);
    const auto first_entry = state.getLog().getEntry(*first_index);
    const auto second_entry = state.getLog().getEntry(*second_while_first_is_uncommitted);
    ASSERT_TRUE(first_entry.has_value());
    ASSERT_TRUE(second_entry.has_value());
    EXPECT_EQ(first_entry->command, "first");
    EXPECT_EQ(second_entry->command, "second");
    ASSERT_TRUE(follower.getLog().getEntry(1).has_value());
    ASSERT_TRUE(follower.getLog().getEntry(2).has_value());
    EXPECT_EQ(follower.getLog().getEntry(1)->command, "first");
    EXPECT_EQ(follower.getLog().getEntry(2)->command, "second");
}

TEST_F(RaftPersistenceTest, LaterQuorumCommitsRetainedPrefixAfterEarlierAttemptFails) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node1";
    config.raft_config.cluster_members = {"node1", "node2", "node3"};
    config.raft_config.persistence_path = journal_path_.string();

    {
        RaftConsensus consensus(config);
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());

        RaftConfig follower_config = config.raft_config;
        follower_config.node_id = "node2";
        follower_config.persistence_path = (directory_ / "follower.wal").string();
        RaftState follower(follower_config);

        std::promise<void> first_in_callback;
        auto entered = first_in_callback.get_future();
        std::promise<void> release_first;
        auto released = release_first.get_future();
        consensus.setReplicationCallback([&](const std::string& node,
                                              const AppendEntriesRequest& request) {
            if (request.entries.back().command == "first") {
                if (node == "node2") {
                    first_in_callback.set_value();
                    released.wait();
                }
                return AppendEntriesResponse{request.term, false, 0};
            }
            if (node == "node2") {
                return follower.handleAppendEntries(request);
            }
            return AppendEntriesResponse{request.term, false, 0};
        });

        auto first = std::async(std::launch::async, [&] {
            return consensus.proposeWithIndex("first");
        });
        const auto entered_status = entered.wait_for(std::chrono::seconds(5));
        if (entered_status != std::future_status::ready) {
            release_first.set_value();
            FAIL() << "first proposal did not enter the callback";
        }
        const auto second_while_first_is_uncommitted = consensus.proposeWithIndex("second");
        release_first.set_value();
        EXPECT_FALSE(first.get().has_value());
        ASSERT_TRUE(second_while_first_is_uncommitted.has_value());
        EXPECT_EQ(*second_while_first_is_uncommitted, 2u);
        EXPECT_EQ(state.getLog().getCommitIndex(), 2u);
        EXPECT_TRUE(state.getLog().getEntry(1).has_value());
        EXPECT_TRUE(state.getLog().getEntry(2).has_value());
        ASSERT_TRUE(follower.getLog().getEntry(1).has_value());
        ASSERT_TRUE(follower.getLog().getEntry(2).has_value());
        EXPECT_EQ(follower.getLog().getEntry(1)->command, "first");
        EXPECT_EQ(follower.getLog().getEntry(2)->command, "second");
        EXPECT_FALSE(consensus.isReadOnly());
    }

    RaftConsensus recovered(config);
    EXPECT_EQ(recovered.getRaftState().getLog().getCommitIndex(), 2u);
    const auto entry = recovered.getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->command, "first");
    auto& recovered_state = recovered.getRaftState();
    recovered_state.becomeCandidate();
    recovered_state.receiveVote("node2", true, recovered_state.getCurrentTerm());
    ASSERT_TRUE(recovered_state.isLeader());
    recovered.setReplicationCallback([](const std::string&,
                                         const AppendEntriesRequest& request) {
        return AppendEntriesResponse{request.term, false, 0};
    });
    EXPECT_FALSE(recovered.proposeWithIndex("after-restart").has_value());
    const auto third = recovered_state.getLog().getEntry(3);
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ(third->command, "after-restart");
    EXPECT_EQ(recovered_state.getLog().getCommitIndex(), 2u);
}

TEST_F(RaftPersistenceTest, AppendEntriesAcknowledgesOnlyTheVerifiedDurablePrefix) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftState follower(config);
        AppendEntriesRequest append;
        append.term = 1;
        append.leader_id = "node1";
        append.entries = {LogEntry{1, 1, "first"}, LogEntry{1, 2, "second"}};
        append.leader_commit = 1;

        const auto append_response = follower.handleAppendEntries(append);
        ASSERT_TRUE(append_response.success);
        EXPECT_EQ(append_response.match_index, 2u);
        EXPECT_EQ(follower.getLog().getCommitIndex(), 1u);

        AppendEntriesRequest heartbeat;
        heartbeat.term = 1;
        heartbeat.leader_id = "node1";
        heartbeat.prev_log_index = 1;
        heartbeat.prev_log_term = 1;
        heartbeat.leader_commit = 1;

        const auto heartbeat_response = follower.handleAppendEntries(heartbeat);
        ASSERT_TRUE(heartbeat_response.success);
        EXPECT_EQ(heartbeat_response.match_index, 1u);
        EXPECT_NE(heartbeat_response.match_index, follower.getLog().getLastLogIndex());
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 1u);
    EXPECT_TRUE(recovered.getLog().getEntry(1).has_value());
    EXPECT_TRUE(recovered.getLog().getEntry(2).has_value());
}

TEST_F(RaftPersistenceTest, AppendEntriesRejectsNonMemberLeaderBeforeChangingTerm) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState follower(config);
    AppendEntriesRequest request;
    request.term = 3;
    request.leader_id = "unconfigured-node";
    request.entries = {LogEntry{3, 1, "must-not-append"}};

    const auto response = follower.handleAppendEntries(request);

    EXPECT_FALSE(response.success);
    EXPECT_EQ(follower.getCurrentTerm(), 0u);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), 0u);

    request.leader_id.clear();
    request.term = 4;
    const auto empty_leader_response = follower.handleAppendEntries(request);
    EXPECT_FALSE(empty_leader_response.success);
    EXPECT_EQ(follower.getCurrentTerm(), 0u);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), 0u);
}

TEST(RaftAppendEntriesTest, VolatileFollowerDoesNotAcknowledgeReplication) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};

    RaftState follower(config);
    AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node1";
    request.entries = {LogEntry{1, 1, "not-durable"}};

    const auto response = follower.handleAppendEntries(request);

    EXPECT_FALSE(response.success);
    EXPECT_EQ(response.term, 0u);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), 0u);
}

TEST_F(RaftPersistenceTest, AppendEntriesRejectsMalformedGapsAndCommittedConflicts) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState follower(config);
    AppendEntriesRequest malformed;
    malformed.term = 1;
    malformed.leader_id = "node1";
    malformed.entries = {LogEntry{1, 1, "first"}, LogEntry{1, 3, "gap"}};
    EXPECT_FALSE(follower.handleAppendEntries(malformed).success);
    EXPECT_EQ(follower.getLog().getLastLogIndex(), 0u);

    AppendEntriesRequest initial;
    initial.term = 1;
    initial.leader_id = "node1";
    initial.entries = {LogEntry{1, 1, "committed"}};
    initial.leader_commit = 1;
    ASSERT_TRUE(follower.handleAppendEntries(initial).success);

    AppendEntriesRequest same_term_conflict = initial;
    same_term_conflict.entries = {LogEntry{1, 1, "different-command"}};
    EXPECT_FALSE(follower.handleAppendEntries(same_term_conflict).success);
    EXPECT_EQ(follower.getLog().getEntry(1)->command, "committed");

    AppendEntriesRequest committed_conflict = initial;
    committed_conflict.term = 2;
    committed_conflict.entries = {LogEntry{2, 1, "conflicting-term"}};
    EXPECT_FALSE(follower.handleAppendEntries(committed_conflict).success);
    EXPECT_EQ(follower.getLog().getCommitIndex(), 1u);
    EXPECT_EQ(follower.getLog().getEntry(1)->command, "committed");
}

TEST_F(RaftPersistenceTest, AppendEntriesRejectsRegressingEntryTerms) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftState follower(config);
        AppendEntriesRequest initial;
        initial.term = 1;
        initial.leader_id = "node1";
        initial.entries = {LogEntry{1, 1, "existing"}};
        initial.leader_commit = 1;
        ASSERT_TRUE(follower.handleAppendEntries(initial).success);

        AppendEntriesRequest invalid_empty_anchor;
        invalid_empty_anchor.term = 2;
        invalid_empty_anchor.leader_id = "node1";
        invalid_empty_anchor.prev_log_term = 1;
        EXPECT_FALSE(follower.handleAppendEntries(invalid_empty_anchor).success);

        AppendEntriesRequest below_previous_term;
        below_previous_term.term = 2;
        below_previous_term.leader_id = "node1";
        below_previous_term.prev_log_index = 1;
        below_previous_term.prev_log_term = 1;
        below_previous_term.entries = {LogEntry{0, 2, "term-regression"}};
        EXPECT_FALSE(follower.handleAppendEntries(below_previous_term).success);
        EXPECT_EQ(follower.getLog().getLastLogIndex(), 1u);

        AppendEntriesRequest within_batch_regression;
        within_batch_regression.term = 2;
        within_batch_regression.leader_id = "node1";
        within_batch_regression.prev_log_index = 1;
        within_batch_regression.prev_log_term = 1;
        within_batch_regression.entries = {
            LogEntry{2, 2, "valid-term"}, LogEntry{1, 3, "term-regression"}};
        EXPECT_FALSE(follower.handleAppendEntries(within_batch_regression).success);
        EXPECT_EQ(follower.getLog().getLastLogIndex(), 1u);
        EXPECT_EQ(follower.getLog().getCommitIndex(), 1u);
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getLog().getLastLogIndex(), 1u);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 1u);
    EXPECT_FALSE(recovered.getLog().getEntry(2).has_value());
}

TEST_F(RaftPersistenceTest, SnapshotCompactionRecoversAnchorAndCommitIndex) {
    {
        RaftLog log(journal_path_.string());
        for (uint64_t index = 1; index <= 3; ++index) {
            log.append(LogEntry{1, index, "entry", index});
        }
        log.setCommitIndex(3);
        log.compactUpTo(2, 1);
    }

    RaftLog recovered(journal_path_.string());
    EXPECT_EQ(recovered.getSnapshotIndex(), 2u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 1u);
    EXPECT_EQ(recovered.getCommitIndex(), 3u);
    EXPECT_TRUE(recovered.hasEntry(2, 1));
    EXPECT_FALSE(recovered.getEntry(1).has_value());
    EXPECT_TRUE(recovered.getEntry(3).has_value());
}

TEST_F(RaftPersistenceTest, RemoteSnapshotInstallPreservesMatchingSuffixAcrossRestart) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftLog log(config.persistence_path);
        log.persistHardState(3, {});
        log.append(LogEntry{1, 1, "entry-1", 1});
        log.append(LogEntry{2, 2, "entry-2", 2});
        log.append(LogEntry{2, 3, "entry-3", 3});
        log.append(LogEntry{3, 4, "entry-4", 4});
        log.setCommitIndex(3);
    }
    {
        RaftState state(config);
        const auto& log = state.getLog();
        ASSERT_TRUE(state.installSnapshotFromLeader("node1", 3, 2, 2));
        EXPECT_EQ(state.getSnapshotIndex(), 2u);
        EXPECT_EQ(state.getSnapshotTerm(), 2u);
        EXPECT_EQ(log.getCommitIndex(), 3u);
        EXPECT_TRUE(log.hasEntry(2, 2));
        EXPECT_FALSE(log.getEntry(2).has_value());
        ASSERT_TRUE(log.getEntry(3).has_value());
        EXPECT_EQ(log.getEntry(3)->command, "entry-3");
        ASSERT_TRUE(log.getEntry(4).has_value());
        EXPECT_EQ(log.getEntry(4)->command, "entry-4");
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getSnapshotIndex(), 2u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 2u);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 3u);
    EXPECT_TRUE(recovered.getLog().hasEntry(2, 2));
    EXPECT_TRUE(recovered.getLog().getEntry(3).has_value());
    EXPECT_TRUE(recovered.getLog().getEntry(4).has_value());
}

TEST_F(RaftPersistenceTest, RemoteSnapshotInstallCanAdvancePastLocalTail) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftLog log(config.persistence_path);
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, "committed", 1});
        log.append(LogEntry{1, 2, "uncommitted", 2});
        log.setCommitIndex(1);
    }
    {
        RaftState state(config);
        const auto& log = state.getLog();
        ASSERT_TRUE(state.installSnapshotFromLeader("node1", 3, 5, 3));
        EXPECT_EQ(state.getSnapshotIndex(), 5u);
        EXPECT_EQ(state.getSnapshotTerm(), 3u);
        EXPECT_EQ(log.getCommitIndex(), 5u);
        EXPECT_EQ(log.getLastLogIndex(), 5u);
        EXPECT_TRUE(log.hasEntry(5, 3));
        EXPECT_FALSE(log.getEntry(1).has_value());
        EXPECT_FALSE(log.getEntry(2).has_value());
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getSnapshotIndex(), 5u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 3u);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 5u);
    EXPECT_TRUE(recovered.getLog().hasEntry(5, 3));
    EXPECT_FALSE(recovered.getLog().getEntry(1).has_value());
}

TEST_F(RaftPersistenceTest, RemoteSnapshotInstallRejectsCommittedConflictWithoutChangingState) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftLog log(config.persistence_path);
        log.persistHardState(2, {});
        log.append(LogEntry{1, 1, "entry-1", 1});
        log.append(LogEntry{2, 2, "entry-2", 2});
        log.setCommitIndex(2);
    }
    {
        RaftState state(config);
        const auto& log = state.getLog();
        state.compactLogForSnapshot(1, 1);

        EXPECT_THROW(
            static_cast<void>(
                state.installSnapshotFromLeader("node1", 3, 2, 3)),
            std::runtime_error);
        EXPECT_FALSE(state.installSnapshotFromLeader("node1", 3, 0, 0));
        EXPECT_FALSE(state.installSnapshotFromLeader("node1", 3, 1, 2));
        EXPECT_EQ(state.getCurrentTerm(), 2u);
        EXPECT_EQ(state.getSnapshotIndex(), 1u);
        EXPECT_EQ(state.getSnapshotTerm(), 1u);
        EXPECT_EQ(log.getCommitIndex(), 2u);
        ASSERT_TRUE(log.getEntry(2).has_value());
        EXPECT_EQ(log.getEntry(2)->command, "entry-2");
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 2u);
    ASSERT_TRUE(recovered.getLog().getEntry(2).has_value());
    EXPECT_EQ(recovered.getLog().getEntry(2)->command, "entry-2");
}

TEST_F(RaftPersistenceTest, LaterSnapshotRejectsTermBehindCommittedBoundaryAcrossRestart) {
    // Exercise both an un-compacted prefix and committed boundaries in or
    // beyond the snapshot anchor. A higher uncommitted term is not the bound.
    for (const int compact_to : {0, 1, 2}) {
        SCOPED_TRACE(compact_to);
        RaftConfig config;
        config.node_id = "node2";
        config.cluster_members = {"node1", "node2", "node3"};
        config.persistence_path = (directory_ /
            ("committed-term-" + std::to_string(compact_to) + ".wal")).string();
        {
            RaftLog log(config.persistence_path);
            log.persistHardState(4, "node2");
            log.append(LogEntry{1, 1, "first"});
            log.append(LogEntry{3, 2, "committed"});
            log.append(LogEntry{4, 3, "uncommitted"});
            log.setCommitIndex(2);
            if (compact_to != 0) {
                log.compactUpTo(compact_to, compact_to == 1 ? 1 : 3);
            }
        }
        std::ifstream before_file(config.persistence_path, std::ios::binary);
        const std::string before((std::istreambuf_iterator<char>(before_file)), {});
        before_file.close();
        {
            RaftState state(config);
            for (const uint64_t index : {3u, 5u}) {
                SCOPED_TRACE(index);
                EXPECT_THROW(
                    static_cast<void>(state.installSnapshotFromLeader("node1", 5, index, 2)),
                    std::runtime_error);
            }
            EXPECT_EQ(state.getCurrentTerm(), 4u);
            EXPECT_EQ(state.getVotedFor(), "node2");
            EXPECT_EQ(state.getSnapshotIndex(), static_cast<uint64_t>(compact_to));
            EXPECT_EQ(state.getLog().getCommitIndex(), 2u);
            ASSERT_TRUE(state.getLog().getEntry(3).has_value());
            EXPECT_EQ(state.getLog().getEntry(3)->command, "uncommitted");
        }
        std::ifstream after_file(config.persistence_path, std::ios::binary);
        const std::string after((std::istreambuf_iterator<char>(after_file)), {});
        EXPECT_EQ(after, before);
        after_file.close();
        {
            RaftState recovered(config);
            EXPECT_EQ(recovered.getCurrentTerm(), 4u);
            EXPECT_EQ(recovered.getVotedFor(), "node2");
            EXPECT_EQ(recovered.getSnapshotIndex(), static_cast<uint64_t>(compact_to));
            EXPECT_EQ(recovered.getLog().getCommitIndex(), 2u);
            ASSERT_TRUE(recovered.getLog().getEntry(3).has_value());
            EXPECT_EQ(recovered.getLog().getEntry(3)->term, 4u);
            EXPECT_THROW(
                static_cast<void>(recovered.installSnapshotFromLeader("node1", 5, 5, 2)),
                std::runtime_error);
            EXPECT_EQ(recovered.getCurrentTerm(), 4u);
            EXPECT_EQ(recovered.getVotedFor(), "node2");
            EXPECT_EQ(recovered.getLog().getCommitIndex(), 2u);
        }
        {
            RaftState recovered(config);
            // Equal to the committed term is allowed even though an
            // uncommitted suffix has a higher term.
            ASSERT_TRUE(recovered.installSnapshotFromLeader("node1", 5, 5, 3));
        }
        RaftState installed(config);
        EXPECT_EQ(installed.getSnapshotIndex(), 5u);
        EXPECT_EQ(installed.getSnapshotTerm(), 3u);
        EXPECT_EQ(installed.getLog().getCommitIndex(), 5u);
    }
}

TEST_F(RaftPersistenceTest, SnapshotInstallFromLeaderPersistsAnchorAndNewTermTogether) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftState follower(config);
        follower.becomeCandidate();
        ASSERT_EQ(follower.getCurrentTerm(), 1u);
        ASSERT_EQ(follower.getVotedFor(), "node2");

        ASSERT_TRUE(follower.installSnapshotFromLeader("node1", 2, 5, 1));
        EXPECT_EQ(follower.getCurrentTerm(), 2u);
        EXPECT_TRUE(follower.getVotedFor().empty());
        EXPECT_EQ(follower.getLeaderId(), "node1");
        EXPECT_EQ(follower.getSnapshotIndex(), 5u);
        EXPECT_EQ(follower.getSnapshotTerm(), 1u);
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 2u);
    EXPECT_TRUE(recovered.getVotedFor().empty());
    EXPECT_EQ(recovered.getSnapshotIndex(), 5u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 1u);
    EXPECT_EQ(recovered.getLog().getCommitIndex(), 5u);
}

TEST_F(RaftPersistenceTest, SameTermSnapshotInstallPreservesPriorVoteAcrossRestart) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    {
        RaftState follower(config);
        follower.becomeCandidate();
        ASSERT_EQ(follower.getCurrentTerm(), 1u);
        ASSERT_EQ(follower.getVotedFor(), "node2");
        ASSERT_TRUE(follower.installSnapshotFromLeader("node1", 1, 5, 1));
        EXPECT_EQ(follower.getCurrentTerm(), 1u);
        EXPECT_EQ(follower.getVotedFor(), "node2");
        EXPECT_EQ(follower.getLeaderId(), "node1");
    }

    RaftState recovered(config);
    EXPECT_EQ(recovered.getCurrentTerm(), 1u);
    EXPECT_EQ(recovered.getVotedFor(), "node2");
    EXPECT_EQ(recovered.getSnapshotIndex(), 5u);
    EXPECT_EQ(recovered.getSnapshotTerm(), 1u);
    VoteRequest request;
    request.term = 1;
    request.candidate_id = "node3";
    request.last_log_index = 5;
    request.last_log_term = 1;
    EXPECT_FALSE(recovered.handleVoteRequest(request).vote_granted);
}

TEST_F(RaftPersistenceTest, SnapshotInstallFromLeaderRejectsStaleAndNonMemberRequests) {
    RaftConfig config;
    config.node_id = "node2";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();

    RaftState follower(config);
    follower.becomeCandidate();
    ASSERT_EQ(follower.getCurrentTerm(), 1u);

    EXPECT_FALSE(follower.installSnapshotFromLeader("node1", 0, 3, 0));
    EXPECT_FALSE(follower.installSnapshotFromLeader("unknown", 2, 3, 1));
    EXPECT_FALSE(follower.installSnapshotFromLeader("node2", 2, 3, 1));
    EXPECT_FALSE(follower.installSnapshotFromLeader("node1", 2, 0, 0));
    EXPECT_FALSE(follower.installSnapshotFromLeader("node1", 2, 3, 0));
    EXPECT_FALSE(follower.installSnapshotFromLeader("node1", 1, 3, 2));
    EXPECT_EQ(follower.getCurrentTerm(), 1u);
    EXPECT_EQ(follower.getVotedFor(), "node2");
    EXPECT_EQ(follower.getSnapshotIndex(), 0u);
    EXPECT_EQ(follower.getLog().getCommitIndex(), 0u);

    RaftConfig volatile_config;
    volatile_config.node_id = "node2";
    volatile_config.cluster_members = {"node1", "node2", "node3"};
    RaftState volatile_follower(volatile_config);
    EXPECT_FALSE(volatile_follower.installSnapshotFromLeader("node1", 1, 3, 1));
}

TEST_F(RaftPersistenceTest, SnapshotPayloadAndCompactedJournalRecoverTogether) {
    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory_ / "snapshots").string();
    const std::vector<uint8_t> snapshot_payload{'s', 't', 'a', 't', 'e'};
    {
        RaftLog log(journal_path_.string());
        log.append(LogEntry{1, 1, "entry-1", 1});
        log.append(LogEntry{1, 2, std::string(4096, 'x'), 2});
        log.setCommitIndex(2);
        RaftSnapshotManager snapshots(snapshot_config);
        ASSERT_TRUE(snapshots.createAndInstall(log, 1, 1, snapshot_payload));
        EXPECT_TRUE(snapshots.createAndInstall(log, 1, 1, snapshot_payload));
        EXPECT_FALSE(snapshots.createAndInstall(log, 1, 1, {'o', 't', 'h', 'e', 'r'}));
        EXPECT_FALSE(snapshots.createAndInstall(
            log, 1, 1, snapshot_payload, {{"extra", {'x'}}}));
    }

    RaftLog recovered(journal_path_.string());
    EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
    EXPECT_EQ(recovered.getCommitIndex(), 2u);
    EXPECT_FALSE(recovered.getEntry(1).has_value());
    ASSERT_TRUE(recovered.getEntry(2).has_value());
    EXPECT_EQ(recovered.getEntry(2)->command.size(), 4096u);

    RaftSnapshotManager recovered_snapshots(snapshot_config);
    const auto snapshot = recovered_snapshots.loadLatestSnapshot();
    ASSERT_TRUE(snapshot.has_value());
    EXPECT_EQ(snapshot->snapshot_index, 1u);
    EXPECT_EQ(snapshot->uncompressed_size, snapshot_payload.size());
    EXPECT_EQ(snapshot->checksum,
              "4ba69735ca53765ed6a709edb56c6ea236b7193a3b29a6b390c346f0f4340e4e");
}

TEST_F(RaftPersistenceTest, ConcurrentSnapshotManagersCannotReplaceSameIndex) {
    RaftSnapshotManager::Config config;
    config.snapshot_directory = (directory_ / "concurrent-snapshots").string();
    RaftSnapshotManager first(config);
    RaftSnapshotManager second(config);
    RaftLog first_log((directory_ / "first.wal").string());
    RaftLog second_log((directory_ / "second.wal").string());
    first_log.append(LogEntry{1, 1, "first", 1});
    second_log.append(LogEntry{1, 1, "second", 1});
    first_log.setCommitIndex(1);
    second_log.setCommitIndex(1);
    std::promise<void> start;
    auto ready = start.get_future().share();
    auto first_result = std::async(std::launch::async, [&] {
        ready.wait();
        return first.createAndInstall(first_log, 1, 1, {'o', 'n', 'e'});
    });
    auto second_result = std::async(std::launch::async, [&] {
        ready.wait();
        return second.createAndInstall(second_log, 1, 1, {'t', 'w', 'o', '!'});
    });
    start.set_value();
    const bool first_installed = first_result.get();
    const bool second_installed = second_result.get();
    EXPECT_NE(first_installed, second_installed);
    const auto installed = first.loadSnapshot(1);
    ASSERT_TRUE(installed.has_value());
    EXPECT_EQ(installed->uncompressed_size, first_installed ? 3u : 4u);
    EXPECT_EQ(first_log.getSnapshotIndex(), first_installed ? 1u : 0u);
    EXPECT_EQ(second_log.getSnapshotIndex(), second_installed ? 1u : 0u);
}

TEST_F(RaftPersistenceTest, SnapshotPublishedDuringPendingApplyCanBeRetried) {
    RaftConfig config;
    config.node_id = "node1";
    config.cluster_members = {"node1", "node2", "node3"};
    config.persistence_path = journal_path_.string();
    RaftState state(config);
    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory_ / "snapshot-retry").string();
    RaftSnapshotManager snapshots(snapshot_config);
    const std::vector<uint8_t> payload{'s', 't', 'a', 't', 'e'};
    std::promise<void> entered;
    auto apply_ready = entered.get_future();
    std::promise<void> release;
    auto release_apply = release.get_future().share();
    state.setCommittedEntriesCallback([&](const RaftLog&, std::string&) {
        entered.set_value();
        release_apply.wait();
        return true;
    });
    AppendEntriesRequest request{};
    request.term = 1;
    request.leader_id = "node2";
    request.entries.emplace_back(1, 1, "committed");
    request.leader_commit = 1;
    auto pending = std::async(std::launch::async, [&] {
        return state.handleAppendEntries(request);
    });
    if (apply_ready.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
        release.set_value();
        pending.wait();
        FAIL() << "follower apply did not start";
    }

    EXPECT_FALSE(snapshots.createAndInstall(state, 1, 1, payload));
    EXPECT_TRUE(snapshots.loadSnapshot(1).has_value());
    EXPECT_EQ(state.getSnapshotIndex(), 0u);
    release.set_value();
    EXPECT_TRUE(pending.get().success);
    EXPECT_TRUE(snapshots.createAndInstall(state, 1, 1, payload));
    EXPECT_EQ(state.getSnapshotIndex(), 1u);
}

TEST_F(RaftPersistenceTest, TransferredSnapshotIsValidatedAndInstalledIdempotently) {
    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "source-snapshots").string();
    source_config.chunk_size_bytes = 16;
    RaftSnapshotManager source(source_config);

    RaftLog source_log((directory_ / "source.wal").string());
    source_log.append(LogEntry{1, 1, "committed", 1});
    source_log.setCommitIndex(1);
    const std::vector<uint8_t> payload{'r', 'a', 'f', 't', '-', 's', 't', 'a', 't', 'e'};
    RaftSnapshotExtensions extensions{
        {"decision-state", std::vector<uint8_t>{'d', 'e', 'c', 'i', 's', 'i', 'o', 'n'}}};
    ASSERT_TRUE(source.createAndInstall(
        source_log, 1, 1, payload, extensions));

    std::vector<uint8_t> snapshot_file;
    std::vector<RaftSnapshotChunk> chunks;
    const auto chunk_count = source.getChunkCount(1);
    ASSERT_GT(chunk_count, 0u);
    for (size_t chunk_index = 0; chunk_index < chunk_count; ++chunk_index) {
        const auto chunk = source.getChunk(1, chunk_index);
        ASSERT_TRUE(chunk.has_value());
        EXPECT_EQ(chunk->chunk_index, chunk_index);
        EXPECT_EQ(chunk->total_chunks, chunk_count);
        chunks.push_back(*chunk);
        snapshot_file.insert(
            snapshot_file.end(), chunk->data.begin(), chunk->data.end());
    }

    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "target-snapshots").string();
    target_config.max_transfer_bytes = snapshot_file.size();
    RaftSnapshotManager target(target_config);

    ASSERT_TRUE(target.installTransferredSnapshot(1, 1, chunks));
    ASSERT_TRUE(target.installTransferredSnapshot(1, 1, chunks));
    for (const auto& entry : std::filesystem::directory_iterator(target_config.snapshot_directory)) {
        EXPECT_FALSE(entry.is_directory()) << entry.path();
    }
    const auto installed = target.loadSnapshot(1);
    ASSERT_TRUE(installed.has_value());
    EXPECT_EQ(installed->snapshot_index, 1u);
    EXPECT_EQ(installed->snapshot_term, 1u);
    ASSERT_EQ(installed->extensions.size(), 1u);
    EXPECT_EQ(installed->extensions.at("decision-state"), extensions.at("decision-state"));

    RaftLog target_log((directory_ / "target.wal").string());
    target_log.append(LogEntry{1, 1, "committed", 1});
    target_log.setCommitIndex(1);
    EXPECT_FALSE(target.createAndInstall(target_log, 1, 1, {'b', 'a', 'd'}, extensions));
    EXPECT_TRUE(target.createAndInstall(target_log, 1, 1, payload, extensions));
    EXPECT_EQ(target_log.getSnapshotIndex(), 1u);

    auto corrupted_file = snapshot_file;
    corrupted_file.back() ^= 0xFF;
    EXPECT_FALSE(target.installTransferredSnapshot(1, 1, corrupted_file));
    auto corrupted_chunks = chunks;
    corrupted_chunks.back().data.back() ^= 0xFF;
    EXPECT_FALSE(target.installTransferredSnapshot(1, 1, corrupted_chunks));
    const auto unchanged = target.loadSnapshot(1);
    ASSERT_TRUE(unchanged.has_value());
    EXPECT_EQ(unchanged->extensions.at("decision-state"), extensions.at("decision-state"));
    EXPECT_FALSE(target.installTransferredSnapshot(2, 1, snapshot_file));
    for (const auto& entry : std::filesystem::directory_iterator(target_config.snapshot_directory)) {
        EXPECT_FALSE(entry.is_directory()) << entry.path();
    }

    auto reordered_chunks = chunks;
    if (reordered_chunks.size() > 1) {
        std::swap(reordered_chunks[0], reordered_chunks[1]);
        RaftSnapshotManager::Config invalid_config;
        invalid_config.snapshot_directory =
            (directory_ / "reordered-snapshots").string();
        RaftSnapshotManager invalid(invalid_config);
        EXPECT_FALSE(invalid.installTransferredSnapshot(1, 1, reordered_chunks));
        auto truncated_chunks = chunks;
        truncated_chunks.pop_back();
        EXPECT_FALSE(invalid.installTransferredSnapshot(1, 1, truncated_chunks));
        auto invalid_final_marker = chunks;
        invalid_final_marker.front().last_chunk = true;
        EXPECT_FALSE(invalid.installTransferredSnapshot(1, 1, invalid_final_marker));
        EXPECT_FALSE(invalid.loadSnapshot(1).has_value());
    }

    RaftSnapshotManager::Config limited_config;
    limited_config.snapshot_directory = (directory_ / "limited-snapshots").string();
    limited_config.max_transfer_bytes = snapshot_file.size() - 1;
    RaftSnapshotManager limited(limited_config);
    EXPECT_FALSE(limited.installTransferredSnapshot(1, 1, snapshot_file));
    EXPECT_FALSE(limited.installTransferredSnapshot(1, 1, chunks));
    EXPECT_FALSE(limited.loadSnapshot(1).has_value());

    RaftSnapshotManager::Config unavailable_config;
    unavailable_config.snapshot_directory = (directory_ / "unavailable-snapshots").string();
    RaftSnapshotManager unavailable(unavailable_config);
    ASSERT_TRUE(std::filesystem::remove(unavailable_config.snapshot_directory));
    EXPECT_FALSE(unavailable.installTransferredSnapshot(1, 1, snapshot_file));
    EXPECT_FALSE(std::filesystem::exists(unavailable_config.snapshot_directory));
}

TEST_F(RaftPersistenceTest, EmptyTransferredSnapshotStillVerifiesApplicationChecksum) {
    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "empty-source").string();
    source_config.chunk_size_bytes = 16;
    RaftSnapshotManager source(source_config);

    RaftLog source_log((directory_ / "empty-source.wal").string());
    source_log.append(LogEntry{1, 1, "committed", 1});
    source_log.setCommitIndex(1);
    ASSERT_TRUE(source.createAndInstall(
        source_log, 1, 1, std::vector<uint8_t>{}));

    std::vector<uint8_t> snapshot_file;
    for (size_t chunk_index = 0; chunk_index < source.getChunkCount(1); ++chunk_index) {
        const auto chunk = source.getChunk(1, chunk_index);
        ASSERT_TRUE(chunk.has_value());
        snapshot_file.insert(
            snapshot_file.end(), chunk->data.begin(), chunk->data.end());
    }
    ASSERT_GT(snapshot_file.size(), 36u);
    snapshot_file[36] ^= 0xFF;

    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "empty-target").string();
    RaftSnapshotManager target(target_config);
    EXPECT_FALSE(target.installTransferredSnapshot(1, 1, snapshot_file));
    EXPECT_FALSE(target.loadSnapshot(1).has_value());
}

TEST_F(RaftPersistenceTest, TransferredSnapshotRejectsUncompressedPayloadOverLimit) {
    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "bounded-source").string();
    source_config.chunk_size_bytes = 16;
    RaftSnapshotManager source(source_config);

    RaftLog source_log((directory_ / "bounded-source.wal").string());
    source_log.append(LogEntry{1, 1, "committed", 1});
    source_log.setCommitIndex(1);
    const std::vector<uint8_t> payload(256, static_cast<uint8_t>('z'));
    ASSERT_TRUE(source.createAndInstall(source_log, 1, 1, payload));

    std::vector<RaftSnapshotChunk> chunks;
    for (size_t chunk_index = 0; chunk_index < source.getChunkCount(1); ++chunk_index) {
        const auto chunk = source.getChunk(1, chunk_index);
        ASSERT_TRUE(chunk.has_value());
        chunks.push_back(*chunk);
    }

    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "bounded-target").string();
    target_config.max_transfer_bytes = 1024 * 1024;
    target_config.max_uncompressed_snapshot_bytes = payload.size() - 1;
    RaftSnapshotManager target(target_config);

    EXPECT_FALSE(target.installTransferredSnapshot(1, 1, chunks));
    EXPECT_FALSE(target.loadSnapshot(1).has_value());
}

TEST_F(RaftPersistenceTest, SnapshotRetentionPreservesInstalledAnchorOverNewerTransfer) {
    RaftSnapshotManager::Config source_config;
    source_config.snapshot_directory = (directory_ / "retention-source").string();
    RaftSnapshotManager source(source_config);
    RaftLog source_log((directory_ / "retention-source.wal").string());
    source_log.append(LogEntry{1, 1, "one", 1});
    source_log.append(LogEntry{1, 2, "two", 2});
    source_log.append(LogEntry{1, 3, "three", 3});
    source_log.setCommitIndex(3);
    ASSERT_TRUE(source.createAndInstall(source_log, 1, 1, {'o', 'l', 'd'}));
    ASSERT_TRUE(source.createAndInstall(source_log, 3, 1, {'n', 'e', 'w'}));

    RaftSnapshotManager::Config target_config;
    target_config.snapshot_directory = (directory_ / "retention-target").string();
    target_config.max_snapshots = 1;
    RaftSnapshotManager target(target_config);
    for (const uint64_t index : {1u, 3u}) {
        const auto incoming = source.getChunk(index, 0);
        ASSERT_TRUE(incoming.has_value());
        ASSERT_EQ(incoming->total_chunks, 1u);
        ASSERT_TRUE(target.installTransferredSnapshot(index, 1, incoming->data));
    }

    const auto target_journal = (directory_ / "retention-target.wal").string();
    {
        RaftLog target_log(target_journal);
        target_log.append(LogEntry{1, 1, "one", 1});
        target_log.append(LogEntry{1, 2, "two", 2});
        target_log.setCommitIndex(2);
        ASSERT_TRUE(target.createAndInstall(target_log, 2, 1, {'c', 'u', 'r'}));
        EXPECT_EQ(target_log.getSnapshotIndex(), 2u);
    }
    RaftLog recovered(target_journal);
    EXPECT_EQ(recovered.getSnapshotIndex(), 2u);
    EXPECT_TRUE(target.loadSnapshot(recovered.getSnapshotIndex()).has_value());
    EXPECT_FALSE(target.loadSnapshot(1).has_value());
    EXPECT_TRUE(target.loadSnapshot(3).has_value());
}

TEST_F(RaftPersistenceTest, SnapshotRetentionRejectsZeroCapacity) {
    RaftSnapshotManager::Config config;
    config.snapshot_directory = (directory_ / "zero-retention").string();
    config.max_snapshots = 0;
    EXPECT_THROW(RaftSnapshotManager manager(config), std::invalid_argument);
}

TEST_F(RaftPersistenceTest, SnapshotMetadataDoesNotCompactUntilCompactionIsRequested) {
    {
        RaftLog log(journal_path_.string());
        log.append(LogEntry{1, 1, "entry-1", 1});
        log.append(LogEntry{1, 2, "entry-2", 2});
        log.setCommitIndex(2);
        log.setSnapshotMeta(1, 1);
        ASSERT_TRUE(log.getEntry(1).has_value());
    }

    RaftLog recovered(journal_path_.string());
    EXPECT_EQ(recovered.getSnapshotIndex(), 1u);
    EXPECT_TRUE(recovered.getEntry(1).has_value());
}

TEST_F(RaftPersistenceTest, TruncationRecoversWithoutDiscardingCommittedEntries) {
    {
        RaftLog log(journal_path_.string());
        log.append(LogEntry{1, 1, "committed", 1});
        log.append(LogEntry{1, 2, "obsolete", 2});
        log.setCommitIndex(1);
        log.truncateFrom(2);
    }

    RaftLog recovered(journal_path_.string());
    EXPECT_EQ(recovered.getCommitIndex(), 1u);
    EXPECT_TRUE(recovered.getEntry(1).has_value());
    EXPECT_FALSE(recovered.getEntry(2).has_value());
    EXPECT_THROW(recovered.truncateFrom(1), std::runtime_error);
}

TEST_F(RaftPersistenceTest, JournalHasExclusiveProcessOwnership) {
    auto owner = std::make_unique<RaftLog>(journal_path_.string());
    EXPECT_THROW(RaftLog(journal_path_.string()), std::runtime_error);
    owner.reset();
    EXPECT_NO_THROW(RaftLog(journal_path_.string()));
}

TEST_F(RaftPersistenceTest, CorruptJournalFailsClosed) {
    {
        std::ofstream corrupt(journal_path_, std::ios::binary);
        corrupt << "E|1|1|0|636d64|0000\n";
    }

    EXPECT_THROW(RaftLog(journal_path_.string()), std::runtime_error);
}

TEST_F(RaftPersistenceTest, IncompleteFinalRecordFailsClosed) {
    {
        std::ofstream incomplete(journal_path_, std::ios::binary);
        incomplete << "E|1|1|0|636d64";
    }

    EXPECT_THROW(RaftLog(journal_path_.string()), std::runtime_error);
}

TEST_F(RaftPersistenceTest, JournalPathThatIsDirectoryFailsClosed) {
    EXPECT_THROW(RaftLog(directory_.string()), std::runtime_error);
}

} // namespace
