#include "sharding/raft_consensus.h"
#include "sharding/raft_membership.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <string>
#include <vector>

namespace {

using themis::sharding::DatabaseGeneration;
using themis::sharding::RaftConfigurationFence;
using themis::sharding::RaftGroupId;
using themis::sharding::RaftMemberRole;
using themis::sharding::RaftMembershipMember;
using themis::sharding::RaftMembershipProtocolConfig;
using themis::sharding::RaftMembershipRecord;
using themis::sharding::RaftMembershipStateMachine;
using themis::sharding::RaftMembershipTransition;
using themis::sharding::RaftStorageNodeId;
using themis::sharding::RaftStorageTrustPolicy;
using themis::sharding::TrustPolicyIdentity;
using themis::sharding::decodeCanonicalRaftMembershipRecord;
using themis::sharding::encodeCanonicalRaftMembershipRecord;
using themis::sharding::encodeRaftMembershipCommand;
using themisdb::sharding::LogEntry;
using themisdb::sharding::RaftConsensus;
using themisdb::sharding::RaftConfig;
using themisdb::sharding::RaftLog;
using themisdb::sharding::RaftSnapshotManager;

const std::string kBinding(64, 'a');

RaftMembershipMember member(
    std::string node, std::string endpoint, char digest) {
    const auto san = node + ".example.test";
    return {
        RaftStorageNodeId{std::move(node)},
        std::move(endpoint),
        "x509_subject_alternative_name",
        san,
        std::string(64, digest)};
}

RaftMembershipMember namedMember(std::string node, char digest) {
    return member(node, node + ".example.test:50051", digest);
}

RaftMembershipRecord initialRecord(
    std::vector<std::string> voters,
    std::vector<std::string> learners = {}) {
    RaftMembershipRecord record{
        1,
        RaftGroupId{"group-a"},
        DatabaseGeneration{"generation-a"},
        1,
        0,
        std::string(64, '0'),
        std::string(64, '1'),
        RaftMembershipTransition::Stable,
        {TrustPolicyIdentity{"trust-a"}, 3},
        {},
        {},
        {voters.begin(), voters.end()},
        {learners.begin(), learners.end()},
        {}};
    std::vector<std::string> all = voters;
    all.insert(all.end(), learners.begin(), learners.end());
    std::sort(all.begin(), all.end());
    for (std::size_t index = 0; index < all.size(); ++index) {
        record.members.push_back(
            namedMember(all[index], static_cast<char>('b' + index)));
    }
    return record;
}

RaftMembershipProtocolConfig protocol(
    RaftMembershipRecord initial = initialRecord({"node-a", "node-b", "node-c"})) {
    return {
        RaftGroupId{"group-a"},
        DatabaseGeneration{"generation-a"},
        {TrustPolicyIdentity{"trust-a"}, 3},
        9,
        std::move(initial)};
}

std::filesystem::path uniquePath(std::string_view suffix) {
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           ("themis-membership-" + std::to_string(stamp) + std::string(suffix));
}

RaftConsensus::Config consensusConfig(
    const std::filesystem::path& journal,
    const std::string& node_id,
    const RaftMembershipProtocolConfig& membership) {
    RaftConsensus::Config result;
    result.raft_config.node_id = node_id;
    const auto replication =
        RaftMembershipStateMachine(membership).replicationMembers();
    result.raft_config.cluster_members =
        {replication.begin(), replication.end()};
    result.raft_config.persistence_path = journal.string();
    result.raft_config.journal_genesis_binding = kBinding;
    result.raft_config.allow_journal_genesis_bootstrap = true;
    result.raft_config.membership_protocol = membership;
    result.enable_partition_detection = false;
    result.raft_config.election_timeout_min_ms = 20;
    result.raft_config.election_timeout_max_ms = 40;
    return result;
}

TEST(RaftMembershipCommittedConfigTests, CanonicalCodecRejectsCorruption) {
    const auto record = initialRecord({"node-a", "node-b", "node-c"});
    const auto encoded = encodeCanonicalRaftMembershipRecord(record);
    EXPECT_EQ(decodeCanonicalRaftMembershipRecord(encoded), record);
    EXPECT_TRUE(encoded.starts_with(
        "{\"schema_version\":1,\"record_type\":\"raft_membership_configuration\""));

    EXPECT_THROW(
        (void)decodeCanonicalRaftMembershipRecord(
            "{\"schema_version\":1,\"schema_version\":1}"),
        std::invalid_argument);
    EXPECT_THROW(
        (void)decodeCanonicalRaftMembershipRecord(encoded + "x"),
        std::invalid_argument);
    auto unknown = encoded;
    unknown.insert(1, "\"unknown\":true,");
    EXPECT_THROW(
        (void)decodeCanonicalRaftMembershipRecord(unknown),
        std::invalid_argument);
    auto bad_version = record;
    bad_version.schema_version = 2;
    EXPECT_THROW((void)encodeCanonicalRaftMembershipRecord(bad_version),
                 std::invalid_argument);
}

TEST(RaftMembershipCommittedConfigTests, StableLearnerThenExactJointMajorities) {
    RaftMembershipStateMachine state(protocol());
    const auto learner = namedMember("node-d", 'f');
    auto learner_record = state.makeAddLearnerRecord(learner);
    EXPECT_EQ(learner_record.transition, RaftMembershipTransition::Stable);
    EXPECT_TRUE(learner_record.learners.contains("node-d"));
    EXPECT_EQ(state.roleOf("node-d"), RaftMemberRole::Removed);

    const auto path = uniquePath(".wal");
    std::error_code error;
    {
        RaftLog log(
            path.string(), kBinding, true, state.encodeDurableState());
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, encodeRaftMembershipCommand(learner_record)});
        log.setCommitIndex(1);
        state.applyCommittedEntries(log);
        EXPECT_EQ(state.roleOf("node-d"), RaftMemberRole::Learner);
        EXPECT_FALSE(state.hasQuorum({"node-a", "node-d"}));
        EXPECT_TRUE(state.hasQuorum({"node-a", "node-b"}));

