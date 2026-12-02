#include "sharding/raft_consensus.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <thread>
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <future>
#include <mutex>
#include <system_error>

using namespace themisdb::sharding;
using namespace std::chrono_literals;

class RaftConsensusTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        persistence_directory_ = std::filesystem::temp_directory_path() /
            ("themis_raft_consensus_" + std::to_string(nonce));
        std::filesystem::create_directories(persistence_directory_);
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(persistence_directory_, error);
    }

    RaftConsensus::Config createConfig(const std::string& node_id, 
                                      const std::vector<std::string>& members) {
        RaftConsensus::Config config;
        config.raft_config.node_id = node_id;
        config.raft_config.cluster_members = members;
        config.raft_config.persistence_path = (persistence_directory_ / "raft.wal").string();
        config.raft_config.election_timeout_min_ms = 50;
        config.raft_config.election_timeout_max_ms = 100;
        config.raft_config.heartbeat_interval_ms = 20;
        config.heartbeat_timeout = 500ms;
        config.partition_detection_interval = 200ms;
        config.enable_partition_detection = true;
        config.enable_split_brain_prevention = true;
        return config;
    }

    void electLeader(RaftConsensus& consensus) {
        auto& state = consensus.getRaftState();
        state.becomeCandidate();
        state.receiveVote("node2", true, state.getCurrentTerm());
        ASSERT_TRUE(state.isLeader());
    }

    std::filesystem::path persistence_directory_;
};

TEST_F(RaftConsensusTest, InitialState) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    EXPECT_FALSE(consensus.isLeader());
    EXPECT_EQ(consensus.getCurrentTerm(), 0);
}

TEST_F(RaftConsensusTest, StartStop) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    consensus.start();
    std::this_thread::sleep_for(100ms);
    
    consensus.stop();
    // Should not crash
}

TEST_F(RaftConsensusTest, ElectionRequestsAndCountsPeerVote) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.raft_config.election_timeout_min_ms = 10;
    config.raft_config.election_timeout_max_ms = 10;
    RaftConsensus consensus(config);

    std::atomic<int> vote_requests{0};
    std::atomic<bool> request_valid{true};
    consensus.setVoteRequestCallback([&](const std::string& voter_id,
                                         const VoteRequest& request) {
        vote_requests.fetch_add(1);
        if (voter_id.empty() || request.candidate_id != "node1" ||
            request.term == 0 || request.last_log_index != 0 ||
            request.last_log_term != 0) {
            request_valid.store(false);
        }
        return VoteResponse{voter_id, request.term, true, {}};
    });

    consensus.start();
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (!consensus.isLeader() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    const bool became_leader = consensus.isLeader();
    consensus.stop();

    EXPECT_TRUE(became_leader);
    EXPECT_GT(vote_requests.load(), 0);
    EXPECT_TRUE(request_valid.load());
}

TEST_F(RaftConsensusTest, ElectionRejectsVoteReportedByDifferentPeer) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.raft_config.election_timeout_min_ms = 10;
    config.raft_config.election_timeout_max_ms = 10;
    RaftConsensus consensus(config);

    std::atomic<int> vote_requests{0};
    consensus.setVoteRequestCallback([&](const std::string& voter_id,
                                         const VoteRequest& request) {
        vote_requests.fetch_add(1);
        const auto claimed_voter = voter_id == "node2" ? "node3" : "node2";
        return VoteResponse{claimed_voter, request.term, true, {}};
    });

    consensus.start();
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (vote_requests.load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    std::this_thread::sleep_for(100ms);
    const bool became_leader = consensus.isLeader();
    consensus.stop();

    EXPECT_GT(vote_requests.load(), 0);
    EXPECT_FALSE(became_leader);
}

TEST_F(RaftConsensusTest, MultiNodeElectionRequiresDurableLocalJournal) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.raft_config.persistence_path.clear();
    config.raft_config.election_timeout_min_ms = 10;
    config.raft_config.election_timeout_max_ms = 10;
    RaftConsensus consensus(config);

    std::atomic<int> vote_requests{0};
    consensus.setVoteRequestCallback([&](const std::string& voter_id,
                                         const VoteRequest& request) {
        vote_requests.fetch_add(1);
        return VoteResponse{voter_id, request.term, true, {}};
    });

    consensus.start();
    std::this_thread::sleep_for(150ms);
    const bool became_leader = consensus.isLeader();
    consensus.stop();

    EXPECT_FALSE(became_leader);
    EXPECT_EQ(vote_requests.load(), 0);
}

TEST_F(RaftConsensusTest, ProposeWhenNotLeader) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    auto future = consensus.propose("test_command");
    auto result = future.get();
    
    EXPECT_FALSE(result);  // Not leader, should fail
}

