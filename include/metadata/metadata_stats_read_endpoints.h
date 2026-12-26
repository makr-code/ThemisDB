/**
 * @file metadata_stats_read_endpoints.h
 * @brief Metadata-owned MCP statistics endpoint contributions.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis::server {
class McpServer;
}

namespace themis::metadata {

class MetadataStatsReadOperation;

/**
 * @brief Register MCP statistics tool and resource contributions.
 * @param server Borrowed MCP registry in pre-start composition phase.
 * @param operation Shared canonical operation; null registers explicit
 *        unavailable behavior without provider fallback.
 * @throws std::invalid_argument or std::logic_error for invalid/duplicate or
 *         late registration.
 * @note The module supplies no authentication provider and never
 * auto-publishes. MCP transports remain responsible for trusted identity and
 * revocation.
 */
void registerMetadataStatsReadMcpEndpoints(
    server::McpServer &server,
    std::shared_ptr<MetadataStatsReadOperation> operation);

} // namespace themis::metadata
