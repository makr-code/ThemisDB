/**
 * @file mcp_entity_read_endpoint.h
 * @brief Explicit entity-module MCP read endpoint contribution.
 */
#pragma once

#include <memory>

namespace themis::server {

class McpServer;
class TenantEntityOperationService;

/**
 * @brief Register the canonical tenant-bound MCP `get_entity` tool.
 * @param server Borrowed MCP registry; registration must complete before start.
 * @param operations Shared host-owned entity operation service. A null provider
 *        registers an explicitly unavailable endpoint.
 * @throws std::invalid_argument for an incomplete or duplicate registration.
 * @throws std::logic_error when the MCP server has already started.
 * @note Principal, tenant and credential revision are copied exclusively from
 *       the authenticated MCP transport context. Tool arguments select only the
 *       exact collection and unqualified key. The endpoint neither constructs a
 *       provider nor falls back to a raw or global storage path.
 */
void registerMcpEntityReadEndpoint(
    McpServer &server,
    std::shared_ptr<TenantEntityOperationService> operations);

} // namespace themis::server
