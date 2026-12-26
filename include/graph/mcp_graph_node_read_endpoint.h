/**
 * @file mcp_graph_node_read_endpoint.h
 * @brief Explicit graph-owned MCP node-property endpoint contribution.
 */
#pragma once

#include <memory>

namespace themis::server {

class McpServer;
class TenantEntityOperationService;

} // namespace themis::server

namespace themis::graph {

/**
 * @brief Register the canonical tenant-bound MCP `kg_node_properties` tool.
 * @param server Borrowed MCP registry; registration completes before start.
 * @param operations Shared host-owned entity operation service. A null provider
 *        registers an explicitly unavailable endpoint.
 * @throws std::invalid_argument for an incomplete or duplicate registration.
 * @throws std::logic_error when the MCP server has already started.
 * @note Principal, tenant and credential revision are copied exclusively from
 *       `McpServer::currentMcpTrustedContext()`. Tool arguments select only an
 *       exact collection and unqualified node key. The endpoint has no raw,
 *       graph-index, query or global-key fallback.
 */
void registerMcpGraphNodeReadEndpoint(
    themis::server::McpServer &server,
    std::shared_ptr<themis::server::TenantEntityOperationService> operations);

} // namespace themis::graph