        const auto joint = state.makePromoteLearnerRecord("node-d");
        log.append(LogEntry{1, 2, encodeRaftMembershipCommand(joint)});
        log.setCommitIndex(2);
        state.applyCommittedEntries(log);
        EXPECT_TRUE(state.isJoint());
        EXPECT_EQ(state.roleOf("node-d"), RaftMemberRole::Voter);
        EXPECT_FALSE(state.hasQuorum({"node-a", "node-b"}));
        EXPECT_TRUE(state.hasQuorum({"node-a", "node-b", "node-c"}));

        const auto final = state.makeFinalizeJointRecord();
        log.append(LogEntry{1, 3, encodeRaftMembershipCommand(final)});
        log.setCommitIndex(3);
        state.applyCommittedEntries(log);
        EXPECT_FALSE(state.isJoint());
        EXPECT_TRUE(state.hasQuorum({"node-a", "node-b", "node-d"}));
    }
    std::filesystem::remove(path, error);
    std::filesystem::remove(path.string() + ".lock", error);
}

TEST(RaftMembershipCommittedConfigTests, LearnerCannotVoteOrCampaign) {
    auto initial = initialRecord({"node-a"});
    initial.learners.insert("node-d");
    initial.members.push_back(namedMember("node-d", 'e'));
    std::sort(initial.members.begin(), initial.members.end(),
              [](const auto& left, const auto& right) {
                  return left.node_id.value() < right.node_id.value();
              });
    const auto config = protocol(std::move(initial));
    const auto path = uniquePath("-learner.wal");
    RaftConsensus consensus(consensusConfig(path, "node-d", config));
    EXPECT_FALSE(consensus.isLeader());
    consensus.getRaftState().becomeCandidate();
    EXPECT_FALSE(consensus.getRaftState().isCandidate());
    EXPECT_EQ(consensus.getRaftState().getCurrentTerm(), 0U);

    themisdb::sharding::VoteRequest vote{
        "node-a", 1, 0, 0,
        consensus.getRaftState().getConfigurationFence()};
    const auto response =
        consensus.getRaftState().handleVoteRequest(vote);
    EXPECT_FALSE(response.vote_granted);
    EXPECT_EQ(consensus.getRaftState().getCurrentTerm(), 0U);
}

TEST(RaftMembershipCommittedConfigTests,
       MembershipApplyPrecedesConsumerAndAppendAcknowledgement) {
    const auto membership = protocol(initialRecord({"node-a", "node-b"}));
    const auto path = uniquePath("-ack.wal");
    RaftConsensus follower(consensusConfig(path, "node-b", membership));
    bool consumer_ran = false;
    follower.setCommittedEntriesCallback(
        [&follower, &consumer_ran](
            const RaftLog&, std::string& error) {
            if (follower.membershipRole("node-d") !=
                RaftMemberRole::Learner) {
                error = "membership was not applied before consumer";
                return false;
            }
            consumer_ran = true;
            return true;
        });

    const auto state = follower.getRaftState().getMembershipStateMachine();
    ASSERT_NE(state, nullptr);
    const auto command = encodeRaftMembershipCommand(
        state->makeAddLearnerRecord(namedMember("node-d", 'e')));
    themisdb::sharding::AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node-a";
    request.leader_commit = 1;
    request.configuration_fence =
        follower.getRaftState().getConfigurationFence();
    request.entries.push_back(LogEntry{1, 1, command});
    const auto response =
        follower.getRaftState().handleAppendEntries(request);
    EXPECT_TRUE(response.success);
    EXPECT_TRUE(consumer_ran);
}

