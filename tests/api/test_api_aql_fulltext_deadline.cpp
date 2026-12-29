/**
 * @file test_api_aql_fulltext_deadline.cpp
 * @brief Focused tests for cooperative deadlines on AQL full-text retrieval (QRY-07).
 */

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "query/aql_runner.h"
#include "query/query_engine.h"
#include "query/query_optimizer.h"
#include "query/request_context.h"
#include "query/terminal_outcome.h"
#include "themis/base/interfaces/index_interface.h"
#include "server/query_api_handler.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/cursor.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

namespace http = boost::beast::http;

struct PollState {
    std::atomic<unsigned int> polls{0};
    unsigned int stop_after = 0;
};

class DispatchStorage final : public themis::IStorageEngine {
public:
    themis::Result<void> open(const std::string&) override {
        return themis::OkVoid();
    }
    void close() override {}
    themis::Result<void> put(const std::string& key,
                             const std::string& value) override {
        values[key] = value;
        return themis::OkVoid();
    }
    themis::Result<std::string> get(const std::string& key) override {
        auto it = values.find(key);
        if (it == values.end()) {
            return themis::Err<std::string>(
                themis::errors::ErrorCode::ERR_DOC_NOT_FOUND, key);
        }
        return themis::Ok(it->second);
    }
    themis::Result<void> del(const std::string& key) override {
        values.erase(key);
        return themis::OkVoid();
    }
    themis::Result<void> scanPrefix(
        std::string_view prefix,
        std::function<bool(std::string_view, std::string_view)> callback) override {
        ++scan_calls;
        for (const auto& [key, value] : values) {
            if (key.starts_with(prefix) && !callback(key, value)) break;
        }
        return themis::OkVoid();
    }
    std::unordered_map<std::string, std::string> values;
    int scan_calls = 0;
};

