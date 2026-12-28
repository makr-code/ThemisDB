/**
 * @file mcp_graph_traversal_endpoint.h
 * @brief Explicit graph-owned MCP traversal endpoint contributions.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::graph {

class GraphTraversalOperation;

/**
 * @brief Register canonical `kg_neighbours` and `kg_shortest_path` endpoints.
 * @param server Borrowed MCP registry.
 * @param operation Exact graph-owned operation; null registers explicit
 *        unavailable endpoints.
 * @note Principal, tenant and credential revision come only from trusted MCP
 *       invocation state. The external schemas and successful JSON envelopes
 *       remain compatible.
 */
void registerMcpGraphTraversalEndpoints(
    themis::server::McpServer &server,
    std::shared_ptr<GraphTraversalOperation> operation);

} // namespace themis::graph
