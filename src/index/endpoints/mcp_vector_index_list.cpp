/**
 * @file mcp_vector_index_list.cpp
 * @brief Index-module-owned MCP vector-index list endpoint.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/index_list_read_endpoints.h"

#include "index/vector_index_list_read_operation.h"
#include "server/mcp_server.h"

#include <utility>

namespace themis::index {
namespace {

[[nodiscard]] const char *
vectorIndexListErrorCode(VectorIndexListReadErrorCode code) {
  switch (code) {
  case VectorIndexListReadErrorCode::invalid_request:
    return "MCP_VECTOR_INDEX_LIST_INVALID";
  case VectorIndexListReadErrorCode::tenant_mismatch:
    return "MCP_TENANT_MISMATCH";
  case VectorIndexListReadErrorCode::forbidden:
    return "MCP_VECTOR_INDEX_ACCESS_DENIED";
  case VectorIndexListReadErrorCode::authorization_stale:
    return "MCP_VECTOR_INDEX_AUTHORIZATION_STALE";
  case VectorIndexListReadErrorCode::credential_stale:
    return "MCP_CREDENTIAL_STALE";
  case VectorIndexListReadErrorCode::provider_unavailable:
    return "VECTOR_INDEX_PROVIDER_UNAVAILABLE";
  case VectorIndexListReadErrorCode::uninitialized:
    return "VECTOR_INDEX_UNINITIALIZED";
  case VectorIndexListReadErrorCode::unscoped:
    return "VECTOR_INDEX_UNSCOPED";
  case VectorIndexListReadErrorCode::inconsistent:
    return "VECTOR_INDEX_INCONSISTENT";
  case VectorIndexListReadErrorCode::cancelled:
    return "VECTOR_INDEX_LIST_CANCELLED";
  case VectorIndexListReadErrorCode::deadline_exceeded:
    return "VECTOR_INDEX_LIST_DEADLINE_EXCEEDED";
  case VectorIndexListReadErrorCode::backend_failure:
    return "VECTOR_INDEX_LIST_FAILED";
  }
  return "VECTOR_INDEX_LIST_FAILED";
}

[[nodiscard]] nlohmann::json vectorIndexListFailure(
    std::string error_code, std::string message) {
  return {{"status", "error"},
          {"error_code", std::move(error_code)},
          {"message", std::move(message)},
          {"indexes", nlohmann::json::array()}};
}

} // namespace

void registerVectorIndexListMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<VectorIndexListReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"index",
       "index.vector.read.list",
       "v1",
       "vector_index_list",
       "List the authorized scoped host vector index",
       {{"type", "object"},
        {"properties",
         {{"collection",
           {{"type", "string"},
            {"description", "Filter by collection (optional)"}}}}}},
       "data:read",
       "tenant-collection:vector_index_list",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!operation) {
           return vectorIndexListFailure(
               "VECTOR_INDEX_PROVIDER_UNAVAILABLE",
               "Vector index provider is not attached");
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return vectorIndexListFailure(
               "AUTHENTICATION_REQUIRED",
               "Verified MCP identity is required");
         }
         const auto outcome = operation->read(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle, identity->trace_context,
              std::nullopt, std::stop_token{}},
             arguments);
         if (outcome.succeeded()) {
           return nlohmann::json{{"indexes", outcome.result->indexes}};
         }
         return vectorIndexListFailure(
             vectorIndexListErrorCode(outcome.error->code),
             outcome.error->message);
       }});
}

} // namespace themis::index