TEST_F(RaftConsensusTest, StopFencesProposalsUntilStartReenablesThem) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.raft_config.election_timeout_min_ms = 5000;
    config.raft_config.election_timeout_max_ms = 5000;
    RaftConsensus consensus(config);
    electLeader(consensus);

    std::atomic<int> replication_calls{0};
    consensus.setReplicationCallback(
        [&](const std::string&, const AppendEntriesRequest& request) {
            replication_calls.fetch_add(1);
            return AppendEntriesResponse{
                request.term, true,
                request.entries.empty() ? request.prev_log_index
                                        : request.entries.back().index};
        });

    // The existing proposal-before-first-start behavior remains supported.
    EXPECT_TRUE(consensus.proposeWithIndex("before-first-start").has_value());
    const auto calls_before_stop = replication_calls.load();

    consensus.stop();
    EXPECT_FALSE(consensus.proposeWithIndex("after-stop").has_value());
    EXPECT_FALSE(consensus.propose("future-after-stop").get());
    EXPECT_EQ(replication_calls.load(), calls_before_stop);

    consensus.start();
    EXPECT_TRUE(consensus.proposeWithIndex("after-restart").has_value());
    EXPECT_GT(replication_calls.load(), calls_before_stop);
    consensus.stop();
}

TEST_F(RaftConsensusTest, ConcurrentStartStopCallsAreSerialized) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.raft_config.election_timeout_min_ms = 5000;
    config.raft_config.election_timeout_max_ms = 5000;
    RaftConsensus consensus(config);

    std::thread starter([&] {
        for (int i = 0; i < 5; ++i) {
            consensus.start();
            std::this_thread::yield();
        }
    });
    std::thread stopper([&] {
        for (int i = 0; i < 5; ++i) {
            consensus.stop();
            std::this_thread::yield();
        }
    });
    starter.join();
    stopper.join();

    consensus.stop();
    EXPECT_FALSE(consensus.proposeWithIndex("after-concurrent-stop").has_value());
}

TEST_F(RaftConsensusTest, StopDrainsInflightProposalBeforeReturning) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    electLeader(consensus);

    std::mutex callback_mutex;
    std::condition_variable callback_cv;
    bool callback_entered = false;
    bool release_callback = false;
    bool apply_entered = false;
    bool release_apply = false;
    consensus.setReplicationCallback(
        [&](const std::string&, const AppendEntriesRequest& request) {
            const auto command = request.entries.empty()
                ? std::string{}
                : request.entries.back().command;
            if (command == "blocked-proposal") {
                std::unique_lock<std::mutex> lock(callback_mutex);
                callback_entered = true;
                callback_cv.notify_all();
                if (!callback_cv.wait_for(lock, 2s, [&] {
                        return release_callback;
                    })) {
                    return AppendEntriesResponse{request.term, false, 0};
                }
            }
            if (command == "fence-probe") {
                return AppendEntriesResponse{request.term, false, 0};
            }
            return AppendEntriesResponse{
                request.term, true,
                request.entries.empty() ? request.prev_log_index
                                        : request.entries.back().index};
        });
    consensus.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string&) {
            std::unique_lock<std::mutex> lock(callback_mutex);
            apply_entered = true;
            callback_cv.notify_all();
            return callback_cv.wait_for(lock, 2s, [&] {
                return release_apply;
            });
        });

    std::promise<std::optional<uint64_t>> proposal_result;
    auto proposal_future = proposal_result.get_future();
    std::thread proposal_thread([&] {
        proposal_result.set_value(consensus.proposeWithIndex("blocked-proposal"));
    });

    bool entered = false;
    {
        std::unique_lock<std::mutex> lock(callback_mutex);
        entered = callback_cv.wait_for(lock, 1s, [&] {
            return callback_entered;
        });
    }
    if (!entered) {
        {
            std::lock_guard<std::mutex> lock(callback_mutex);
            release_callback = true;
        }
        callback_cv.notify_all();
        proposal_thread.join();
        FAIL() << "proposal did not enter its replication callback";
    }

    std::promise<void> stop_result;
    auto stop_future = stop_result.get_future();
    std::thread stop_thread([&] {
        consensus.stop();
        stop_result.set_value();
    });

    // Failed probe proposals are accepted only before stop closes admission;
    // the callback rejects them so they cannot commit.
    const auto fence_deadline = std::chrono::steady_clock::now() + 1s;
    bool fence_observed = false;
    while (std::chrono::steady_clock::now() < fence_deadline) {
        if (!consensus.proposeWithIndex("fence-probe")) {
            fence_observed = true;
            break;
        }
        std::this_thread::sleep_for(1ms);
    }

    EXPECT_TRUE(fence_observed);
    EXPECT_EQ(stop_future.wait_for(50ms), std::future_status::timeout);
    {
        std::lock_guard<std::mutex> lock(callback_mutex);
        release_callback = true;
    }
    callback_cv.notify_all();

    bool applied = false;
    {
        std::unique_lock<std::mutex> lock(callback_mutex);
        applied = callback_cv.wait_for(lock, 1s, [&] {
            return apply_entered;
        });
    }
    EXPECT_TRUE(applied);
    EXPECT_EQ(stop_future.wait_for(50ms), std::future_status::timeout);
    {
        std::lock_guard<std::mutex> lock(callback_mutex);
        release_apply = true;
    }
    callback_cv.notify_all();

    EXPECT_EQ(proposal_future.wait_for(1s), std::future_status::ready);
    EXPECT_TRUE(proposal_future.get().has_value());
    EXPECT_EQ(stop_future.wait_for(1s), std::future_status::ready);
    proposal_thread.join();
    stop_thread.join();
    EXPECT_EQ(consensus.getRaftState().getLog().getCommitIndex(), 1);
    EXPECT_FALSE(consensus.proposeWithIndex("after-drain").has_value());
}

