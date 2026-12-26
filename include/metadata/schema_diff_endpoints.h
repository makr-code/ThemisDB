/**
 * @file schema_diff_endpoints.h
 * @brief Metadata-owned MCP schema-version diff endpoint contribution.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis {

namespace server {
class McpServer;
}

namespace metadata {

class SchemaDiffReadOperation;

/**
 * @brief Register the preserved `schema_diff` MCP tool.
 * @param server MCP registry receiving the explicit metadata contribution.
 * @param operation Exact host-owned canonical diff operation. Null registers a
 *        truthful unavailable endpoint and never creates a local provider.
 * @throws std::invalid_argument for an incomplete or duplicate registration.
 * @throws std::logic_error if the MCP server is already running.
 * @note Public discovery preserves required collection and optional string
 *       version_a/version_b. Identity and credential state come only from the
 *       authenticated MCP transport context.
 */
void registerSchemaDiffMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<SchemaDiffReadOperation> operation);

} // namespace metadata
} // namespace themis
