#include <gtest/gtest.h>

#include "server/changefeed_api_handler.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>

namespace {

using themis::Changefeed;
using themis::RocksDBWrapper;
using themis::server::AsyncSSEStream;

class ChangefeedSsePollingContractTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = (std::filesystem::temp_directory_path() /
                 ("themis-sse-polling-" +
                  std::to_string(std::chrono::steady_clock::now()
                                     .time_since_epoch()
                                     .count()))).string();
        RocksDBWrapper::Config config;
        config.db_path = path_;
        database_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(database_->open());
        Changefeed::RetentionPolicy retention;
        retention.enabled = false;
        changefeed_ = std::make_shared<Changefeed>(
            database_->getRawDB(), nullptr, retention);
    }

    void TearDown() override {
        changefeed_.reset();
        database_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    void append(std::string key) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = std::move(key);
        event.value = "{}";
        changefeed_->recordEvent(std::move(event));
    }

    std::string path_;
    std::shared_ptr<RocksDBWrapper> database_;
    std::shared_ptr<Changefeed> changefeed_;
};

TEST_F(ChangefeedSsePollingContractTest,
       SparseFilteredBacklogAdvancesPastNonMatchingEvents) {
    for (int i = 0; i < 250; ++i) {
        append("other:" + std::to_string(i));
    }
    append("alpha:target");

    std::ostringstream output;
    AsyncSSEStream::Config config;
    config.from_sequence = 0;
    config.max_duration_seconds = 1;
    config.heartbeat_interval_ms = 0;
    config.max_events_per_drain = 10;
    AsyncSSEStream stream(changefeed_, output, "", config);

    EXPECT_EQ(stream.run("alpha:", {}), 1u);
    EXPECT_NE(output.str().find("alpha:target"), std::string::npos);
    EXPECT_EQ(stream.getDroppedEventCount(), 0u);
}

TEST_F(ChangefeedSsePollingContractTest,
       RateLimitIsEnforcedAndIncompleteWindowIsExplicit) {
    for (int i = 0; i < 5; ++i) {
        append("rate:" + std::to_string(i));
    }

    std::ostringstream output;
    AsyncSSEStream::Config config;
    config.from_sequence = 0;
    config.max_duration_seconds = 1;
    config.heartbeat_interval_ms = 0;
    config.max_events_per_drain = 10;
    config.max_events_per_second = 2;
    AsyncSSEStream stream(changefeed_, output, "", config);

    EXPECT_EQ(stream.run("rate:", {}), 2u);
    EXPECT_GE(stream.getDroppedEventCount(), 1u);
}

TEST_F(ChangefeedSsePollingContractTest,
       PendingRedeliveryConsumesTheSameInitialRateBudget) {
    for (int i = 0; i < 3; ++i) {
        append("pending:" + std::to_string(i));
    }

    std::ostringstream output;
    AsyncSSEStream::Config config;
    config.from_sequence = 0;
    config.max_duration_seconds = 1;
    config.heartbeat_interval_ms = 0;
    config.max_events_per_drain = 10;
    config.max_events_per_second = 2;
    config.initial_rate_window_events = 2;
    AsyncSSEStream stream(changefeed_, output, "", config);

    EXPECT_EQ(stream.run("pending:", {}), 0u);
    EXPECT_GE(stream.getDroppedEventCount(), 1u);
    EXPECT_TRUE(output.str().empty());
}

TEST_F(ChangefeedSsePollingContractTest,
       ResumeCursorNeverMovesBackward) {
    append("resume:1");

    std::ostringstream output;
    AsyncSSEStream::Config config;
    config.from_sequence = 42;
    config.max_duration_seconds = 1;
    config.heartbeat_interval_ms = 0;
    config.max_events_per_drain = 10;
    AsyncSSEStream stream(changefeed_, output, "", config);

    EXPECT_EQ(stream.run("resume:", {}), 0u);
    append("resume:2");
    EXPECT_TRUE(output.str().empty());
}

}  // namespace
