/**
 * @file test_mcp_kg_tools.cpp
 * @brief Focused tests for MCP knowledge graph tool dispatch and errors.
 */

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "server/mcp_server.h"
#include <boost/asio/io_context.hpp>
#include <string>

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

    void SetUp() override {
        server.start();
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
};

TEST_F(McpKgToolsTest, RejectsMissingRequiredParameters) {
    EXPECT_EQ(callTool("kg_neighbours", json::object())["error"],
              "missing parameter: node_id");
    EXPECT_EQ(callTool("kg_shortest_path", {{"to_node", "n/2"}})["error"],
              "missing parameter: from_node");
    EXPECT_EQ(callTool("kg_shortest_path", {{"from_node", "n/1"}})["error"],
              "missing parameter: to_node");
    EXPECT_EQ(callTool("kg_node_properties", json::object())["error"],
              "missing parameter: node_id");
}

TEST_F(McpKgToolsTest, MissingDatabaseIsAnErrorRatherThanAnEmptyResult) {
    for (const auto& result : {
             callTool("kg_neighbours", {{"node_id", "n/1"}}),
             callTool("kg_shortest_path", {{"from_node", "n/1"}, {"to_node", "n/2"}}),
             callTool("kg_node_properties", {{"node_id", "n/1"}})}) {
        EXPECT_EQ(result["status"], "error");
        EXPECT_EQ(result["message"], "Database not attached or not open");
    }
}

TEST_F(McpKgToolsTest, SameNodeWithoutDatabaseDoesNotInventAPath) {
    const auto result = callTool("kg_shortest_path", {
        {"from_node", "n/1"}, {"to_node", "n/1"}
    });
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["message"], "Database not attached or not open");
    EXPECT_FALSE(result.contains("found"));
}

} // namespace
