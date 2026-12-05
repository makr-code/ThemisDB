#include <gtest/gtest.h>

#include "analytics/automl.h"
#include "analytics/model_artifact_store.h"
#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "server/policy_engine.h"
#include "server/query_api_handler.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

namespace http = boost::beast::http;
using themisdb::analytics::AutoML;
using themisdb::analytics::AutoMLConfig;
using themisdb::analytics::AutoMLMetric;
using themisdb::analytics::AutoMLModel;
using themisdb::analytics::AutoMLTask;
using themisdb::analytics::DataPoint;
using themisdb::analytics::ModelAlgorithm;
using themisdb::analytics::ModelArtifactIdentity;
using themisdb::analytics::ModelArtifactStore;

AutoMLModel trainModel(double slope, double intercept) {
    std::vector<DataPoint> training;
    for (int i = 0; i < 12; ++i) {
        DataPoint point;
        point.id = "row-" + std::to_string(i);
        point.set("x", static_cast<double>(i));
        point.set("y", slope * static_cast<double>(i) + intercept);
        training.push_back(std::move(point));
    }

    AutoMLConfig config;
    config.target = "y";
    config.task = AutoMLTask::REGRESSION;
    config.metric = AutoMLMetric::R2;
    config.algorithms = {ModelAlgorithm::LINEAR_REGRESSION};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = false;
    config.ensemble = false;
    AutoML automl;
    return automl.trainRegressor(training, config);
}

class AqlAutoMLInferenceTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix =
            std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("themis_aql_automl_" + std::to_string(suffix))).string();

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_;
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_shared<themis::SecondaryIndexManager>(*db_);

        themis::BaseEntity row("sample-1");
        row.setField("x", 2.0);
        ASSERT_TRUE(index_->put("samples", row).ok);

        ModelArtifactStore store(db_, 10 * 1024 * 1024, 1);
        model_v1_ = trainModel(2.0, 1.0);
        model_v2_ = trainModel(4.0, 3.0);
        ASSERT_EQ(store.put(
            ModelArtifactIdentity{"tenant-a", "automl", "risk", "v1"},
            model_v1_.serialize()), ModelArtifactStore::PutStatus::Stored);
        ASSERT_EQ(store.put(
            ModelArtifactIdentity{"tenant-a", "automl", "risk", "v2"},
            model_v2_.serialize()), ModelArtifactStore::PutStatus::Stored);

        auth_ = std::make_shared<themis::AuthMiddleware>();
        addToken("reader-a", "reader-a", "tenant-a",
                 {"data:read", "analytics:artifacts:read"});
        addToken("data-only-a", "data-only-a", "tenant-a", {"data:read"});
        addToken("reader-b", "reader-b", "tenant-b",
                 {"data:read", "analytics:artifacts:read"});

        policy_.setPolicies({
            collectionPolicy("reader-a"),
            collectionPolicy("data-only-a"),
            collectionPolicy("reader-b")
        });
        handler_ = std::make_unique<themis::server::QueryApiHandler>(
            db_, index_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
            auth_, false, false, 100, 0, 0, "tenant-a", false, &policy_);
    }

    void TearDown() override {
        handler_.reset();
        index_.reset();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    static themis::PolicyEngine::Policy collectionPolicy(const std::string& user) {
        themis::PolicyEngine::Policy policy;
        policy.id = "read-samples-" + user;
        policy.subjects = {user};
        policy.actions = {"read"};
        policy.resources = {"collection:samples"};
        policy.effect_allow = true;
        return policy;
    }

    void addToken(
        std::string token,
        std::string user,
        std::string tenant,
        std::unordered_set<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig config;
        config.token = std::move(token);
        config.user_id = std::move(user);
        config.tenant_id = std::move(tenant);
        config.scopes = std::move(scopes);
        auth_->addToken(config);
    }

    http::response<http::string_body> query(
        const std::string& token,
        const std::string& version,
        const std::string& features = "{x: 2}") const {
        http::request<http::string_body> request{http::verb::post, "/query/aql", 11};
        request.set(http::field::authorization, "Bearer " + token);
        request.body() = nlohmann::json{
            {"query",
             "FOR d IN samples LET p = AUTOML_PREDICT(\"risk\", \"" +
                 version + "\", " + features +
                 ") RETURN {key: d._key, prediction: p}"}
        }.dump();
        request.prepare_payload();
        return handler_->handleQueryAql(request);
    }

    std::string db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> index_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    themis::PolicyEngine policy_;
    std::unique_ptr<themis::server::QueryApiHandler> handler_;
    AutoMLModel model_v1_;
    AutoMLModel model_v2_;
};

