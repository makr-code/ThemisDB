/**
 * @file test_two_phase_commit_participant_wal.cpp
 * @brief Participant COMMIT timestamp validation across durable WAL restart.
 */
#include <gtest/gtest.h>

#include "sharding/two_phase_commit_participant.h"
#include "sharding/wal_manager.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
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

class ScopedEnvironmentVariable {
public:
    ScopedEnvironmentVariable(std::string name, std::string value)
        : name_(std::move(name)) {
        if (const char* previous = std::getenv(name_.c_str())) {
            previous_ = previous;
            had_previous_ = true;
        }
#if defined(_WIN32)
        if (_putenv_s(name_.c_str(), value.c_str()) != 0) {
            throw std::runtime_error("cannot set test environment variable");
        }
#else
        if (::setenv(name_.c_str(), value.c_str(), 1) != 0) {
            throw std::runtime_error("cannot set test environment variable");
        }
#endif
    }

    ~ScopedEnvironmentVariable() {
#if defined(_WIN32)
        (void)_putenv_s(name_.c_str(),
                        had_previous_ ? previous_.c_str() : "");
#else
        if (had_previous_) {
            (void)::setenv(name_.c_str(), previous_.c_str(), 1);
        } else {
            (void)::unsetenv(name_.c_str());
        }
#endif
    }

    ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
    ScopedEnvironmentVariable& operator=(
        const ScopedEnvironmentVariable&) = delete;

private:
    std::string name_;
    std::string previous_;
    bool had_previous_{false};
};

void persistCommit(const std::string& directory,
                   const std::optional<nlohmann::json>& timestamp) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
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

