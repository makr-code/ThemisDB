// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include "server/timeseries_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "timeseries/tsstore.h"

#include <rocksdb/options.h>
#include <rocksdb/utilities/transaction_db.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace {

namespace http = boost::beast::http;

struct PollState {
    std::atomic<unsigned int> polls{0};
    unsigned int stop_after{0};
};

bool stopAfterPolls(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    return state->polls.fetch_add(1, std::memory_order_relaxed) + 1 >=
           state->stop_after;
}

class TimeSeriesRequestContextTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix =
            std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = std::filesystem::current_path() /
                   (".svr-ts-01-" + std::to_string(suffix));
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());

        themis::TSStore::Config ts_config;
        ts_config.compression = themis::TSStore::CompressionType::None;
        store_ = std::make_shared<themis::TSStore>(
            storage_->getRawDB(), nullptr, ts_config);
        handler_ = std::make_unique<themis::server::TimeSeriesApiHandler>(
            storage_, store_, nullptr, nullptr);
    }

    void TearDown() override {
        handler_.reset();
        store_.reset();
        storage_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    http::request<http::string_body> makeRequest(const char* target) const {
        http::request<http::string_body> request{
            http::verb::post, target, 11};
        request.body() = nlohmann::json{
            {"metric", "svr-ts-01"},
            {"entity", "server"},
            {"from_ms", 0},
            {"to_ms", 100000},
            {"limit", 10000}}.dump();
        request.prepare_payload();
        return request;
    }

    void putRaw(const std::string& key, const std::string& value) {
        ASSERT_TRUE(storage_->getRawDB()
                        ->Put(rocksdb::WriteOptions{}, key, value)
                        .ok());
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::TSStore> store_;
    std::unique_ptr<themis::server::TimeSeriesApiHandler> handler_;
};

TEST_F(TimeSeriesRequestContextTest, ExpiredDeadlineReturns408WithoutResults) {
    themis::query::RequestContext expired(
        nullptr,
        themis::query::RequestContext::Clock::now() -
            std::chrono::milliseconds{1});

    const auto response =
        handler_->handleQuery(makeRequest("/ts/query"), expired);

    ASSERT_EQ(response.result(), http::status::request_timeout)
        << response.body();
    EXPECT_EQ(response.body().find("\"data\""), std::string::npos);

    const auto aggregate = handler_->handleAggregate(
        makeRequest("/ts/aggregate"), expired);
    ASSERT_EQ(aggregate.result(), http::status::request_timeout)
        << aggregate.body();
    EXPECT_EQ(aggregate.body().find("\"aggregation\""), std::string::npos);
}

TEST_F(TimeSeriesRequestContextTest,
       CancellationDuringScanReturns499WithoutPartialResults) {
    for (int i = 0; i < 64; ++i) {
        themis::TSStore::DataPoint point{
            "svr-ts-01", "server", i, static_cast<double>(i),
            nlohmann::json::object(), nlohmann::json::object()};
        ASSERT_TRUE(store_->putDataPoint(point));
    }

    PollState state;
    state.stop_after = 8;
    themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);

    const auto response =
        handler_->handleQuery(makeRequest("/ts/query"), cancelled);

    ASSERT_EQ(response.result(), static_cast<http::status>(499))
        << response.body();
    EXPECT_EQ(response.body().find("\"data\""), std::string::npos);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);

    const auto aggregate = handler_->handleAggregate(
        makeRequest("/ts/aggregate"), cancelled);
    ASSERT_EQ(aggregate.result(), static_cast<http::status>(499))
        << aggregate.body();
    EXPECT_EQ(aggregate.body().find("\"aggregation\""), std::string::npos);
}

TEST_F(TimeSeriesRequestContextTest, MalformedRawRecordFailsQueryAndAggregate) {
    putRaw("ts:svr-ts-01:server:00000000000000000100", "{not-json");
    const themis::query::RequestContext active;

    const auto query = handler_->handleQuery(
        makeRequest("/ts/query"), active);
    ASSERT_EQ(query.result(), http::status::internal_server_error)
        << query.body();
    EXPECT_EQ(query.body().find("\"data\""), std::string::npos);

    const auto aggregate = handler_->handleAggregate(
        makeRequest("/ts/aggregate"), active);
    ASSERT_EQ(aggregate.result(), http::status::internal_server_error)
        << aggregate.body();
    EXPECT_EQ(aggregate.body().find("\"aggregation\""), std::string::npos);
}

TEST_F(TimeSeriesRequestContextTest,
       MalformedChunkFailsQueryAndAggregate) {
    putRaw("tsc:svr-ts-01:server:100:200", "{not-json");
    const themis::query::RequestContext active;

    const auto query = handler_->handleQuery(
        makeRequest("/ts/query"), active);
    ASSERT_EQ(query.result(), http::status::internal_server_error)
        << query.body();
    EXPECT_EQ(query.body().find("\"data\""), std::string::npos);

    const auto aggregate = handler_->handleAggregate(
        makeRequest("/ts/aggregate"), active);
    ASSERT_EQ(aggregate.result(), http::status::internal_server_error)
        << aggregate.body();
    EXPECT_EQ(aggregate.body().find("\"aggregation\""), std::string::npos);
}

} // namespace
