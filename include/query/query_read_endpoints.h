/**
 * @file query_read_endpoints.h
 * @brief Query-module-owned MCP read-query endpoint contribution.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::query {

class QueryReadOperation;

/**
 * @brief Register the canonical MCP `query` contribution.
 * @param server Borrowed MCP registry; registration must occur before start.
 * @param operation Shared canonical operation; null yields explicit unavailable.
 * @throws std::invalid_argument or std::logic_error for duplicate/late
 *         registration.
 * @note The endpoint obtains principal, tenant and credential revision only
 *       from `McpServer::currentMcpTrustedContext()`.
 */
void registerQueryReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<QueryReadOperation> operation);

} // namespace themis::query