void persistPrepare(const std::string& directory) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry prepare;
    prepare.transaction_id = "txn";
    prepare.type = WALEntryType::PREPARE_TX;
    prepare.data = {
        {"transaction_id", "txn"},
        {"coordinator_shard", "coord"},
        {"shard_id", "shard"},
        {"vote", true},
        {"operations", nlohmann::json::array()},
        {"fencing_token", {
            {"epoch", 1},
            {"issuer", "coord"},
            {"shard_id", "shard"},
            {"issued_at_ms", 1}
        }}
    };
    ASSERT_GT(wal.append(prepare).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

void persistCommitIntent(const std::string& directory, int64_t timestamp) {
    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = true;
    WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
    WALEntry intent;
    intent.transaction_id = "txn";
    intent.type = WALEntryType::COMMIT_INTENT;
    intent.data = {
        {"transaction_id", "txn"},
        {"coordinator_shard", "coord"},
        {"shard_id", "shard"},
        {"phase", "commit_intent"},
        {"commit_timestamp", timestamp}
    };
    ASSERT_GT(wal.append(intent).offset, 0u);
    ASSERT_TRUE(wal.flushDurable());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, ConflictingCommitIntentBlocksRestart) {
    TemporaryWal directory;
    persistPrepare(directory.path());
    persistCommitIntent(directory.path(), 123);
    persistCommitIntent(directory.path(), 456);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     CommitIntentTypeIsExclusiveToParticipantDomain) {
    TemporaryWal directory;
    persistPrepare(directory.path());
    persistCommitIntent(directory.path(), 123);

    WALEntry intent;
    intent.type = WALEntryType::COMMIT_INTENT;
    intent.transaction_id = "txn";
    intent.data = nlohmann::json::object();
    const auto serialized = intent.serialize();
    ASSERT_FALSE(serialized.empty());
    EXPECT_EQ(serialized.front(),
              static_cast<uint8_t>(WALEntryType::COMMIT_INTENT));
    EXPECT_GT(serialized.front(),
              static_cast<uint8_t>(WALEntryType::PREPARE_TX));
    EXPECT_THROW(WALEntry::deserialize(
                     serialized, WALTypeDomain::CANONICAL),
                 std::runtime_error);
    EXPECT_NO_THROW(WALEntry::deserialize(
        serialized, WALTypeDomain::PARTICIPANT_2PC));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, OrphanedCommitIntentBlocksRestart) {
    TemporaryWal directory;
    persistCommitIntent(directory.path(), 123);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest, CanonicalDirectoryCannotOpenAsParticipant) {
    TemporaryWal directory;
    {
        WALManagerConfig config;
        config.wal_directory = directory.path();
        config.sync_on_write = true;
        WALManager canonical(config, WALTypeDomain::CANONICAL);
        WALEntry foreign;
        foreign.type = WALEntryType::INSERT;
        foreign.transaction_id = "foreign";
        foreign.data = {{"key", "wrong-stream"}};
        ASSERT_GT(canonical.append(foreign).offset, 0u);
        ASSERT_TRUE(canonical.flushDurable());
    }

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    EXPECT_THROW(TwoPhaseCommitParticipant("shard", config), std::runtime_error);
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
        WALManager wal(config, WALTypeDomain::PARTICIPANT_2PC);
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

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerPreservesTwoParticipantStreamsAcrossReopen) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };

    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        EXPECT_FALSE(WALManagerSharedOwner::open(shared_config));

        WALManagerConfig a_config;
        a_config.sync_on_write = true;
        a_config.shared_owner = owner;
        a_config.shared_stream_id = "participant/a";
        a_config.shared_shard_id = "shard-a";
        a_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager a(a_config, WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_THROW(
            (WALManager(a_config, WALTypeDomain::PARTICIPANT_2PC)),
            std::runtime_error);

        WALManagerConfig b_config = a_config;
        b_config.shared_stream_id = "participant/b";
        b_config.shared_shard_id = "shard-b";
        WALManager b(b_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry commit;
        commit.type = WALEntryType::COMMIT_TX;
        commit.data = nlohmann::json::object();
        commit.transaction_id = "txn-a-1";
        const LSN a1 = a.append(commit);
        commit.transaction_id = "txn-b-1";
        const LSN b1 = b.append(commit);
        commit.transaction_id = "txn-a-2";
        const LSN a2 = a.append(commit);

        EXPECT_EQ(a1.offset, 2u);
        EXPECT_EQ(b1.offset, 3u);
        EXPECT_EQ(a2.offset, 4u);
        EXPECT_TRUE(a.read(a1).has_value());
        EXPECT_FALSE(a.read(b1).has_value());
        EXPECT_TRUE(b.read(b1).has_value());
        EXPECT_EQ(owner->lastSequence(), 4u);
        EXPECT_THROW(a.checkpoint(), std::runtime_error);
        EXPECT_THROW(a.truncate(a2), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);

    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.shared_wal_owner = reopened;
    participant_config.sync_wal_writes = true;
    participant_config.shared_wal_stream_id = "participant/a";
    TwoPhaseCommitParticipant participant_a(
        "shard-a", participant_config);

    participant_config.shared_wal_stream_id = "participant/b";
    TwoPhaseCommitParticipant participant_b(
        "shard-b", participant_config);

    EXPECT_EQ(participant_a.getTransactionState("txn-a-1"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(participant_a.getTransactionState("txn-a-2"),
              ParticipantTxnState::COMMITTED);
    EXPECT_FALSE(participant_a.getTransactionState("txn-b-1").has_value());
    EXPECT_EQ(participant_b.getTransactionState("txn-b-1"),
              ParticipantTxnState::COMMITTED);
    EXPECT_FALSE(participant_b.getTransactionState("txn-a-1").has_value());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerSerializesConcurrentParticipantAppends) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    std::vector<uint64_t> sequences(100, 0);
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);

        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager a(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        WALManager b(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        auto append_range = [&sequences](WALManager& manager, size_t begin) {
            for (size_t i = begin; i < begin + 50; ++i) {
                WALEntry entry;
                entry.type = WALEntryType::COMMIT_TX;
                entry.transaction_id = "txn-" + std::to_string(i);
                entry.data = nlohmann::json::object();
                sequences[i] = manager.append(entry).offset;
            }
        };
        std::thread first(append_range, std::ref(a), 0);
        std::thread second(append_range, std::ref(b), 50);
        first.join();
        second.join();

        EXPECT_EQ(owner->lastSequence(), 101u);
    }
    std::sort(sequences.begin(), sequences.end());
    for (size_t index = 0; index < sequences.size(); ++index) {
        EXPECT_EQ(sequences[index], index + 2);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    for (const auto& stream : {"participant/a", "participant/b"}) {
        WALManagerConfig manager_config;
        manager_config.shared_owner = reopened;
        manager_config.shared_stream_id = stream;
        manager_config.shared_shard_id =
            std::string_view(stream) == "participant/a" ? "shard-a" : "shard-b";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        for (const auto& record : manager.readRange(LSN(1, 0))) {
            const auto suffix =
                std::stoull(record.transaction_id.substr(4));
            EXPECT_EQ(record.lsn.offset, sequences[suffix]);
            const auto point = manager.read(record.lsn);
            ASSERT_TRUE(point.has_value());
            EXPECT_EQ(point->lsn, record.lsn);
        }
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerLiveCapacityMatchesStrictReopenLimits) {
    for (const auto limit_kind : {0, 1}) {
        SCOPED_TRACE(limit_kind);
        TemporaryWal directory;
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "bounded";
        entry.data = nlohmann::json::object();

        WALManagerSharedConfig shared_config;
        shared_config.wal_directory = directory.path();
        shared_config.streams = {
            {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
            {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
        };
        if (limit_kind == 0) {
            // One durable manifest plus one user record.
            shared_config.max_recovery_records = 2;
        } else {
            const auto manifest_bytes =
                20u + 12u +
                std::string("participant/a").size() +
                kParticipant2PCSharedWALCodec.size() +
                std::string("shard-a").size() +
                12u +
                std::string("participant/b").size() +
                kParticipant2PCSharedWALCodec.size() +
                std::string("shard-b").size();
            shared_config.max_recovery_bytes =
                manifest_bytes + entry.size();
        }

        {
            auto owner_result =
                WALManagerSharedOwner::open(shared_config);
            ASSERT_TRUE(owner_result);
            auto owner = std::move(*owner_result);
            WALManagerConfig manager_config;
            manager_config.shared_owner = owner;
            manager_config.shared_stream_id = "participant/a";
            manager_config.shared_shard_id = "shard-a";
            manager_config.shared_codec_id =
                std::string(kParticipant2PCSharedWALCodec);
            WALManager manager(manager_config,
                               WALTypeDomain::PARTICIPANT_2PC);

            EXPECT_EQ(manager.append(entry).offset, 2u);
            entry.transaction_id = "must-not-commit";
            EXPECT_THROW(manager.append(entry), std::runtime_error);
            EXPECT_EQ(owner->lastSequence(), 2u);
            EXPECT_FALSE(manager.read(LSN(1, 3)).has_value());
        }

        auto reopened_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(reopened_result);
        auto reopened = std::move(*reopened_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = reopened;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        EXPECT_TRUE(manager.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(manager.read(LSN(1, 3)).has_value());
    }
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ConsumerRecoveryFailurePoisonsSharedOwner) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig config;
    config.shared_owner = owner;
    config.shared_stream_id = "participant/a";
    config.shared_shard_id = "shard-a";
    config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    auto a = std::make_unique<WALManager>(
        config, WALTypeDomain::PARTICIPANT_2PC);
    config.shared_stream_id = "participant/b";
    config.shared_shard_id = "shard-b";
    WALManager b(config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "must-recover";
    entry.data = nlohmann::json::object();
    (void)a->append(entry);

    // Releasing only a's lease models a consumer restart while b remains live.
    config.shared_stream_id = "participant/a";
    config.shared_shard_id = "shard-a";
    config.recovery_callback =
        [](const WALEntry&) { return false; };
    a.reset();
    EXPECT_THROW(
        WALManager(
            config, WALTypeDomain::PARTICIPANT_2PC),
        std::runtime_error);

    entry.transaction_id = "must-not-ack";
    EXPECT_THROW(b.append(entry), std::runtime_error);
    EXPECT_FALSE(b.hasCompleteRecoveryReplay());
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestUsesCanonicalIdentityNotConfigurationOrder) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"},
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
        EXPECT_EQ((*owner)->lastSequence(), 1u);
    }

    std::reverse(config.streams.begin(), config.streams.end());
    auto reopened = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(reopened);
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestBoundsRejectWithoutPhysicalPublication) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    config.max_manifest_bytes = 1;
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(config),
        std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(directory.path()) / "wal_000001.log"));

    config.max_manifest_bytes = 1024;
    config.max_recovery_records = 0;
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(config),
        std::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(directory.path()) / "wal_000001.log"));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsMissingAdditionalOrReassignedStreams) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }

    auto missing = config;
    missing.streams.pop_back();
    EXPECT_FALSE(WALManagerSharedOwner::open(missing));

    auto additional = config;
    additional.streams.push_back(
        {"participant/c", std::string(kParticipant2PCSharedWALCodec), "shard-c"});
    EXPECT_FALSE(WALManagerSharedOwner::open(additional));

    auto reassigned = config;
    reassigned.streams.front().shard_id = "shard-c";
    EXPECT_FALSE(WALManagerSharedOwner::open(reassigned));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsCorruptionAndUnexpectedRecords) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }

    const auto segment =
        std::filesystem::path(directory.path()) / "wal_000001.log";
    {
        std::fstream file(segment, std::ios::binary | std::ios::in |
                                       std::ios::out);
        ASSERT_TRUE(file);
        file.seekg(0, std::ios::end);
        const auto size = file.tellg();
        ASSERT_GT(size, 1);
        file.seekg(0, std::ios::beg);
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file);
        byte ^= 1;
        file.seekp(0, std::ios::beg);
        file.write(&byte, 1);
    }
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsDuplicateManifest) {
    TemporaryWal directory;
    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner = WALManagerSharedOwner::open(config);
        ASSERT_TRUE(owner);
    }
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.path();
    storage_config.max_key_bytes = 4096;
    storage_config.max_value_bytes = 1024 * 1024;
    auto raw = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(raw);
    auto appended = (*raw)->appendPut(
        "themis.shared_wal.manifest.v1", "unexpected");
    ASSERT_TRUE(appended);
    raw->reset();
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedManifestRejectsOldPerStreamRegistrationFormat) {
    TemporaryWal directory;
    themis::WALStorage::Config storage_config;
    storage_config.dir = directory.path();
    storage_config.max_key_bytes = 4096;
    storage_config.max_value_bytes = 1024 * 1024;
    auto raw = themis::WALStorage::open(storage_config);
    ASSERT_TRUE(raw);
    auto appended = (*raw)->appendPut(
        "themis.shared_wal.registration.v2", "legacy-registration");
    ASSERT_TRUE(appended);
    raw->reset();

    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ParticipantCannotTakeOverPersistedShardStream) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        WALEntry commit;
        commit.type = WALEntryType::COMMIT_TX;
        commit.transaction_id = "a-only";
        commit.data = nlohmann::json::object();
        (void)manager.append(commit);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    {
        TwoPhaseCommitParticipant::Config rightful;
        rightful.shared_wal_owner = reopened;
        rightful.shared_wal_stream_id = "participant/a";
        TwoPhaseCommitParticipant participant_a("shard-a", rightful);
        EXPECT_EQ(participant_a.getTransactionState("a-only"),
                  ParticipantTxnState::COMMITTED);
        EXPECT_TRUE(participant_a.onCommit("a-only"));

        TwoPhaseCommitParticipant::Config takeover;
        takeover.shared_wal_owner = reopened;
        takeover.shared_wal_stream_id = "participant/a";
        EXPECT_THROW(
            TwoPhaseCommitParticipant("shard-b", takeover),
            std::invalid_argument);
        EXPECT_TRUE(reopened->lastSequence() >= 2u);
    }
    reopened.reset();

    auto reassigned_config = shared_config;
    reassigned_config.streams.front().shard_id = "shard-b";
    EXPECT_FALSE(WALManagerSharedOwner::open(reassigned_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     EmptyStreamRegistrationPreventsLaterReassignment) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result =
            WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        EXPECT_EQ((*owner_result)->lastSequence(), 1u);
    }

    shared_config.streams.front().shard_id = "shard-b";
    EXPECT_FALSE(WALManagerSharedOwner::open(shared_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedAppendRejectsPayloadShardMismatchForEveryParticipantType) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    for (const auto type : {
             WALEntryType::PREPARE_TX,
             WALEntryType::COMMIT_INTENT,
             WALEntryType::COMMIT_TX,
             WALEntryType::ABORT_TX,
             WALEntryType::CHECKPOINT}) {
        SCOPED_TRACE(static_cast<unsigned>(type));
        WALEntry entry;
        entry.type = type;
        entry.transaction_id = "mismatched-shard";
        entry.data = {{"shard_id", "shard-b"}};
        EXPECT_THROW(manager.append(entry), std::runtime_error);
    }
    EXPECT_EQ(owner->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerRejectsUnknownPersistedIdentity) {
    TemporaryWal directory;
    WALManagerSharedConfig write_config;
    write_config.wal_directory = directory.path();
    write_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };

    {
        auto owner_result = WALManagerSharedOwner::open(write_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config,
                           WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        WALManager other(manager_config,
                         WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "foreign-stream";
        entry.data = nlohmann::json::object();
        (void)manager.append(entry);
        entry.transaction_id = "registered-stream";
        (void)other.append(entry);
    }

    auto wrong_codec_config = write_config;
    wrong_codec_config.streams[0].codec_id =
        "themis.2pc-participant/v2";
    EXPECT_THROW(
        (void)WALManagerSharedOwner::open(wrong_codec_config),
        std::invalid_argument);

    write_config.streams.resize(1);
    EXPECT_FALSE(WALManagerSharedOwner::open(write_config));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerNeverInterpretsDedicatedUnmarkedWAL) {
    TemporaryWal directory;
    {
        WALManagerConfig dedicated;
        dedicated.wal_directory = directory.path();
        dedicated.sync_on_write = true;
        WALManager manager(dedicated, WALTypeDomain::PARTICIPANT_2PC);
        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "legacy";
        entry.data = nlohmann::json::object();
        (void)manager.append(entry);
    }

    WALManagerSharedConfig shared;
    shared.wal_directory = directory.path();
    shared.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(shared));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ParticipantRejectsAmbiguousSharedConfiguration) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory.path();
    config.shared_wal_owner = std::move(*owner_result);
    config.shared_wal_stream_id = "participant/a";
    EXPECT_THROW(
        TwoPhaseCommitParticipant("shard-a", config),
        std::invalid_argument);
}

