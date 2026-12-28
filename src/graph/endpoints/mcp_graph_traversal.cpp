/**
 * @file mcp_graph_traversal.cpp
 * @brief Graph-owned MCP adapters for bounded neighbor and path traversal.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "graph/mcp_graph_traversal_endpoint.h"

#include "graph/graph_traversal_operation.h"
#include "server/mcp_server.h"

#include <limits>
#include <utility>

namespace themis::graph {
namespace {

const nlohmann::json kNeighboursSchema = {
    {"type", "object"},
    {"properties",
     {{"node_id",
       {{"type", "string"}, {"description", "Source node ID"}}},
      {"depth",
       {{"type", "integer"},
        {"description", "BFS depth (1–5)"},
        {"default", 1},
        {"minimum", 1},
        {"maximum", 5}}},
      {"edge_types",
       {{"type", "array"},
        {"items", {{"type", "string"}}},
        {"description", "Edge type filter (empty = all)"}}},
      {"max_nodes",
       {{"type", "integer"},
        {"description", "Max nodes returned (1–1000)"},
        {"default", 100},
        {"minimum", 1},
        {"maximum", 1000}}},
      {"collection",
       {{"type", "string"},
        {"description", "Graph/collection name (optional)"}}}}},
    {"required", {"node_id"}}};

const nlohmann::json kShortestPathSchema = {
    {"type", "object"},
    {"properties",
     {{"from_node",
       {{"type", "string"}, {"description", "Start node ID"}}},
      {"to_node",
       {{"type", "string"}, {"description", "End node ID"}}},
      {"collection",
       {{"type", "string"},
        {"description", "Graph/collection name (optional)"}}},
      {"max_hops",
       {{"type", "integer"},
        {"description", "Maximum hop count"},
        {"default", 10}}}}},
    {"required", {"from_node", "to_node"}}};

[[nodiscard]] const char *
graphErrorCode(GraphTraversalErrorCode code) {
  switch (code) {
  case GraphTraversalErrorCode::invalid_request:
    return "INVALID_GRAPH_IDENTIFIER";
  case GraphTraversalErrorCode::tenant_mismatch:
    return "MCP_TENANT_MISMATCH";
  case GraphTraversalErrorCode::forbidden:
    return "ACCESS_DENIED";
  case GraphTraversalErrorCode::authorization_stale:
    return "AUTHORIZATION_STALE";
  case GraphTraversalErrorCode::provider_unavailable:
    return "GRAPH_PROVIDER_UNAVAILABLE";
  case GraphTraversalErrorCode::missing_start:
    return "GRAPH_NODE_NOT_FOUND";
  case GraphTraversalErrorCode::missing_target:
    return "GRAPH_TARGET_NOT_FOUND";
  case GraphTraversalErrorCode::limit_exceeded:
    return "GRAPH_LIMIT_EXCEEDED";
  case GraphTraversalErrorCode::cancelled:
    return "GRAPH_CANCELLED";
  case GraphTraversalErrorCode::deadline_exceeded:
    return "GRAPH_DEADLINE_EXCEEDED";
  case GraphTraversalErrorCode::malformed_graph:
    return "MALFORMED_GRAPH";
  case GraphTraversalErrorCode::backend_failure:
    return "GRAPH_BACKEND_ERROR";
  }
  return "GRAPH_BACKEND_ERROR";
}

[[nodiscard]] nlohmann::json
graphFailure(const GraphTraversalOutcome &outcome) {
  return {
      {"status", "error"},
      {"error_code", graphErrorCode(outcome.error->code)},
      {"message", outcome.error->message}};
}

[[nodiscard]] bool integerArgument(const nlohmann::json &arguments,
                                   std::string_view name,
                                   std::int64_t &value) {
  if (!arguments.contains(std::string(name))) {
    return false;
  }
  const auto &field = arguments.at(std::string(name));
  if (!field.is_number_integer()) {
    return false;
  }
  if (field.is_number_unsigned() &&
      field.get<std::uint64_t>() >
          static_cast<std::uint64_t>(
              std::numeric_limits<std::int64_t>::max())) {
    return false;
  }
  value = field.get<std::int64_t>();
  return true;
}

[[nodiscard]] bool validMcpGraphIdentifier(std::string_view value,
                                           std::size_t maximum = 1024) {
  if (value.empty() || value.size() > maximum ||
      value.find(':') != std::string_view::npos) {
    return false;
  }
  for (std::size_t index = 0; index < value.size(); ++index) {
    const auto ch = static_cast<unsigned char>(value[index]);
    if (ch < 0x20 || ch == 0x7f) {
      return false;
    }
    if (ch == 0xc2 && index + 1 < value.size()) {
      const auto next = static_cast<unsigned char>(value[index + 1]);
      if (next >= 0x80 && next <= 0x9f) {
        return false;
      }
    }
  }
  return true;
}

[[nodiscard]] std::optional<std::string>
optionalCollection(const nlohmann::json &arguments) {
  if (!arguments.contains("collection")) {
    return std::string{"default"};
  }
  if (!arguments["collection"].is_string()) {
    return std::nullopt;
  }
  auto collection = arguments["collection"].get<std::string>();
  return collection.empty() ? std::string{"default"} : std::move(collection);
}

[[nodiscard]] nlohmann::json
nodesJson(const GraphTraversalResult &result) {
  auto nodes = nlohmann::json::array();
  for (const auto &node : result.nodes) {
    nodes.push_back(
        {{"id", node.id}, {"properties", node.properties}});
  }
  return nodes;
}

[[nodiscard]] nlohmann::json
edgesJson(const GraphTraversalResult &result, bool neighbours) {
  auto edges = nlohmann::json::array();
  for (const auto &edge : result.edges) {
    nlohmann::json record{
        {"from", edge.from}, {"to", edge.to}, {"type", edge.type}};
    if (neighbours) {
      record["weight"] = edge.weight;
    }
    edges.push_back(std::move(record));
  }
  return edges;
}

} // namespace

/**
 * @copydoc themis::graph::registerMcpGraphTraversalEndpoints
 */