class DispatchIndex final : public themis::IIndexManager {
public:
    std::optional<themis::IndexCapabilities> getCapabilities(
        std::string_view) const override { return std::nullopt; }
    std::optional<themis::IndexStatistics> getIndexSummary(
        std::string_view) const override { return std::nullopt; }
    themis::Result<themis::ISecondaryIndex*> createSecondaryIndex(
        std::string_view, std::string_view, const std::string&) override {
        return themis::Err<themis::ISecondaryIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    themis::Result<themis::IVectorIndex*> createVectorIndex(
        std::string_view, uint32_t, const std::string&) override {
        return themis::Err<themis::IVectorIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    themis::Result<themis::IGraphIndex*> createGraphIndex(
        std::string_view, const std::string&) override {
        return themis::Err<themis::IGraphIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    themis::Result<themis::ISecondaryIndex*> getSecondaryIndex(
        std::string_view) const override {
        return themis::Err<themis::ISecondaryIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    themis::Result<themis::IVectorIndex*> getVectorIndex(
        std::string_view) const override {
        return themis::Err<themis::IVectorIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    themis::Result<themis::IGraphIndex*> getGraphIndex(
        std::string_view) const override {
        return themis::Err<themis::IGraphIndex*>(
            themis::errors::ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    themis::Result<std::vector<std::string>> lookupSecondaryIndex(
        std::string_view collection, std::string_view column,
        std::string_view value) const override {
        std::string normalized(value);
        if (normalized.size() >= 2 &&
            normalized.front() == '"' && normalized.back() == '"') {
            normalized = nlohmann::json::parse(normalized).get<std::string>();
        }
        const auto it = keys.find(std::string(collection) + ":" +
                                  std::string(column) + "=" + normalized);
        if (it != keys.end()) {
            return themis::Ok(it->second);
        }
        const std::string prefix =
            std::string(collection) + ":" + std::string(column) + "=";
        for (const auto& [candidate, result] : keys) {
            if (candidate.starts_with(prefix)) {
                return themis::Ok(result);
            }
        }
        return themis::Ok(std::vector<std::string>{});
    }
    themis::Result<void> dropIndex(std::string_view) override {
        return themis::OkVoid();
    }
    std::vector<std::string> listIndexes() const override { return {}; }
    themis::Result<themis::IndexType> getIndexType(
        std::string_view) const override {
        return themis::Err<themis::IndexType>(
            themis::errors::ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    std::unordered_map<std::string, std::vector<std::string>> keys;
};

bool stopAfterPolls(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    const auto poll = state->polls.fetch_add(1, std::memory_order_relaxed) + 1;
    return state->stop_after != 0 && poll >= state->stop_after;
}

bool stopOnPoll(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    const auto poll = state->polls.fetch_add(1, std::memory_order_relaxed) + 1;
    return state->stop_after != 0 && poll == state->stop_after;
}

bool pauseOnPoll(const void* opaque) noexcept {
    auto* state = const_cast<PollState*>(static_cast<const PollState*>(opaque));
    const auto poll = state->polls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (poll == state->stop_after) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    }
    return false;
}

class AqlFulltextDeadlineTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = std::filesystem::current_path() / ".qry07-api-test-data" /
                   ("aql_fulltext_" + std::to_string(suffix));
        std::filesystem::create_directories(db_path_.parent_path());

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        index_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        const auto index_status = index_->createFulltextIndex("articles", "content");
        ASSERT_TRUE(index_status.ok) << index_status.message;
        const auto category_index_status = index_->createIndex("articles", "category");
        ASSERT_TRUE(category_index_status.ok) << category_index_status.message;
        const auto status_index_status = index_->createIndex("articles", "status");
        ASSERT_TRUE(status_index_status.ok) << status_index_status.message;
        const auto rank_index_status = index_->createRangeIndex("articles", "rank");
        ASSERT_TRUE(rank_index_status.ok) << rank_index_status.message;
        for (int i = 0; i < 128; ++i) {
            themis::BaseEntity entity("article-" + std::to_string(i));
            entity.setField("content", "deadlineprobe fulltext cancellation coverage");
            entity.setField("category", i % 2 == 0 ? "even" : "odd");
            entity.setField("status", "published");
            entity.setField("rank", std::to_string(i));
            entity.setField("unindexed", "fallback");
            const auto put_status = index_->put("articles", entity);
            ASSERT_TRUE(put_status.ok) << put_status.message;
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

    static http::request<http::string_body> makeRequest(
        std::string query,
        bool allow_full_scan = false
    ) {
        http::request<http::string_body> req{http::verb::post, "/query/aql", 11};
        nlohmann::json body{{"query", std::move(query)}};
        if (allow_full_scan) {
            body["allow_full_scan"] = true;
        }
        req.body() = body.dump();
        req.prepare_payload();
        return req;
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> index_;
    std::unique_ptr<themis::server::QueryApiHandler> handler_;
};

TEST_F(AqlFulltextDeadlineTest, RequestAwareIndexedQueryWorksWithEitherOptimizeSetting) {
    const std::string query =
        "FOR d IN articles FILTER d.category == \"even\" RETURN d";
    themis::query::QueryEngine engine(*db_, *index_);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.allow_full_scan = false;
    for (bool optimize : {false, true}) {
        SCOPED_TRACE(optimize);
        dispatch.optimize = optimize;
        engine.setAqlDispatchOptions(dispatch);
        auto stop_reason = themis::query::StopReason::None;
        const auto result = themis::executeAql(
            query, engine, themis::query::RequestContext{}, &stop_reason);
        ASSERT_TRUE(result) << result.error().message();
        EXPECT_EQ(stop_reason, themis::query::StopReason::None);
        ASSERT_EQ(result->at("results").size(), 64u);
        for (const auto& row : result->at("results")) {
            EXPECT_EQ(row.at("category"), "even");
        }
    }
}

TEST_F(AqlFulltextDeadlineTest, RunnerAndHttpShareLimitsAndRejectDmlBeforeMutation) {
    const std::string query =
        "FOR d IN articles FILTER d.category == \"even\" RETURN d";
    themis::query::QueryEngine engine(*db_, *index_);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.optimize = true;
    dispatch.allow_full_scan = false;
    dispatch.limits.max_rows = 1;
    engine.setAqlDispatchOptions(dispatch);

    const auto direct = themis::executeAql(
        query, engine, themis::query::RequestContext{});
    ASSERT_FALSE(direct);
    EXPECT_EQ(direct.error().code(),
              themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
    EXPECT_EQ(themis::query::terminalOutcomeFromError(direct.error()),
              themis::query::TerminalOutcome::TruncatedByCap);

    auto request = makeRequest(query);
    auto request_body = nlohmann::json::parse(request.body());
    request_body["max_rows"] = 1;
    request_body["allow_full_scan"] = false;
    request.body() = request_body.dump();
    request.prepare_payload();
    const auto http_result = handler_->handleQueryAql(request);
    ASSERT_EQ(http_result.result(), http::status::payload_too_large)
        << http_result.body();
    const auto http_body = nlohmann::json::parse(http_result.body());
    EXPECT_EQ(http_body.at("terminal_outcome"), "truncated_by_cap");
    EXPECT_TRUE(http_body.at("truncated").get<bool>());
    EXPECT_FALSE(http_body.contains("entities"));

    const auto before = db_->get(
        themis::KeySchema::makeRelationalKey("articles", "article-0"));
    ASSERT_TRUE(before);
    ASSERT_TRUE(before->has_value());
    const auto dml = handler_->handleQueryAql(
        makeRequest("INSERT {name: \"mutated\"} INTO articles"));
    EXPECT_EQ(dml.result(), http::status::bad_request);
    const auto after = db_->get(
        themis::KeySchema::makeRelationalKey("articles", "article-0"));
    ASSERT_TRUE(after);
    ASSERT_TRUE(after->has_value());
    EXPECT_EQ(*after, *before);
}

TEST_F(AqlFulltextDeadlineTest, RunnerAndHttpShareProjectedResultsUnderConcurrency) {
    const std::string query =
        "FOR d IN articles FILTER d.category == \"even\" "
        "SORT d.rank DESC LIMIT 3 RETURN {key:d._key, category:d.category}";
    themis::query::QueryEngine engine(*db_, *index_);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.optimize = true;
    dispatch.allow_full_scan = false;
    engine.setAqlDispatchOptions(dispatch);
    const auto direct = themis::executeAql(query, engine);
    ASSERT_TRUE(direct) << direct.error().message();
    ASSERT_TRUE((*direct)["results"].is_array());
    ASSERT_EQ((*direct)["results"].size(), 3u);

    const auto http_result = handler_->handleQueryAql(makeRequest(query));
    ASSERT_EQ(http_result.result(), http::status::ok) << http_result.body();
    const auto http_body = nlohmann::json::parse(http_result.body());
    EXPECT_EQ(http_body.at("results"), direct->at("results"));
    EXPECT_EQ(http_body.at("terminal_outcome"), direct->at("terminal_outcome"));

    std::array<std::thread, 4> workers;
    std::atomic<unsigned int> successes{0};
    for (auto& worker : workers) {
        worker = std::thread([&] {
            for (int i = 0; i < 8; ++i) {
                if (themis::executeAql(
                        "FOR d IN articles FILTER d.category == \"even\" RETURN d",
                        engine)) {
                    ++successes;
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    EXPECT_EQ(successes.load(), 32u);
}

TEST_F(AqlFulltextDeadlineTest, SortUsesSourceValuesAndCollectIsDispatched) {
    for (const auto& [pk, rank] :
         std::array<std::pair<std::string, int>, 3>{
             {{"a", 3}, {"b", 1}, {"c", 2}}}) {
        themis::BaseEntity entity(pk);
        entity.setField("rank", std::to_string(rank));
        entity.setField("bucket", rank % 2 == 0 ? "even" : "odd");
        ASSERT_TRUE(index_->put("semantic", entity).ok);
    }
    themis::query::QueryEngine engine(*db_, *index_);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.allow_full_scan = true;
    engine.setAqlDispatchOptions(dispatch);

    const auto sorted = themis::executeAql(
        "FOR d IN semantic SORT d.rank DESC RETURN {id:d._key}", engine);
    ASSERT_TRUE(sorted) << sorted.error().message();
    ASSERT_EQ((*sorted)["results"].size(), 3u);
    EXPECT_EQ((*sorted)["results"][0]["id"], "a");
    EXPECT_EQ((*sorted)["results"][1]["id"], "c");
    EXPECT_EQ((*sorted)["results"][2]["id"], "b");

    const auto collected = themis::executeAql(
        "FOR d IN semantic COLLECT bucket = d.bucket "
        "AGGREGATE total = COUNT() RETURN {bucket:bucket,total:total}", engine);
    ASSERT_TRUE(collected) << collected.error().message();
    EXPECT_EQ((*collected)["type"], "collect");
    ASSERT_EQ((*collected)["results"].size(), 2u);
    EXPECT_EQ((*collected)["results"][0]["bucket"], "even");
    EXPECT_EQ((*collected)["results"][0]["total"], 1);
    EXPECT_EQ((*collected)["results"][1]["bucket"], "odd");
    EXPECT_EQ((*collected)["results"][1]["total"], 2);

    ASSERT_TRUE(index_->createRangeIndex("semantic", "rank").ok);
    dispatch.allow_full_scan = false;
    engine.setAqlDispatchOptions(dispatch);
    const auto indexed_projection = themis::executeAql(
        "FOR d IN semantic FILTER d.rank >= '1' SORT d.rank DESC "
        "RETURN {id:d._key}", engine);
    ASSERT_TRUE(indexed_projection) << indexed_projection.error().message();
    ASSERT_EQ((*indexed_projection)["results"].size(), 3u);
}

TEST_F(AqlFulltextDeadlineTest,
       InterfaceProjectionJoinAndCorruptionPreserveTypedOutcomesWithoutHiddenScan) {
    auto storage = std::make_shared<DispatchStorage>();
    auto indexes = std::make_shared<DispatchIndex>();
    const auto put = [&](const std::string& table,
                         const std::string& pk,
                         const nlohmann::json& value) {
        themis::BaseEntity entity = themis::BaseEntity::fromJson(pk, value.dump());
        const auto blob = entity.serialize();
        storage->values[themis::KeySchema::makeRelationalKey(table, pk)] =
            std::string(blob.begin(), blob.end());
        indexes->keys[table + ":kind=selected"].push_back(pk);
    };
    put("left_items", "1", {{"kind", "selected"}, {"join", "x"}});
    put("right_items", "2", {{"kind", "selected"}, {"join", "x"}});

    themis::query::QueryEngine engine(storage, indexes);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.allow_full_scan = false;
    engine.setAqlDispatchOptions(dispatch);

    const auto projected = themis::executeAql(
        "FOR l IN left_items FILTER l.kind == 'selected' "
        "SORT l.join ASC RETURN {join:l.join}", engine);
    ASSERT_TRUE(projected) << projected.error().message();
    EXPECT_EQ(storage->scan_calls, 0);

    const auto let_result = themis::executeAql(
        "FOR l IN left_items LET value = l.join "
        "FILTER l.kind == 'selected' RETURN {join:value}", engine);
    ASSERT_TRUE(let_result) << let_result.error().message();
    ASSERT_EQ((*let_result)["results"].size(), 1u);
    EXPECT_EQ(storage->scan_calls, 0);

    const auto joined = themis::executeAql(
        "FOR l IN left_items FOR r IN right_items "
        "FILTER l.kind == 'selected' AND r.kind == 'selected' AND l.join == r.join "
        "RETURN {left:l.join,right:r.join}", engine);
    ASSERT_TRUE(joined) << joined.error().message();
    ASSERT_EQ((*joined)["results"].size(), 1u);
    EXPECT_EQ(storage->scan_calls, 0);

    storage->values[themis::KeySchema::makeRelationalKey(
        "left_items", "1")] = "{broken";
    const auto corrupt = themis::executeAql(
        "FOR l IN left_items FILTER l.kind == 'selected' RETURN l", engine);
    ASSERT_FALSE(corrupt) << (corrupt ? (*corrupt).dump() : "error result");
    EXPECT_EQ(corrupt.error().code(),
              themis::errors::ErrorCode::ERR_STORAGE_CORRUPTION);
}

TEST_F(AqlFulltextDeadlineTest,
       InterfaceSemanticFullScanBudgetRejectsWithoutPartialRows) {
    auto storage = std::make_shared<DispatchStorage>();
    for (int i = 0; i < 128; ++i) {
        themis::BaseEntity entity(std::to_string(i));
        entity.setField("group", i % 2 == 0 ? "even" : "odd");
        const auto blob = entity.serialize();
        storage->values[themis::KeySchema::makeRelationalKey(
            "interface_rows", std::to_string(i))] =
            std::string(blob.begin(), blob.end());
    }
    auto indexes = std::make_shared<DispatchIndex>();
    themis::query::QueryEngine engine(storage, indexes);
    themis::query::QueryEngine::AqlDispatchOptions dispatch;
    dispatch.allow_full_scan = true;
    engine.setAqlDispatchOptions(dispatch);

    const std::vector<std::string> queries{
        "FOR d IN interface_rows RETURN {key:d._key}",
        "FOR d IN interface_rows LET key = d._key RETURN {key:key}",
        "FOR a IN interface_rows FOR b IN interface_rows "
        "FILTER a._key == b._key RETURN {key:a._key}",
        "FOR d IN interface_rows COLLECT group = d.group "
        "AGGREGATE total = COUNT() RETURN {group:group,total:total}"};
    for (const auto& query : queries) {
        for (const size_t limit : {size_t{127}, size_t{128}}) {
            const auto result = themis::executeAql(
                query, engine,
                themis::query::RequestContext{}.withFullScanEntryLimit(limit));
            if (limit == 127) {
                ASSERT_FALSE(result);
                EXPECT_EQ(result.error().code(),
                          themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            } else {
                ASSERT_TRUE(result) << result.error().message();
            }
        }
    }
}

TEST_F(AqlFulltextDeadlineTest, JoinCapsMaskedBodyAndHonorsLateCancellation) {
    const std::string email = "long-sensitive-address-for-testing@example.com";
    const nlohmann::json doc{{"join_key", "same"}, {"email", email}};
    ASSERT_TRUE(index_->put("join_left", themis::BaseEntity::fromJson("1", doc.dump())).ok);
    ASSERT_TRUE(index_->put("join_right", themis::BaseEntity::fromJson("2", doc.dump())).ok);
    auto req = makeRequest(
        "FOR a IN join_left FOR b IN join_right FILTER a.join_key == b.join_key RETURN a", true);
    const auto unmasked = handler_->handleQueryAql(req);
    ASSERT_EQ(unmasked.result(), http::status::ok) << unmasked.body();
    ASSERT_NE(unmasked.body().find(email), std::string::npos);

    auto policy = themis::security::QueryMaskingPolicy::create();
    policy->declareField("email", "partial", themis::utils::PIIType::EMAIL);
    handler_->setQueryMaskingPolicy(policy);
    PollState baseline;
    const auto masked = handler_->handleQueryAql(
        req, themis::query::RequestContext(nullptr, std::nullopt, &stopAfterPolls, &baseline));
    ASSERT_EQ(masked.result(), http::status::ok) << masked.body();
    EXPECT_EQ(masked.body().find(email), std::string::npos);
    ASSERT_LT(masked.body().size(), unmasked.body().size());

    auto request_body = nlohmann::json::parse(req.body());
    request_body["max_memory_bytes"] = masked.body().size();
    req.body() = request_body.dump();
    req.prepare_payload();
    const auto bounded = handler_->handleQueryAql(req);
    ASSERT_EQ(bounded.result(), http::status::ok) << bounded.body();
    EXPECT_EQ(bounded.body(), masked.body());

    const auto polls = baseline.polls.load(std::memory_order_relaxed);
    ASSERT_GE(polls, 5u);
    // Last three polls are response checkpoints; the preceding two are
    // the outer probe and the matching fanout loop.
    for (unsigned int distance = 0; distance < 5; ++distance) {
        PollState stopping;
        stopping.stop_after = polls - distance;
        const auto cancelled = handler_->handleQueryAql(
            req, themis::query::RequestContext(nullptr, std::nullopt, &stopOnPoll, &stopping));
        ASSERT_EQ(cancelled.result_int(), 499u) << cancelled.body();
        EXPECT_EQ(nlohmann::json::parse(cancelled.body()).at("terminal_outcome"),
                  "cancelled");
        EXPECT_FALSE(nlohmann::json::parse(cancelled.body()).contains("entities"));
        EXPECT_EQ(stopping.polls.load(std::memory_order_relaxed), stopping.stop_after);
    }
    PollState scan_stopping;
    scan_stopping.stop_after = 2;
    const auto scan_cancelled = handler_->handleQueryAql(
        req, themis::query::RequestContext(nullptr, std::nullopt, &stopOnPoll, &scan_stopping));
    ASSERT_EQ(scan_cancelled.result_int(), 499u) << scan_cancelled.body();
    EXPECT_EQ(scan_stopping.polls.load(std::memory_order_relaxed), scan_stopping.stop_after);
    EXPECT_FALSE(nlohmann::json::parse(scan_cancelled.body()).contains("entities"));

    request_body["timeout_ms"] = 1000;
    req.body() = request_body.dump();
    req.prepare_payload();
    // Poll 2 is inside the first request-aware fallback; polls - 4 and - 3
    // are the outer probe and fanout. Delay until the body deadline expires.
    for (const auto pause_at : {2u, polls - 4, polls - 3}) {
        PollState pausing;
        pausing.stop_after = pause_at;
        const auto timed_out = handler_->handleQueryAql(
            req, themis::query::RequestContext(nullptr, std::nullopt, &pauseOnPoll, &pausing));
        EXPECT_GE(pausing.polls.load(std::memory_order_relaxed), pause_at);
        ASSERT_EQ(timed_out.result(), http::status::request_timeout) << timed_out.body();
        EXPECT_FALSE(nlohmann::json::parse(timed_out.body()).contains("entities"));
    }
}

TEST_F(AqlFulltextDeadlineTest, ProjectsJsonStringArraysWithoutReinterpretingOtherTypes) {
    auto first = themis::BaseEntity::fromJson(
        "1", R"({"id":"pr:1","fixes":["issue:350","issue:351"],"empty":[],"numeric":[1,2],"mixed":["a",1],"encoded":"[\"x\"]","name":"text","number":42,"flag":true})");
    auto second = themis::BaseEntity::fromJson(
        "2", R"({"id":"pr:2","fixes":[],"empty":["issue:999"],"name":"other","number":0,"flag":false})");
    themis::BaseEntity binary("3");
    binary.setField("id", std::string("pr:3"));
    binary.setField("fixes", std::string("[\"not an array\"]"));
    binary.setField("name", std::string("binary"));
    ASSERT_TRUE(index_->put("projections", first).ok);
    ASSERT_TRUE(index_->put("projections", second).ok);
    ASSERT_TRUE(index_->put("projections", binary).ok);

    const auto response = handler_->handleQueryAql(makeRequest(
        "FOR d IN projections RETURN {id:d.id, fixes:d.fixes, empty:d.empty, absent:d.absent, "
        "numeric:d.numeric, mixed:d.mixed, encoded:d.encoded, name:d.name, "
        "number:d.number, flag:d.flag}", true));
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = nlohmann::json::parse(response.body());
    ASSERT_TRUE(body.contains("results"));
    ASSERT_EQ(body["results"].size(), 3u);
    nlohmann::json rows = nlohmann::json::object();
    for (const auto& row : body["results"]) rows[row["id"].get<std::string>()] = row;
    ASSERT_TRUE(rows.contains("pr:1"));
    ASSERT_TRUE(rows.contains("pr:2"));
    ASSERT_TRUE(rows.contains("pr:3"));
    EXPECT_EQ(rows["pr:1"]["fixes"], nlohmann::json::array({"issue:350", "issue:351"}));
    EXPECT_EQ(rows["pr:1"]["empty"], nlohmann::json::array());
    EXPECT_TRUE(rows["pr:1"]["absent"].is_null());
    EXPECT_TRUE(rows["pr:1"]["numeric"].is_null());
    EXPECT_TRUE(rows["pr:1"]["mixed"].is_null());
    EXPECT_EQ(rows["pr:1"]["encoded"], "[\"x\"]");
    EXPECT_EQ(rows["pr:1"]["name"], "text");
    EXPECT_EQ(rows["pr:1"]["number"], 42);
    EXPECT_EQ(rows["pr:1"]["flag"], "true");
    EXPECT_EQ(rows["pr:2"]["fixes"], nlohmann::json::array());
    EXPECT_EQ(rows["pr:2"]["empty"], nlohmann::json::array({"issue:999"}));
    EXPECT_EQ(rows["pr:2"]["number"], 0);
    EXPECT_EQ(rows["pr:2"]["flag"], "false");
    EXPECT_EQ(rows["pr:3"]["fixes"], "[\"not an array\"]");
    EXPECT_EQ(rows["pr:3"]["name"], "binary");
}

TEST_F(AqlFulltextDeadlineTest, MasksProjectedStringArrayElements) {
    auto entity = themis::BaseEntity::fromJson(
        "1", R"({"contact":["sensitive-doc-001","sensitive-doc-002"]})");
    ASSERT_TRUE(index_->put("projections", entity).ok);
    auto policy = themis::security::QueryMaskingPolicy::create();
    policy->declareField("contact", "strict");
    handler_->setQueryMaskingPolicy(policy);

    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN projections RETURN {contact:d.contact}", true));
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto result = nlohmann::json::parse(response.body())["results"];
    ASSERT_EQ(result.size(), 1u);
    const auto& contacts = result[0]["contact"];
    ASSERT_TRUE(contacts.is_array());
    ASSERT_EQ(contacts.size(), 2u);
    EXPECT_NE(contacts[0], "sensitive-doc-001");
    EXPECT_NE(contacts[1], "sensitive-doc-002");
}

TEST_F(AqlFulltextDeadlineTest, ProjectionPollsEachRowAndDiscardsPartialResults) {
    for (int i = 0; i < 4; ++i) {
        auto entity = themis::BaseEntity::fromJson(
            std::to_string(i), R"({"fixes":["projection-marker"]})");
        ASSERT_TRUE(index_->put("projection_stops", entity).ok);
    }

    for (const bool cursor : {false, true}) {
        SCOPED_TRACE(cursor ? "cursor" : "non-cursor");
        auto request = makeRequest("FOR d IN projection_stops RETURN d", true);
        auto body = nlohmann::json::parse(request.body());
        body["use_cursor"] = cursor;
        body["page_size"] = 2;
        request.body() = body.dump();
        request.prepare_payload();

        PollState baseline;
        auto response = handler_->handleQueryAql(
            request, themis::query::RequestContext(nullptr, std::nullopt, &stopAfterPolls, &baseline));
        ASSERT_EQ(response.result(), http::status::ok) << response.body();

        body["query"] = "FOR d IN projection_stops RETURN {fixes:d.fixes}";
        request.body() = body.dump();
        request.prepare_payload();
        PollState projected;
        response = handler_->handleQueryAql(
            request, themis::query::RequestContext(nullptr, std::nullopt, &stopAfterPolls, &projected));
        ASSERT_EQ(response.result(), http::status::ok) << response.body();
        const auto result = nlohmann::json::parse(response.body());
        const auto& rows = result[cursor ? "items" : "results"];
        ASSERT_EQ(rows.size(), cursor ? 2u : 4u);
        for (const auto& row : rows) {
            EXPECT_EQ(row["fixes"], nlohmann::json::array({"projection-marker"}));
        }

        // Both result shapes poll each returned row; request setup and final
        // response checks contribute the same count for both paths.
        const auto baseline_polls = baseline.polls.load(std::memory_order_relaxed);
        const auto expected_rows = cursor ? 2u : 4u;
        ASSERT_GE(baseline_polls, expected_rows + 2);
        EXPECT_GE(projected.polls.load(std::memory_order_relaxed),
                  expected_rows);
        PollState stopping;
        const auto pre_projection_polls = baseline_polls - expected_rows - 2;
        ASSERT_GT(pre_projection_polls, 0u);
        stopping.stop_after = pre_projection_polls + 1;
        response = handler_->handleQueryAql(
            request, themis::query::RequestContext(nullptr, std::nullopt, &stopOnPoll, &stopping));
        ASSERT_EQ(response.result_int(), 499u) << response.body();
        const auto error = nlohmann::json::parse(response.body());
        EXPECT_EQ(error.at("terminal_outcome"), "cancelled");
        EXPECT_FALSE(error.contains(cursor ? "items" : "results"));
        EXPECT_EQ(response.body().find("projection-marker"), std::string::npos);
        EXPECT_EQ(stopping.polls.load(std::memory_order_relaxed), stopping.stop_after);

        body["query"] = "FOR d IN projection_stops RETURN d";
        request.body() = body.dump();
        request.prepare_payload();
        PollState entity_stopping;
        entity_stopping.stop_after = stopping.stop_after;
        response = handler_->handleQueryAql(
            request, themis::query::RequestContext(
                nullptr, std::nullopt, &stopOnPoll, &entity_stopping));
        ASSERT_EQ(response.result_int(), 499u) << response.body();
        EXPECT_FALSE(nlohmann::json::parse(response.body()).contains(
            cursor ? "items" : "results"));
        EXPECT_EQ(response.body().find("projection-marker"), std::string::npos);
        EXPECT_EQ(entity_stopping.polls.load(std::memory_order_relaxed),
                  entity_stopping.stop_after);
    }
}

TEST_F(AqlFulltextDeadlineTest, MaxRowsIsCheckedBeforeProjectionAndExcludesCursorLookahead) {
    for (int i = 0; i < 4; ++i) {
        auto entity = themis::BaseEntity::fromJson(
            std::to_string(i), R"({"fixes":["projection-marker"]})");
        ASSERT_TRUE(index_->put("projection_stops", entity).ok);
    }

    auto request = makeRequest(
        "FOR d IN projection_stops RETURN {fixes:d.fixes}", true);
    auto body = nlohmann::json::parse(request.body());

    PollState baseline_polls;
    const auto baseline = handler_->handleQueryAql(
        request, themis::query::RequestContext(
            nullptr, std::nullopt, &stopAfterPolls, &baseline_polls));
    ASSERT_EQ(baseline.result(), http::status::ok) << baseline.body();

    body["max_rows"] = 2;
    request.body() = body.dump();
    request.prepare_payload();

    PollState projection_polls;
    const auto rejected = handler_->handleQueryAql(
        request, themis::query::RequestContext(
            nullptr, std::nullopt, &stopAfterPolls, &projection_polls));
    ASSERT_EQ(rejected.result(), http::status::payload_too_large) << rejected.body();
    const auto error = nlohmann::json::parse(rejected.body());
    EXPECT_NE(error["message"].get<std::string>().find("max_rows"),
              std::string::npos);
    EXPECT_FALSE(error.contains("result"));
    EXPECT_EQ(error.at("terminal_outcome"), "truncated_by_cap");
    EXPECT_TRUE(error.at("truncated").get<bool>());
    EXPECT_EQ(rejected.body().find("projection-marker"), std::string::npos);
    const auto baseline_poll_count =
        baseline_polls.polls.load(std::memory_order_relaxed);
    const auto limited_poll_count =
        projection_polls.polls.load(std::memory_order_relaxed);
    EXPECT_LE(limited_poll_count, baseline_poll_count);

    body["use_cursor"] = true;
    body["page_size"] = 2;
    request.body() = body.dump();
    request.prepare_payload();
    const auto paged = handler_->handleQueryAql(request);
    ASSERT_EQ(paged.result(), http::status::ok) << paged.body();
    const auto page = nlohmann::json::parse(paged.body());
    ASSERT_EQ(page["items"].size(), 2u);
    EXPECT_TRUE(page["has_more"].get<bool>());
}

TEST_F(AqlFulltextDeadlineTest, SerializedResponseLimitUsesExactByteBoundary) {
    auto entity = themis::BaseEntity::fromJson(
        "1", R"({"text":"response-marker \"quoted\" \\ slash"})");
    ASSERT_TRUE(index_->put("response_budget", entity).ok);
    themis::BaseEntity large("2");
    large.setField("text", std::string(12000, 'x') + "\xc3\xa4\"\\");
    ASSERT_TRUE(index_->put("response_budget", large).ok);

    for (const bool cursor : {false, true}) {
        SCOPED_TRACE(cursor ? "cursor" : "non-cursor");
        auto request = makeRequest("FOR d IN response_budget RETURN {text:d.text}", true);
        auto body = nlohmann::json::parse(request.body());
        body["use_cursor"] = cursor;
        request.body() = body.dump();
        request.prepare_payload();

        const auto baseline = handler_->handleQueryAql(request);
        ASSERT_EQ(baseline.result(), http::status::ok) << baseline.body();
        const auto baseline_json = nlohmann::json::parse(baseline.body());
        const auto row_bytes =
            baseline_json.at(cursor ? "items" : "results").dump().size();

        body["max_memory_bytes"] = row_bytes;
        request.body() = body.dump();
        request.prepare_payload();

        const auto at_limit = handler_->handleQueryAql(request);
        ASSERT_EQ(at_limit.result(), http::status::ok) << at_limit.body();
        EXPECT_EQ(nlohmann::json::parse(at_limit.body()).at(
                      cursor ? "items" : "results"),
                  baseline_json.at(cursor ? "items" : "results"));

        body["max_memory_bytes"] = row_bytes - 1;
        request.body() = body.dump();
        request.prepare_payload();
        const auto rejected = handler_->handleQueryAql(request);
        ASSERT_EQ(rejected.result(), http::status::payload_too_large) << rejected.body();
        const auto error = nlohmann::json::parse(rejected.body());
        EXPECT_NE(error["message"].get<std::string>().find("max_memory_bytes"),
                  std::string::npos);
        EXPECT_FALSE(error.contains(cursor ? "items" : "results"));
        EXPECT_EQ(error.at("terminal_outcome"), "truncated_by_cap");
        EXPECT_TRUE(error.at("truncated").get<bool>());
        EXPECT_EQ(rejected.body().find("response-marker"), std::string::npos);
    }
}

TEST_F(AqlFulltextDeadlineTest, SerializedResponseLimitStopsBeforeLaterInvalidUtf8) {
    themis::BaseEntity entity("1");
    entity.setField("text", std::string(1, static_cast<char>(0xff)));
    ASSERT_TRUE(index_->put("response_budget_invalid", entity).ok);

    auto request = makeRequest(
        "FOR d IN response_budget_invalid RETURN {text:d.text}", true);
    auto body = nlohmann::json::parse(request.body());
    body["max_memory_bytes"] = 1;
    request.body() = body.dump();
    request.prepare_payload();

    const auto limited = handler_->handleQueryAql(request);
    ASSERT_EQ(limited.result(), http::status::internal_server_error)
        << limited.body();
    const auto limited_error = nlohmann::json::parse(limited.body());
    EXPECT_EQ(limited_error.at("terminal_outcome"), "invalid_result");
    EXPECT_FALSE(limited_error.at("truncated").get<bool>());

    body["max_memory_bytes"] = 10000;
    request.body() = body.dump();
    request.prepare_payload();
    const auto invalid = handler_->handleQueryAql(request);
    ASSERT_EQ(invalid.result(), http::status::internal_server_error)
        << invalid.body();
    EXPECT_EQ(nlohmann::json::parse(invalid.body()).at("terminal_outcome"),
              "invalid_result");
}

TEST_F(AqlFulltextDeadlineTest, CursorUsesProjectedRowsAndPageBoundary) {
    for (int i = 0; i < 3; ++i) {
        auto entity = themis::BaseEntity::fromJson(
            std::to_string(i),
            R"({"fixes":["issue:350","issue:351"],"secret":"not-projected"})");
        ASSERT_TRUE(index_->put("projections", entity).ok);
    }

    auto req = makeRequest("FOR d IN projections RETURN {fixes:d.fixes}", true);
    auto request_body = nlohmann::json::parse(req.body());
    request_body["use_cursor"] = true;
    request_body["page_size"] = 1;
    req.body() = request_body.dump();
    req.prepare_payload();

    const auto response = handler_->handleQueryAql(req);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = nlohmann::json::parse(response.body());
    ASSERT_EQ(body["items"].size(), 1u);
    EXPECT_EQ(body["items"][0],
              (nlohmann::json{{"fixes", nlohmann::json::array({"issue:350", "issue:351"})}}));
    EXPECT_EQ(body["batch_size"], 1);
    EXPECT_EQ(body["page_info"]["page_size"], 1);
    EXPECT_EQ(body["has_more"], true);
    EXPECT_TRUE(body.contains("next_cursor"));

    request_body["query"] = "FOR d IN projections RETURN d.fixes";
    req.body() = request_body.dump();
    req.prepare_payload();
    const auto scalar_response = handler_->handleQueryAql(req);
    ASSERT_EQ(scalar_response.result(), http::status::ok) << scalar_response.body();
    const auto scalar_body = nlohmann::json::parse(scalar_response.body());
    ASSERT_EQ(scalar_body["items"].size(), 1u);
    EXPECT_EQ(scalar_body["items"][0], nlohmann::json::array({"issue:350", "issue:351"}));

    request_body["query"] = "FOR d IN projections RETURN d";
    req.body() = request_body.dump();
    req.prepare_payload();
    const auto full_response = handler_->handleQueryAql(req);
    ASSERT_EQ(full_response.result(), http::status::ok) << full_response.body();
    const auto full_body = nlohmann::json::parse(full_response.body());
    ASSERT_EQ(full_body["items"].size(), 1u);
    ASSERT_TRUE(full_body["items"][0].is_object());
    EXPECT_EQ(full_body["items"][0]["secret"],
              "not-projected");
}

TEST_F(AqlFulltextDeadlineTest, CursorMasksProjectedStringArrayElements) {
    auto entity = themis::BaseEntity::fromJson(
        "1", R"({"contact":["sensitive-doc-001","sensitive-doc-002"],"secret":"not-projected"})");
    ASSERT_TRUE(index_->put("projections", entity).ok);
    auto policy = themis::security::QueryMaskingPolicy::create();
    policy->declareField("contact", "strict");
    handler_->setQueryMaskingPolicy(policy);

    auto req = makeRequest("FOR d IN projections RETURN {contact:d.contact}", true);
    auto body = nlohmann::json::parse(req.body());
    body["use_cursor"] = true;
    req.body() = body.dump();
    req.prepare_payload();
    const auto response = handler_->handleQueryAql(req);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto items = nlohmann::json::parse(response.body())["items"];
    ASSERT_EQ(items.size(), 1u);
    ASSERT_TRUE(items[0].is_object());
    EXPECT_FALSE(items[0].contains("secret"));
    ASSERT_TRUE(items[0]["contact"].is_array());
    ASSERT_EQ(items[0]["contact"].size(), 2u);
    EXPECT_NE(items[0]["contact"][0], "sensitive-doc-001");
    EXPECT_NE(items[0]["contact"][1], "sensitive-doc-002");
}

TEST_F(AqlFulltextDeadlineTest, CursorProjectionContinuesAcrossSortedPages) {
    ASSERT_TRUE(index_->createRangeIndex("paged", "rank").ok);
    const std::vector<std::string> ranks{"a", "a", "a", "b", "c"};
    for (size_t i = 0; i < ranks.size(); ++i) {
        const auto id = std::to_string(i);
        const nlohmann::json doc{
            {"id", id}, {"rank", ranks[i]},
            {"fixes", nlohmann::json::array({"issue:" + id})},
            {"contact", nlohmann::json::array({"sensitive-doc-" + id})},
            {"secret", "not-projected"}, {"__sort_value__", "wrong-anchor"}
        };
        ASSERT_TRUE(index_->put("paged", themis::BaseEntity::fromJson(id, doc.dump())).ok);
    }

    const auto run_pages = [&](const std::string& query, size_t page_size,
                               size_t effective_size, bool masked, bool allow_full_scan) {
        nlohmann::json request_body{
            {"query", query}, {"use_cursor", true}, {"page_size", page_size},
            {"allow_full_scan", allow_full_scan}
        };
        std::vector<std::string> seen;
        size_t page = 0;
        for (;;) {
            http::request<http::string_body> req{http::verb::post, "/query/aql", 11};
            req.body() = request_body.dump();
            req.prepare_payload();
            const auto response = handler_->handleQueryAql(req);
            ASSERT_EQ(response.result(), http::status::ok) << response.body();
            const auto body = nlohmann::json::parse(response.body());
            const auto count = std::min(effective_size, ranks.size() - seen.size());
            ASSERT_EQ(body["items"].size(), count) << body.dump();
            EXPECT_EQ(body["batch_size"], count);
            EXPECT_EQ(body["page_info"]["page_size"], count);
            EXPECT_EQ(body["page_info"]["has_prev_page"], page != 0);
            for (const auto& item : body["items"]) {
                ASSERT_TRUE(item.is_object()) << item;
                ASSERT_EQ(item.size(), 3u);
                const auto expected_id = std::to_string(seen.size());
                EXPECT_EQ(item["id"], expected_id);
                EXPECT_EQ(item["fixes"], nlohmann::json::array({"issue:" + expected_id}));
                ASSERT_TRUE(item["contact"].is_array());
                ASSERT_EQ(item["contact"].size(), 1u);
                if (masked) {
                    EXPECT_NE(item["contact"][0], "sensitive-doc-" + expected_id);
                } else {
                    EXPECT_EQ(item["contact"][0], "sensitive-doc-" + expected_id);
                }
                seen.push_back(item["id"].get<std::string>());
            }
            ++page;
            const bool more = seen.size() < ranks.size();
            EXPECT_EQ(body["has_more"], more) << body.dump();
            EXPECT_EQ(body["page_info"]["has_next_page"], more);
            if (!more) {
                EXPECT_FALSE(body.contains("next_cursor"));
                break;
            }
            ASSERT_TRUE(body.contains("next_cursor")) << body.dump();
            ASSERT_FALSE(body["next_cursor"].get<std::string>().empty());
            const auto decoded = themis::utils::Cursor::decodeDetailed(
                body["next_cursor"].get<std::string>());
            ASSERT_TRUE(decoded.has_value());
            EXPECT_FALSE(decoded->order_value.has_value());
            request_body["cursor"] = body["next_cursor"];
            ASSERT_LE(page, ranks.size());
        }
        EXPECT_EQ(seen, (std::vector<std::string>{"0", "1", "2", "3", "4"}));
        EXPECT_GE(page, 3u);
    };

    const std::string projection =
        " RETURN {id:d.id, fixes:d.fixes, contact:d.contact}";
    run_pages("FOR d IN paged SORT d.rank ASC" + projection, 2, 2, false, true);
    run_pages("FOR d IN paged SORT d.rank ASC LIMIT 2" + projection, 1, 2, false, false);
    auto policy = themis::security::QueryMaskingPolicy::create();
    policy->declareField("contact", "strict");
    handler_->setQueryMaskingPolicy(policy);
    run_pages("FOR d IN paged SORT d.rank ASC" + projection, 0, 1, true, true);
}

TEST_F(AqlFulltextDeadlineTest, IndexedSearchReturnsResultsAndNoMatchRemainsEmptySuccess) {
    const auto found = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") RETURN d"));
    ASSERT_EQ(found.result(), http::status::ok) << found.body();
    EXPECT_GT(nlohmann::json::parse(found.body())["count"].get<size_t>(), 0u);

    const auto filtered = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") "
                    "AND d.category == \"even\" AND d.status == \"published\" RETURN d"));
    ASSERT_EQ(filtered.result(), http::status::ok) << filtered.body();
    EXPECT_EQ(nlohmann::json::parse(filtered.body())["count"], 64);

    const auto absent = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"absenttoken\") RETURN d"));
    ASSERT_EQ(absent.result(), http::status::ok) << absent.body();
    EXPECT_EQ(nlohmann::json::parse(absent.body())["count"], 0);
}

TEST_F(AqlFulltextDeadlineTest, ExpiredServerDeadlineReturns504WithoutResults) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") RETURN d"),
        expired);

    ASSERT_EQ(response.result_int(), 504u);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, ClientCancellationReturns504WithoutPartialResults) {
    auto token = std::make_shared<themis::query::QueryCancellationToken>();
    token->cancel();
    const themis::query::RequestContext cancelled(token);
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") RETURN d"),
        cancelled);

    ASSERT_EQ(response.result_int(), 499u);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, CancellationDuringPrefixScanDiscardsPartialResults) {
    PollState state;
    state.stop_after = 6;  // Handler, engine stages, then the 64-entry index-scan poll.
    const themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") RETURN d"),
        cancelled);

    ASSERT_EQ(response.result_int(), 499u);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, StructuralPredicateExecutionHonorsCancellation) {
    PollState state;
    state.stop_after = 35;  // After candidate copy, during structural key-list intersection.
    const themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"deadlineprobe\") "
                    "AND d.category == \"even\" AND d.status == \"published\" RETURN d"),
        cancelled);

