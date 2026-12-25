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

void registerIndexListReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<IndexListReadOperation> operation);

} // namespace themis::index
