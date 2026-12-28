/**
 * @file test_mcp_kg_tools.cpp
 * @brief Focused tests for MCP knowledge graph tool dispatch and errors.
 */

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "graph/graph_traversal_operation.h"
#include "graph/mcp_graph_node_read_endpoint.h"
#include "graph/mcp_graph_traversal_endpoint.h"
#include "mcp_test_access.h"
#include "index/graph_index.h"
#include "index/property_graph.h"
#include "server/mcp_server.h"
#include "server/mcp_entity_read_endpoint.h"
#include "server/policy_engine.h"
#include "server/tenant_entity_operation_service.h"
#include "server/tenant_manager.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include <boost/asio/io_context.hpp>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using json = nlohmann::json;

class McpKgToolsTest : public ::testing::Test {
protected:
    static themis::server::McpServer::Config config() {
        themis::server::McpServer::Config result;
        result.enable_stdio = false;
        result.enable_sse = false;
        result.enable_websocket = false;
        return result;
    }

    boost::asio::io_context io;
    themis::server::McpServer server{io, config()};
    std::filesystem::path database_path;
    std::shared_ptr<themis::RocksDBWrapper> database;

    void SetUp() override {
        themis::graph::registerMcpGraphNodeReadEndpoint(server, nullptr);
        themis::graph::registerMcpGraphTraversalEndpoints(server, nullptr);
        server.start();
    }

    void TearDown() override {
        if (database) {
            database->close();
        }
        std::error_code error;
        if (!database_path.empty()) {
            std::filesystem::remove_all(database_path, error);
        }
    }

    void attachOpenDatabase() {
        createAndAttachDatabase();
    }

    json callTool(const std::string& tool_name, const json& args) {
        const auto response = server.handleRequest({
            {"jsonrpc", "2.0"},
            {"id", 1},
            {"method", "tools/call"},
            {"params", {{"name", tool_name}, {"arguments", args}}}
        });
        if (!response.contains("result") ||
            !response["result"].contains("content") ||
            response["result"]["content"].empty()) {
            ADD_FAILURE() << response.dump();
            return json::object();
        }
        return json::parse(response["result"]["content"][0]["text"].get<std::string>());
    }

private:
    void createAndAttachDatabase() {
        database_path = std::filesystem::temp_directory_path() /
            ("themis_mcp_kg_tools_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = database_path.string();
        database = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(database->open());
        server.attachDatabase(database);
    }
};

TEST_F(McpKgToolsTest, RejectsMissingRequiredParameters) {
    EXPECT_EQ(callTool("kg_neighbours", json::object())["error_code"],
              "INVALID_GRAPH_IDENTIFIER");
    EXPECT_EQ(callTool("kg_shortest_path", {{"to_node", "n/2"}})["error_code"],
              "INVALID_GRAPH_IDENTIFIER");
    EXPECT_EQ(callTool("kg_shortest_path", {{"from_node", "n/1"}})["error_code"],
              "INVALID_GRAPH_IDENTIFIER");
    EXPECT_EQ(callTool("kg_node_properties", json::object())["error_code"],
              "INVALID_GRAPH_IDENTIFIER");
}

TEST_F(McpKgToolsTest, MissingDatabaseIsAnErrorRatherThanAnEmptyResult) {
    for (const auto& result : {
             callTool("kg_neighbours", {{"node_id", "n/1"}}),
             callTool("kg_shortest_path", {{"from_node", "n/1"}, {"to_node", "n/2"}}),
             callTool("kg_node_properties",
                      {{"node_id", "n/1"}, {"collection", "tenant-a"}})}) {
        EXPECT_EQ(result["status"], "error");
        EXPECT_TRUE(result["error_code"] == "GRAPH_PROVIDER_UNAVAILABLE" ||
                    result["error_code"] == "ENTITY_PROVIDER_UNAVAILABLE");
    }
}

TEST_F(McpKgToolsTest, SameNodeWithoutDatabaseDoesNotInventAPath) {
    const auto result = callTool("kg_shortest_path", {
        {"from_node", "n/1"}, {"to_node", "n/1"}
    });
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "GRAPH_PROVIDER_UNAVAILABLE");
    EXPECT_FALSE(result.contains("found"));
}

