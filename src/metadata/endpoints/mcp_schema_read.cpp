/**
 * @file mcp_schema_read.cpp
 * @brief Metadata-owned MCP adapter for the canonical schema read.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_read_endpoints.h"

#include "metadata/schema_read_operation.h"
#include "server/mcp_server.h"

#include <stdexcept>
#include <utility>

namespace themis::metadata {

void registerSchemaReadMcpEndpoint(
    server::McpServer &server, std::shared_ptr<SchemaReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"metadata",
       "schema.read.full",
       "v1",
       "get_schema",
       "Get database schema information",
       {{"type", "object"}, {"properties", nlohmann::json::object()}},
       "schema:read",
       "*",
       true,
       [&server, operation](const nlohmann::json &arguments) {
         (void)arguments;
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"message", "Trusted MCP identity unavailable"},
               {"database_connected", false},
               {"integration_level", "minimal"},
               {"nodes", nlohmann::json::array()},
               {"edges", nlohmann::json::array()},
               {"properties", nlohmann::json::object()}};
         }

         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "SCHEMA_UNAVAILABLE"},
               {"message", "Schema read provider is unavailable"},
               {"database_connected", false},
               {"integration_level", "minimal"},
               {"nodes", nlohmann::json::array()},
               {"edges", nlohmann::json::array()},
               {"properties", nlohmann::json::object()}};
         }
         const auto outcome = operation->read(
             {{identity->principal, identity->tenant_id,
               identity->credential_revision_handle, identity->trace_context,
               std::nullopt, std::stop_token{}},
              SchemaReadTarget::full_database,
              {},
              "*"});
         if (outcome.succeeded()) {
           auto result = outcome.result->value;
           result["integration_level"] = "full";
           result["database_connected"] = true;
           return result;
         }

         const auto &error = *outcome.error;
         return nlohmann::json{
             {"status", "error"},
             {"error_code", error.code == SchemaReadErrorCode::unavailable
                                ? "SCHEMA_UNAVAILABLE"
                                : "SCHEMA_READ_FAILED"},
             {"message", error.message},
             {"database_connected",
              error.code != SchemaReadErrorCode::unavailable},
             {"integration_level",
              error.code == SchemaReadErrorCode::unavailable ? "minimal"
                                                             : "full"},
             {"nodes", nlohmann::json::array()},
             {"edges", nlohmann::json::array()},
             {"properties", nlohmann::json::object()}};
       }});

  server.registerMcpResourceEndpoint(
      {"metadata", "schema.read.full", "v1", "schema://database",
       "Database schema information", "application/json", "schema:read", "*",
       true, [&server, operation](const std::string &uri) {
         if (uri != "schema://database") {
           return nlohmann::json{{"status", "error"},
                                 {"message", "Schema resource not found"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"message", "Trusted MCP identity unavailable"}};
         }
         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"message", "Schema read provider is unavailable"}};
         }
         const auto outcome = operation->read(
             {{identity->principal, identity->tenant_id,
               identity->credential_revision_handle, identity->trace_context,
               std::nullopt, std::stop_token{}},
              SchemaReadTarget::full_database,
              {},
              "*"});
         if (outcome.succeeded()) {
           return outcome.result->value;
         }
         return nlohmann::json{{"status", "error"},
                               {"message", outcome.error->message}};
       }});
}

} // namespace themis::metadata
