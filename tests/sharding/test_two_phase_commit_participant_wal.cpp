/**
 * @file test_two_phase_commit_participant_wal.cpp
 * @brief Participant COMMIT timestamp validation across durable WAL restart.
 */
#include <gtest/gtest.h>

#include "sharding/two_phase_commit_participant.h"
#include "sharding/wal_manager.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#if defined(__linux__)
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace themis::sharding;

namespace {

class TemporaryWal {
public:
    TemporaryWal() {
        const auto root = std::filesystem::temp_directory_path();
        for (size_t attempt = 0;; ++attempt) {
            path_ = root / ("themis_participant_timestamp_" +
                std::to_string(std::chrono::steady_clock::now()
                                   .time_since_epoch().count()) +
                "_" + std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(path_, error)) {
                return;
            }
            if (error) {
                throw std::filesystem::filesystem_error(
                    "create participant WAL directory", path_, error);
            }
        }
    }

    ~TemporaryWal() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

void persistCommit(const std::string& directory,
                   const std::optional<nlohmann::json>& timestamp) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config);
    WALEntry entry;
    entry.transaction_id = "txn";
    entry.type = WALEntryType::COMMIT_TX;
    entry.data = nlohmann::json::object();
    if (timestamp) {
        entry.data["commit_timestamp"] = *timestamp;
    }
    ASSERT_GT(wal.append(entry).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, MalformedCommitBlocksRestart) {
    using json = nlohmann::json;
    for (const auto& value : std::vector<json>{
             nullptr, 0, -1, (std::numeric_limits<int64_t>::min)(),
             false, true, "12", 1.0, 12.75, 1e100,
             uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
             (std::numeric_limits<uint64_t>::max)()}) {
        SCOPED_TRACE(value.dump());
        TemporaryWal directory;
        persistCommit(directory.path(), value);
        TwoPhaseCommitParticipant::Config config;
        config.wal_directory = directory.path();
        try {
            TwoPhaseCommitParticipant participant("shard", config);
            FAIL() << "corrupt timestamp did not fail recovery";
        } catch (const std::runtime_error& error) {
            EXPECT_NE(std::string(error.what()).find(
                          "invalid participant COMMIT WAL timestamp for txn"),
                      std::string::npos);
        } catch (...) {
            FAIL() << "corrupt timestamp failed without the recovery diagnostic";
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, BoundariesAndMissingTimestampSurviveRestart) {
    using json = nlohmann::json;
    for (const auto& value : std::vector<std::optional<json>>{
             std::nullopt, json(1), json((std::numeric_limits<int64_t>::max)())}) {
        SCOPED_TRACE(value ? value->dump() : "missing");
        TemporaryWal directory;
        persistCommit(directory.path(), value);
        TwoPhaseCommitParticipant::Config config;
        config.wal_directory = directory.path();
        for (int restart = 0; restart < 2; ++restart) {
            TwoPhaseCommitParticipant participant("shard", config);
            EXPECT_EQ(participant.getTransactionState("txn"),
                      ParticipantTxnState::COMMITTED);
            EXPECT_TRUE(participant.onCommit("txn"));
            EXPECT_EQ(participant.recoverFromWAL(), 0u);
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, LaterMalformedCommitBlocksRestart) {
    TemporaryWal directory;
    {
        WALManagerConfig config;
        config.wal_directory = directory.path();
        config.sync_on_write = true;
        WALManager wal(config);
        WALEntry entry;
        entry.transaction_id = "txn";
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"commit_timestamp", 1}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.data["commit_timestamp"] = 12.75;
        ASSERT_GT(wal.append(entry).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

#if defined(__linux__)
int runFreshProcessWorker(const char* directory, bool valid) {
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory;
    try {
        TwoPhaseCommitParticipant participant("shard", config);
        if (!valid || participant.getTransactionState("txn") !=
                          ParticipantTxnState::COMMITTED) {
            std::cerr << "unexpected participant recovery result\n";
            return EXIT_FAILURE;
        }
    } catch (const std::runtime_error& error) {
        if (valid || std::string(error.what()).find(
                         "invalid participant COMMIT WAL timestamp for txn") ==
                         std::string::npos) {
            std::cerr << "unexpected participant recovery error: " << error.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, FreshProcessRejectsCorruptCommit) {
    using json = nlohmann::json;
    for (const auto& test : std::vector<std::pair<std::optional<json>, bool>>{
             {json(12.75), false},
             {std::nullopt, true},
             {json(1), true},
             {json((std::numeric_limits<int64_t>::max)()), true}}) {
        SCOPED_TRACE(test.first ? test.first->dump() : "missing");
        TemporaryWal directory;
        persistCommit(directory.path(), test.first);
        const auto wal_path = directory.path();
        const pid_t child = fork();
        ASSERT_GE(child, 0);
        if (child == 0) {
            execl("/proc/self/exe", "participant-wal-test",
                  "--participant-wal-worker", wal_path.c_str(),
                  test.second ? "1" : "0", static_cast<char*>(nullptr));
            _exit(127);
        }
        int status = 0;
        pid_t finished;
        do {
            finished = waitpid(child, &status, 0);
        } while (finished < 0 && errno == EINTR);
        ASSERT_EQ(finished, child);
        ASSERT_TRUE(WIFEXITED(status));
        EXPECT_EQ(WEXITSTATUS(status), 0);
    }
}
#endif

} // namespace

int main(int argc, char** argv) {
#if defined(__linux__)
    if (argc == 4 && std::string(argv[1]) == "--participant-wal-worker") {
        return runFreshProcessWorker(argv[2], std::string(argv[3]) == "1");
    }
#endif
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