TEST_F(McpKgToolsTest, NodePropertiesAcceptOnlyUnqualifiedVertexIds) {
    const std::vector<std::string> invalid_ids{
        "", "node:n/1", "rel:users:n/1", std::string(1025, 'x'),
        std::string("bad\nid")
    };
    for (const auto& node_id : invalid_ids) {
        const auto result = callTool("kg_node_properties", {{"node_id", node_id}});
        EXPECT_EQ(result["error_code"], "INVALID_GRAPH_IDENTIFIER") << node_id;
    }
}

TEST_F(McpKgToolsTest, RejectsCollectionBeforeDatabaseAccess) {
    const auto missing_collection = callTool("kg_node_properties", {
        {"node_id", "n/1"}
    });
    EXPECT_EQ(missing_collection["error_code"], "COLLECTION_REQUIRED");

    const auto empty_collection = callTool(
        "kg_node_properties", {{"node_id", "n/1"}, {"collection", ""}});
    EXPECT_EQ(empty_collection["error_code"], "COLLECTION_REQUIRED");
}

TEST_F(McpKgToolsTest, NodePropertiesNeverUseGlobalOrRawKeysWithoutProvider) {
    attachOpenDatabase();
    const std::string raw_entity = R"({"source":"relational raw-key collision"})";
    ASSERT_TRUE(database->put(
        "n/1", std::vector<uint8_t>(raw_entity.begin(), raw_entity.end())));

    const auto result = callTool("kg_node_properties", {
        {"node_id", "n/1"}, {"collection", "allowed"}
    });
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "ENTITY_PROVIDER_UNAVAILABLE");
    EXPECT_EQ(result.dump().find("relational raw-key collision"), std::string::npos);
}

class McpKgScopedEntityTest : public ::testing::Test {
protected:
    boost::asio::io_context io;
    std::filesystem::path path;
    std::shared_ptr<themis::RocksDBWrapper> database;
    std::shared_ptr<themis::SecondaryIndexManager> secondary;
    std::shared_ptr<themis::GraphIndexManager> graph;
    std::shared_ptr<themis::VectorIndexManager> vector;
    std::unique_ptr<themis::PropertyGraphManager> property_graph;
    std::shared_ptr<themis::TransactionManager> transactions;
    std::shared_ptr<themis::AuthMiddleware> auth;
    std::shared_ptr<themis::PolicyEngine> policies;
    std::shared_ptr<themis::server::TenantEntityOperationService> entities;
    std::shared_ptr<themis::server::McpServer> server;
    std::shared_ptr<themis::graph::GraphTraversalOperation> graph_operation;
    themis::TenantManager& tenants = themis::TenantManager::instance();
    std::string tenant_id;
    themis::server::TenantEntityOperationService::Identity identity;
    bool tenant_created = false;