TEST_F(RaftConsensusTest, BecomeLeaderAndPropose) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    electLeader(consensus);
    
    // Set up callback that always succeeds
    int replication_calls = 0;
    consensus.setReplicationCallback([&](const std::string&, const AppendEntriesRequest& request) {
        replication_calls++;
        const auto match_index = request.entries.empty()
            ? request.prev_log_index
            : request.entries.back().index;
        return AppendEntriesResponse{request.term, true, match_index};
    });
    
    consensus.start();
    
    auto future = consensus.propose("test_command");
    auto result = future.wait_for(1s);
    
    EXPECT_EQ(result, std::future_status::ready);
    EXPECT_TRUE(future.get());
    EXPECT_GT(replication_calls, 0);
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, PartitionDetection) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    consensus.start();
    std::this_thread::sleep_for(300ms);
    
    // Initially should have quorum
    EXPECT_TRUE(consensus.hasQuorum());
    
    // Simulate partition by not responding to heartbeats
    auto status = consensus.getPartitionStatus();
    EXPECT_FALSE(status.is_partitioned);  // Not partitioned initially
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, ReadOnlyOnMinorityPartition) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    config.read_only_on_partition = true;
    RaftConsensus consensus(config);
    
    consensus.start();
    
    // Initially not read-only
    EXPECT_FALSE(consensus.isReadOnly());
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, HeartbeatCallback) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    int heartbeat_count = 0;
    consensus.setHeartbeatCallback([&]([[maybe_unused]] const std::string& node_id,
                                       [[maybe_unused]] const Heartbeat& hb) {
        heartbeat_count++;
        return true;
    });
    
    electLeader(consensus);
    consensus.start();
    
    std::this_thread::sleep_for(150ms);
    
    // Should have sent multiple heartbeats
    EXPECT_GT(heartbeat_count, 0);
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, ReceiveHeartbeat) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    Heartbeat hb;
    hb.leader_id = "node2";
    hb.term = 5;
    hb.commit_index = 10;
    hb.timestamp = std::chrono::steady_clock::now();
    
    consensus.receiveHeartbeat(hb);
    
    // Should become follower and update term
    EXPECT_FALSE(consensus.isLeader());
    EXPECT_FALSE(consensus.isReadOnly());
}

TEST_F(RaftConsensusTest, ReplicaStateTracking) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    consensus.start();
    std::this_thread::sleep_for(100ms);
    
    auto states = consensus.getReplicaStates();
    EXPECT_EQ(states.size(), 2);  // Two other nodes
    
    // Check that replicas are tracked
    for (const auto& state : states) {
        EXPECT_TRUE(state.node_id == "node2" || state.node_id == "node3");
    }
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, AppendEntriesResponse) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    electLeader(consensus);
    consensus.start();
    
    AppendEntriesResponse response;
    response.term = 1;
    response.success = true;
    response.match_index = 5;
    
    consensus.receiveAppendEntriesResponse("node2", response);
    
    // Check replica state updated
    auto states = consensus.getReplicaStates();
    auto it = std::find_if(states.begin(), states.end(),
        [](const ReplicaState& s) { return s.node_id == "node2"; });
    
    EXPECT_NE(it, states.end());
    if (it != states.end()) {
        EXPECT_EQ(it->match_index, 5);
    }
    
    consensus.stop();
}

TEST_F(RaftConsensusTest, QuorumCheck) {
    auto config = createConfig("node1", {"node1", "node2", "node3"});
    RaftConsensus consensus(config);
    
    consensus.start();
    
    // With all nodes healthy, should have quorum
    EXPECT_TRUE(consensus.hasQuorum());
    
    consensus.stop();
}