void registerMcpGraphTraversalEndpoints(
    server::McpServer &server,
    std::shared_ptr<GraphTraversalOperation> operation) {
  server.registerMcpToolEndpoint(
      {"graph",
       "graph.neighbours.read",
       "v1",
       "kg_neighbours",
       "Retrieve neighbours of a graph node with configurable depth and "
       "edge-type filters",
       kNeighboursSchema,
       "data:read",
       "tenant-collection:argument.collection-or-default",
       true,
       [&server, operation](const nlohmann::json &arguments) {
         if (!arguments.is_object() ||
             !arguments.contains("node_id") ||
             !arguments["node_id"].is_string()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "node_id must be a string"}};
         }
         const auto collection = optionalCollection(arguments);
         if (!collection || !validMcpGraphIdentifier(*collection) ||
             !validMcpGraphIdentifier(
                 arguments["node_id"].get_ref<const std::string &>())) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "collection must be a string"}};
         }
         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "GRAPH_PROVIDER_UNAVAILABLE"},
               {"message", "Graph traversal provider is unavailable"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"}};
         }

         std::int64_t depth = 1;
         if (arguments.contains("depth") &&
             !integerArgument(arguments, "depth", depth)) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "depth must be an integer"}};
         }
         std::int64_t max_nodes = 100;
         if (arguments.contains("max_nodes") &&
             !integerArgument(arguments, "max_nodes", max_nodes)) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "max_nodes must be an integer"}};
         }
         std::vector<std::string> edge_types;
         if (arguments.contains("edge_types")) {
           if (!arguments["edge_types"].is_array()) {
             return nlohmann::json{
                 {"status", "error"},
                 {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                 {"message", "edge_types must be an array"}};
           }
           for (const auto &value : arguments["edge_types"]) {
             if (!value.is_string()) {
               return nlohmann::json{
                   {"status", "error"},
                   {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                   {"message", "edge_types must contain strings"}};
             }
             edge_types.push_back(value.get<std::string>());
           }
         }
         if (edge_types.size() > 1 ||
             (!edge_types.empty() &&
              !validMcpGraphIdentifier(edge_types.front(), 128))) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "edge_types must contain at most one valid type"}};
         }
         if (depth < 1 || depth > 5 || max_nodes < 1 || max_nodes > 1000) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "Graph traversal limits are out of range"}};
         }

         const auto outcome = operation->neighbours(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context, std::nullopt, std::stop_token{}},
             {arguments["node_id"].get<std::string>(), *collection,
              static_cast<int>(depth), std::move(edge_types),
              static_cast<std::size_t>(max_nodes)});
         if (!outcome.succeeded()) {
           return graphFailure(outcome);
         }
         const auto &result = *outcome.result;
         return nlohmann::json{
             {"node_id", arguments["node_id"].get<std::string>()},
             {"depth_reached", result.depth_reached},
             {"nodes", nodesJson(result)},
             {"edges", edgesJson(result, true)},
             {"truncated", false}};
       }});

  server.registerMcpToolEndpoint(
      {"graph",
       "graph.shortest_path.read",
       "v1",
       "kg_shortest_path",
       "Find the shortest path between two graph nodes",
       kShortestPathSchema,
       "data:read",
       "tenant-collection:argument.collection-or-default",
       true,
       [&server, operation](const nlohmann::json &arguments) {
         if (!arguments.is_object() ||
             !arguments.contains("from_node") ||
             !arguments["from_node"].is_string() ||
             !arguments.contains("to_node") ||
             !arguments["to_node"].is_string()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "from_node and to_node must be strings"}};
         }
         const auto collection = optionalCollection(arguments);
         if (!collection || !validMcpGraphIdentifier(*collection) ||
             !validMcpGraphIdentifier(
                 arguments["from_node"].get_ref<const std::string &>()) ||
             !validMcpGraphIdentifier(
                 arguments["to_node"].get_ref<const std::string &>())) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "collection must be a string"}};
         }
         std::int64_t max_hops = 10;
         if (arguments.contains("max_hops") &&
             !integerArgument(arguments, "max_hops", max_hops)) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "max_hops must be an integer"}};
         }
         if (max_hops < 0 || max_hops > 10) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "max_hops is out of range"}};
         }
         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "GRAPH_PROVIDER_UNAVAILABLE"},
               {"message", "Graph traversal provider is unavailable"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"}};
         }
         const auto outcome = operation->shortestPath(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context, std::nullopt, std::stop_token{}},
             {arguments["from_node"].get<std::string>(),
              arguments["to_node"].get<std::string>(), *collection,
              static_cast<int>(max_hops)});
         if (!outcome.succeeded()) {
           return graphFailure(outcome);
         }
         const auto &result = *outcome.result;
         return nlohmann::json{
             {"path", nodesJson(result)},
             {"edges", edgesJson(result, false)},
             {"hop_count", result.hop_count},
             {"found", result.found}};
       }});
}

} // namespace themis::graph
