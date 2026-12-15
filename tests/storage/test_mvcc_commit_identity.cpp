// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "storage/hlc.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

using themis::HLCTimestamp;
using themis::MVCCStore;
using themis::RocksDBWrapper;

TEST(MvccCommitTimestampTest, ConvertsNanosecondsExactlyAtBoundariesAndMaximum) {
    constexpr uint64_t kNanosecondsPerMillisecond = 1'000'000;

    const auto before_boundary =
        HLCTimestamp::fromUnixNanoseconds(999'999);
    EXPECT_EQ(before_boundary.physical(), 0);
    EXPECT_EQ(before_boundary.logical(), 999'999);

    const auto boundary =
        HLCTimestamp::fromUnixNanoseconds(1'000'000);
    EXPECT_EQ(boundary.physical(), 1);
    EXPECT_EQ(boundary.logical(), 0);

    const auto fractional =
        HLCTimestamp::fromUnixNanoseconds(42'123'456);
    EXPECT_EQ(fractional.physical(), 42);
    EXPECT_EQ(fractional.logical(), 123'456);

    const auto maximum_ns =
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    const auto maximum =
        HLCTimestamp::fromUnixNanoseconds(std::numeric_limits<int64_t>::max());
    EXPECT_EQ(maximum.physical(), maximum_ns / kNanosecondsPerMillisecond);
    EXPECT_EQ(maximum.logical(), maximum_ns % kNanosecondsPerMillisecond);
}

TEST(MvccCommitTimestampTest, RejectsNonPositiveNanoseconds) {
    EXPECT_THROW((void)HLCTimestamp::fromUnixNanoseconds(0), std::invalid_argument);
    EXPECT_THROW((void)HLCTimestamp::fromUnixNanoseconds(-1), std::invalid_argument);
}

class MvccCommitIdentityTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        database_path_ = std::filesystem::temp_directory_path() /
            ("themis_mvcc_commit_identity_" + std::to_string(nonce));
        ASSERT_TRUE(openDatabase());
    }

    void TearDown() override {
        store_.reset();
        if (database_) {
            database_->close();
            database_.reset();
        }
        std::error_code error;
        std::filesystem::remove_all(database_path_, error);
    }

    bool openDatabase() {
        RocksDBWrapper::Config config;
        config.db_path = database_path_.string();
        config.enable_wal = true;
        database_ = std::make_shared<RocksDBWrapper>(config);
        if (!database_->open()) {
            return false;
        }
        store_ = std::make_unique<MVCCStore>(database_, clock_);
        return true;
    }

    void closeDatabase() {
        store_.reset();
        database_->close();
        database_.reset();
    }

    static std::vector<uint8_t> bytes(std::string_view value) {
        return {value.begin(), value.end()};
    }

    std::filesystem::path database_path_;
    std::shared_ptr<RocksDBWrapper> database_;
    std::shared_ptr<themis::HybridLogicalClock> clock_ =
        std::make_shared<themis::HybridLogicalClock>();
    std::unique_ptr<MVCCStore> store_;
};

TEST_F(MvccCommitIdentityTest, RollbackRetryAndReopenPreserveIdentityVersion) {
    const auto timestamp = HLCTimestamp::fromUnixNanoseconds(123'456'789);
    const MVCCStore::VersionIdentity identity{"coordinator-a", "transaction-a"};
    const auto value = bytes("durable-version");

    {
        auto aborted = database_->beginTransaction();
        ASSERT_TRUE(aborted);
        EXPECT_EQ(store_->putVersionInTxn(
                      *aborted, "entity/key", value, timestamp, identity),
                  MVCCStore::VersionWriteOutcome::APPLIED);
        EXPECT_GT(clock_->peek(), timestamp);
        aborted->rollback();
    }

    {
        auto absent = database_->beginTransaction();
        ASSERT_TRUE(absent);
        EXPECT_FALSE(store_->getVersionInTxn(
            *absent, "entity/key", timestamp, identity).has_value());
        absent->rollback();
    }

    {
        auto committed = database_->beginTransaction();
        ASSERT_TRUE(committed);
        ASSERT_EQ(store_->putVersionInTxn(
                      *committed, "entity/key", value, timestamp, identity),
                  MVCCStore::VersionWriteOutcome::APPLIED);
        ASSERT_TRUE(committed->commit());
    }

    closeDatabase();
    ASSERT_TRUE(openDatabase());

    {
        auto replay = database_->beginTransaction();
        ASSERT_TRUE(replay);
        EXPECT_EQ(store_->putVersionInTxn(
                      *replay, "entity/key", value, timestamp, identity),
                  MVCCStore::VersionWriteOutcome::ALREADY_PRESENT);
        EXPECT_EQ(store_->getVersionInTxn(
                      *replay, "entity/key", timestamp, identity),
                  std::optional<std::vector<uint8_t>>(value));
        ASSERT_TRUE(replay->commit());
    }
}

TEST_F(MvccCommitIdentityTest, RejectsIdentityAndPayloadCollisionsWithoutOverwrite) {
    const auto timestamp = HLCTimestamp::fromUnixNanoseconds(987'654'321);
    const MVCCStore::VersionIdentity identity{"coordinator-a", "transaction-a"};
    const MVCCStore::VersionIdentity other_identity{"coordinator-b", "transaction-b"};
    const auto original = bytes("original");

    auto first = database_->beginTransaction();
    ASSERT_TRUE(first);
    ASSERT_EQ(store_->putVersionInTxn(
                  *first, "entity/key", original, timestamp, identity),
              MVCCStore::VersionWriteOutcome::APPLIED);
    ASSERT_TRUE(first->commit());

    auto identity_conflict = database_->beginTransaction();
    ASSERT_TRUE(identity_conflict);
    EXPECT_EQ(store_->putVersionInTxn(
                  *identity_conflict, "entity/key", original, timestamp, other_identity),
              MVCCStore::VersionWriteOutcome::CONFLICT);
    identity_conflict->rollback();

    auto payload_conflict = database_->beginTransaction();
    ASSERT_TRUE(payload_conflict);
    EXPECT_EQ(store_->putVersionInTxn(
                  *payload_conflict, "entity/key", bytes("changed"), timestamp, identity),
              MVCCStore::VersionWriteOutcome::CONFLICT);
    payload_conflict->rollback();

    auto timestamp_conflict = database_->beginTransaction();
    ASSERT_TRUE(timestamp_conflict);
    EXPECT_EQ(store_->putVersionInTxn(
                  *timestamp_conflict, "entity/key", original,
                  HLCTimestamp(timestamp.value + 1), identity),
              MVCCStore::VersionWriteOutcome::CONFLICT);
    timestamp_conflict->rollback();

    auto verify = database_->beginTransaction();
    ASSERT_TRUE(verify);
    EXPECT_EQ(store_->getVersionInTxn(*verify, "entity/key", timestamp, identity),
              std::optional<std::vector<uint8_t>>(original));
    EXPECT_FALSE(store_->getVersionInTxn(
        *verify, "entity/key", timestamp, other_identity).has_value());
    verify->rollback();
}

TEST_F(MvccCommitIdentityTest, EmptyPayloadIsStoredAsAnIdentityBearingTombstone) {
    const auto timestamp = HLCTimestamp::fromUnixNanoseconds(246'802'468);
    const MVCCStore::VersionIdentity identity{"coordinator-a", "transaction-delete"};
    const std::vector<uint8_t> tombstone;

    {
        auto transaction = database_->beginTransaction();
        ASSERT_TRUE(transaction);
        EXPECT_EQ(store_->putVersionInTxn(
                      *transaction, "entity/deleted", tombstone, timestamp, identity),
                  MVCCStore::VersionWriteOutcome::APPLIED);
        ASSERT_TRUE(transaction->commit());
    }

    {
        auto reader = database_->beginTransaction();
        ASSERT_TRUE(reader);
        const auto stored = store_->getVersionInTxn(
            *reader, "entity/deleted", timestamp, identity);
        ASSERT_TRUE(stored.has_value());
        EXPECT_TRUE(stored->empty());
        reader->rollback();
    }
}

TEST_F(MvccCommitIdentityTest, LegacyMvccScansIgnoreIdentityNamespaceRecords) {
    constexpr std::string_view kIdentityNamespace = "\x01themis.mvcc.v2:";
    const auto timestamp = HLCTimestamp::fromUnixNanoseconds(135'791'357);
    const MVCCStore::VersionIdentity short_identity{"c", "t"};

    auto transaction = database_->beginTransaction();
    ASSERT_TRUE(transaction);
    ASSERT_EQ(store_->putVersionInTxn(
                  *transaction, "entity/key", bytes("v2-only"), timestamp,
                  short_identity),
              MVCCStore::VersionWriteOutcome::APPLIED);
    ASSERT_TRUE(transaction->commit());

    auto legacy_read = store_->getLatest("entity/key");
    ASSERT_TRUE(legacy_read);
    EXPECT_FALSE(legacy_read.value().has_value());

    std::vector<std::string> discovered_keys;
    store_->scanBaseKeys([&](std::string_view key) {
        discovered_keys.emplace_back(key);
        return true;
    });
    EXPECT_TRUE(discovered_keys.empty());

    std::vector<std::string> prefixed_keys;
    const auto prefix_scan = store_->scanBaseKeysWithPrefix(
        kIdentityNamespace, [&](std::string_view key) {
            prefixed_keys.emplace_back(key);
            return true;
        });
    ASSERT_TRUE(prefix_scan);
    EXPECT_TRUE(prefixed_keys.empty());

    auto reader_result = store_->beginSnapshot();
    ASSERT_TRUE(reader_result);
    auto reader = std::move(reader_result).value();
    const auto visible = reader.selectVisiblePrefix(
        "", timestamp, 10, sizeof(std::string), 1024, 100);
    ASSERT_TRUE(visible);
    EXPECT_TRUE(visible->empty());

    MVCCStore::SnapshotExportOptions export_options;
    export_options.include_key = [](std::string_view) { return true; };
    const auto exported = store_->exportSnapshot(export_options);
    ASSERT_TRUE(exported);
    EXPECT_TRUE(exported->records.empty());
}

} // namespace