    void SetUp() override {
        tenant_id = "mcp-graph-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        path = std::filesystem::temp_directory_path() / tenant_id;
        themis::TenantConfig tenant;
        tenant.tenant_id = tenant_id;
        tenant.display_name = tenant_id;
        ASSERT_EQ(tenants.createTenant(tenant),
                  themis::TenantManager::CreateResult::Success);
        tenant_created = true;

        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = path.string();
        database = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(database->open());
        secondary = std::make_shared<themis::SecondaryIndexManager>(*database);
        graph = std::make_shared<themis::GraphIndexManager>(*database);
        property_graph =
            std::make_unique<themis::PropertyGraphManager>(*database);
        vector = std::make_shared<themis::VectorIndexManager>(*database);
        transactions = std::make_shared<themis::TransactionManager>(
            *database, *secondary, *graph, *vector);

        auth = std::make_shared<themis::AuthMiddleware>();
        themis::AuthMiddleware::TokenConfig token;
        token.token = "mcp-graph-reader";
        token.user_id = "graph-reader";
        token.tenant_id = tenant_id;
        token.scopes = {"admin", "data:read", "data:write"};
        auth->addToken(token);
        const auto authorization = auth->authorize(token.token, "data:read");
        ASSERT_TRUE(authorization.authorized);
        identity = {authorization.user_id, authorization.tenant_id,
                    authorization.credential_revision_handle};

        policies = std::make_shared<themis::PolicyEngine>();
        grant("graph-a");
        grant("graph-empty");
        entities = std::make_shared<
            themis::server::TenantEntityOperationService>(
                transactions, auth, policies.get(), &tenants);
        graph_operation = themis::graph::makeGraphTraversalOperation(
            graph, policies, auth, tenant_id);

        themis::server::McpServer::Config config;
        config.enable_stdio = false;
        config.enable_sse = false;
        config.enable_websocket = false;
        server = std::make_shared<themis::server::McpServer>(io, config);
        server->attachDatabase(database);
        server->attachTenantEntityOperationService(entities);
        server->setAuthorizationProviders(
            auth, nullptr, tenant_id);
        themis::server::registerMcpEntityReadEndpoint(*server, entities);
        themis::graph::registerMcpGraphNodeReadEndpoint(*server, entities);
        themis::graph::registerMcpGraphTraversalEndpoints(
            *server, graph_operation);
        server->start();
    }

    void TearDown() override {
        if (server) {
            server->stop();
        }
        server.reset();
        entities.reset();
        graph_operation.reset();
        transactions.reset();
        vector.reset();
        property_graph.reset();
        graph.reset();
        secondary.reset();
        if (database) {
            (void)database->close();
        }
        if (tenant_created) {
            (void)tenants.deleteTenant(tenant_id);
        }
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    void grant(const std::string& collection) {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id, collection);
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy policy;
        policy.id = "grant-" + collection;
        policy.name = policy.id;
        policy.subjects = {"graph-reader"};
        policy.actions = {"read", "write"};
        policy.resources = {*resource};
        policies->addPolicy(std::move(policy));
    }

    json callAuthenticated(const std::string& tool, const json& arguments) {
        const json request{
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {
                {"_meta", {
                    {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
                    {"io.modelcontextprotocol/clientCapabilities", json::object()}
                }},
                {"name", tool}, {"arguments", arguments}
            }}
        };
        const auto response =
            themis::server::McpServerTestAccess::dispatchAuthenticated(
                *server, request, identity.principal, identity.tenant_id, {},
                identity.credential_revision_handle);
        if (!response.contains("result")) {
            ADD_FAILURE() << response.dump();
            return json::object();
        }
        return json::parse(
            response.at("result").at("content").at(0).at("text")
                .get<std::string>());
    }
};

TEST_F(McpKgScopedEntityTest, NodePropertiesAreExactCollectionScoped) {
    ASSERT_TRUE(entities->put(
        identity, "graph-a", "same-node", R"({"source":"graph-a"})").ok());
    const auto found = callAuthenticated("kg_node_properties", {
        {"collection", "graph-a"}, {"node_id", "same-node"}
    });
    EXPECT_EQ(found["status"], "success");
    EXPECT_EQ(found["outcome"], "FOUND");
    EXPECT_EQ(found["collection"], "graph-a");
    EXPECT_EQ(found["properties"]["source"], "graph-a");

    const auto cross_collection = callAuthenticated("kg_node_properties", {
        {"collection", "graph-empty"}, {"node_id", "same-node"}
    });
    EXPECT_EQ(cross_collection["status"], "success");
    EXPECT_EQ(cross_collection["outcome"], "NOT_FOUND");
    EXPECT_FALSE(cross_collection["found"].get<bool>());
    EXPECT_TRUE(cross_collection["properties"].empty());
}

