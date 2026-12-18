/**
 * @file test_api_vector_search_deadline.cpp
 * @brief Focused tests for the cooperative deadline on POST /vector/search (QRY-07).
 *
 * Covers handler-level behavior only: client-disconnect cancellation is not
 * observable in synchronous dispatch and is not tested here.
 */

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "query/request_context.h"
#include "server/vector_api_handler.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

namespace {

namespace http = boost::beast::http;
using themis::server::VectorApiHandler;

struct PollState {
    std::atomic<unsigned int> polls{0};
    unsigned int stop_after = 0;
};

bool stopAfterPolls(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    const auto poll = state->polls.fetch_add(1, std::memory_order_relaxed) + 1;
    return state->stop_after != 0 && poll >= state->stop_after;
}

class VectorSearchDeadlineTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = std::filesystem::current_path() / ".qry07-api-test-data" /
                   ("vector_search_" + std::to_string(suffix));
        std::filesystem::create_directories(db_path_.parent_path());

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        index_ = std::make_shared<themis::VectorIndexManager>(*db_);
        const auto init = index_->init("vectors", 1, themis::VectorIndexManager::Metric::L2);
        ASSERT_TRUE(init.ok) << init.message;
        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        const auto tenant_index = secondary_index_->createIndex("vectors", "tenant");
        ASSERT_TRUE(tenant_index.ok) << tenant_index.message;
        const auto rank_index = secondary_index_->createIndex("vectors", "rank");
        ASSERT_TRUE(rank_index.ok) << rank_index.message;
        const auto score_index = secondary_index_->createIndex("vectors", "score");
        ASSERT_TRUE(score_index.ok) << score_index.message;
        const auto active_index = secondary_index_->createIndex("vectors", "active");
        ASSERT_TRUE(active_index.ok) << active_index.message;
        for (int i = 0; i < 8; ++i) {
            themis::BaseEntity entity("pk-" + std::to_string(i));
            entity.setField("embedding", std::vector<float>{static_cast<float>(i)});
            entity.setField("tenant", i < 4 ? "blue" : "red");
            entity.setField("rank", static_cast<int64_t>(i));
            entity.setField("score", static_cast<double>(i) + 0.25);
            entity.setField("active", i == 3);
            const auto status = index_->addEntity(entity);
            ASSERT_TRUE(status.ok) << status.message;
            const auto stored = secondary_index_->put("vectors", entity);
            ASSERT_TRUE(stored.ok) << stored.message;
        }
        handler_ = std::make_unique<VectorApiHandler>(
            db_, index_, nullptr, nullptr, nullptr, secondary_index_);
    }

    void TearDown() override {
        handler_.reset();
        secondary_index_.reset();
        index_.reset();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    static http::request<http::string_body> makeRequest(const nlohmann::json& body) {
        http::request<http::string_body> req{http::verb::post, "/vector/search", 11};
        req.body() = body.dump();
        req.prepare_payload();
        return req;
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::VectorIndexManager> index_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::unique_ptr<VectorApiHandler> handler_;
};

} // namespace

TEST_F(VectorSearchDeadlineTest, DefaultOverloadIsUnboundedAndReturnsResults) {
    const auto res = handler_->handleSearch(makeRequest({{"vector", {0.0}}, {"k", 3}}));
    ASSERT_EQ(res.result(), http::status::ok);
    EXPECT_EQ(nlohmann::json::parse(res.body())["count"], 3);
}

TEST_F(VectorSearchDeadlineTest, ContextWithoutDeadlineIsUnbounded) {
    const auto res = handler_->handleSearch(makeRequest({{"vector", {0.0}}, {"k", 3}}),
                                            themis::query::RequestContext{});
    EXPECT_EQ(res.result(), http::status::ok);
}

TEST_F(VectorSearchDeadlineTest, ExpiredDeadlineReturns504WithoutResults) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto res = handler_->handleSearch(makeRequest({{"vector", {0.0}}, {"k", 3}}), expired);
    ASSERT_EQ(res.result(), http::status::gateway_timeout);
    const auto body = res.body();
    EXPECT_EQ(body.find("pk-"), std::string::npos);
    EXPECT_EQ(body.find("\"results\""), std::string::npos);
}

TEST_F(VectorSearchDeadlineTest, ExpiredDeadlineReturns504InCursorMode) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto res = handler_->handleSearch(
        makeRequest({{"vector", {0.0}}, {"k", 3}, {"use_cursor", true}}), expired);
    ASSERT_EQ(res.result(), http::status::gateway_timeout);
    EXPECT_EQ(res.body().find("\"items\""), std::string::npos);
}

