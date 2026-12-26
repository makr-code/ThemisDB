/**
 * @file mcp_query_explain.cpp
 * @brief Query-module-owned MCP adapter for canonical explain plans.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/query_explain_endpoints.h"

#include "query/query_explain_operation.h"
#include "server/mcp_server.h"

#include <optional>
#include <string>
#include <utility>

namespace themis::query {
namespace {

[[nodiscard]] const char *
queryExplainErrorCode(QueryExplainErrorCode code) {
  switch (code) {
  case QueryExplainErrorCode::invalid_request:
  case QueryExplainErrorCode::invalid_query:
    return "MCP_QUERY_EXPLAIN_INVALID";
  case QueryExplainErrorCode::invalid_language:
    return "MCP_QUERY_EXPLAIN_INVALID_LANGUAGE";
  case QueryExplainErrorCode::bind_variables_unsupported:
    return "BIND_VARIABLES_UNSUPPORTED";
  case QueryExplainErrorCode::tenant_mismatch:
    return "MCP_TENANT_MISMATCH";
  case QueryExplainErrorCode::forbidden:
    return "MCP_QUERY_EXPLAIN_ACCESS_DENIED";
  case QueryExplainErrorCode::authorization_stale:
    return "MCP_QUERY_EXPLAIN_AUTHORIZATION_STALE";
  case QueryExplainErrorCode::provider_unavailable:
    return "QUERY_EXPLAIN_PROVIDER_UNAVAILABLE";
  case QueryExplainErrorCode::credential_stale:
    return "MCP_QUERY_EXPLAIN_CREDENTIAL_STALE";
  case QueryExplainErrorCode::cancelled:
    return "QUERY_EXPLAIN_CANCELLED";
  case QueryExplainErrorCode::deadline_exceeded:
    return "QUERY_EXPLAIN_DEADLINE_EXCEEDED";
  case QueryExplainErrorCode::query_input_limit_exceeded:
    return "QUERY_EXPLAIN_INPUT_LIMIT_EXCEEDED";
  case QueryExplainErrorCode::serialized_plan_limit_exceeded:
    return "QUERY_EXPLAIN_PLAN_LIMIT_EXCEEDED";
  case QueryExplainErrorCode::backend_failure:
    return "QUERY_EXPLAIN_FAILED";
  }
  return "QUERY_EXPLAIN_FAILED";
}

[[nodiscard]] nlohmann::json queryExplainFailure(
    const char *code, std::string message,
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
  return {{"status", "error"},
          {"error_code", code},
          {"message", std::move(message)},
          {"query", query},
          {"language", language}};
}

} // namespace

void registerQueryExplainMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<QueryExplainOperation> operation) {
  server.registerMcpToolEndpoint(
      {"query",
       "query.explain",
       "v1",
       "explain_query",
       "Return the query execution plan and cost estimate",
       {{"type", "object"},
        {"properties",
         {{"query",
           {{"type", "string"}, {"description", "Query string"}}},
          {"language",
           {{"type", "string"},
            {"enum", {"aql", "cypher", "sql"}},
            {"default", "aql"},
            {"description", "Query language"}}}}},
        {"required", {"query"}}},
       "data:read",
       "tenant-collection:query.collections",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!operation) {
           return queryExplainFailure(
               "QUERY_EXPLAIN_PROVIDER_UNAVAILABLE",
               "Query explain provider is unavailable", arguments);
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return queryExplainFailure(
               "AUTHENTICATION_REQUIRED",
               "Verified MCP identity is required", arguments);
         }
         const auto outcome = operation->execute(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context, std::nullopt, std::stop_token{}},
             arguments);
         if (!outcome.succeeded()) {
           return queryExplainFailure(
               queryExplainErrorCode(outcome.error->code),
               outcome.error->message, arguments);
         }

         const auto &result = *outcome.result;
         nlohmann::json response{
             {"status", "success"},
             {"message", "Query plan generated successfully"},
             {"query", result.query},
             {"language", result.language},
             {"plan", result.plan}};
         if (result.transpiled_aql) {
           response["transpiled_aql"] = *result.transpiled_aql;
         }
         return response;
       }});
}

} // namespace themis::query
