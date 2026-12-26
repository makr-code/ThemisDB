#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "query/query_explain_operation.h"
#include "query/query_read_operation.h"
#include "query/query_engine.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>

namespace {

using themis::PolicyEngine;
using themis::query::QueryExplainContext;
using themis::query::QueryExplainErrorCode;
using themis::query::QueryExplainLimits;
using themis::query::QueryExplainOperation;
using themis::query::QueryReadContext;
using themis::query::QueryReadErrorCode;
using themis::query::QueryReadLimits;
using themis::query::QueryReadOperation;
using json = nlohmann::json;

class QueryReadOperationTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    path_ = std::filesystem::temp_directory_path() /
            ("themis-query-read-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence.fetch_add(1)));
    themis::RocksDBWrapper::Config config;
    config.db_path = path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database_->open());
    secondary_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_ = std::make_shared<themis::GraphIndexManager>(*database_);
    vector_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    engine_ = std::make_shared<themis::query::QueryEngine>(
        *database_, *secondary_, *graph_, vector_.get(), nullptr);
    policy_ = std::make_shared<PolicyEngine>();
    grant("orders");
    auth_ = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = "query-explain-operation-token";
    token.user_id = "alice";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "data:read"};
    auth_->addToken(std::move(token));
    const auto authorization =
        auth_->authorize("query-explain-operation-token", "admin");
    ASSERT_TRUE(authorization.authorized) << authorization.reason;
    credential_revision_ = authorization.credential_revision_handle;
    ASSERT_TRUE(secondary_->put(
        "orders",
        themis::BaseEntity::fromFields(
            "one", {{"status", "open"}, {"amount", int64_t{1}}})).ok);
    ASSERT_TRUE(secondary_->put(
        "orders",
        themis::BaseEntity::fromFields(
            "two", {{"status", "closed"}, {"amount", int64_t{2}}})).ok);
  }

  void TearDown() override {
    auth_.reset();
    engine_.reset();
    vector_.reset();
    graph_.reset();
    secondary_.reset();
    if (database_) {
      database_->close();
    }
    database_.reset();
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    EXPECT_FALSE(error) << error.message();
  }

  void grant(const std::string &collection) {
    PolicyEngine::Policy policy;
    policy.id = "read-" + collection;
    policy.subjects = {"alice"};
    policy.actions = {"read"};
    policy.resources = {
        *PolicyEngine::canonicalTenantCollectionResource("tenant-a",
                                                         collection)};
    policy_ ? policy_->addPolicy(std::move(policy))
            : throw std::logic_error("policy unavailable");
  }

  [[nodiscard]] QueryReadContext context() const {
    return {"alice", "tenant-a", "credential-v1", "trace", std::nullopt,
            std::stop_token{}};
  }

  [[nodiscard]] std::shared_ptr<QueryReadOperation>
  operation(QueryReadLimits limits = {}) const {
    return std::make_shared<QueryReadOperation>(
        engine_, policy_, "tenant-a", limits);
  }

  [[nodiscard]] QueryExplainContext explainContext() const {
    return {"alice", "tenant-a", credential_revision_, "trace", std::nullopt,
            std::stop_token{}};
  }

  [[nodiscard]] std::shared_ptr<QueryExplainOperation>
  explainOperation(QueryExplainLimits limits = {}) const {
    return std::make_shared<QueryExplainOperation>(
        engine_, policy_, auth_, "tenant-a", limits);
  }

  std::filesystem::path path_;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<themis::SecondaryIndexManager> secondary_;
  std::shared_ptr<themis::GraphIndexManager> graph_;
  std::shared_ptr<themis::VectorIndexManager> vector_;
  std::shared_ptr<themis::query::QueryEngine> engine_;
  std::shared_ptr<PolicyEngine> policy_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  std::string credential_revision_;
};

TEST_F(QueryReadOperationTest, ExecutesAqlSqlAndCypherWithCompatibleResults) {
  for (const auto &arguments :
       {json{{"query", "FOR x IN orders RETURN x"}, {"language", "AQL"}},
        json{{"query", "SELECT * FROM orders"}, {"language", "sql"}},
        json{{"query", "MATCH (n:orders) RETURN n"},
             {"language", "cypher"}}}) {
    const auto outcome = operation()->execute(context(), arguments);
    ASSERT_TRUE(outcome.succeeded())
        << (outcome.error ? outcome.error->message : std::string{});
    ASSERT_TRUE(outcome.result->results.contains("results"));
    EXPECT_EQ(outcome.result->results["results"].size(), 2u);
    if (arguments["language"] == "sql" ||
        arguments["language"] == "cypher") {
      EXPECT_TRUE(outcome.result->transpiled_aql.has_value());
    }
  }
}

