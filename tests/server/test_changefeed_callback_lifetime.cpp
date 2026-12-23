#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

#include "api/graphql.h"
#include "api/graphql_ws_handler.h"
#include "cdc/changefeed.h"
#include "server/changefeed_api_handler.h"
#include "storage/rocksdb_wrapper.h"

namespace {

class ChangefeedCallbackLifetimeTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("changefeed-callback-lifetime-" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch()
                                        .count())))
                       .string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(
            themis::RocksDBWrapper::Config{.db_path = db_path_});
        ASSERT_TRUE(storage_->open());
        changefeed_ = std::make_shared<themis::Changefeed>(
            storage_->getRawDB());
    }

    void TearDown() override {
        changefeed_.reset();
        if (storage_) {
            storage_->close();
        }
        std::filesystem::remove_all(db_path_);
    }

    void publish(std::string key) const {
        themis::Changefeed::ChangeEvent event;
        event.key = std::move(key);
        event.value = "{}";
        event.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
        event.timestamp_ms =
            static_cast<int64_t>(
                std::chrono::system_clock::now().time_since_epoch().count() /
                1'000'000);
        changefeed_->recordEvent(event);
    }

    std::string db_path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::Changefeed> changefeed_;
};

TEST_F(ChangefeedCallbackLifetimeTest,
       SseCallbackSurvivesTeardownWithoutOwningStream) {
    std::ostringstream output;
    themis::server::AsyncSSEStream::Config config;
    config.max_duration_seconds = 2;
    config.heartbeat_interval_ms = 0;

    themis::server::AsyncSSEStream stream(changefeed_, output, "", config);
    std::thread run_thread([&stream] { stream.run("orders:", {}); });
    std::thread publish_thread([this] {
        for (int i = 0; i < 200; ++i) {
            publish("orders:" + std::to_string(i));
            std::this_thread::yield();
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stream.close();
    publish_thread.join();
    run_thread.join();

    EXPECT_NO_THROW(publish("orders:after-close"));
}

TEST_F(ChangefeedCallbackLifetimeTest,
       GraphQlCallbackSurvivesResetAndHandlerDestruction) {
    auto handler =
        std::make_unique<themis::api::GraphQLWsHandler>(
            themis::graphql::ThemisSchemaBuilder::build(),
            themis::graphql::QueryLimits::defaults(),
            changefeed_.get());

    handler->handleFrame(R"({"type":"connection_init"})");
    const auto responses = handler->handleFrame(
        R"({"type":"subscribe","id":"orders","payload":{"query":"subscription { onChange(collection: \"orders\") { key } }"}})");
    ASSERT_FALSE(responses.empty());

    std::thread publish_thread([this] {
        for (int i = 0; i < 200; ++i) {
            publish("orders:" + std::to_string(i));
            std::this_thread::yield();
        }
    });

    handler->reset();
    handler.reset();
    publish_thread.join();

    EXPECT_NO_THROW(publish("orders:after-destroy"));
}

}  // namespace
