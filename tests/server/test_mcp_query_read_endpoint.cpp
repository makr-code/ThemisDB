#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "mcp_test_access.h"
#include "query/query_engine.h"
#include "query/query_explain_endpoints.h"
#include "query/query_explain_operation.h"
#include "query/query_read_endpoints.h"
#include "query/query_read_operation.h"
#include "server/auth_middleware.h"
#include "server/mcp_server.h"
#include "server/policy_engine.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <boost/asio.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace {

using json = nlohmann::json;

constexpr const char *kToken = "query-read-endpoint-token";

class McpQueryReadEndpointTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    path_ = std::filesystem::temp_directory_path() /
            ("themis-mcp-query-read-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence.fetch_add(1)));
    themis::RocksDBWrapper::Config database_config;
    database_config.db_path = path_.string();
    database_ =
        std::make_shared<themis::RocksDBWrapper>(database_config);
    ASSERT_TRUE(database_->open());
    secondary_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_ = std::make_shared<themis::GraphIndexManager>(*database_);
    vector_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    engine_ = std::make_shared<themis::query::QueryEngine>(
        *database_, *secondary_, *graph_, vector_.get(), nullptr);
    ASSERT_TRUE(secondary_->put(
        "orders",
        themis::BaseEntity::fromFields(
            "one", {{"status", "open"}, {"amount", int64_t{7}}})).ok);

    policy_ = std::make_shared<themis::PolicyEngine>();
    themis::PolicyEngine::Policy grant;
    grant.id = "query-read-orders";
    grant.subjects = {"alice"};
    grant.actions = {"read"};
    grant.resources = {
        *themis::PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", "orders")};
    grant.effect_allow = true;
    policy_->addPolicy(std::move(grant));

    auth_ = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = kToken;
    token.user_id = "alice";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "data:read"};
    auth_->addToken(std::move(token));

    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    server_ =
        std::make_shared<themis::server::McpServer>(io_context_, config);
    server_->attachDatabase(database_);
    operation_ = themis::query::makeQueryReadOperation(
        engine_, policy_, "tenant-a");
    explain_operation_ = themis::query::makeQueryExplainOperation(
        engine_, policy_, auth_, "tenant-a");
  }

  void TearDown() override {
    if (server_) {
      server_->stop();
    }
    server_.reset();
    operation_.reset();
    explain_operation_.reset();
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

  void startEndpoint(
      const std::shared_ptr<themis::query::QueryReadOperation> &operation) {
    themis::query::registerQueryReadMcpEndpoint(*server_, operation);
    server_->setAuthorizationProviders(auth_, nullptr, "tenant-a");
    server_->start();
  }

  void startExplainEndpoint(
      const std::shared_ptr<themis::query::QueryExplainOperation> &operation) {
    themis::query::registerQueryExplainMcpEndpoint(*server_, operation);
    server_->setAuthorizationProviders(auth_, nullptr, "tenant-a");
    server_->start();
  }

  [[nodiscard]] json dispatch(json request) const {
    const auto authorization = auth_->authorize(kToken, "admin");
    EXPECT_TRUE(authorization.authorized) << authorization.reason;
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    if (request["params"].is_object()) {
      request["params"]["_meta"] = metadata;
    } else {
      request["params"] = {{"_meta", metadata}};
    }
    return themis::server::McpServerTestAccess::dispatchAuthenticated(
        *server_, request, "alice", "tenant-a", {},
        authorization.credential_revision_handle);
  }

  [[nodiscard]] json callArguments(const json &arguments,
                                   std::string id = "call") const {
    return callTool("query", arguments, std::move(id));
  }

  [[nodiscard]] json callTool(std::string name, const json &arguments,
                              std::string id = "call") const {
    return dispatch({
        {"jsonrpc", "2.0"},
        {"id", std::move(id)},
        {"method", "tools/call"},
        {"params",
         {{"name", std::move(name)}, {"arguments", arguments}}}});
  }

  boost::asio::io_context io_context_;
  std::filesystem::path path_;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<themis::SecondaryIndexManager> secondary_;
  std::shared_ptr<themis::GraphIndexManager> graph_;
  std::shared_ptr<themis::VectorIndexManager> vector_;
  std::shared_ptr<themis::query::QueryEngine> engine_;
  std::shared_ptr<themis::PolicyEngine> policy_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  std::shared_ptr<themis::query::QueryReadOperation> operation_;
  std::shared_ptr<themis::query::QueryExplainOperation> explain_operation_;
  std::shared_ptr<themis::server::McpServer> server_;
};

