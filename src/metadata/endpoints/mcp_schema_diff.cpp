/**
 * @file mcp_schema_diff.cpp
 * @brief Metadata-owned MCP adapter for persisted schema-version diffs.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_diff_endpoints.h"

#include "metadata/schema_diff_read_operation.h"
#include "server/mcp_server.h"

#include <optional>
#include <string>
#include <utility>

namespace themis::metadata {
namespace {

[[nodiscard]] const char *schemaDiffErrorCode(SchemaDiffReadErrorCode code) {
  switch (code) {
  case SchemaDiffReadErrorCode::invalid_input:
    return "SCHEMA_DIFF_INVALID_INPUT";
  case SchemaDiffReadErrorCode::forbidden:
    return "SCHEMA_ACCESS_DENIED";
  case SchemaDiffReadErrorCode::unavailable:
    return "SCHEMA_DIFF_UNAVAILABLE";
  case SchemaDiffReadErrorCode::no_history:
    return "SCHEMA_VERSION_HISTORY_NOT_FOUND";
  case SchemaDiffReadErrorCode::version_not_found:
    return "SCHEMA_VERSION_NOT_FOUND";
  case SchemaDiffReadErrorCode::stale_credential:
    return "SCHEMA_DIFF_CREDENTIAL_STALE";
  case SchemaDiffReadErrorCode::cancelled:
    return "SCHEMA_DIFF_CANCELLED";
  case SchemaDiffReadErrorCode::deadline_exceeded:
    return "SCHEMA_DIFF_DEADLINE_EXCEEDED";
  case SchemaDiffReadErrorCode::backend_failure:
    return "SCHEMA_DIFF_FAILED";
  }
  return "SCHEMA_DIFF_FAILED";
}

[[nodiscard]] nlohmann::json
schemaDiffError(const char *code, std::string message) {
  return {{"status", "error"},
          {"error_code", code},
          {"message", std::move(message)}};
}

} // namespace

void registerSchemaDiffMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<SchemaDiffReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"metadata",
       "schema.read.diff",
       "v1",
       "schema_diff",
       "Compare schema versions for a collection and return added/removed/changed fields",
       {{"type", "object"},
        {"properties",
         {{"collection",
           {{"type", "string"}, {"description", "Collection name"}}},
          {"version_a",
           {{"type", "string"},
            {"description", "Base version (default: current)"}}},
          {"version_b",
           {{"type", "string"},
            {"description", "Target version (default: current)"}}}}},
        {"required", {"collection"}}},
       "schema:read",
       "tenant-collection:argument.collection",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!arguments.is_object() ||
             !arguments.contains("collection") ||
             !arguments["collection"].is_string() ||
             arguments["collection"].get_ref<const std::string &>().empty()) {
           return schemaDiffError(
               "SCHEMA_DIFF_INVALID_INPUT",
               "An exact non-empty collection is required");
         }
         std::optional<std::string> version_a;
         if (arguments.contains("version_a")) {
           if (!arguments["version_a"].is_string()) {
             return schemaDiffError(
                 "SCHEMA_DIFF_INVALID_INPUT",
                 "version_a must be a string");
           }
           version_a = arguments["version_a"].get<std::string>();
         }
         std::optional<std::string> version_b;
         if (arguments.contains("version_b")) {
           if (!arguments["version_b"].is_string()) {
             return schemaDiffError(
                 "SCHEMA_DIFF_INVALID_INPUT",
                 "version_b must be a string");
           }
           version_b = arguments["version_b"].get<std::string>();
         }
         if (!operation) {
           return schemaDiffError(
               "SCHEMA_DIFF_UNAVAILABLE",
               "Schema diff provider is unavailable");
         }

         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"}};
         }

         const auto outcome = operation->read(
             {{identity->principal,
               identity->tenant_id,
               identity->credential_revision_handle,
               identity->trace_context,
               std::nullopt,
               std::stop_token{}},
              arguments["collection"].get<std::string>(),
              std::move(version_a),
              std::move(version_b)});
         if (outcome.succeeded()) {
           return outcome.result->value;
         }
         return schemaDiffError(
             schemaDiffErrorCode(outcome.error->code),
             outcome.error->message);
       }});
}

} // namespace themis::metadata
