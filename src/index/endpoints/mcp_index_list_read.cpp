/**
 * @file mcp_index_list_read.cpp
 * @brief Index-module-owned MCP index-list adapter.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/index_list_read_endpoints.h"

#include "index/index_list_read_operation.h"
#include "server/mcp_server.h"

namespace themis::index {

void registerIndexListReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<IndexListReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"index", "index.read.list", "v1", "list_indexes",
       "List all database indexes",
       {{"type", "object"}, {"properties", nlohmann::json::object()}},
       "schema:read", "*", true,
       [&server, operation](const nlohmann::json &) {
         if (!operation) {
           return nlohmann::json{{"status", "error"},
                                 {"message", "Index manager not initialized"},
                                 {"indexes", nlohmann::json::array()}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"message", "Trusted MCP identity unavailable"},
               {"indexes", nlohmann::json::array()}};
         }
         const auto outcome = operation->read(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle, identity->trace_context,
              std::nullopt, std::stop_token{}});
         if (outcome.succeeded()) {
           return nlohmann::json{{"status", "success"},
                                 {"indexes", outcome.result->indexes},
                                 {"total_count",
                                  outcome.result->indexes.size()}};
         }
         return nlohmann::json{
             {"status", "error"},
             {"message",
              outcome.error->code == IndexListReadErrorCode::backend_failure
                  ? "Failed to list indexes: " + outcome.error->message
                  : outcome.error->message},
             {"indexes", nlohmann::json::array()}};
       }});
}

} // namespace themis::index
