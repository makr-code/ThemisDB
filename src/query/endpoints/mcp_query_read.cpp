/**
 * @file mcp_query_read.cpp
 * @brief Query-module-owned MCP adapter for bounded read queries.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/query_read_endpoints.h"

#include "query/query_read_operation.h"
#include "server/mcp_server.h"

#include <utility>

namespace themis::query {
namespace {

[[nodiscard]] const char *queryReadErrorCode(QueryReadErrorCode code) {
  switch (code) {
  case QueryReadErrorCode::invalid_request:
    return "MCP_QUERY_INVALID";
  case QueryReadErrorCode::invalid_language:
    return "MCP_QUERY_INVALID_LANGUAGE";
  case QueryReadErrorCode::invalid_query:
    return "MCP_QUERY_INVALID";
  case QueryReadErrorCode::bind_variables_unsupported:
    return "BIND_VARIABLES_UNSUPPORTED";
  case QueryReadErrorCode::tenant_mismatch:
    return "MCP_TENANT_MISMATCH";
  case QueryReadErrorCode::forbidden:
    return "MCP_QUERY_ACCESS_DENIED";
  case QueryReadErrorCode::provider_unavailable:
    return "QUERY_PROVIDER_UNAVAILABLE";
  case QueryReadErrorCode::read_only_violation:
    return "AQL_READ_ONLY_VIOLATION";
  case QueryReadErrorCode::cancelled:
    return "QUERY_CANCELLED";
  case QueryReadErrorCode::deadline_exceeded:
    return "QUERY_DEADLINE_EXCEEDED";
  case QueryReadErrorCode::row_limit_exceeded:
    return "QUERY_ROW_LIMIT_EXCEEDED";
  case QueryReadErrorCode::serialized_result_limit_exceeded:
    return "QUERY_RESULT_LIMIT_EXCEEDED";
  case QueryReadErrorCode::bounded_execution_unsupported:
    return "QUERY_BOUNDED_EXECUTION_UNSUPPORTED";
  case QueryReadErrorCode::backend_failure:
    return "QUERY_EXECUTION_FAILED";
  }
  return "QUERY_EXECUTION_FAILED";
}

[[nodiscard]] nlohmann::json
queryReadFailure(const QueryReadOutcome &outcome,
                 const nlohmann::json &arguments) {
  const auto query =
      arguments.is_object() && arguments.contains("query") &&
              arguments["query"].is_string()
          ? arguments["query"].get<std::string>()
          : std::string{};
  const auto language =
      arguments.is_object() && arguments.contains("language") &&
              arguments["language"].is_string()
          ? arguments["language"].get<std::string>()
          : std::string{"aql"};
  return {
      {"status", "error"},
      {"error_code", queryReadErrorCode(outcome.error->code)},
      {"message", outcome.error->message},
      {"query", query},
      {"language", language}};
}

} // namespace

void registerQueryReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<QueryReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"query",
       "query.read.execute",
       "v1",
       "query",
       "Execute AQL, Cypher, or SQL query on ThemisDB",
       {{"type", "object"},
        {"properties",
         {{"query",
           {{"type", "string"}, {"description", "Query string"}}},
          {"language",
           {{"type", "string"},
            {"enum", {"aql", "cypher", "sql", "auto"}},
            {"default", "aql"},
            {"description",
             "Query language (aql=full support, others pending)"}}}}},
        {"required", {"query"}}},
       "data:read",
       "tenant-collection:query.collections",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!operation) {
           const auto query =
               arguments.is_object() && arguments.contains("query") &&
                       arguments["query"].is_string()
                   ? arguments["query"].get<std::string>()
                   : std::string{};
           const auto language =
               arguments.is_object() && arguments.contains("language") &&
                       arguments["language"].is_string()
                   ? arguments["language"].get<std::string>()
                   : std::string{"aql"};
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "QUERY_PROVIDER_UNAVAILABLE"},
               {"message", "Query provider not attached"},
               {"query", query},
               {"language", language}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           const auto query =
               arguments.is_object() && arguments.contains("query") &&
                       arguments["query"].is_string()
                   ? arguments["query"].get<std::string>()
                   : std::string{};
           const auto language =
               arguments.is_object() && arguments.contains("language") &&
                       arguments["language"].is_string()
                   ? arguments["language"].get<std::string>()
                   : std::string{"aql"};
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"},
               {"query", query},
               {"language", language}};
         }
         const auto outcome = operation->execute(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context, std::nullopt, std::stop_token{}},
             arguments);
         if (!outcome.succeeded()) {
           return queryReadFailure(outcome, arguments);
         }

         const auto &result = *outcome.result;
         if (result.transpiled_aql) {
           const auto display_language =
               result.language == "sql" ? "SQL" : "Cypher";
           return nlohmann::json{
               {"status", "success"},
               {"message",
                std::string(display_language) +
                    " query executed successfully (via AQL transpilation)"},
               {"query", result.query},
               {"transpiled_aql", *result.transpiled_aql},
               {"language", result.language},
               {"results", result.results}};
         }
         return nlohmann::json{
             {"status", "success"},
             {"message", "AQL query executed successfully"},
             {"query", result.query},
             {"language", result.language},
             {"results", result.results}};
       }});
}

} // namespace themis::query
