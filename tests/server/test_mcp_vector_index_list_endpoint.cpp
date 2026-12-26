#include <gtest/gtest.h>

#include "index/detail/vector_ownership_schema.h"
#include "index/index_list_read_endpoints.h"
#include "index/vector_index.h"
#include "index/vector_index_inventory_operation.h"
#include "index/vector_index_list_read_operation.h"
#include "mcp_test_access.h"
#include "server/auth_middleware.h"
#include "server/mcp_server.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <boost/asio.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

using json = nlohmann::json;
constexpr const char *kToken = "vector-index-list-endpoint-token";

class McpVectorIndexListEndpointTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    path_ = std::filesystem::temp_directory_path() /
            ("themis-mcp-vector-index-list-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence.fetch_add(1)));
    themis::RocksDBWrapper::Config config;
    config.db_path = path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database_->open());
    manager_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    ASSERT_TRUE(manager_->initScoped(
                    themis::VectorNamespaceIdentity{"tenant-a", "docs"},
                    "endpoint-vectors", 3,
                    themis::VectorIndexManager::Metric::COSINE).ok);
    registry_ =
        std::make_shared<themis::server::ScopedVectorWriterRegistry>();
    ASSERT_TRUE(registry_->registerWriter(
        {"tenant-a", "docs", "endpoint-vectors", manager_}));

    policy_ = std::make_shared<themis::PolicyEngine>();
    themis::PolicyEngine::Policy grant;
    grant.id = "vector-list-docs";
    grant.subjects = {"alice"};
    grant.actions = {"read"};
    grant.resources = {
        *themis::PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", "docs")};
    policy_->addPolicy(std::move(grant));

    auth_ = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = kToken;
    token.user_id = "alice";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "data:read", "vector:index:inventory"};
    auth_->addToken(std::move(token));

    themis::server::McpServer::Config server_config;
    server_config.enable_stdio = false;
    server_config.enable_sse = false;
    server_config.enable_websocket = false;
    server_ =
        std::make_shared<themis::server::McpServer>(io_, server_config);
    server_->attachDatabase(database_);
    operation_ = themis::index::makeVectorIndexListReadOperation(
        registry_, policy_, auth_, "tenant-a");
  }

  void TearDown() override {
    if (server_) {
      server_->stop();
    }
    server_.reset();
    operation_.reset();
    registry_->clear();
    registry_.reset();
    manager_.reset();
    policy_.reset();
    auth_.reset();
    if (database_) {
      database_->close();
    }
    database_.reset();
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    EXPECT_FALSE(error) << error.message();
  }

  void start(
      const std::shared_ptr<
          themis::index::VectorIndexListReadOperation> &operation) {
    themis::index::registerVectorIndexListMcpEndpoint(
        *server_, operation);
    server_->setAuthorizationProviders(auth_, nullptr, "tenant-a");
    server_->start();
  }

  void startInventory(
      const std::shared_ptr<
          themis::index::VectorIndexInventoryOperation>& operation) {
    themis::index::registerVectorIndexInventoryMcpEndpoint(
        *server_, operation);
    server_->setAuthorizationProviders(auth_, nullptr, "tenant-a");
    server_->start();
  }

  [[nodiscard]] json dispatch(json request) const {
    const auto authorization = auth_->authorize(kToken, "admin");
    EXPECT_TRUE(authorization.authorized);
    request["params"]["_meta"] = {
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    return themis::server::McpServerTestAccess::dispatchAuthenticated(
        *server_, request, "alice", "tenant-a", {},
        authorization.credential_revision_handle);
  }

  [[nodiscard]] json call(const json &arguments,
                          std::string id = "call") const {
    return dispatch(
        {{"jsonrpc", "2.0"}, {"id", std::move(id)},
         {"method", "tools/call"},
         {"params", {{"name", "vector_index_list"},
                     {"arguments", arguments}}}});
  }

  boost::asio::io_context io_;
  std::filesystem::path path_;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<themis::VectorIndexManager> manager_;
  std::shared_ptr<themis::server::ScopedVectorWriterRegistry> registry_;
  std::shared_ptr<themis::PolicyEngine> policy_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  std::shared_ptr<themis::index::VectorIndexListReadOperation> operation_;
  std::shared_ptr<themis::server::McpServer> server_;
};