TEST_F(McpQueryReadEndpointTest,
       RegistersCompatibleSchemaAndExecutesThroughTrustedOperation) {
  startEndpoint(operation_);
  const auto listed = dispatch(
      {{"jsonrpc", "2.0"}, {"id", "list"}, {"method", "tools/list"}});
  ASSERT_TRUE(listed.contains("result")) << listed.dump();
  ASSERT_EQ(listed["result"]["tools"].size(), 1u);
  const auto &tool = listed["result"]["tools"][0];
  EXPECT_EQ(tool["name"], "query");
  EXPECT_EQ(tool["inputSchema"]["required"], json::array({"query"}));
  EXPECT_EQ(tool["inputSchema"]["properties"]["language"]["enum"],
            json::array({"aql", "cypher", "sql", "auto"}));

  const auto response = callArguments(
      {{"query", "FOR x IN orders RETURN x"}, {"language", "aql"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["status"], "success");
  EXPECT_EQ(body["message"], "AQL query executed successfully");
  EXPECT_EQ(body["query"], "FOR x IN orders RETURN x");
  EXPECT_EQ(body["language"], "aql");
  EXPECT_EQ(body["results"]["results"].size(), 1u);
}

TEST_F(McpQueryReadEndpointTest, DenialAndSpoofingUseTypedToolOutcomes) {
  startEndpoint(operation_);
  const auto denied = callArguments(
      {{"query", "FOR x IN protected RETURN x"}, {"language", "aql"}});
  ASSERT_TRUE(denied.contains("result")) << denied.dump();
  EXPECT_TRUE(denied["result"]["isError"].get<bool>());
  const auto denied_body = json::parse(
      denied["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(denied_body["error_code"], "MCP_QUERY_ACCESS_DENIED");

  const auto spoofed = callArguments(
      {{"query", "FOR x IN orders RETURN x"},
       {"language", "aql"},
       {"principal", "mallory"}});
  ASSERT_TRUE(spoofed.contains("result")) << spoofed.dump();
  const auto spoofed_body = json::parse(
      spoofed["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(spoofed_body["error_code"], "MCP_QUERY_INVALID");
}

TEST_F(McpQueryReadEndpointTest, MissingOperationFailsExplicitly) {
  startEndpoint(nullptr);
  const auto response = callArguments(
      {{"query", "FOR x IN orders RETURN x"}, {"language", "aql"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["status"], "error");
  EXPECT_EQ(body["error_code"], "QUERY_PROVIDER_UNAVAILABLE");
  EXPECT_TRUE(response["result"]["isError"].get<bool>());
}

TEST_F(McpQueryReadEndpointTest,
       ExplainRegistersCompatibleSchemaAndPublishesRealPlan) {
  startExplainEndpoint(explain_operation_);
  const auto listed = dispatch(
      {{"jsonrpc", "2.0"}, {"id", "list-explain"}, {"method", "tools/list"}});
  ASSERT_TRUE(listed.contains("result")) << listed.dump();
  ASSERT_EQ(listed["result"]["tools"].size(), 1u);
  const auto &tool = listed["result"]["tools"][0];
  EXPECT_EQ(tool["name"], "explain_query");
  EXPECT_EQ(tool["inputSchema"]["required"], json::array({"query"}));
  EXPECT_EQ(tool["inputSchema"]["properties"]["language"]["enum"],
            json::array({"aql", "cypher", "sql"}));

  const auto response = callTool(
      "explain_query",
      {{"query", "SELECT * FROM orders"}, {"language", "sql"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["status"], "success");
  EXPECT_EQ(body["query"], "SELECT * FROM orders");
  EXPECT_EQ(body["language"], "sql");
  EXPECT_TRUE(body.contains("transpiled_aql"));
  EXPECT_EQ(body["plan"]["mode"], "EXPLAIN");
  EXPECT_TRUE(body["plan"].contains("plan"));
}

TEST_F(McpQueryReadEndpointTest, ExplainDenialAndMissingProviderAreTyped) {
  startExplainEndpoint(explain_operation_);
  const auto denied = callTool(
      "explain_query",
      {{"query", "FOR x IN protected RETURN x"}, {"language", "aql"}});
  ASSERT_TRUE(denied.contains("result")) << denied.dump();
  EXPECT_TRUE(denied["result"]["isError"].get<bool>());
  EXPECT_EQ(json::parse(denied["result"]["content"][0]["text"]
                            .get<std::string>())["error_code"],
            "MCP_QUERY_EXPLAIN_ACCESS_DENIED");
}

TEST_F(McpQueryReadEndpointTest, MissingExplainOperationFailsExplicitly) {
  startExplainEndpoint(nullptr);
  const auto response = callTool(
      "explain_query",
      {{"query", "FOR x IN orders RETURN x"}, {"language", "aql"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_TRUE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["error_code"], "QUERY_EXPLAIN_PROVIDER_UNAVAILABLE");
}

} // namespace