TEST_F(McpKgScopedEntityTest, NodePropertiesReturnTypedDeniedAndStorageOutcomes) {
    ASSERT_TRUE(entities->put(
        identity, "graph-a", "stored", R"({"source":"graph-a"})").ok());
    database->close();
    const auto denied = callAuthenticated("kg_node_properties", {
        {"collection", "graph-denied"}, {"node_id", "stored"}
    });
    EXPECT_EQ(denied["status"], "error");
    EXPECT_EQ(denied["error_code"], "ACCESS_DENIED");
    EXPECT_FALSE(denied.contains("properties"));

    const auto storage = callAuthenticated("kg_node_properties", {
        {"collection", "graph-a"}, {"node_id", "stored"}
    });
    EXPECT_EQ(storage["status"], "error");
    EXPECT_EQ(storage["error_code"], "STORAGE_ERROR");
    EXPECT_FALSE(storage.contains("properties"));
}

TEST_F(McpKgScopedEntityTest, TraversalsUseRealBoundedGraphBackend) {
    themis::BaseEntity root("root");
    root.setField("id", std::string{"root"});
    root.setField("name", std::string{"Root"});
    themis::BaseEntity middle("middle");
    middle.setField("id", std::string{"middle"});
    middle.setField("name", std::string{"Middle"});
    themis::BaseEntity target("target");
    target.setField("id", std::string{"target"});
    target.setField("name", std::string{"Target"});
    ASSERT_TRUE(property_graph->addNode(root, "graph-a").ok);
    ASSERT_TRUE(property_graph->addNode(middle, "graph-a").ok);
    ASSERT_TRUE(property_graph->addNode(target, "graph-a").ok);
    themis::BaseEntity first("root-middle");
    first.setField("id", std::string{"root-middle"});
    first.setField("_from", std::string{"root"});
    first.setField("_to", std::string{"middle"});
    first.setField("_type", std::string{"LINK"});
    first.setField("_weight", 2.5);
    themis::BaseEntity second("middle-target");
    second.setField("id", std::string{"middle-target"});
    second.setField("_from", std::string{"middle"});
    second.setField("_to", std::string{"target"});
    second.setField("_type", std::string{"LINK"});
    ASSERT_TRUE(property_graph->addEdge(first, "graph-a").ok);
    ASSERT_TRUE(property_graph->addEdge(second, "graph-a").ok);

    const auto neighbours = callAuthenticated("kg_neighbours", {
        {"node_id", "root"},
        {"collection", "graph-a"},
        {"depth", 2},
        {"edge_types", {"LINK"}},
        {"max_nodes", 8}
    });
    EXPECT_EQ(neighbours,
              json({{"node_id", "root"},
                    {"depth_reached", 2},
                    {"nodes",
                     json::array({
                         {{"id", "root"},
                          {"properties", {{"id", "root"}, {"name", "Root"}}}},
                         {{"id", "middle"},
                          {"properties",
                           {{"id", "middle"}, {"name", "Middle"}}}},
                         {{"id", "target"},
                          {"properties",
                           {{"id", "target"}, {"name", "Target"}}}}})},
                    {"edges",
                     json::array({
                         {{"from", "root"}, {"to", "middle"},
                          {"type", "LINK"}, {"weight", 2.5}},
                         {{"from", "middle"}, {"to", "target"},
                          {"type", "LINK"}, {"weight", 1.0}}})},
                    {"truncated", false}}));

    const auto path = callAuthenticated("kg_shortest_path", {
        {"from_node", "root"},
        {"to_node", "target"},
        {"collection", "graph-a"},
        {"max_hops", 2}
    });
    EXPECT_EQ(path["found"], true);
    EXPECT_EQ(path["hop_count"], 2);
    ASSERT_EQ(path["path"].size(), 3u);
    ASSERT_EQ(path["edges"].size(), 2u);
    EXPECT_EQ(path["path"][1]["properties"]["name"], "Middle");
    EXPECT_EQ(path["edges"][0]["from"], "root");
    EXPECT_EQ(path["edges"][1]["to"], "target");

    const auto zero_hop = callAuthenticated("kg_shortest_path", {
        {"from_node", "root"},
        {"to_node", "root"},
        {"collection", "graph-a"},
        {"max_hops", 0}
    });
    EXPECT_EQ(zero_hop["found"], true);
    EXPECT_EQ(zero_hop["hop_count"], 0);
    ASSERT_EQ(zero_hop["path"].size(), 1u);
    EXPECT_TRUE(zero_hop["edges"].empty());
}