    ASSERT_EQ(response.result_int(), 499u);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, AllowFullScanFallbackReturnsMatchingEntities) {
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.unindexed == \"fallback\" RETURN d", true));

    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(nlohmann::json::parse(response.body())["count"], 128);

    const auto fulltext_response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER FULLTEXT(d.content, \"absenttoken\") RETURN d", true));
    ASSERT_EQ(fulltext_response.result(), http::status::ok) << fulltext_response.body();
    EXPECT_EQ(nlohmann::json::parse(fulltext_response.body())["count"], 0);
}

TEST_F(AqlFulltextDeadlineTest, ServerContextFullScanBudgetIsOptInAndFailsWithoutRows) {
    const themis::query::RequestContext request;
    for (const auto& query : {"FOR d IN articles RETURN d",
                              "FOR d IN articles FILTER d.unindexed == \"fallback\" RETURN d"}) {
        for (size_t limit : {size_t{0}, size_t{128}}) {
            const auto response = handler_->handleQueryAql(
                makeRequest(query, true), request.withFullScanEntryLimit(limit));
            ASSERT_EQ(response.result(), http::status::ok) << response.body();
            EXPECT_EQ(nlohmann::json::parse(response.body())["count"], 128);
        }
        const auto response = handler_->handleQueryAql(
            makeRequest(query, true), request.withFullScanEntryLimit(127));
        ASSERT_EQ(response.result(), http::status::payload_too_large) << response.body();
        const auto body = nlohmann::json::parse(response.body());
        EXPECT_EQ(body["error"], true);
        EXPECT_EQ(body["status_code"], 413);
        EXPECT_EQ(body.at("terminal_outcome"), "truncated_by_cap");
        EXPECT_TRUE(body.at("truncated").get<bool>());
        EXPECT_NE(body["message"].get<std::string>().find("max scan entries"),
                  std::string::npos);
        EXPECT_FALSE(body.contains("result"));
        EXPECT_FALSE(body.contains("count"));
        EXPECT_EQ(response.body().find("article-"), std::string::npos);
    }

    // Indexed execution is deliberately not subject to the full-scan budget.
    const auto indexed = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.category == \"even\" RETURN d", true),
        request.withFullScanEntryLimit(1));
    ASSERT_EQ(indexed.result(), http::status::ok) << indexed.body();
    EXPECT_EQ(nlohmann::json::parse(indexed.body())["count"], 64);
}

