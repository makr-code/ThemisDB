/**
 * @file mcp_metadata_stats_read.cpp
 * @brief Metadata-owned MCP adapters for database statistics.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/metadata_stats_read_endpoints.h"

#include "metadata/metadata_stats_read_operation.h"
#include "server/mcp_server.h"

namespace themis::metadata {

void registerMetadataStatsReadMcpEndpoints(
    server::McpServer &server,
    std::shared_ptr<MetadataStatsReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"metadata",
       "statistics.read.database",
       "v1",
       "get_stats",
       "Get database statistics",
       {{"type", "object"}, {"properties", nlohmann::json::object()}},
       "statistics:read",
       "*",
       true,
       [&server, operation](const nlohmann::json &) {
         const auto identity = server.currentMcpTrustedContext();
         if (!identity || !operation) {
           return nlohmann::json{
               {"status", "error"},
               {"message", "Database statistics provider is unavailable"},
               {"database_connected", false},
               {"node_count", 0},
               {"edge_count", 0},
               {"storage_size_bytes", 0}};
         }
         const auto outcome = operation->read(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle, identity->trace_context,
              std::nullopt, std::stop_token{}});
         if (outcome.succeeded()) {
           const auto &value = outcome.result->value;
           return nlohmann::json{{"status", "success"},
                                 {"database_connected", true},
                                 {"integration_level", "full"},
                                 {"version", value["version"]},
                                 {"table_count", value["table_count"]},
                                 {"total_rows", value["total_rows"]},
                                 {"capabilities", value["capabilities"]}};
         }
         const bool unavailable =
             outcome.error->code == MetadataStatsReadErrorCode::unavailable;
         auto response = nlohmann::json{
             {"status", "error"},
             {"database_connected", !unavailable},
             {"integration_level", unavailable ? "minimal" : "full"}};
         response["message"] = unavailable
                                   ? outcome.error->message
                                   : std::string("Failed to retrieve stats: ") +
                                         outcome.error->message;
         if (unavailable) {
           response["node_count"] = 0;
           response["edge_count"] = 0;
           response["storage_size_bytes"] = 0;
         }
         return response;
       }});

  server.registerMcpResourceEndpoint(
      {"metadata", "statistics.read.database", "v1", "stats://database",
       "Database statistics", "application/json", "statistics:read", "*", true,
       [&server, operation](const std::string &) {
         const auto identity = server.currentMcpTrustedContext();
         if (!identity || !operation) {
           return nlohmann::json{
               {"status", "disconnected"},
               {"database_open", false},
               {"message", "Database not attached or not open"}};
         }
         const auto outcome = operation->read(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle, identity->trace_context,
              std::nullopt, std::stop_token{}});
         if (outcome.succeeded()) {
           const auto &value = outcome.result->value;
           return nlohmann::json{{"status", "connected"},
                                 {"database_open", true},
                                 {"version", value["version"]},
                                 {"table_count", value["table_count"]},
                                 {"total_rows", value["total_rows"]},
                                 {"capabilities", value["capabilities"]},
                                 {"last_refresh", value["last_refresh"]}};
         }
         if (outcome.error->code == MetadataStatsReadErrorCode::unavailable) {
           return nlohmann::json{
               {"status", "disconnected"},
               {"database_open", false},
               {"message", "Database not attached or not open"}};
         }
         return nlohmann::json{
             {"status", "connected"},
             {"database_open", true},
             {"message", "Error retrieving stats: " + outcome.error->message}};
       }});
}

} // namespace themis::metadata
