/**
 * @file index_list_read_endpoints.h
 * @brief Index-module-owned MCP index-list endpoint contribution.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::index {

class IndexListReadOperation;
class VectorIndexInventoryOperation;
class VectorIndexListReadOperation;

/**
 * @brief Register the explicit MCP list_indexes contribution.
 * @param server Borrowed MCP registry; registration must occur before start.
 * @param operation Shared canonical operation; null produces explicit
 * unavailable.
 * @throws std::invalid_argument or std::logic_error for duplicate/late
 *         registration.
 * @note No provider is discovered or constructed by the endpoint; network
 *       identity and credential-currentness remain transport-owned.
 */
void registerIndexListReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<IndexListReadOperation> operation);

/**
 * @brief Register the explicit MCP `vector_index_list` contribution.
 * @param server Borrowed MCP registry; registration must occur before start.
 * @param operation Shared canonical operation; null produces a typed
 *        provider-unavailable result.
 * @throws std::invalid_argument or std::logic_error for duplicate/late
 *         registration.
 * @note The endpoint performs no provider discovery and obtains identity only
 *       from the authenticated MCP transport.
 */
void registerVectorIndexListMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<VectorIndexListReadOperation> operation);

/**
 * @brief Register the administrative MCP `vector_index_inventory` tool.
 * @param server Borrowed MCP registry; registration must occur before start.
 * @param operation Shared canonical global operation from the host-owned registry.
 * @throws std::invalid_argument or std::logic_error for invalid registration.
 * @note The operation performs the `vector:index:inventory` credential fence;
 *       MCP network administrative admission remains transport-owned.
 */
void registerVectorIndexInventoryMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<VectorIndexInventoryOperation> operation);

} // namespace themis::index