TEST_F(McpKgScopedEntityTest, TraversalsReturnTypedDenialMissingAndLimitOutcomes) {
    themis::BaseEntity root("root");
    root.setField("id", std::string{"root"});
    themis::BaseEntity target("target");
    target.setField("id", std::string{"target"});
    themis::BaseEntity missing("missing-edge-target");
    missing.setField("id", std::string{"missing-edge-target"});
    ASSERT_TRUE(property_graph->addNode(root, "graph-a").ok);
    ASSERT_TRUE(property_graph->addNode(target, "graph-a").ok);
    ASSERT_TRUE(property_graph->addNode(missing, "graph-a").ok);
    themis::BaseEntity edge("root-target");
    edge.setField("id", std::string{"root-target"});
    edge.setField("_from", std::string{"root"});
    edge.setField("_to", std::string{"target"});
    ASSERT_TRUE(property_graph->addEdge(edge, "graph-a").ok);

    const auto denied = callAuthenticated("kg_neighbours", {
        {"node_id", "root"}, {"collection", "graph-denied"}});
    EXPECT_EQ(denied["error_code"], "ACCESS_DENIED");

    const auto missing_start = callAuthenticated("kg_neighbours", {
        {"node_id", "absent"}, {"collection", "graph-a"}});
    EXPECT_EQ(missing_start["error_code"], "GRAPH_NODE_NOT_FOUND");

    const auto missing_target = callAuthenticated("kg_shortest_path", {
        {"from_node", "root"},
        {"to_node", "absent"},
        {"collection", "graph-a"},
        {"max_hops", 1}});
    EXPECT_EQ(missing_target["error_code"], "GRAPH_TARGET_NOT_FOUND");

    const auto limited = callAuthenticated("kg_neighbours", {
        {"node_id", "root"},
        {"collection", "graph-a"},
        {"depth", 1},
        {"max_nodes", 1}});
    EXPECT_EQ(limited["error_code"], "GRAPH_LIMIT_EXCEEDED");
    EXPECT_FALSE(limited.contains("nodes"));

    ASSERT_TRUE(database->close());
    const auto denied_before_provider = callAuthenticated(
        "kg_shortest_path",
        {{"from_node", "root"},
         {"to_node", "target"},
         {"collection", "graph-denied"},
         {"max_hops", 1}});
    EXPECT_EQ(denied_before_provider["error_code"], "ACCESS_DENIED");
}

TEST_F(McpKgScopedEntityTest, OperationRejectsStaleCancelAndDeadlineBeforePublication) {
    themis::BaseEntity root("root");
    root.setField("id", std::string{"root"});
    ASSERT_TRUE(property_graph->addNode(root, "graph-a").ok);
    themis::graph::GraphNeighboursRequest request{"root", "graph-a", 1, {}, 8};

    const auto context = themis::graph::GraphTraversalContext{
        identity.principal, identity.tenant_id,
        identity.credential_revision_handle, {}, std::nullopt,
        std::stop_token{}};
    std::stop_source cancellation;
    cancellation.request_stop();
    const auto cancelled = graph_operation->neighbours(
        {context.principal, context.tenant_id,
         context.credential_revision_handle, {}, std::nullopt,
         cancellation.get_token()},
        request);
    ASSERT_TRUE(cancelled.error);
    EXPECT_EQ(cancelled.error->code,
              themis::graph::GraphTraversalErrorCode::cancelled);

    const auto expired = graph_operation->neighbours(
        {context.principal, context.tenant_id,
         context.credential_revision_handle, {},
         std::chrono::steady_clock::now() - std::chrono::milliseconds(1),
         {}},
        request);
    ASSERT_TRUE(expired.error);
    EXPECT_EQ(expired.error->code,
              themis::graph::GraphTraversalErrorCode::deadline_exceeded);

    auth->removeToken("mcp-graph-reader");
    const auto stale = graph_operation->neighbours(context, request);
    ASSERT_TRUE(stale.error);
    EXPECT_EQ(stale.error->code,
              themis::graph::GraphTraversalErrorCode::authorization_stale);
}

