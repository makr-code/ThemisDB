/**
 * @file test_mcp_schema_diff_endpoint.cpp
 * @brief Batch B9 metadata-owned MCP schema-diff endpoint regressions.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "mcp_test_access.h"
#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_diff_endpoints.h"
#include "metadata/schema_diff_read_operation.h"
#include "metadata/schema_manager.h"
#include "metadata/schema_version_manager.h"
#include "server/auth_middleware.h"
#include "server/mcp_server.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace {

using json = nlohmann::json;
using themis::metadata::MetadataOperation;

constexpr const char *kToken = "schema-diff-endpoint-token";
constexpr const char *kProtocol =
    themis::server::McpServer::kProtocolVersion;

json metadata() {
  return {{"io.modelcontextprotocol/protocolVersion", kProtocol},
          {"io.modelcontextprotocol/clientCapabilities", json::object()}};
}

json callRequest(std::string id, json arguments) {
  return {{"jsonrpc", "2.0"},
          {"id", std::move(id)},
          {"method", "tools/call"},
          {"params",
           {{"_meta", metadata()},
            {"name", "schema_diff"},
            {"arguments", std::move(arguments)}}}};
}

json content(const json &response) {
  return json::parse(
      response.at("result").at("content").at(0).at("text").get<std::string>());
}

class SchemaDiffEndpointTest : public testing::Test {
protected:
  void SetUp() override {
    path = std::filesystem::temp_directory_path() /
        ("themis-schema-diff-endpoint-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    themis::RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.enable_blobdb = false;
    database = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database->open());
    secondary =
        std::make_unique<themis::SecondaryIndexManager>(*database);
    schema = std::make_shared<themis::SchemaManager>(
        *database, secondary.get());
    versions = std::make_shared<themis::SchemaVersionManager>(
        *database, *schema);

    themis::SchemaManager::TableSchema table;
    table.name = "orders";
    table.type = "document";
    themis::SchemaManager::PropertyInfo id;
    id.name = "id";
    id.type = "integer";
    id.nullable = false;
    table.properties = {id};
    ASSERT_TRUE(schema->setTableSchema("orders", table));
    ASSERT_TRUE(versions->createSchemaVersion(
        "orders", "test", "initial").ok);

    themis::AuthMiddleware::TokenConfig token;
    token.token = kToken;
    token.user_id = "schema-user";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "schema:read"};
    auth->addToken(std::move(token));
    security->grant(
        "schema-user", MetadataOperation::READ_SCHEMA, "orders");
    security->grant(
        "schema-user", MetadataOperation::READ_SCHEMA, "no_history");
    operation =
        themis::metadata::makeSchemaDiffReadOperation(
            versions, security, auth);
  }

  void TearDown() override {
    operation.reset();
    versions.reset();
    schema.reset();
    secondary.reset();
    if (database) {
      database->close();
    }
    database.reset();
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }

  std::filesystem::path path;
  std::shared_ptr<themis::RocksDBWrapper> database;
  std::unique_ptr<themis::SecondaryIndexManager> secondary;
  std::shared_ptr<themis::SchemaManager> schema;
  std::shared_ptr<themis::SchemaVersionManager> versions;
  std::shared_ptr<themis::AuthMiddleware> auth =
      std::make_shared<themis::AuthMiddleware>();
  std::shared_ptr<
      themis::metadata::InMemoryRbacMetadataSecurityProvider>
      security =
          std::make_shared<
              themis::metadata::InMemoryRbacMetadataSecurityProvider>();
  std::shared_ptr<themis::metadata::SchemaDiffReadOperation> operation;
};

TEST(McpSchemaDiffRegistryTest, McpServerNoLongerRegistersLocalTool) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server =
      std::make_shared<themis::server::McpServer>(io, config);
  server->start();

  const auto listed = server->handleRequest(
      {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"},
       {"params", json::object()}});
  for (const auto &tool : listed.at("result").at("tools")) {
    EXPECT_NE(tool.at("name"), "schema_diff");
  }
}

TEST_F(SchemaDiffEndpointTest,
       PreservesDiscoverySchemaAndPublishesRealEmptyDiff) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server =
      std::make_shared<themis::server::McpServer>(io, config);
  themis::metadata::registerSchemaDiffMcpEndpoint(*server, operation);
  server->setAuthorizationProviders(auth, security, "tenant-a");
  server->start();

  const auto revision = auth->authorize(kToken, "admin")
                            .credential_revision_handle;
  const auto list =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          {{"jsonrpc", "2.0"},
           {"id", "list"},
           {"method", "tools/list"},
           {"params", {{"_meta", metadata()}}}},
          "schema-user", "tenant-a", {}, revision);
  json tool;
  for (const auto &entry : list.at("result").at("tools")) {
    if (entry.at("name") == "schema_diff") {
      tool = entry;
    }
  }
  ASSERT_TRUE(tool.is_object());
  EXPECT_EQ(tool["inputSchema"]["required"], json::array({"collection"}));
  EXPECT_EQ(tool["inputSchema"]["properties"]["version_a"]["type"], "string");
  EXPECT_EQ(tool["inputSchema"]["properties"]["version_b"]["type"], "string");

  const auto response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          callRequest("same",
                      {{"collection", "orders"},
                       {"version_a", "1"},
                       {"version_b", "1"}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(response.contains("result")) << response.dump();
  EXPECT_FALSE(response["result"]["isError"].get<bool>());
  const auto result = content(response);
  EXPECT_TRUE(result["diff_available"].get<bool>());
  EXPECT_EQ(result["collection"], "orders");
  EXPECT_TRUE(result["added"].empty());
  EXPECT_TRUE(result["removed"].empty());
  EXPECT_TRUE(result["modified"].empty());
}

TEST_F(SchemaDiffEndpointTest,
       InvalidMissingProviderDeniedAndStaleErrorsAreExplicit) {
  boost::asio::io_context io;
  themis::server::McpServer::Config config;
  config.enable_stdio = false;
  config.enable_sse = false;
  config.enable_websocket = false;
  auto server =
      std::make_shared<themis::server::McpServer>(io, config);
  themis::metadata::registerSchemaDiffMcpEndpoint(*server, operation);
  server->setAuthorizationProviders(auth, security, "tenant-a");
  server->start();
  const auto revision = auth->authorize(kToken, "admin")
                            .credential_revision_handle;

  const auto invalid =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          callRequest("invalid",
                      {{"collection", "orders"},
                       {"version_a", "1.5"}}),
          "schema-user", "tenant-a", {}, revision);
  EXPECT_TRUE(invalid["result"]["isError"].get<bool>());
  EXPECT_EQ(content(invalid)["error_code"], "SCHEMA_DIFF_INVALID_INPUT");

  const auto no_history =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          callRequest("no-history", {{"collection", "no_history"}}),
          "schema-user", "tenant-a", {}, revision);
  EXPECT_TRUE(no_history["result"]["isError"].get<bool>());
  EXPECT_EQ(content(no_history)["error_code"],
            "SCHEMA_VERSION_HISTORY_NOT_FOUND");

  const auto denied =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          callRequest("denied", {{"collection", "private"}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(denied.contains("error")) << denied.dump();
  EXPECT_EQ(denied["error"]["data"]["error_code"],
            "MCP_METADATA_ACCESS_DENIED");

  boost::asio::io_context missing_io;
  auto missing_server =
      std::make_shared<themis::server::McpServer>(missing_io, config);
  themis::metadata::registerSchemaDiffMcpEndpoint(
      *missing_server, nullptr);
  missing_server->setAuthorizationProviders(auth, security, "tenant-a");
  missing_server->start();
  const auto missing =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *missing_server,
          callRequest("missing", {{"collection", "orders"}}),
          "schema-user", "tenant-a", {}, revision);
  EXPECT_TRUE(missing["result"]["isError"].get<bool>());
  EXPECT_EQ(content(missing)["error_code"], "SCHEMA_DIFF_UNAVAILABLE");

  auth->removeToken(kToken);
  const auto stale =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server,
          callRequest("stale", {{"collection", "orders"}}),
          "schema-user", "tenant-a", {}, revision);
  ASSERT_TRUE(stale.contains("error")) << stale.dump();
  EXPECT_EQ(stale["error"]["data"]["error_code"],
            "MCP_CREDENTIAL_STALE");
}

} // namespace