TEST_F(AqlFulltextDeadlineTest,
       SemanticFullScanBudgetCoversProjectionLetJoinAndCollect) {
    const themis::query::RequestContext request;
    const std::vector<std::string> queries{
        "FOR d IN articles RETURN {key:d._key}",
        "FOR d IN articles LET key = d._key RETURN {key:key}",
        "FOR a IN articles FOR b IN articles "
        "FILTER a._key == b._key RETURN {key:a._key}",
        "FOR d IN articles COLLECT category = d.category "
        "AGGREGATE total = COUNT() RETURN {category:category,total:total}"};

    for (const auto& query : queries) {
        for (const size_t limit : {size_t{127}, size_t{128}, size_t{129}}) {
            const auto response = handler_->handleQueryAql(
                makeRequest(query, true), request.withFullScanEntryLimit(limit));
            if (limit == 127) {
                ASSERT_EQ(response.result(), http::status::payload_too_large)
                    << response.body();
                const auto body = nlohmann::json::parse(response.body());
                EXPECT_EQ(body.at("terminal_outcome"), "truncated_by_cap");
                EXPECT_FALSE(body.contains("results"));
                EXPECT_EQ(response.body().find("article-"), std::string::npos);
            } else {
                ASSERT_EQ(response.result(), http::status::ok) << response.body();
            }
        }
    }
}