TEST_F(McpKgScopedEntityTest, OperationMapsStorageFailureWithoutFallback) {
    themis::BaseEntity root("root");
    root.setField("id", std::string{"root"});
    ASSERT_TRUE(property_graph->addNode(root, "graph-a").ok);
    ASSERT_TRUE(database->close());
    const auto result = graph_operation->neighbours(
        {identity.principal, identity.tenant_id,
         identity.credential_revision_handle, {}, std::nullopt, {}},
        {"root", "graph-a", 1, {}, 8});
    ASSERT_TRUE(result.error);
    EXPECT_EQ(result.error->code,
              themis::graph::GraphTraversalErrorCode::backend_failure);
}

TEST_F(McpKgScopedEntityTest, TraversalMapsMalformedBackendWithoutPartialResult) {
    themis::BaseEntity root("root");
    root.setField("id", std::string{"root"});
    themis::BaseEntity target("target");
    target.setField("id", std::string{"target"});
    themis::BaseEntity edge("link");
    edge.setField("id", std::string{"link"});
    edge.setField("_from", std::string{"root"});
    edge.setField("_to", std::string{"target"});
    ASSERT_TRUE(property_graph->addNode(root, "graph-a").ok);
    ASSERT_TRUE(property_graph->addNode(target, "graph-a").ok);
    ASSERT_TRUE(property_graph->addEdge(edge, "graph-a").ok);
    ASSERT_TRUE(database->getRawDB()
                    ->Delete(
                        rocksdb::WriteOptions{},
                        "graph:in:graph-a:target:link")
                    .ok());

    const auto result = callAuthenticated(
        "kg_neighbours",
        {{"node_id", "root"},
         {"collection", "graph-a"},
         {"depth", 1},
         {"max_nodes", 4}});
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "MALFORMED_GRAPH");
    EXPECT_FALSE(result.contains("nodes"));
}

TEST_F(McpKgScopedEntityTest, NodePropertiesRejectOversizedValues) {
    ASSERT_TRUE(
        entities
            ->put(identity, "graph-a", "oversized",
                  json{{"blob", std::string(1024 * 1024, 'x')}}.dump())
            .ok());
    const auto oversized = callAuthenticated("kg_node_properties", {
        {"collection", "graph-a"}, {"node_id", "oversized"}
    });
    EXPECT_EQ(oversized["status"], "error");
    EXPECT_EQ(oversized["error_code"], "ENTITY_TOO_LARGE");
    EXPECT_FALSE(oversized.contains("properties"));
    EXPECT_EQ(oversized.dump().find(std::string(64, 'x')), std::string::npos);
}

TEST_F(McpKgScopedEntityTest, NodePropertiesRejectStaleCredentialBeforeRead) {
    ASSERT_TRUE(entities->put(
        identity, "graph-a", "stale-node", R"({"source":"graph-a"})").ok());
    auth->removeToken("mcp-graph-reader");
    const json request{
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}
            }},
            {"name", "kg_node_properties"},
            {"arguments",
             {{"collection", "graph-a"}, {"node_id", "stale-node"}}}
        }}
    };
    const auto response =
        themis::server::McpServerTestAccess::dispatchAuthenticated(
            *server, request, identity.principal, identity.tenant_id, {},
            identity.credential_revision_handle);
    ASSERT_TRUE(response.contains("error")) << response.dump();
    EXPECT_EQ(response.at("error").at("data").at("error_code"),
              "MCP_CREDENTIAL_STALE");
    EXPECT_FALSE(response.contains("result"));
}

