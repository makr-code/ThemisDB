#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "mcp_test_access.h"
#include "server/auth_middleware.h"
#include "server/mcp_entity_read_endpoint.h"
#include "server/mcp_server.h"
#include "server/policy_engine.h"
#include "server/tenant_entity_operation_service.h"
#include "server/tenant_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using json = nlohmann::json;

class McpEntityReadEndpointTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<unsigned long long> sequence{0};
    tenant_id_ =
        "mcp-entity-" +
        std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
        "-" + std::to_string(sequence.fetch_add(1));
    database_path_ =
        std::filesystem::temp_directory_path() / tenant_id_;

    themis::TenantConfig tenant;
    tenant.tenant_id = tenant_id_;
    tenant.display_name = tenant_id_;
    ASSERT_EQ(tenants_.createTenant(tenant),
              themis::TenantManager::CreateResult::Success);
    tenant_created_ = true;

    themis::RocksDBWrapper::Config database_config;
    database_config.db_path = database_path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(database_config);
    ASSERT_TRUE(database_->open());
    secondary_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_ = std::make_shared<themis::GraphIndexManager>(*database_);
    vector_ = std::make_shared<themis::VectorIndexManager>(*database_);
    transactions_ = std::make_shared<themis::TransactionManager>(
        *database_, *secondary_, *graph_, *vector_);

    auth_ = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = "entity-reader-token";
    token.user_id = principal_;
    token.tenant_id = tenant_id_;
    token.scopes = {"admin", "data:read", "data:write"};
    auth_->addToken(token);
    const auto authorization = auth_->authorize(token.token, "data:read");
    ASSERT_TRUE(authorization.authorized);
    identity_ = {authorization.user_id, authorization.tenant_id,
                 authorization.credential_revision_handle};

    policies_ = std::make_unique<themis::PolicyEngine>();
    grantCollection("orders");
    operations_ =
        std::make_shared<themis::server::TenantEntityOperationService>(
            transactions_, auth_, policies_.get(), &tenants_);

    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    server_ =
        std::make_shared<themis::server::McpServer>(io_context_, config);
    server_->setAuthorizationProviders(
        auth_, nullptr, tenant_id_);
    themis::server::registerMcpEntityReadEndpoint(*server_, operations_);
    server_->start();
  }

  void TearDown() override {
    if (server_) {
      server_->stop();
    }
    server_.reset();
    operations_.reset();
    transactions_.reset();
    vector_.reset();
    graph_.reset();
    secondary_.reset();
    policies_.reset();
    auth_.reset();
    if (database_) {
      (void)database_->close();
    }
    database_.reset();
    if (tenant_created_) {
      (void)tenants_.deleteTenant(tenant_id_);
    }
    std::error_code error;
    std::filesystem::remove_all(database_path_, error);
  }

  void grantCollection(const std::string &collection) {
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, collection);
    ASSERT_TRUE(resource);
    themis::PolicyEngine::Policy policy;
    policy.id = "entity-read-" + collection;
    policy.name = policy.id;
    policy.subjects = {principal_};
    policy.actions = {"read", "write"};
    policy.resources = {*resource};
    policies_->addPolicy(std::move(policy));
  }

  [[nodiscard]] json dispatch(
      const std::string &method, const json &params) const {
    auto request_params = params;
    request_params["_meta"] = {
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    return themis::server::McpServerTestAccess::dispatchAuthenticated(
        *server_,
        {{"jsonrpc", "2.0"},
         {"id", 1},
         {"method", method},
         {"params", std::move(request_params)}},
        identity_.principal, identity_.tenant_id, {},
        identity_.credential_revision_handle);
  }

  [[nodiscard]] json call(const json &arguments) const {
    const auto response = dispatch(
        "tools/call", {{"name", "get_entity"}, {"arguments", arguments}});
    if (!response.contains("result")) {
      ADD_FAILURE() << response.dump();
      return json::object();
    }
    return json::parse(
        response.at("result").at("content").at(0).at("text")
            .get<std::string>());
  }

  boost::asio::io_context io_context_;
  std::filesystem::path database_path_;
  themis::TenantManager &tenants_ = themis::TenantManager::instance();
  std::string tenant_id_;
  std::string principal_ = "entity-reader";
  bool tenant_created_ = false;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<themis::SecondaryIndexManager> secondary_;
  std::shared_ptr<themis::GraphIndexManager> graph_;
  std::shared_ptr<themis::VectorIndexManager> vector_;
  std::shared_ptr<themis::TransactionManager> transactions_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  std::unique_ptr<themis::PolicyEngine> policies_;
  std::shared_ptr<themis::server::TenantEntityOperationService> operations_;
  std::shared_ptr<themis::server::McpServer> server_;
  themis::server::TenantEntityOperationService::Identity identity_;
};