TEST_F(AqlFulltextDeadlineTest, ConfiguredHandlerBudgetCannotBeRaisedByRequest) {
    auto bounded = std::make_unique<themis::server::QueryApiHandler>(
        db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        false, false, 127);
    auto req = makeRequest("FOR d IN articles RETURN d", true);
    auto body = nlohmann::json::parse(req.body());
    body["full_scan_entry_limit"] = 100000;
    body["aql_full_scan_entry_limit"] = 0;
    req.body() = body.dump();
    req.set("X-Full-Scan-Entry-Limit", "100000");
    req.prepare_payload();

    for (size_t caller_limit : {size_t{0}, size_t{1000}}) {
        const auto response = bounded->handleQueryAql(
            req, themis::query::RequestContext{}.withFullScanEntryLimit(caller_limit));
        ASSERT_EQ(response.result(), http::status::payload_too_large) << response.body();
        EXPECT_FALSE(nlohmann::json::parse(response.body()).contains("result"));
        EXPECT_EQ(response.body().find("article-"), std::string::npos);
    }
    const auto tightened = std::make_unique<themis::server::QueryApiHandler>(
        db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        false, false, 128);
    const auto response = tightened->handleQueryAql(
        req, themis::query::RequestContext{}.withFullScanEntryLimit(127));
    EXPECT_EQ(response.result(), http::status::payload_too_large) << response.body();
    const auto default_response = handler_->handleQueryAql(req);
    ASSERT_EQ(default_response.result(), http::status::ok) << default_response.body();
    EXPECT_EQ(nlohmann::json::parse(default_response.body())["count"], 128);
}

class AqlFullScanSstFailureTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis_aql_sst_fault_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.enable_blobdb = false;
        config.block_cache_size_mb = 8;
        config.level0_file_num_compaction_trigger = 100;
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        handler_ = std::make_unique<themis::server::QueryApiHandler>(
            db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, false);

        uint32_t rng = 0x12345678;
        for (int i = 0; i < 256; ++i) {
            std::string payload(1024, ' ');
            for (auto& ch : payload) {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                ch = static_cast<char>('!' + rng % 90);
            }
            const auto key = "a" + std::to_string(1000 + i);
            themis::BaseEntity entity(key);
            entity.setField("unindexed", std::string("yes"));
            entity.setField("payload", payload);
            ASSERT_TRUE(db_->put(themis::KeySchema::makeRelationalKey("items", key),
                                 entity.serialize()));
        }
    }

    void TearDown() override {
        handler_.reset();
        index_.reset();
        db_.reset();
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    static http::request<http::string_body> request(const std::string& query) {
        http::request<http::string_body> req{http::verb::post, "/query/aql", 11};
        req.body() = nlohmann::json{{"query", query}, {"allow_full_scan", true}}.dump();
        req.prepare_payload();
        return req;
    }

    void corruptSst(bool first_block) {
        db_->flush();
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(path_)) {
            if (entry.path().extension() == ".sst") files.push_back(entry.path());
        }
        ASSERT_EQ(files.size(), 1u);
        const auto size = std::filesystem::file_size(files.front());
        ASSERT_GT(size, 100000u);
        db_->close();
        std::fstream file(files.front(), std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(file.is_open());
        const auto offset = static_cast<std::streamoff>(first_block ? 0 : size / 2);
        file.seekg(offset);
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file.good());
        byte ^= 0x7f;
        file.seekp(offset);
        file.write(&byte, 1);
        file.flush();
        ASSERT_TRUE(file.good());
        file.close();
        ASSERT_TRUE(db_->open());
    }

    void verifyFailure(bool first_block) {
        const auto healthy = handler_->handleQueryAql(request("FOR d IN items RETURN d"));
        ASSERT_EQ(healthy.result(), http::status::ok) << healthy.body();
        ASSERT_EQ(nlohmann::json::parse(healthy.body())["count"], 256);
        corruptSst(first_block);
        ASSERT_FALSE(HasFatalFailure());
        size_t visited = 0;
        const auto scan = db_->scanPrefix(
            themis::KeySchema::makeRelationalKey("items", ""),
            [&](std::string_view, std::string_view) { ++visited; return true; });
        ASSERT_FALSE(scan);
        ASSERT_EQ(scan.error().code(), themis::errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        if (first_block) EXPECT_EQ(visited, 0u);
        else EXPECT_GT(visited, 0u);

        for (const auto& query : {"FOR d IN items RETURN d",
                                  "FOR d IN items FILTER d.unindexed == \"yes\" RETURN d"}) {
            const auto response = handler_->handleQueryAql(request(query));
            ASSERT_EQ(response.result(), http::status::internal_server_error) << response.body();
            const auto body = nlohmann::json::parse(response.body());
            EXPECT_EQ(body.at("status_code"), 500);
            EXPECT_EQ(body.at("terminal_outcome"), "invalid_result");
            EXPECT_TRUE(body.at("error_code").is_number_integer());
            EXPECT_FALSE(body.at("truncated").get<bool>());
            EXPECT_EQ(response.body().find("a1000"), std::string::npos);
            EXPECT_EQ(response.body().find(path_.string()), std::string::npos);
        }
        if (!first_block) {
            const auto budget_response = handler_->handleQueryAql(
                request("FOR d IN items RETURN d"),
                themis::query::RequestContext{}.withFullScanEntryLimit(1));
            ASSERT_EQ(budget_response.result(), http::status::payload_too_large);
            const auto body = nlohmann::json::parse(budget_response.body());
            EXPECT_EQ(body["error"], true);
            EXPECT_EQ(body["status_code"], 413);
            EXPECT_EQ(body.at("terminal_outcome"), "truncated_by_cap");
            EXPECT_TRUE(body.at("truncated").get<bool>());
            EXPECT_FALSE(body.contains("result"));
            EXPECT_NE(body["message"].get<std::string>().find("max scan entries"),
                      std::string::npos);
        }
        const auto storage_response = handler_->handleQueryAql(
            request("FOR d IN items RETURN d"),
            themis::query::RequestContext{}.withFullScanEntryLimit(1000));
        ASSERT_EQ(storage_response.result(), http::status::internal_server_error);
        EXPECT_FALSE(nlohmann::json::parse(storage_response.body()).contains("result"));
        auto token = std::make_shared<themis::query::QueryCancellationToken>();
        token->cancel();
        const auto cancelled = handler_->handleQueryAql(
            request("FOR d IN items RETURN d"),
            themis::query::RequestContext(token).withFullScanEntryLimit(1));
        EXPECT_EQ(cancelled.result_int(), 499u);
        EXPECT_FALSE(nlohmann::json::parse(cancelled.body()).contains("result"));
        const auto expired = handler_->handleQueryAql(
            request("FOR d IN items RETURN d"),
            themis::query::RequestContext::withTimeout(std::chrono::milliseconds(0))
                .withFullScanEntryLimit(1));
        EXPECT_EQ(expired.result(), http::status::gateway_timeout);
        EXPECT_FALSE(nlohmann::json::parse(expired.body()).contains("result"));
    }

    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> index_;
    std::unique_ptr<themis::server::QueryApiHandler> handler_;
};

