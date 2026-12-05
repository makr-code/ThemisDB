/**
 * @file test_api_query_deadline.cpp
 * @brief Regression coverage for server deadlines on POST /query (QRY-07).
 */

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "query/request_context.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/query_api_handler.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

namespace {

namespace http = boost::beast::http;

struct PollState {
    std::atomic<unsigned int> polls{0};
    unsigned int stop_after = 0;
};

bool stopAfterPolls(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    const auto poll = state->polls.fetch_add(1, std::memory_order_relaxed) + 1;
    return state->stop_after != 0 && poll >= state->stop_after;
}

bool pauseOnFirstPoll(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    if (state->polls.fetch_add(1, std::memory_order_relaxed) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return false;
}

class QueryDeadlineTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = std::filesystem::current_path() / ".qry07-api-test-data" /
                   ("query_" + std::to_string(suffix));
        std::filesystem::create_directories(db_path_.parent_path());

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        index_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        for (int i = 0; i < 512; ++i) {
            themis::BaseEntity entity("article-" + std::to_string(i));
            entity.setField("category", "known");
            ASSERT_TRUE(index_->put("articles", entity).ok);
        }
        handler_ = std::make_unique<themis::server::QueryApiHandler>(
            db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, false);
    }

    void TearDown() override {
        handler_.reset();
        index_.reset();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    static http::request<http::string_body> makeRequest(const std::string& value = "known") {
        http::request<http::string_body> req{http::verb::post, "/query", 11};
        req.body() = nlohmann::json{
            {"table", "articles"},
            {"predicates", nlohmann::json::array({{{"column", "category"}, {"value", value}}})},
            {"allow_full_scan", true},
            {"return", "entities"}
        }.dump();
        req.prepare_payload();
        return req;
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> index_;
    std::unique_ptr<themis::server::QueryApiHandler> handler_;
};

TEST_F(QueryDeadlineTest, TenantMismatchIsDeniedBeforeQueryExecution) {
    auto auth = std::make_shared<themis::AuthMiddleware>();
    auth->addToken({"reader", "reader", "tenant-b",
                    {"data:read"}});

    themis::PolicyEngine policy;
    themis::PolicyEngine::Policy collection_policy;
    collection_policy.id = "reader-articles";
    collection_policy.subjects = {"reader"};
    collection_policy.actions = {"read"};
    collection_policy.resources = {"collection:articles"};
    collection_policy.effect_allow = true;
    policy.setPolicies({collection_policy});

    auto tenant_handler = std::make_unique<themis::server::QueryApiHandler>(
        db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        auth, false, false, 0, 0, 0, "tenant-a", false, &policy);

    auto request = makeRequest();
    request.set(http::field::authorization, "Bearer reader");
    const auto response =
        tenant_handler->handleQuery(request, themis::query::RequestContext{});

    EXPECT_EQ(response.result(), http::status::forbidden);
    EXPECT_NE(response.body().find("tenant"), std::string::npos);
}

TEST_F(QueryDeadlineTest, FullScanSuccessReturnsMatchingEntities) {
    const themis::query::RequestContext active_request;
    const auto response = handler_->handleQuery(makeRequest(), active_request);

    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = nlohmann::json::parse(response.body());
    EXPECT_EQ(body["count"], 512);
    EXPECT_EQ(body["entities"].size(), 512u);
}

TEST_F(QueryDeadlineTest, NoMatchesRemainSuccessfulEmptyResults) {
    const auto response = handler_->handleQuery(makeRequest("missing"));

    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = nlohmann::json::parse(response.body());
    EXPECT_EQ(body["count"], 0);
    EXPECT_TRUE(body["entities"].empty());
}

TEST_F(QueryDeadlineTest, ExpiredServerDeadlineReturns504WithoutResults) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto response = handler_->handleQuery(makeRequest(), expired);

    ASSERT_EQ(response.result(), http::status::gateway_timeout);
    EXPECT_EQ(response.body().find("\"entities\""), std::string::npos);
}

TEST_F(QueryDeadlineTest, StricterBodyTimeoutRetains408Status) {
    auto request = makeRequest();
    auto body = nlohmann::json::parse(request.body());
    body["timeout_ms"] = 1;
    request.body() = body.dump();
    request.prepare_payload();

    PollState state;
    const themis::query::RequestContext server_request(
        nullptr, std::nullopt, &pauseOnFirstPoll, &state);
    const auto response = handler_->handleQuery(request, server_request);

    ASSERT_EQ(response.result(), http::status::request_timeout) << response.body();
    EXPECT_EQ(response.body().find("\"entities\""), std::string::npos);
}

TEST_F(QueryDeadlineTest, CancellationDuringFallbackScanDiscardsPartialResults) {
    PollState state;
    state.stop_after = 8;
    const themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto response = handler_->handleQuery(makeRequest(), cancelled);

    ASSERT_EQ(response.result(), http::status::gateway_timeout) << response.body();
    EXPECT_EQ(response.body().find("\"entities\""), std::string::npos);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
}

} // namespace
