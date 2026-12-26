/**
 * @file mcp_schema_validation.cpp
 * @brief Metadata-owned MCP adapter for active-schema document validation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_validation_endpoints.h"

#include "metadata/schema_validation_operation.h"
#include "server/mcp_server.h"

#include <string>
#include <utility>

namespace themis::metadata {
namespace {

[[nodiscard]] const char *
validationErrorCode(SchemaValidationErrorCode code) {
  switch (code) {
  case SchemaValidationErrorCode::invalid_request:
    return "SCHEMA_VALIDATION_INVALID_INPUT";
  case SchemaValidationErrorCode::forbidden:
    return "SCHEMA_ACCESS_DENIED";
  case SchemaValidationErrorCode::unavailable:
    return "SCHEMA_UNAVAILABLE";
  case SchemaValidationErrorCode::not_found:
    return "SCHEMA_NOT_FOUND";
  case SchemaValidationErrorCode::unsupported_type:
    return "SCHEMA_UNSUPPORTED_TYPE";
  case SchemaValidationErrorCode::deadline_exceeded:
  case SchemaValidationErrorCode::cancelled:
  case SchemaValidationErrorCode::backend_failure:
    return "SCHEMA_VALIDATION_FAILED";
  }
  return "SCHEMA_VALIDATION_FAILED";
}

} // namespace

void registerSchemaValidationMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<SchemaValidationOperation> operation) {
  server.registerMcpToolEndpoint(
      {"metadata",
       "schema.validate.document",
       "v1",
       "schema_validate",
       "Validate a document against the collection schema",
       {{"type", "object"},
        {"properties",
         {{"collection",
           {{"type", "string"}, {"description", "Collection name"}}},
          {"document",
           {{"type", "object"},
            {"description", "Document to validate"}}}}},
        {"required", {"collection", "document"}}},
       "schema:read",
       "tenant-collection:argument.collection",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!arguments.is_object() ||
             !arguments.contains("collection") ||
             !arguments["collection"].is_string() ||
             arguments["collection"].get_ref<const std::string &>().empty()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "SCHEMA_VALIDATION_INVALID_INPUT"},
               {"message", "An exact collection is required"}};
         }
         if (!arguments.contains("document") ||
             !arguments["document"].is_object()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "SCHEMA_VALIDATION_INVALID_INPUT"},
               {"message", "document must be a JSON object"}};
         }
         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "SCHEMA_UNAVAILABLE"},
               {"message", "Schema validation provider is unavailable"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"}};
         }

         const auto outcome = operation->validate(
             {{identity->principal, identity->tenant_id,
               identity->credential_revision_handle, identity->trace_context,
               std::nullopt, std::stop_token{}},
              arguments["collection"].get<std::string>(),
              arguments["document"]});
         if (outcome.succeeded()) {
           auto errors = nlohmann::json::array();
           for (const auto &error : outcome.result->errors) {
             errors.push_back(
                 {{"field", error.field}, {"message", error.message}});
           }
           return nlohmann::json{
               {"valid", outcome.result->valid},
               {"errors", std::move(errors)},
               {"validation_scope", outcome.result->validation_scope}};
         }
         return nlohmann::json{
             {"status", "error"},
             {"error_code", validationErrorCode(outcome.error->code)},
             {"message", outcome.error->message}};
       }});
}

} // namespace themis::metadata