TEST_F(AqlFullScanSstFailureTest, CorruptionAfterRowsReturns500WithoutPartialResults) {
    verifyFailure(false);
}

TEST_F(AqlFullScanSstFailureTest, CorruptionAtSeekReturns500WithoutPartialResults) {
    verifyFailure(true);
}

TEST_F(AqlFulltextDeadlineTest, KeyFallbackPreservesTransientScanCancellation) {
    themis::query::QueryEngine engine(*db_, *index_);
    for (const bool missing_index : {false, true}) {
        themis::query::ConjunctiveQuery query;
        query.table = "articles";
        if (missing_index) {
            query.predicates.push_back({"unindexed", "fallback"});
        }
        auto healthy_reason = themis::query::StopReason::None;
        auto healthy = engine.executeAndKeysWithFallback(
            query, false, themis::query::RequestContext{}, &healthy_reason);
        ASSERT_TRUE(healthy);
        ASSERT_EQ(healthy->size(), 128u);
        ASSERT_EQ(healthy_reason, themis::query::StopReason::None);

        for (const bool expose_reason : {false, true}) {
            SCOPED_TRACE(missing_index ? "missing index" : "no predicates");
            SCOPED_TRACE(expose_reason ? "stop reason output" : "no stop reason output");
            PollState state;
            // Cancel once at the scan checkpoint for entry 65, after 64 matches.
            state.stop_after = missing_index ? 9 : 5;
            const themis::query::RequestContext request(
                nullptr, std::nullopt, &stopOnPoll, &state);
            auto stop_reason = themis::query::StopReason::None;
            auto keys = engine.executeAndKeysWithFallback(
                query, false, request, expose_reason ? &stop_reason : nullptr);

            EXPECT_FALSE(keys) << "unexpected successful key count: "
                               << (keys ? keys->size() : 0);
            if (!keys) {
                EXPECT_EQ(keys.error().code(),
                          themis::errors::ErrorCode::ERR_QUERY_CANCELLED);
                EXPECT_NE(keys.error().message().find("cancelled"), std::string::npos);
            }
            if (expose_reason) {
                EXPECT_EQ(stop_reason, themis::query::StopReason::Cancelled);
            }
            EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
        }
    }
}