TEST_F(QueryReadOperationTest, NormalizesAutoAndRejectsInvalidInput) {
  const auto automatic = operation()->execute(
      context(),
      {{"query", "SELECT * FROM orders"}, {"language", "auto"}});
  ASSERT_TRUE(automatic.succeeded());
  EXPECT_EQ(automatic.result->language, "sql");

  EXPECT_EQ(operation()->execute(context(), {{"query", "nonsense"}})
                .error->code,
            QueryReadErrorCode::invalid_query);
  EXPECT_EQ(operation()->execute(
                context(),
                {{"query", "FOR x IN orders RETURN x"}, {"language", "sparql"}})
                .error->code,
            QueryReadErrorCode::invalid_language);
  EXPECT_EQ(operation()->execute(
                context(),
                {{"query", "FOR x IN orders RETURN x"},
                 {"bind_vars", json::object()}})
                .error->code,
            QueryReadErrorCode::bind_variables_unsupported);
}

TEST_F(QueryReadOperationTest, RejectsIdentitySpoofingAndReadOnlyViolations) {
  const auto spoofed = operation()->execute(
      context(), {{"query", "FOR x IN orders RETURN x"},
                  {"tenant_id", "tenant-b"}});
  ASSERT_TRUE(spoofed.error);
  EXPECT_EQ(spoofed.error->code, QueryReadErrorCode::invalid_request);

  const auto mutation = operation()->execute(
      context(), {{"query", "REMOVE x IN orders"}, {"language", "aql"}});
  ASSERT_TRUE(mutation.error);
  EXPECT_EQ(mutation.error->code, QueryReadErrorCode::read_only_violation);
}