TEST(RaftMembershipCommittedConfigTests,
       IdempotentReplayAndBadEpochDigestOrFenceFailClosed) {
    RaftMembershipStateMachine state(protocol(initialRecord({"node-a"})));
    const auto path = uniquePath("-replay.wal");
    {
        RaftLog log(
            path.string(), kBinding, true, state.encodeDurableState());
        log.persistHardState(1, {});
        const auto record =
            state.makeAddLearnerRecord(namedMember("node-b", 'b'));
        log.append(LogEntry{1, 1, encodeRaftMembershipCommand(record)});
        log.setCommitIndex(1);
        state.applyCommittedEntries(log);
        EXPECT_NO_THROW(state.applyCommittedEntries(log));

        auto bad_epoch = record;
        bad_epoch.epoch += 5;
        EXPECT_THROW(state.applyCommittedEntry(
                         log, LogEntry{1, 2,
                                       encodeRaftMembershipCommand(bad_epoch)}),
                     std::invalid_argument);
    }

    auto fence = state.configurationFence();
    auto stale = fence;
    --stale.committed_epoch;
    EXPECT_THROW(state.requireFence(stale), std::invalid_argument);
    auto future = fence;
    future.committed_config_index += 1;
    EXPECT_THROW(state.requireFence(future), std::invalid_argument);
    auto conflict = fence;
    conflict.configuration_sha256[0] =
        conflict.configuration_sha256[0] == '0' ? '1' : '0';
    EXPECT_THROW(state.requireFence(conflict), std::invalid_argument);
}

TEST(RaftMembershipCommittedConfigTests,
       CrashAfterCommitBeforeApplyReopensByDeterministicReplay) {
    const auto config = protocol(initialRecord({"node-a"}));
    const auto state = std::make_shared<RaftMembershipStateMachine>(config);
    const auto path = uniquePath("-crash.wal");
    std::string command;
    {
        RaftLog log(
            path.string(), kBinding, true, state->encodeDurableState());
        log.persistHardState(1, {});
        command = encodeRaftMembershipCommand(
            state->makeAddLearnerRecord(namedMember("node-b", 'b')));
        log.append(LogEntry{1, 1, command});
        log.setCommitIndex(1);
    }

    const auto cfg = consensusConfig(path, "node-a", config);
    RaftConsensus reopened(cfg);
    EXPECT_EQ(reopened.membershipRole("node-b"), RaftMemberRole::Learner);
    EXPECT_EQ(
        reopened.getRaftState().getMembershipStateMachine()
            ->appliedState().applied_index,
        1U);
}

TEST(RaftMembershipCommittedConfigTests,
       CrashAfterApplyReopensExactCursorWithoutDuplication) {
    const auto config = protocol(initialRecord({"node-a"}));
    RaftMembershipStateMachine state(config);
    const auto path = uniquePath("-applied.wal");
    {
        RaftLog log(
            path.string(), kBinding, true, state.encodeDurableState());
        log.persistHardState(1, {});
        log.append(LogEntry{
            1, 1,
            encodeRaftMembershipCommand(
                state.makeAddLearnerRecord(namedMember("node-b", 'b')))});
        log.setCommitIndex(1);
        state.applyCommittedEntries(log);
    }
    RaftConsensus reopened(consensusConfig(path, "node-a", config));
    EXPECT_EQ(
        reopened.getRaftState().getMembershipStateMachine()
            ->appliedState().applied_index,
        1U);
    EXPECT_EQ(reopened.membershipRole("node-b"), RaftMemberRole::Learner);
}

TEST(RaftMembershipCommittedConfigTests,
       ProtocolSnapshotRejectsMissingMembershipExtension) {
    const auto config = protocol(initialRecord({"node-a"}));
    RaftMembershipStateMachine state(config);
    const auto path = uniquePath("-snapshot.wal");
    const auto snapshots_path = uniquePath("-snapshots");
    {
        RaftLog log(
            path.string(), kBinding, true, state.encodeDurableState());
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, "ordinary"});
        log.setCommitIndex(1);
        RaftSnapshotManager snapshots(
            RaftSnapshotManager::Config{snapshots_path.string()});
        ASSERT_TRUE(snapshots.createAndInstall(
            log, 1, 1, std::vector<std::uint8_t>{'x'}));
    }
    RaftConsensus reopened(consensusConfig(path, "node-a", config));
    RaftSnapshotManager snapshots(
        RaftSnapshotManager::Config{snapshots_path.string()});
    EXPECT_THROW(
        (void)reopened.restoreCommittedEntryConsumerSnapshot(snapshots),
        std::runtime_error);
}

TEST(RaftMembershipCommittedConfigTests,
       ExistingStaticJournalIsNeverAdoptedAsProtocol) {
    const auto path = uniquePath("-static.wal");
    {
        RaftLog log(path.string(), kBinding, true);
        log.persistHardState(1, {});
    }
    EXPECT_THROW(
        (void)RaftConsensus(
            consensusConfig(path, "node-a",
                            protocol(initialRecord({"node-a"})))),
        std::runtime_error);
}

}  // namespace
