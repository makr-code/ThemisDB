/**
 * @file mcp_vector_index_inventory.cpp
 * @brief Index-module-owned administrative global vector-index inventory.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/index_list_read_endpoints.h"

#include "index/vector_index_inventory_operation.h"
#include "server/mcp_server.h"

#include <utility>

namespace themis::index {
namespace {

[[nodiscard]] const char*
inventoryCompleteness(VectorIndexInventoryCompleteness completeness) {
  switch (completeness) {
  case VectorIndexInventoryCompleteness::complete:
    return "complete";
  case VectorIndexInventoryCompleteness::partial:
    return "partial";
  case VectorIndexInventoryCompleteness::failed:
    return "failed";
  }
  return "failed";
}

[[nodiscard]] const char*
inventoryErrorCode(VectorIndexInventoryErrorCode code) {
  switch (code) {
  case VectorIndexInventoryErrorCode::invalid_request:
    return "MCP_VECTOR_INDEX_INVENTORY_INVALID";
  case VectorIndexInventoryErrorCode::forbidden:
    return "MCP_VECTOR_INDEX_INVENTORY_FORBIDDEN";
  case VectorIndexInventoryErrorCode::credential_stale:
    return "MCP_CREDENTIAL_STALE";
  case VectorIndexInventoryErrorCode::provider_unavailable:
    return "VECTOR_INDEX_INVENTORY_PROVIDER_UNAVAILABLE";
  case VectorIndexInventoryErrorCode::source_failed:
    return "VECTOR_INDEX_INVENTORY_SOURCE_FAILED";
  case VectorIndexInventoryErrorCode::source_generation_mismatch:
    return "VECTOR_INDEX_INVENTORY_GENERATION_MISMATCH";
  case VectorIndexInventoryErrorCode::cursor_unknown:
    return "VECTOR_INDEX_INVENTORY_CURSOR_UNKNOWN";
  case VectorIndexInventoryErrorCode::cursor_expired:
    return "VECTOR_INDEX_INVENTORY_CURSOR_EXPIRED";
  case VectorIndexInventoryErrorCode::cursor_binding_stale:
    return "VECTOR_INDEX_INVENTORY_CURSOR_BINDING_STALE";
  case VectorIndexInventoryErrorCode::cursor_limit_exceeded:
    return "VECTOR_INDEX_INVENTORY_CURSOR_LIMIT";
  case VectorIndexInventoryErrorCode::cancelled:
    return "VECTOR_INDEX_INVENTORY_CANCELLED";
  case VectorIndexInventoryErrorCode::deadline_exceeded:
    return "VECTOR_INDEX_INVENTORY_DEADLINE_EXCEEDED";
  case VectorIndexInventoryErrorCode::backend_failure:
    return "VECTOR_INDEX_INVENTORY_FAILED";
  }
  return "VECTOR_INDEX_INVENTORY_FAILED";
}

[[nodiscard]] nlohmann::json inventoryFailure(
    std::string error_code,
    std::string message,
    std::optional<std::uint64_t> source_generation = std::nullopt) {
  nlohmann::json result{
      {"status", "error"},
      {"completeness", "failed"},
      {"error_code", std::move(error_code)},
      {"message", std::move(message)},
      {"indexes", nlohmann::json::array()},
      {"issues", nlohmann::json::array()}};
  if (source_generation) {
    result["source_generation"] = *source_generation;
  }
  return result;
}

} // namespace

void registerVectorIndexInventoryMcpEndpoint(
    server::McpServer& server,
    std::shared_ptr<VectorIndexInventoryOperation> operation) {
  server.registerMcpToolEndpoint(
      {"index",
       "index.vector.read.inventory",
       "v1",
       "vector_index_inventory",
       "Inventory all host-owned scoped vector indexes for authorized administration",
       {{"type", "object"},
        {"additionalProperties", false},
        {"properties",
         {{"limit",
           {{"type", "integer"},
            {"minimum", 1},
            {"description", "Server-bounded initial page size"}}},
          {"cursor",
           {{"type", "string"},
            {"description", "Opaque operation-owned continuation cursor"}}}}}},
       std::string(kVectorIndexInventoryScope),
       "administrative:vector_index_inventory",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json& arguments) {
         if (!operation) {
           return inventoryFailure(
               "VECTOR_INDEX_INVENTORY_PROVIDER_UNAVAILABLE",
               "Vector index inventory provider is not attached");
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return inventoryFailure(
               "AUTHENTICATION_REQUIRED",
               "Verified MCP identity is required");
         }
         const auto outcome = operation->read(
             {identity->principal,
              identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context,
              std::nullopt,
              std::stop_token{}},
             arguments);
         if (!outcome.succeeded()) {
           return inventoryFailure(
               inventoryErrorCode(outcome.error->code),
               outcome.error->message,
               outcome.error->source_generation);
         }
         const auto& result = *outcome.result;
         return nlohmann::json{
             {"completeness", inventoryCompleteness(result.completeness)},
             {"source_generation", result.source_generation},
             {"indexes", result.indexes},
             {"issues", result.issues},
             {"next_cursor", result.next_cursor}};
       }});
}

} // namespace themis::index
