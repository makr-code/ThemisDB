#include <gtest/gtest.h>

#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_read_operation.h"
#include "metadata/schema_validation_endpoints.h"
#include "metadata/schema_validation_operation.h"
#include "mcp_test_access.h"
#include "server/auth_middleware.h"
#include "server/mcp_server.h"

#include <atomic>
#include <memory>
#include <string>
#include <utility>

namespace {

using json = nlohmann::json;
using themis::metadata::MetadataOperation;

constexpr const char *kToken = "schema-validation-endpoint-token";
constexpr const char *kProtocol =
    themis::server::McpServer::kProtocolVersion;

class TableSource final : public themis::metadata::ISchemaReadSource {
public:
  explicit TableSource(json table) : table_(std::move(table)) {}

  themis::metadata::SchemaReadOutcome
  read(const themis::metadata::SchemaReadRequest &request) override {
    ++calls;
    last_operation_resource = request.resource;
    return themis::metadata::SchemaReadOutcome::success(
        {themis::metadata::SchemaReadTarget::table, request.collection,
         table_});
  }

  json table_;
  mutable std::atomic<int> calls{0};
  std::string last_operation_resource;
};

json metadata() {
  return {{"io.modelcontextprotocol/protocolVersion", kProtocol},
          {"io.modelcontextprotocol/clientCapabilities", json::object()}};
}

json request(std::string id, std::string name, json arguments) {
  return {{"jsonrpc", "2.0"},
          {"id", std::move(id)},
          {"method", "tools/call"},
          {"params",
           {{"_meta", metadata()},
            {"name", std::move(name)},
            {"arguments", std::move(arguments)}}}};
}

json content(const json &response) {
  return json::parse(
      response.at("result").at("content").at(0).at("text").get<std::string>());
}

class SchemaValidationEndpointTest : public testing::Test {
protected:
  void SetUp() override {
    themis::AuthMiddleware::TokenConfig token;
    token.token = kToken;
    token.user_id = "schema-user";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "schema:read"};
    auth->addToken(std::move(token));

    provider->grant(
        "schema-user", MetadataOperation::READ_SCHEMA, "orders");
    const json table{
        {"name", "orders"},
        {"properties",
         json::array(
             {{{"name", "id"},
               {"type", "integer"},
               {"nullable", false}},
              {{"name", "description"},
               {"type", "string"},
               {"nullable", true}}})}};
    source = std::make_shared<TableSource>(table);
    read_operation =
        std::make_shared<themis::metadata::SchemaReadOperation>(
            source, provider);
    operation =
        themis::metadata::makeSchemaValidationOperation(read_operation);
  }

  std::shared_ptr<themis::AuthMiddleware> auth =
      std::make_shared<themis::AuthMiddleware>();
  std::shared_ptr<themis::metadata::InMemoryRbacMetadataSecurityProvider>
      provider =
          std::make_shared<themis::metadata::InMemoryRbacMetadataSecurityProvider>();
  std::shared_ptr<TableSource> source;
  std::shared_ptr<themis::metadata::SchemaReadOperation> read_operation;
  std::shared_ptr<themis::metadata::SchemaValidationOperation> operation;
};

TEST(McpSchemaValidationRegistryTest, McpServerNoLongerRegistersLocalTool) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server = std::make_shared<themis::server::McpServer>(io, config);
  server->start();

  const auto listed = server->handleRequest(
      {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"},
       {"params", json::object()}});
  for (const auto &tool : listed.at("result").at("tools")) {
    EXPECT_NE(tool.at("name"), "schema_validate");
  }
}

TEST_F(SchemaValidationEndpointTest,
       PreservesDiscoverySchemaAndCanonicalSuccessEnvelope) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server = std::make_shared<themis::server::McpServer>(io, config);
  themis::metadata::registerSchemaValidationMcpEndpoint(
      *server, operation);
  server->setAuthorizationProviders(
      auth, provider, "tenant-a");
  server->start();

  const auto revision = auth->authorize(kToken, "admin")
                            .credential_revision_handle;
  ASSERT_FALSE(revision.empty());
  const auto list = themis::server::McpServerTestAccess::dispatchAuthenticated(
      *server,
      {{"jsonrpc", "2.0"},
       {"id", "list"},
       {"method", "tools/list"},
       {"params", {{"_meta", metadata()}}}},
      "schema-user", "tenant-a", {}, revision);
  json found;
  for (const auto &tool : list.at("result").at("tools")) {
    if (tool.at("name") == "schema_validate") {
      found = tool;
    }
  }
  ASSERT_TRUE(found.is_object());
  EXPECT_EQ(found["description"],
            "Validate a document against the collection schema");
  EXPECT_EQ(found["inputSchema"]["required"],
            json::array({"collection", "document"}));

  const auto response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          request("validate", "schema_validate",
                  {{"collection", "orders"}, {"document", {{"id", 4}}}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto result = content(response);
  EXPECT_EQ(result,
            json({{"valid", true},
                  {"errors", json::array()},
                  {"validation_scope", "required_fields"}}));
  EXPECT_EQ(source->calls.load(), 1);
  EXPECT_EQ(source->last_operation_resource, "orders");
}

TEST_F(SchemaValidationEndpointTest,
       DeniedStaleAndMissingProviderReturnExplicitErrorsBeforeRead) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server = std::make_shared<themis::server::McpServer>(io, config);
  themis::metadata::registerSchemaValidationMcpEndpoint(
      *server, operation);
  server->setAuthorizationProviders(
      auth, provider, "tenant-a");
  server->start();

  const auto revision = auth->authorize(kToken, "admin")
                            .credential_revision_handle;
  const auto denied =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          request("denied", "schema_validate",
                  {{"collection", "private"},
                   {"document", json::object()}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(denied.contains("error")) << denied.dump();
  EXPECT_EQ(denied["error"]["data"]["error_code"],
            "MCP_METADATA_ACCESS_DENIED");
  EXPECT_EQ(source->calls.load(), 0);

  auth->removeToken(kToken);
  const auto stale =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          request("stale", "schema_validate",
                  {{"collection", "orders"},
                   {"document", json::object()}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(stale.contains("error")) << stale.dump();
  EXPECT_EQ(stale["error"]["data"]["error_code"],
            "MCP_CREDENTIAL_STALE");
  EXPECT_EQ(source->calls.load(), 0);

  boost::asio::io_context missing_io;
  auto missing_server =
      std::make_shared<themis::server::McpServer>(missing_io, config);
  themis::metadata::registerSchemaValidationMcpEndpoint(
      *missing_server, nullptr);
  themis::AuthMiddleware::TokenConfig replacement = {};
  replacement.token = kToken;
  replacement.user_id = "schema-user";
  replacement.tenant_id = "tenant-a";
  replacement.scopes = {"admin", "schema:read"};
  auth->addToken(std::move(replacement));
  const auto replacement_revision =
      auth->authorize(kToken, "admin").credential_revision_handle;
  missing_server->setAuthorizationProviders(
      auth, provider, "tenant-a");
  missing_server->start();
  const auto unavailable =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *missing_server,
          request("unavailable", "schema_validate",
                  {{"collection", "orders"},
                   {"document", json::object()}}),
          "schema-user", "tenant-a", {}, replacement_revision);
  ASSERT_TRUE(unavailable.contains("result")) << unavailable.dump();
  EXPECT_TRUE(unavailable["result"]["isError"].get<bool>());
  EXPECT_EQ(content(unavailable)["error_code"], "SCHEMA_UNAVAILABLE");
}

} // namespace