TEST_F(AqlAutoMLInferenceTest, UsesOnlyTheRequestedImmutableVersion) {
    DataPoint input;
    input.set("x", 2.0);
    const auto expected_v1 = model_v1_.predictOne(input);
    const auto expected_v2 = model_v2_.predictOne(input);
    ASSERT_NE(expected_v1, expected_v2);

    const auto v1_response = query("reader-a", "v1");
    ASSERT_EQ(v1_response.result(), http::status::ok) << v1_response.body();
    const auto v1 = nlohmann::json::parse(v1_response.body());
    ASSERT_EQ(v1.at("count"), 1U);
    EXPECT_EQ(v1.at("entities").at(0).at("prediction").get<std::string>(), expected_v1);

    const auto v2_response = query("reader-a", "v2");
    ASSERT_EQ(v2_response.result(), http::status::ok) << v2_response.body();
    const auto v2 = nlohmann::json::parse(v2_response.body());
    ASSERT_EQ(v2.at("count"), 1U);
    EXPECT_EQ(v2.at("entities").at(0).at("prediction").get<std::string>(), expected_v2);

    const auto absent_version = query("reader-a", "not-a-version");
    EXPECT_EQ(absent_version.result(), http::status::not_found);
}

TEST_F(AqlAutoMLInferenceTest, RequiresArtifactReadScopeAndMatchingTenant) {
    EXPECT_EQ(query("data-only-a", "v1").result(), http::status::forbidden);
    EXPECT_EQ(query("reader-b", "v1").result(), http::status::forbidden);
}

TEST_F(AqlAutoMLInferenceTest, RejectsInferenceOutsideLetExpressions) {
    http::request<http::string_body> request{http::verb::post, "/query/aql", 11};
    request.set(http::field::authorization, "Bearer reader-a");
    request.body() = nlohmann::json{
        {"query",
         "FOR d IN samples RETURN AUTOML_PREDICT(\"risk\", \"v1\", {x: 2})"}
    }.dump();
    request.prepare_payload();

    EXPECT_EQ(handler_->handleQueryAql(request).result(), http::status::bad_request);
}

TEST_F(AqlAutoMLInferenceTest, InvalidFeatureFailsWithoutReturningPartialRows) {
    themis::BaseEntity invalid_row("sample-invalid");
    invalid_row.setField("x", std::string("not-numeric"));
    ASSERT_TRUE(index_->put("samples", invalid_row).ok);

    const auto response = query("reader-a", "v1", "{x: d.x}");
    EXPECT_EQ(response.result(), http::status::bad_request);
    const auto error = nlohmann::json::parse(response.body());
    EXPECT_FALSE(error.contains("entities"));
}

TEST_F(AqlAutoMLInferenceTest, EnforcesConfiguredScanBudgetBeforeInference) {
    for (int i = 0; i < 100; ++i) {
        themis::BaseEntity row("sample-" + std::to_string(i + 2));
        row.setField("x", static_cast<double>(i));
        ASSERT_TRUE(index_->put("samples", row).ok);
    }

    const auto response = query("reader-a", "v1");
    EXPECT_EQ(response.result(), http::status::bad_request);
    EXPECT_NE(response.body().find("exceeded max scan entries of 100"),
              std::string::npos);
}

} // namespace
