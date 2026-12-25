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

void registerMetadataStatsReadMcpEndpoints(
    server::McpServer &server,
    std::shared_ptr<MetadataStatsReadOperation> operation);

} // namespace themis::metadata