#if defined(__linux__)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerFailsClosedAfterDubiousFlush) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.sync_on_write = false;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "before-flush-fault";
    entry.data = nlohmann::json::object();
    (void)manager.append(entry);
    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    EXPECT_FALSE(manager.flushDurable());
    EXPECT_THROW(manager.append(entry), std::runtime_error);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     InitialManifestFlushFailureBlocksPublicationWithAsyncPolicy) {
    TemporaryWal directory;
    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    EXPECT_FALSE(WALManagerSharedOwner::open(shared_config));

    // A later strict reopen may accept only if a complete valid manifest is
    // physically observable; it does not reinterpret or repair the failure.
    auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened);
    EXPECT_EQ((*reopened)->lastSequence(), 1u);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerFailsClosedAfterPartialWriteFault) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = false;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.sync_on_write = false;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "partial-write";
    entry.data = nlohmann::json::object();
    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_WRITE_FAIL_AFTER_HEADER_ONCE", "1");
    EXPECT_THROW(manager.append(entry), std::runtime_error);
    EXPECT_THROW(manager.append(entry), std::runtime_error);
}
#endif

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerPoisonsOnExceptionAfterPhysicalAppend) {
#if !defined(THEMIS_TEST_BUILD)
    GTEST_SKIP() << "requires a test-isolated WALManager fault-injection build";
#endif
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_shard_id = "shard-a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "persisted-before-exception";
        entry.data = nlohmann::json::object();
        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE", "1");
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 2u);
        EXPECT_FALSE(manager.hasCompleteRecoveryReplay());
        EXPECT_THROW(manager.append(entry), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = reopened;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto recovered = manager.read(LSN(1, 2));
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->transaction_id, "persisted-before-exception");
    EXPECT_EQ(recovered->lsn, LSN(1, 2));
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     ManagerPublicationExceptionPoisonsSharedOwner) {
#if !defined(THEMIS_TEST_BUILD)
    GTEST_SKIP() << "requires a test-isolated WALManager fault-injection build";
#endif
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    {
        auto owner_result = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(owner_result);
        auto owner = std::move(*owner_result);
        WALManagerConfig manager_config;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "participant/a";
        manager_config.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        manager_config.shared_shard_id = "shard-a";
        WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
        manager_config.shared_stream_id = "participant/b";
        manager_config.shared_shard_id = "shard-b";
        WALManager other(manager_config, WALTypeDomain::PARTICIPANT_2PC);

        WALEntry entry;
        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "publication-failed";
        entry.data = nlohmann::json::object();
        ScopedEnvironmentVariable fault(
            "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE", "1");
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), 2u);
        EXPECT_FALSE(manager.read(LSN(1, 2)).has_value());
        EXPECT_FALSE(manager.hasCompleteRecoveryReplay());
        EXPECT_THROW(manager.append(entry), std::runtime_error);
        entry.transaction_id = "other-must-not-ack";
        EXPECT_THROW(other.append(entry), std::runtime_error);
    }

    auto reopened_result =
        WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened_result);
    auto reopened = std::move(*reopened_result);
    WALManagerConfig manager_config;
    manager_config.shared_owner = reopened;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    manager_config.shared_shard_id = "shard-a";
    WALManager manager(manager_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto recovered = manager.read(LSN(1, 2));
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->transaction_id, "publication-failed");
}

