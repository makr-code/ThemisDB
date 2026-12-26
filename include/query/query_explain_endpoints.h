/**
 * @file query_explain_endpoints.h
 * @brief Query-module-owned MCP explain endpoint contribution.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::query {

class QueryExplainOperation;

/**
 * @brief Register the canonical MCP `explain_query` contribution.
 * @param server Borrowed MCP registry; registration must occur before start.
 * @param operation Shared canonical operation; null yields explicit unavailable.
 * @throws std::invalid_argument or std::logic_error for duplicate/late
 *         registration.
 * @note The endpoint obtains identity only from the authenticated MCP trusted
 *       context and preserves the public `query`/optional `language` schema.
 */
void registerQueryExplainMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<QueryExplainOperation> operation);

} // namespace themis::query