TEST_F(McpKgScopedEntityTest, EntityReadUsesTheSameVerifiedCollectionBoundary) {
    ASSERT_TRUE(entities->put(
        identity, "graph-a", "entity", R"({"kind":"vertex"})").ok());
    const auto found = callAuthenticated("get_entity", {
        {"collection", "graph-a"}, {"key", "entity"}
    });
    EXPECT_EQ(found["outcome"], "FOUND");
    EXPECT_EQ(found["value"]["kind"], "vertex");

    const auto missing = callAuthenticated("get_entity", {
        {"collection", "graph-empty"}, {"key", "entity"}
    });
    EXPECT_EQ(missing["status"], "success");
    EXPECT_EQ(missing["outcome"], "NOT_FOUND");

    const auto missing_collection = callAuthenticated(
        "get_entity", {{"key", "entity"}});
    EXPECT_EQ(missing_collection["error_code"], "COLLECTION_REQUIRED");
}

TEST(McpGraphNodeReadRegistryTest, PreservesDiscoveryAndRejectsDuplicates) {
    boost::asio::io_context io;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    themis::server::McpServer server(io, config);
    themis::graph::registerMcpGraphNodeReadEndpoint(server, nullptr);
    EXPECT_THROW(
        themis::graph::registerMcpGraphNodeReadEndpoint(server, nullptr),
        std::invalid_argument);
    server.start();

    const auto response = server.handleRequest(
        {{"jsonrpc", "2.0"},
         {"id", 1},
         {"method", "tools/list"},
         {"params", json::object()}});
    ASSERT_TRUE(response.contains("result")) << response.dump();
    const auto endpoint = std::find_if(
        response["result"]["tools"].begin(),
        response["result"]["tools"].end(), [](const json &tool) {
          return tool.at("name") == "kg_node_properties";
        });
    ASSERT_NE(endpoint, response["result"]["tools"].end());
    EXPECT_EQ(endpoint->at("description"),
              "Get all properties of a graph node from one verified collection");
    EXPECT_EQ(
        endpoint->at("inputSchema"),
        json({{"type", "object"},
              {"properties",
               {{"node_id",
                 {{"type", "string"},
                  {"minLength", 1},
                  {"maxLength", 1024},
                  {"description",
                   "Unqualified graph vertex primary key; no control "
                   "characters or ':'"}}},
                {"collection",
                 {{"type", "string"},
                  {"minLength", 1},
                  {"description", "Exact tenant collection to read"}}}}},
              {"required", {"node_id", "collection"}}}));
}

TEST(McpGraphTraversalRegistryTest, PreservesSchemasAndRejectsDuplicates) {
    boost::asio::io_context io;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    themis::server::McpServer server(io, config);
    themis::graph::registerMcpGraphTraversalEndpoints(server, nullptr);
    EXPECT_THROW(
        themis::graph::registerMcpGraphTraversalEndpoints(server, nullptr),
        std::invalid_argument);
    server.start();

    const auto response = server.handleRequest(
        {{"jsonrpc", "2.0"},
         {"id", 1},
         {"method", "tools/list"},
         {"params", json::object()}});
    ASSERT_TRUE(response.contains("result")) << response.dump();
    const auto neighbours = std::find_if(
        response["result"]["tools"].begin(),
        response["result"]["tools"].end(),
        [](const json &tool) { return tool.at("name") == "kg_neighbours"; });
    const auto shortest = std::find_if(
        response["result"]["tools"].begin(),
        response["result"]["tools"].end(),
        [](const json &tool) {
          return tool.at("name") == "kg_shortest_path";
        });
    ASSERT_NE(neighbours, response["result"]["tools"].end());
    ASSERT_NE(shortest, response["result"]["tools"].end());
    EXPECT_EQ(neighbours->at("description"),
              "Retrieve neighbours of a graph node with configurable depth "
              "and edge-type filters");
    EXPECT_EQ(neighbours->at("inputSchema").at("properties").at("max_nodes")
                  .at("maximum"),
              1000);
    EXPECT_EQ(neighbours->at("inputSchema").at("required"),
              json::array({"node_id"}));
    EXPECT_EQ(shortest->at("inputSchema").at("properties").at("max_hops")
                  .at("default"),
              10);
    EXPECT_EQ(shortest->at("inputSchema").at("required"),
              json::array({"from_node", "to_node"}));
}

} // namespace