#if defined(__linux__)
TEST(TwoPhaseCommitParticipantWalTimestampTest,
     SharedOwnerInvalidatesOtherConsumersDurabilityMarker) {
    TemporaryWal directory;
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = directory.path();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"},
        {"participant/b", std::string(kParticipant2PCSharedWALCodec), "shard-b"}
    };
    auto owner_result = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(owner_result);
    auto owner = std::move(*owner_result);

    WALManagerConfig manager_config;
    manager_config.shared_owner = owner;
    manager_config.shared_stream_id = "participant/a";
    manager_config.shared_shard_id = "shard-a";
    manager_config.shared_codec_id =
        std::string(kParticipant2PCSharedWALCodec);
    WALManager a(manager_config, WALTypeDomain::PARTICIPANT_2PC);
    manager_config.shared_stream_id = "participant/b";
    manager_config.shared_shard_id = "shard-b";
    WALManager b(manager_config, WALTypeDomain::PARTICIPANT_2PC);

    WALEntry entry;
    entry.type = WALEntryType::COMMIT_TX;
    entry.transaction_id = "confirmed-a";
    entry.data = nlohmann::json::object();
    (void)a.append(entry);
    ASSERT_TRUE(a.flushDurable());

    ScopedEnvironmentVariable fault(
        "THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1");
    entry.transaction_id = "uncertain-b";
    EXPECT_THROW(b.append(entry), std::runtime_error);
    EXPECT_FALSE(a.flushDurable());
    EXPECT_THROW(a.append(entry), std::runtime_error);
}
#endif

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