TEST_F(VectorSearchDeadlineTest, StopDuringSerializationDiscardsPartialOutput) {
    // Measure the exact poll count for KNN alone, then stop on the first
    // handler-side poll while it materializes the completed search results.
    PollState search_polls;
    const themis::query::RequestContext counting(
        nullptr, std::nullopt, &stopAfterPolls, &search_polls);
    auto [search_status, search_results] = index_->searchKnn(
        std::vector<float>{0.0f}, 8, nullptr, counting);
    ASSERT_TRUE(search_status.ok) << search_status.message;
    ASSERT_EQ(search_results.size(), 8u);
    ASSERT_GT(search_polls.polls.load(std::memory_order_relaxed), 0u);

    PollState state;
    state.stop_after = search_polls.polls.load(std::memory_order_relaxed) + 2;
    const themis::query::RequestContext ctx(nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto res = handler_->handleSearch(makeRequest({{"vector", {0.0}}, {"k", 8}}), ctx);

    ASSERT_EQ(res.result(), http::status::gateway_timeout);
    EXPECT_EQ(res.body().find("pk-"), std::string::npos);
    EXPECT_EQ(res.body().find("\"results\""), std::string::npos);
}

TEST_F(VectorSearchDeadlineTest, ValidationStatusPrecedesDeadline) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto res = handler_->handleSearch(makeRequest({{"k", 3}}), expired);
    EXPECT_EQ(res.result(), http::status::bad_request);
}

TEST_F(VectorSearchDeadlineTest, EqualityFilterRunsBeforeAnnAndUsesNearestMatch) {
    const auto res = handler_->handleSearch(
        makeRequest({{"vector", {0.0}}, {"k", 2}, {"filter", {{"tenant", "red"}}}}));

    ASSERT_EQ(res.result(), http::status::ok);
    const auto body = nlohmann::json::parse(res.body());
    ASSERT_EQ(body["count"], 2);
    EXPECT_EQ(body["results"][0]["pk"], "pk-4");
    EXPECT_EQ(body["results"][1]["pk"], "pk-5");
}

TEST_F(VectorSearchDeadlineTest, IndexedScalarEqualityUsesCanonicalEncoding) {
    const std::vector<std::pair<nlohmann::json, std::string>> filters = {
        {nlohmann::json{{"rank", 3}}, "pk-3"},
        {nlohmann::json{{"score", 3.25}}, "pk-3"},
        {nlohmann::json{{"active", true}}, "pk-3"},
        {nlohmann::json{{"tenant", "blue"}}, "pk-0"}
    };

    for (const auto& [filter, expected_pk] : filters) {
        SCOPED_TRACE(filter.dump());
        const auto res = handler_->handleSearch(makeRequest({
            {"vector", {0.0}}, {"k", 1}, {"filter", filter}}));
        ASSERT_EQ(res.result(), http::status::ok) << res.body();
        const auto body = nlohmann::json::parse(res.body());
        ASSERT_EQ(body["count"], 1);
        EXPECT_EQ(body["results"][0]["pk"], expected_pk);
    }
}

TEST_F(VectorSearchDeadlineTest, MultipleEqualityFiltersAreConjunctive) {
    const auto missing_index =
        secondary_index_->createIndex("vectors", "kind");
    ASSERT_TRUE(missing_index.ok) << missing_index.message;
    themis::BaseEntity entity("pk-9");
    entity.setField("embedding", std::vector<float>{-1.0f});
    entity.setField("tenant", "blue");
    entity.setField("kind", "report");
    ASSERT_TRUE(index_->addEntity(entity).ok);
    ASSERT_TRUE(secondary_index_->put("vectors", entity).ok);

    const auto res = handler_->handleSearch(makeRequest({
        {"vector", {-1.0}}, {"k", 10},
        {"filter", {{"tenant", "blue"}, {"kind", "report"}}}}));

    ASSERT_EQ(res.result(), http::status::ok);
    const auto body = nlohmann::json::parse(res.body());
    ASSERT_EQ(body["count"], 1);
    EXPECT_EQ(body["results"][0]["pk"], "pk-9");
}

TEST_F(VectorSearchDeadlineTest, EmptyFilterPreservesUnfilteredSearch) {
    const auto res = handler_->handleSearch(
        makeRequest({{"vector", {0.0}}, {"k", 3}, {"filter", nlohmann::json::object()}}));
    ASSERT_EQ(res.result(), http::status::ok);
    EXPECT_EQ(nlohmann::json::parse(res.body())["count"], 3);
}

TEST_F(VectorSearchDeadlineTest, RejectsNonScalarFilterValuesWithoutSearching) {
    const auto res = handler_->handleSearch(makeRequest({
        {"vector", {0.0}}, {"k", 3},
        {"filter", {{"tenant", nlohmann::json::array({"blue"})}}}}));
    EXPECT_EQ(res.result(), http::status::bad_request);
}

TEST_F(VectorSearchDeadlineTest, FilteredExpiredDeadlineReturns504WithoutResults) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto res = handler_->handleSearch(
        makeRequest({{"vector", {0.0}}, {"k", 3},
                     {"filter", {{"tenant", "blue"}}}}),
        expired);

    ASSERT_EQ(res.result(), http::status::gateway_timeout);
    EXPECT_EQ(res.body().find("\"results\""), std::string::npos);
}
