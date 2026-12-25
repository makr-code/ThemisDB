#include <gtest/gtest.h>

#include "cdc/changefeed.h"
#include "utils/logger.h"

#include <rocksdb/utilities/options_util.h>
#include <rocksdb/utilities/transaction_db.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace themis::utils {

// Changefeed's only logger dependency in these focused gates is the template
// logging path's metrics storage. Keep the logger infrastructure local so this
// target does not need the unrelated aggregate module graph.
LogMetrics Logger::metrics_{};

LogMetrics& Logger::metricsStorage() {
    return metrics_;
}

}  // namespace themis::utils

namespace {

namespace fs = std::filesystem;
using themis::Changefeed;

class ChangefeedReplayGatesTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = (fs::temp_directory_path() /
                    ("themis_cdc_replay_gates_" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch()
                                        .count())))
                       .string();
        fs::create_directories(db_path_);

        rocksdb::Options options;
        options.create_if_missing = true;
        options.merge_operator = Changefeed::makeSequenceMergeOperator();
        rocksdb::TransactionDBOptions transaction_options;
        rocksdb::TransactionDB* raw_db = nullptr;
        ASSERT_TRUE(rocksdb::TransactionDB::Open(
                        options, transaction_options, db_path_, &raw_db)
                        .ok());
        db_.reset(raw_db);
        feed_ = std::make_unique<Changefeed>(db_.get());
    }

    void TearDown() override {
        Changefeed::TestHooks::clearListIteratorStatusFailure();
        feed_.reset();
        db_.reset();
        std::error_code ignored;
        fs::remove_all(db_path_, ignored);
    }

    Changefeed::ChangeEvent makeEvent(size_t index) const {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "profile:" + std::to_string(index);
        event.value = std::string(32, static_cast<char>('a' + (index % 26)));
        return event;
    }

    std::string db_path_;
    std::unique_ptr<rocksdb::TransactionDB> db_;
    std::unique_ptr<Changefeed> feed_;
};

TEST_F(ChangefeedReplayGatesTest, IteratorStatusFailureThrowsWithoutPartialResult) {
    for (size_t i = 0; i < 8; ++i) {
        feed_->recordEvent(makeEvent(i));
    }

    Changefeed::ListOptions options;
    options.limit = 8;
    Changefeed::TestHooks::failListIteratorStatusAfter(3);

    std::optional<std::vector<Changefeed::ChangeEvent>> result;
    EXPECT_THROW(
        {
            result.emplace(feed_->listEvents(options));
        },
        std::runtime_error);
    EXPECT_FALSE(result.has_value())
        << "A failed iterator status must not expose already scanned events";
}