int runSharedManifestWorker(const char* directory) {
    WALManagerSharedConfig config;
    config.wal_directory = directory;
    config.sync_on_write = false;
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner = WALManagerSharedOwner::open(config);
    if (!owner || (*owner)->lastSequence() != 1) {
        return EXIT_FAILURE;
    }
    // open() explicitly flushed the manifest. Simulate abrupt process death
    // after publication would have become possible but before normal unwind.
    _exit(EXIT_SUCCESS);
}

TEST(TwoPhaseCommitParticipantWalTimestampTest,
     AbruptExitAfterManifestPublicationReopensOneRecord) {
    TemporaryWal directory;
    const pid_t child = fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        execl("/proc/self/exe", "participant-wal-test",
              "--participant-shared-manifest-worker",
              directory.path().c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    pid_t finished;
    do {
        finished = waitpid(child, &status, 0);
    } while (finished < 0 && errno == EINTR);
    ASSERT_EQ(finished, child);
    ASSERT_TRUE(WIFEXITED(status));
    ASSERT_EQ(WEXITSTATUS(status), 0);

    WALManagerSharedConfig config;
    config.wal_directory = directory.path();
    config.sync_on_write = false;
    config.streams = {
        {"participant/a", std::string(kParticipant2PCSharedWALCodec), "shard-a"}
    };
    auto owner = WALManagerSharedOwner::open(config);
    ASSERT_TRUE(owner);
    EXPECT_EQ((*owner)->lastSequence(), 1u);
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
    if (argc == 3 &&
        std::string(argv[1]) == "--participant-shared-manifest-worker") {
        return runSharedManifestWorker(argv[2]);
    }
    if (argc == 4 && std::string(argv[1]) == "--participant-wal-worker") {
        return runFreshProcessWorker(argv[2], std::string(argv[3]) == "1");
    }
#endif
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
