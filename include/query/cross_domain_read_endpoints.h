/**
 * @file cross_domain_read_endpoints.h
 * @brief MCP endpoint for the canonical cross-domain read operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::query {
class CrossDomainReadOperation;

/// @brief Register the production MCP host surface for cross-domain reads.
void registerCrossDomainReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<CrossDomainReadOperation> operation);

} // namespace themis::query