TEST_F(ChangefeedReplayGatesTest, MissingSequenceThrowsWithoutPartialReplay) {
    for (size_t i = 0; i < 3; ++i) {
        feed_->recordEvent(makeEvent(i));
    }
    ASSERT_TRUE(db_->Delete(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000002").ok());

    Changefeed::ListOptions options;
    options.limit = 3;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, MissingCommittedTailThrows) {
    for (size_t i = 0; i < 3; ++i) {
        feed_->recordEvent(makeEvent(i));
    }
    ASSERT_TRUE(db_->Delete(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000003").ok());

    Changefeed::ListOptions options;
    options.from_sequence = 2;
    options.limit = 1;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, EventAboveSnapshotWatermarkFailsClosed) {
    feed_->recordEvent(makeEvent(0));
    feed_->recordEvent(makeEvent(1));
    const uint64_t stale_watermark = 1;
    const std::string stale_value(
        reinterpret_cast<const char*>(&stale_watermark),
        sizeof(stale_watermark));
    ASSERT_TRUE(db_->Put(
        rocksdb::WriteOptions{}, "changefeed_sequence", stale_value).ok());

    Changefeed::ListOptions options;
    options.limit = 2;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, GapMarkerAboveSnapshotWatermarkFailsClosed) {
    for (size_t i = 0; i < 3; ++i) {
        feed_->recordEvent(makeEvent(i));
    }
    ASSERT_EQ(feed_->deleteOldEvents(4), 3u);
    const uint64_t stale_watermark = 2;
    const std::string stale_value(
        reinterpret_cast<const char*>(&stale_watermark),
        sizeof(stale_watermark));
    ASSERT_TRUE(db_->Put(
        rocksdb::WriteOptions{}, "changefeed_sequence", stale_value).ok());

    Changefeed::ListOptions options;
    options.limit = 1;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, EventSequenceMustMatchStorageKey) {
    feed_->recordEvent(makeEvent(0));
    auto stored = makeEvent(0);
    stored.sequence = 2;
    ASSERT_TRUE(db_->Put(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000001",
        stored.toJson().dump()).ok());

    Changefeed::ListOptions options;
    options.limit = 1;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, UnknownEventTypeFailsClosed) {
    feed_->recordEvent(makeEvent(0));
    nlohmann::json stored = {
        {"sequence", 1},
        {"type", "UNKNOWN"},
        {"key", "profile:0"},
        {"value", "{}"},
        {"timestamp_ms", 1},
        {"metadata", nullptr},
    };
    ASSERT_TRUE(db_->Put(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000001",
        stored.dump()).ok());

    Changefeed::ListOptions options;
    options.limit = 1;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);
}

TEST_F(ChangefeedReplayGatesTest, ReplayBeforeRetentionBoundaryFailsClosed) {
    for (size_t i = 0; i < 3; ++i) {
        feed_->recordEvent(makeEvent(i));
    }
    ASSERT_TRUE(db_->Delete(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000001").ok());

    Changefeed::ListOptions options;
    options.from_sequence = 0;
    options.limit = 3;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);

    options.from_sequence = 1;
    EXPECT_EQ(feed_->listEvents(options).size(), 2u);
}

TEST_F(ChangefeedReplayGatesTest, ManagedRetentionIsTerminalBeforeItsBoundary) {
    for (size_t i = 0; i < 3; ++i) {
        feed_->recordEvent(makeEvent(i));
    }
    ASSERT_EQ(feed_->deleteOldEvents(2), 1u);

    Changefeed::ListOptions options;
    options.limit = 3;
    EXPECT_THROW(feed_->listEvents(options), std::runtime_error);

    options.from_sequence = 1;
    const auto retained = feed_->listEvents(options);
    ASSERT_EQ(retained.size(), 2u);
    EXPECT_EQ(retained.front().sequence, 2u);
    EXPECT_EQ(retained.back().sequence, 3u);
}

TEST_F(ChangefeedReplayGatesTest, BoundedReplayFixedProfileLatencyBaseline) {
    constexpr size_t kStoredEvents = 1024;
    constexpr size_t kFromIndex = 255;
    constexpr size_t kReplayLimit = 128;
    constexpr size_t kMeasuredRuns = 21;
    constexpr long long kPerReplaySafetyCeilingMs = 10000;

    std::vector<uint64_t> sequences;
    sequences.reserve(kStoredEvents);
    for (size_t i = 0; i < kStoredEvents; ++i) {
        sequences.push_back(feed_->recordEvent(makeEvent(i)).sequence);
    }

    Changefeed::ListOptions options;
    options.from_sequence = sequences[kFromIndex];
    options.limit = kReplayLimit;

    // Warm cache and fixed cursor path before measurement.
    ASSERT_EQ(feed_->listEvents(options).size(), kReplayLimit);

    std::vector<long long> latency_us;
    latency_us.reserve(kMeasuredRuns);
    for (size_t run = 0; run < kMeasuredRuns; ++run) {
        const auto start = std::chrono::steady_clock::now();
        const auto events = feed_->listEvents(options);
        const auto elapsed_us =
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start)
                .count();

        ASSERT_EQ(events.size(), kReplayLimit);
        ASSERT_EQ(events.front().sequence, sequences[kFromIndex + 1]);
        ASSERT_EQ(events.back().sequence,
                  sequences[kFromIndex + kReplayLimit]);
        latency_us.push_back(elapsed_us);
    }

    std::sort(latency_us.begin(), latency_us.end());
    const long long median_us = latency_us[latency_us.size() / 2];
    const long long p95_us =
        latency_us[(latency_us.size() * 95 - 1) / 100];

    RecordProperty("bounded_profile_stored_events",
                   static_cast<int>(kStoredEvents));
    RecordProperty("bounded_profile_limit", static_cast<int>(kReplayLimit));
    RecordProperty("bounded_profile_runs", static_cast<int>(kMeasuredRuns));
    RecordProperty("bounded_replay_median_us", median_us);
    RecordProperty("bounded_replay_p95_us", p95_us);

    // Count/order are exact. The wide deadline is an environment-independent
    // safety gate for this fixed bounded profile, not a hardware throughput
    // claim: a regression to polling, full-store replay, or deadlock exceeds it.
    EXPECT_LT(p95_us, kPerReplaySafetyCeilingMs * 1000)
        << "median_us=" << median_us << ", p95_us=" << p95_us;
}

}  // namespace