TEST_F(McpVectorIndexListEndpointTest,
       RegistersCompatibleDiscoveryAndPublishesExactProvider) {
  start(operation_);
  const auto listed = dispatch(
      {{"jsonrpc", "2.0"}, {"id", "list"}, {"method", "tools/list"}});
  ASSERT_TRUE(listed.contains("result")) << listed.dump();
  ASSERT_EQ(listed["result"]["tools"].size(), 1u);
  const auto &tool = listed["result"]["tools"][0];
  EXPECT_EQ(tool["name"], "vector_index_list");
  EXPECT_EQ(tool["inputSchema"]["properties"]["collection"]["type"],
            "string");
  EXPECT_FALSE(tool["inputSchema"].contains("required"));

  const auto response = call({{"collection", "docs"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  ASSERT_EQ(body["indexes"].size(), 1u);
  EXPECT_EQ(body["indexes"][0]["name"], "endpoint-vectors");
  EXPECT_EQ(body["indexes"][0]["collection"], "docs");
  EXPECT_EQ(body["indexes"][0]["dimension"], 3);
  EXPECT_EQ(body["indexes"][0]["metric"], "cosine");
  EXPECT_EQ(body["indexes"][0]["vector_count"], 0);
  EXPECT_EQ(body["indexes"][0]["status"], "initialized");
}

TEST_F(McpVectorIndexListEndpointTest,
       DenialAndMissingOperationUseTypedToolOutcomes) {
  start(operation_);
  const auto denied = call({{"collection", "protected"}}, "denied");
  ASSERT_TRUE(denied.contains("result")) << denied.dump();
  EXPECT_TRUE(denied["result"]["isError"].get<bool>());
  const auto denied_body = json::parse(
      denied["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(denied_body["error_code"],
            "MCP_VECTOR_INDEX_ACCESS_DENIED");
  EXPECT_TRUE(denied_body["indexes"].is_array());

  const auto spoofed =
      call({{"collection", "docs"}, {"principal", "mallory"}}, "spoofed");
  ASSERT_TRUE(spoofed.contains("result")) << spoofed.dump();
  const auto spoofed_body = json::parse(
      spoofed["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(spoofed_body["error_code"],
            "MCP_VECTOR_INDEX_LIST_INVALID");
}

TEST_F(McpVectorIndexListEndpointTest, MissingOperationFailsExplicitly) {
  start(nullptr);
  const auto response = call({{"collection", "docs"}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_TRUE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["error_code"],
            "VECTOR_INDEX_PROVIDER_UNAVAILABLE");
}

TEST_F(McpVectorIndexListEndpointTest,
       StaleCredentialIsDeniedBeforeEndpointProviderAccess) {
  start(operation_);
  const auto authorization = auth_->authorize(kToken, "admin");
  ASSERT_TRUE(authorization.authorized);
  auth_->removeToken(kToken);
  const auto response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server_,
          {{"jsonrpc", "2.0"},
           {"id", "stale"},
           {"method", "tools/call"},
           {"params",
            {{"_meta",
              {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
               {"io.modelcontextprotocol/clientCapabilities",
                json::object()}}},
             {"name", "vector_index_list"},
             {"arguments", {{"collection", "docs"}}}}}},
          "alice", "tenant-a", {},
          authorization.credential_revision_handle);
  ASSERT_TRUE(response.contains("error")) << response.dump();
  EXPECT_EQ(response["error"]["data"]["error_code"],
            "MCP_CREDENTIAL_STALE");
}

TEST_F(McpVectorIndexListEndpointTest,
       AdministrativeInventoryHasDistinctDiscoveryAndCompleteGenerationResult) {
  startInventory(themis::index::makeVectorIndexInventoryOperation(
      registry_, auth_, nullptr, 25, std::chrono::seconds{5}));
  const auto listed = dispatch(
      {{"jsonrpc", "2.0"}, {"id", "inventory-list"},
       {"method", "tools/list"}});
  ASSERT_EQ(listed["result"]["tools"].size(), 1u);
  const auto& tool = listed["result"]["tools"][0];
  EXPECT_EQ(tool["name"], "vector_index_inventory");
  EXPECT_EQ(tool["inputSchema"]["additionalProperties"], false);
  EXPECT_TRUE(tool["inputSchema"]["properties"].contains("cursor"));

  const auto response = dispatch(
      {{"jsonrpc", "2.0"}, {"id", "inventory-call"},
       {"method", "tools/call"},
       {"params", {{"name", "vector_index_inventory"},
                   {"arguments", {{"limit", 1}}}}}});
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["completeness"], "complete");
  EXPECT_GT(body["source_generation"].get<std::uint64_t>(), 0u);
  ASSERT_EQ(body["indexes"].size(), 1u);
  EXPECT_EQ(body["indexes"][0]["tenant_id"], "tenant-a");
  EXPECT_EQ(body["indexes"][0]["logical_index_name"],
            "endpoint-vectors");
  EXPECT_TRUE(body["next_cursor"].get_ref<const std::string&>().empty());
}

TEST_F(McpVectorIndexListEndpointTest,
       AdministrativeInventoryRequiresDedicatedCredentialScope) {
  themis::AuthMiddleware::TokenConfig admin_only;
  admin_only.token = "vector-inventory-admin-only";
  admin_only.user_id = "bob";
  admin_only.tenant_id = "tenant-a";
  admin_only.scopes = {"admin"};
  auth_->addToken(std::move(admin_only));
  startInventory(themis::index::makeVectorIndexInventoryOperation(
      registry_, auth_, nullptr, 25, std::chrono::seconds{5}));
  const auto authorization =
      auth_->authorize("vector-inventory-admin-only", "admin");
  ASSERT_TRUE(authorization.authorized);
  const auto response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server_,
          {{"jsonrpc", "2.0"},
           {"id", "inventory-denied"},
           {"method", "tools/call"},
           {"params",
            {{"_meta",
              {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
               {"io.modelcontextprotocol/clientCapabilities",
                json::object()}}},
             {"name", "vector_index_inventory"},
             {"arguments", json::object()}}}},
          "bob", "tenant-a", {},
          authorization.credential_revision_handle);
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_TRUE(response["result"]["isError"].get<bool>());
  const auto body = json::parse(
      response["result"]["content"][0]["text"].get<std::string>());
  EXPECT_EQ(body["completeness"], "failed");
  EXPECT_EQ(body["error_code"],
            "MCP_VECTOR_INDEX_INVENTORY_FORBIDDEN");
}

} // namespace