TEST_F(McpEntityReadEndpointTest, RegistersPreservedDiscoveryContract) {
  const auto response = dispatch("tools/list", json::object());
  ASSERT_TRUE(response.contains("result")) << response.dump();
  const auto &tools = response.at("result").at("tools");
  const auto endpoint = std::find_if(
      tools.begin(), tools.end(), [](const json &tool) {
        return tool.at("name") == "get_entity";
      });
  ASSERT_NE(endpoint, tools.end());
  EXPECT_EQ((*endpoint).at("description"), "Retrieve an entity by key");
  EXPECT_EQ(
      (*endpoint).at("inputSchema"),
      json({{"type", "object"},
            {"properties",
             {{"collection", {{"type", "string"}}},
              {"key", {{"type", "string"},
                       {"description", "Unqualified entity primary key"}}}}},
            {"required", {"collection", "key"}}}));
}

TEST_F(McpEntityReadEndpointTest, ReadsFoundAndMissingThroughCanonicalService) {
  ASSERT_TRUE(operations_
                  ->put(identity_, "orders", "42",
                        R"({"total":42,"status":"open"})")
                  .ok());
  ASSERT_TRUE(database_->put(
      "orders:raw", std::vector<std::uint8_t>(
                        {'{', '"', 'r', 'a', 'w', '"', ':', '1', '}'})));

  const auto found =
      call({{"collection", "orders"}, {"key", "42"}});
  EXPECT_EQ(found,
            json({{"status", "success"},
                  {"outcome", "FOUND"},
                  {"collection", "orders"},
                  {"key", "42"},
                  {"value", {{"total", 42}, {"status", "open"}}},
                  {"found", true}}));

  const auto missing =
      call({{"collection", "orders"}, {"key", "raw"}});
  EXPECT_EQ(missing,
            json({{"status", "success"},
                  {"outcome", "NOT_FOUND"},
                  {"collection", "orders"},
                  {"key", "raw"},
                  {"found", false}}));
}

TEST_F(McpEntityReadEndpointTest, PreservesTypedInputAndDenialErrors) {
  EXPECT_EQ(call({{"key", "42"}}).at("error_code"), "COLLECTION_REQUIRED");
  EXPECT_EQ(call({{"collection", "orders"}}).at("error_code"),
            "INVALID_ENTITY_KEY");

  const auto denied = call({{"collection", "private"}, {"key", "42"}});
  EXPECT_EQ(denied.at("status"), "error");
  EXPECT_EQ(denied.at("error_code"), "ACCESS_DENIED");
  EXPECT_FALSE(denied.contains("value"));
}

TEST_F(McpEntityReadEndpointTest, RejectsOversizedEntitiesWithoutDisclosure) {
  ASSERT_TRUE(
      operations_
          ->put(identity_, "orders", "oversized",
                json{{"blob", std::string(1024 * 1024, 'x')}}.dump())
          .ok());
  const auto oversized =
      call({{"collection", "orders"}, {"key", "oversized"}});
  EXPECT_EQ(oversized.at("status"), "error");
  EXPECT_EQ(oversized.at("error_code"), "ENTITY_TOO_LARGE");
  EXPECT_FALSE(oversized.contains("value"));
  EXPECT_EQ(oversized.dump().find(std::string(64, 'x')), std::string::npos);
}

TEST_F(McpEntityReadEndpointTest, RejectsStaleCredentialBeforeProviderDispatch) {
  auth_->removeToken("entity-reader-token");
  const auto response = dispatch(
      "tools/call",
      {{"name", "get_entity"},
       {"arguments", {{"collection", "orders"}, {"key", "42"}}}});
  ASSERT_TRUE(response.contains("error")) << response.dump();
  EXPECT_EQ(response.at("error").at("data").at("error_code"),
            "MCP_CREDENTIAL_STALE");
  EXPECT_FALSE(response.contains("result"));
}

TEST(McpEntityReadRegistryTest, MissingProviderFailsExplicitly) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server =
      std::make_shared<themis::server::McpServer>(io, config);
  themis::server::registerMcpEntityReadEndpoint(*server, nullptr);

  EXPECT_THROW(
      themis::server::registerMcpEntityReadEndpoint(*server, nullptr),
      std::invalid_argument);
  server->start();

  const auto response = server->handleRequest(
      {{"jsonrpc", "2.0"},
       {"id", 1},
       {"method", "tools/call"},
       {"params",
        {{"name", "get_entity"},
         {"arguments", {{"collection", "orders"}, {"key", "42"}}}}}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  const auto content = json::parse(
      response.at("result").at("content").at(0).at("text")
          .get<std::string>());
  EXPECT_EQ(content.at("status"), "error");
  EXPECT_EQ(content.at("error_code"), "ENTITY_PROVIDER_UNAVAILABLE");
}

} // namespace