TEST_F(AqlFulltextDeadlineTest, ExpiredDeadlineStopsAllowFullScanFallback) {
    const themis::query::RequestContext expired(
        nullptr, themis::query::RequestContext::Clock::now() - std::chrono::milliseconds{1});
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.unindexed == \"fallback\" RETURN d", true),
        expired);

    ASSERT_EQ(response.result_int(), 504u);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, CancellationDuringFallbackFilteringDiscardsPartialResults) {
    PollState state;
    state.stop_after = 9;  // Cancel on the 65th row's 64-entry scan checkpoint.
    const themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.unindexed == \"fallback\" RETURN d", true),
        cancelled);

    ASSERT_EQ(response.result_int(), 499u);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, RangeAwareExecutionReturnsResults) {
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.rank >= \"0\" RETURN d"));

    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(nlohmann::json::parse(response.body())["count"], 128);
}

TEST_F(AqlFulltextDeadlineTest, CancellationDuringRangeAwareKeyProcessingDiscardsResults) {
    PollState state;
    state.stop_after = 10;  // After dispatch and range scan, during candidate copying.
    const themis::query::RequestContext cancelled(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    const auto response = handler_->handleQueryAql(
        makeRequest("FOR d IN articles FILTER d.rank >= \"0\" RETURN d"),
        cancelled);

    ASSERT_EQ(response.result_int(), 499u);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
    EXPECT_EQ(response.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, OptimizedEqualityQueryReturnsResultsAndMapsCancellation) {
    const auto query =
        "FOR d IN articles FILTER d.category == \"even\" AND "
        "d.status == \"published\" RETURN d";
    const auto response = handler_->handleQueryAql(makeRequest(query));
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(nlohmann::json::parse(response.body())["count"], 64);

    auto token = std::make_shared<themis::query::QueryCancellationToken>();
    token->cancel();
    const auto cancelled = handler_->handleQueryAql(
        makeRequest(query), themis::query::RequestContext(token));
    ASSERT_EQ(cancelled.result_int(), 499u);
    EXPECT_EQ(cancelled.body().find("article-"), std::string::npos);
}

TEST_F(AqlFulltextDeadlineTest, OptimizedEqualityIntersectionPollsAndDiscardsPartialResults) {
    themis::query::QueryEngine engine(*db_, *index_);
    themis::query::QueryOptimizer optimizer(*index_);
    themis::query::ConjunctiveQuery query;
    query.table = "articles";
    query.predicates.push_back({"category", "even"});
    query.predicates.push_back({"status", "published"});
    const auto plan = optimizer.chooseOrderForAndQuery(query);

    PollState state;
    state.stop_after = 10;  // After both index scans, during key-list intersection.
    const themis::query::RequestContext request(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    themis::query::StopReason stop_reason = themis::query::StopReason::None;
    auto result = optimizer.executeOptimizedEntities(
        engine, query, plan, request, &stop_reason);

    EXPECT_FALSE(result);
    EXPECT_EQ(stop_reason, themis::query::StopReason::Cancelled);
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
}

TEST_F(AqlFulltextDeadlineTest, OptimizerStopsBetweenEqualityEstimates) {
    themis::query::QueryOptimizer optimizer(*index_);
    themis::query::ConjunctiveQuery query;
    query.table = "articles";
    query.predicates.push_back({"category", "even"});
    query.predicates.push_back({"status", "published"});

    const auto expected_plan = optimizer.chooseOrderForAndQuery(query);
    themis::query::StopReason stop_reason = themis::query::StopReason::None;
    const auto request_plan = optimizer.chooseOrderForAndQuery(
        query, themis::query::RequestContext{}, &stop_reason);
    ASSERT_EQ(stop_reason, themis::query::StopReason::None);
    ASSERT_EQ(request_plan.orderedPredicates.size(),
              expected_plan.orderedPredicates.size());
    for (size_t i = 0; i < expected_plan.orderedPredicates.size(); ++i) {
        EXPECT_EQ(request_plan.orderedPredicates[i].column,
                  expected_plan.orderedPredicates[i].column);
        EXPECT_EQ(request_plan.orderedPredicates[i].value,
                  expected_plan.orderedPredicates[i].value);
    }

    PollState state;
    state.stop_after = 4;  // After first estimate, before the second index estimate.
    const themis::query::RequestContext request(
        nullptr, std::nullopt, &stopAfterPolls, &state);
    stop_reason = themis::query::StopReason::None;
    const auto plan = optimizer.chooseOrderForAndQuery(
        query, request, &stop_reason);

    EXPECT_EQ(stop_reason, themis::query::StopReason::Cancelled);
    EXPECT_TRUE(plan.orderedPredicates.empty());
    EXPECT_TRUE(plan.details.empty());
    EXPECT_GE(state.polls.load(std::memory_order_relaxed), state.stop_after);
}

} // namespace
