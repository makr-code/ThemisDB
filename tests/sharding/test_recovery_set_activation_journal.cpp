// Copyright 2026 ThemisDB
// Licensed under MIT License

#include <gtest/gtest.h>

#include "sharding/recovery_set_activation_journal.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using Journal = themis::sharding::RecoverySetActivationJournal;

namespace {

class RecoverySetActivationJournalTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce =
            std::chrono::high_resolution_clock::now().time_since_epoch().count();
        root_ = fs::temp_directory_path() /
                ("themis_recovery_set_activation_" + std::to_string(nonce));
        artifacts_ = root_ / "artifacts";
        fs::create_directories(artifacts_);
    }

    void TearDown() override {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    Journal::Config config() const {
        return {
            root_ / "journal",
            artifacts_,
            "group-a",
            "generation-7",
            32,
            1024 * 1024,
        };
    }

    void writeFile(const fs::path& relative, std::string_view value) const {
        const auto path = artifacts_ / relative;
        fs::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        ASSERT_TRUE(output);
        output.write(value.data(), static_cast<std::streamsize>(value.size()));
        ASSERT_TRUE(output);
    }

    Journal::Manifest manifest(Journal& journal,
                               uint64_t epoch,
                               uint64_t index,
                               std::string_view suffix) const {
        const std::vector<std::pair<Journal::ArtifactRole, std::string>> paths = {
            {Journal::ArtifactRole::DatabaseCheckpoint,
             "db-" + std::string(suffix)},
            {Journal::ArtifactRole::RaftSnapshot,
             "raft-" + std::string(suffix) + ".bin"},
            {Journal::ArtifactRole::TwoPhaseCommitDecisions,
             "decisions-" + std::string(suffix) + ".json"},
            {Journal::ArtifactRole::ParticipantRecoveryState,
             "participant-" + std::string(suffix) + ".wal"},
        };

        for (const auto& [role, relative] : paths) {
            if (role == Journal::ArtifactRole::DatabaseCheckpoint) {
                fs::create_directories(artifacts_ / relative);
                writeFile(fs::path(relative) / "CURRENT", "rocksdb-state");
            } else {
                writeFile(relative, "state-" + std::string(suffix));
            }
        }

        Journal::Manifest result;
        result.raft_group_id = "group-a";
        result.database_generation = "generation-7";
        result.activation_epoch = epoch;
        result.snapshot_index = index;
        result.snapshot_term = 3;
        result.database_applied_index = index;
        result.database_applied_term = 3;
        result.database_command_digest = std::string(64, 'a');
        for (const auto& [role, relative] : paths) {
            result.artifacts.push_back(
                {role, relative, journal.calculateArtifactDigest(relative)});
        }
        return result;
    }

    fs::path root_;
    fs::path artifacts_;
};

TEST_F(RecoverySetActivationJournalTest, EmptyJournalDoesNotSelectGenesis) {
    {
        Journal journal(config());
        EXPECT_FALSE(journal.active().has_value());
    }
    Journal reopened(config());
    EXPECT_FALSE(reopened.active().has_value());
}

TEST_F(RecoverySetActivationJournalTest, ActivationReopensWithVerifiedArtifacts) {
    {
        Journal journal(config());
        const auto expected = manifest(journal, 1, 25, "one");
        journal.activate(expected);
        const auto active = journal.active();
        ASSERT_TRUE(active.has_value());
        EXPECT_EQ(active->activation_epoch, 1);
        EXPECT_EQ(active->snapshot_index, 25);
        EXPECT_EQ(active->artifacts.size(), 4);
    }

    Journal reopened(config());
    const auto active = reopened.active();
    ASSERT_TRUE(active.has_value());
    EXPECT_EQ(active->raft_group_id, "group-a");
    EXPECT_EQ(active->database_generation, "generation-7");
    EXPECT_EQ(active->snapshot_index, 25);
}

TEST_F(RecoverySetActivationJournalTest, RejectsInvalidAndNonMonotonicSets) {
    Journal journal(config());
    auto first = manifest(journal, 1, 25, "one");
    journal.activate(first);

    auto same_boundary = manifest(journal, 2, 25, "two");
    EXPECT_THROW(journal.activate(std::move(same_boundary)),
                 std::invalid_argument);

    auto bad_digest = manifest(journal, 2, 26, "two");
    bad_digest.artifacts.front().sha256 = std::string(64, '0');
    EXPECT_THROW(journal.activate(std::move(bad_digest)),
                 std::runtime_error);

    auto path_escape = manifest(journal, 2, 26, "three");
    path_escape.artifacts.front().relative_path = "../outside";
    EXPECT_THROW(journal.activate(std::move(path_escape)),
                 std::invalid_argument);

    auto mismatched_watermark = manifest(journal, 2, 26, "watermark");
    mismatched_watermark.database_applied_index = 25;
    EXPECT_THROW(journal.activate(std::move(mismatched_watermark)),
                 std::invalid_argument);

    auto duplicate_role = manifest(journal, 2, 26, "four");
    duplicate_role.artifacts.back().role =
        duplicate_role.artifacts.front().role;
    EXPECT_THROW(journal.activate(std::move(duplicate_role)),
                 std::invalid_argument);
    EXPECT_EQ(journal.active()->snapshot_index, 25);
}

#ifdef _WIN32
TEST_F(RecoverySetActivationJournalTest, RejectsCaseAliasedOverlappingPaths) {
    Journal journal(config());
    auto invalid = manifest(journal, 1, 25, "one");
    invalid.artifacts[1].relative_path = "DB-one/CURRENT";

    EXPECT_THROW(journal.activate(std::move(invalid)), std::invalid_argument);
}
#endif

TEST_F(RecoverySetActivationJournalTest, DamagedLatestSetDoesNotFallback) {
    {
        Journal journal(config());
        journal.activate(manifest(journal, 1, 25, "one"));
        journal.activate(manifest(journal, 2, 26, "two"));
    }

    fs::remove(artifacts_ / "participant-two.wal");
    EXPECT_THROW((Journal(config())), std::runtime_error);
}

TEST_F(RecoverySetActivationJournalTest, DamagedSelectedSetBlocksNewActivation) {
    Journal journal(config());
    journal.activate(manifest(journal, 1, 25, "one"));
    fs::remove(artifacts_ / "participant-one.wal");

    EXPECT_THROW(journal.activate(manifest(journal, 2, 26, "two")),
                 std::runtime_error);
    EXPECT_THROW((void)journal.active(), std::runtime_error);
}

TEST_F(RecoverySetActivationJournalTest, RejectsIncompleteJournalTail) {
    {
        Journal journal(config());
        journal.activate(manifest(journal, 1, 25, "one"));
    }

    const auto segment = root_ / "journal" / "wal_000001.log";
    ASSERT_TRUE(fs::exists(segment));
    const auto original_size = fs::file_size(segment);
    ASSERT_GT(original_size, 1U);
    fs::resize_file(segment, original_size - 1);
    EXPECT_THROW((Journal(config())), std::runtime_error);
    EXPECT_EQ(fs::file_size(segment), original_size - 1);
}

}  // namespace