TEST_F(QueryReadOperationTest, AuthorizesEveryCollectionBeforeExecution) {
  const auto denied = operation()->execute(
      context(), {{"query",
                   "FOR x IN orders FOR y IN protected RETURN {x:x,y:y}"}});
  ASSERT_TRUE(denied.error);
  EXPECT_EQ(denied.error->code, QueryReadErrorCode::forbidden);

  auto mismatch = context();
  mismatch.tenant_id = "tenant-b";
  const auto tenant = operation()->execute(
      mismatch, {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(tenant.error);
  EXPECT_EQ(tenant.error->code, QueryReadErrorCode::tenant_mismatch);
}

TEST_F(QueryReadOperationTest, FailsExplicitlyForUnavailableProviders) {
  QueryReadOperation missing_engine(
      nullptr, policy_, "tenant-a", QueryReadLimits{});
  EXPECT_EQ(missing_engine.execute(
                context(), {{"query", "FOR x IN orders RETURN x"}})
                .error->code,
            QueryReadErrorCode::provider_unavailable);

  QueryReadOperation missing_policy(
      engine_, nullptr, "tenant-a", QueryReadLimits{});
  EXPECT_EQ(missing_policy.execute(
                context(), {{"query", "FOR x IN orders RETURN x"}})
                .error->code,
            QueryReadErrorCode::provider_unavailable);
}

TEST_F(QueryReadOperationTest, ObservesCancellationAndDeadline) {
  std::stop_source cancellation;
  auto cancelled_context = context();
  cancelled_context.cancellation = cancellation.get_token();
  cancellation.request_stop();
  const auto cancelled = operation()->execute(
      cancelled_context, {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(cancelled.error);
  EXPECT_EQ(cancelled.error->code, QueryReadErrorCode::cancelled);

  auto deadline_context = context();
  deadline_context.deadline =
      std::chrono::steady_clock::now() - std::chrono::milliseconds{1};
  const auto expired = operation()->execute(
      deadline_context, {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(expired.error);
  EXPECT_EQ(expired.error->code, QueryReadErrorCode::deadline_exceeded);
}

TEST_F(QueryReadOperationTest, EnforcesRowsAndSerializedResultLimits) {
  QueryReadLimits row_limits;
  row_limits.max_rows = 1;
  const auto rows =
      operation(row_limits)->execute(
          context(), {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(rows.error);
  EXPECT_EQ(rows.error->code, QueryReadErrorCode::row_limit_exceeded);

  QueryReadLimits byte_limits;
  byte_limits.max_serialized_result_bytes = 1;
  const auto bytes =
      operation(byte_limits)->execute(
          context(), {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(bytes.error);
  EXPECT_EQ(bytes.error->code,
            QueryReadErrorCode::serialized_result_limit_exceeded);
}

TEST_F(QueryReadOperationTest, RejectsUnsupportedBoundedExecutionShapes) {
  const auto traversal = operation()->execute(
      context(),
      {{"query",
        "FOR v IN 1..1 OUTBOUND 'one' GRAPH 'orders' RETURN v"}});
  ASSERT_TRUE(traversal.error);
  EXPECT_EQ(traversal.error->code,
            QueryReadErrorCode::bounded_execution_unsupported);
}

TEST_F(QueryReadOperationTest, ExplainUsesRealPlannerForAqlSqlAndCypher) {
  const std::array<std::pair<std::string, std::string>, 3> cases{{
      {"FOR x IN orders RETURN x", "AQL"},
      {"SELECT * FROM orders", "sql"},
      {"MATCH (n:orders) RETURN n", "cypher"}}};
  for (const auto &[query, language] : cases) {
    const auto outcome = explainOperation()->execute(
        explainContext(),
        {{"query", query}, {"language", language},
         {"analyze", true}});
    ASSERT_TRUE(outcome.succeeded())
        << (outcome.error ? outcome.error->message : std::string{});
    ASSERT_TRUE(outcome.result->plan.is_object());
    EXPECT_EQ(outcome.result->plan["mode"], "EXPLAIN");
    EXPECT_TRUE(outcome.result->plan.contains("plan"));
    EXPECT_FALSE(outcome.result->plan["plan"].empty());
    EXPECT_EQ(outcome.result->query, query);
    if (outcome.result->language == "aql") {
      EXPECT_FALSE(outcome.result->transpiled_aql);
    } else {
      EXPECT_TRUE(outcome.result->transpiled_aql);
    }
  }

  const auto automatic = explainOperation()->execute(
      explainContext(),
      {{"query", "SELECT * FROM orders"}, {"language", " auto "}});
  ASSERT_TRUE(automatic.succeeded());
  EXPECT_EQ(automatic.result->language, "sql");
}

TEST_F(QueryReadOperationTest, ExplainRejectsInvalidAndUnauthorizedInput) {
  EXPECT_EQ(
      explainOperation()
          ->execute(explainContext(), {{"query", "nonsense"}})
          .error->code,
      QueryExplainErrorCode::invalid_query);
  EXPECT_EQ(
      explainOperation()
          ->execute(explainContext(),
                    {{"query", "FOR x IN orders RETURN x"},
                     {"language", "sparql"}})
          .error->code,
      QueryExplainErrorCode::invalid_language);
  EXPECT_EQ(
      explainOperation()
          ->execute(explainContext(),
                    {{"query", "FOR x IN orders RETURN x"},
                     {"bind_vars", json::object()}})
          .error->code,
      QueryExplainErrorCode::bind_variables_unsupported);

  const auto denied = explainOperation()->execute(
      explainContext(),
      {{"query",
        "FOR x IN orders FOR y IN protected RETURN {x:x,y:y}"}});
  ASSERT_TRUE(denied.error);
  EXPECT_EQ(denied.error->code, QueryExplainErrorCode::forbidden);

  auto mismatch = explainContext();
  mismatch.tenant_id = "tenant-b";
  EXPECT_EQ(
      explainOperation()
          ->execute(mismatch, {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::tenant_mismatch);
}

TEST_F(QueryReadOperationTest, ExplainFailsForMissingAndStaleProviders) {
  QueryExplainOperation missing_engine(
      nullptr, policy_, auth_, "tenant-a", QueryExplainLimits{});
  EXPECT_EQ(
      missing_engine
          .execute(explainContext(),
                   {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::provider_unavailable);

  QueryExplainOperation missing_auth(
      engine_, policy_, nullptr, "tenant-a", QueryExplainLimits{});
  EXPECT_EQ(
      missing_auth
          .execute(explainContext(),
                   {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::provider_unavailable);

  auth_->removeToken("query-explain-operation-token");
  const auto stale = explainOperation()->execute(
      explainContext(), {{"query", "FOR x IN orders RETURN x"}});
  ASSERT_TRUE(stale.error);
  EXPECT_EQ(stale.error->code, QueryExplainErrorCode::credential_stale);
}

TEST_F(QueryReadOperationTest, ExplainEnforcesStopAndByteBounds) {
  std::stop_source cancellation;
  auto cancelled_context = explainContext();
  cancelled_context.cancellation = cancellation.get_token();
  cancellation.request_stop();
  EXPECT_EQ(
      explainOperation()
          ->execute(cancelled_context,
                    {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::cancelled);

  auto deadline_context = explainContext();
  deadline_context.deadline =
      std::chrono::steady_clock::now() - std::chrono::milliseconds{1};
  EXPECT_EQ(
      explainOperation()
          ->execute(deadline_context,
                    {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::deadline_exceeded);

  QueryExplainLimits input_limits;
  input_limits.max_query_input_bytes = 1;
  EXPECT_EQ(
      explainOperation(input_limits)
          ->execute(explainContext(),
                    {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::query_input_limit_exceeded);

  QueryExplainLimits plan_limits;
  plan_limits.max_serialized_plan_bytes = 1;
  EXPECT_EQ(
      explainOperation(plan_limits)
          ->execute(explainContext(),
                    {{"query", "FOR x IN orders RETURN x"}})
          .error->code,
      QueryExplainErrorCode::serialized_plan_limit_exceeded);
}

} // namespace
