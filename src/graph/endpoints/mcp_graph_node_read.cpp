/**
 * @file mcp_graph_node_read.cpp
 * @brief Graph-owned MCP adapter for tenant-scoped node-property reads.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "graph/mcp_graph_node_read_endpoint.h"

#include "server/mcp_server.h"
#include "server/tenant_entity_operation_service.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <string>
#include <utility>

namespace themis::graph {
namespace {

bool validNodeId(const std::string &value) {
  if (value.empty() || value.size() > 1024 ||
      value.find(':') != std::string::npos ||
      std::any_of(value.begin(), value.end(), [](unsigned char ch) {
        return ch < 0x20 || ch == 0x7f;
      })) {
    return false;
  }
  for (std::size_t index = 0; index < value.size(); ++index) {
    const auto ch = static_cast<unsigned char>(value[index]);
    if (ch == 0xc2 && index + 1 < value.size()) {
      const auto next = static_cast<unsigned char>(value[index + 1]);
      if (next >= 0x80 && next <= 0x9f) {
        return false;
      }
    }
  }
  return true;
}

} // namespace

void registerMcpGraphNodeReadEndpoint(
    server::McpServer &server,
    std::shared_ptr<server::TenantEntityOperationService> operations) {
  server.registerMcpToolEndpoint(
      {"graph",
       "graph.node.read",
       "v1",
       "kg_node_properties",
       "Get all properties of a graph node from one verified collection",
       {{"type", "object"},
        {"properties",
         {{"node_id",
           {{"type", "string"},
            {"minLength", 1},
            {"maxLength", 1024},
            {"description",
             "Unqualified graph vertex primary key; no control characters or ':'"}}},
          {"collection",
           {{"type", "string"},
            {"minLength", 1},
            {"description", "Exact tenant collection to read"}}}}},
        {"required", {"node_id", "collection"}}},
       "data:read",
       "tenant-collection:argument.collection",
       true,
       [&server, operations = std::move(operations)](
           const nlohmann::json &args) {
         if (!args.is_object()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", "Tool arguments must be an object"}};
         }
         if (!args.contains("node_id") || !args["node_id"].is_string()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message",
                "node_id must be an unqualified graph vertex primary key"}};
         }
         const auto node_id = args["node_id"].get<std::string>();
         if (!validNodeId(node_id)) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message",
                "node_id must be non-empty, at most 1024 bytes, unqualified, "
                "and contain no control characters"}};
         }
         if (!args.contains("collection") ||
             !args["collection"].is_string() ||
             args["collection"].get_ref<const std::string &>().empty()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "COLLECTION_REQUIRED"},
               {"message", "An exact collection is required"}};
         }
         if (!operations) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "ENTITY_PROVIDER_UNAVAILABLE"},
               {"message", "Tenant-aware entity provider is unavailable"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified tenant identity is required"}};
         }

         constexpr std::size_t kMaxEntityBytes = 1024 * 1024;
         const auto collection = args["collection"].get<std::string>();
         const server::TenantEntityOperationService::Identity
             operation_identity{
                 identity->principal,
                 identity->tenant_id,
                 identity->credential_revision_handle};
         server::TenantEntityOperationService::Result result;
         try {
           result = operations->read(
               operation_identity, collection, node_id, kMaxEntityBytes);
         } catch (const std::exception &) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "STORAGE_ERROR"},
               {"message", "Graph node storage read failed"}};
         }
         if (result.ok()) {
           if (!result.entity_json) {
             return nlohmann::json{
                 {"status", "success"},
                 {"outcome", "NOT_FOUND"},
                 {"collection", collection},
                 {"id", node_id},
                 {"properties", nlohmann::json::object()},
                 {"found", false}};
           }
           try {
             return nlohmann::json{
                 {"status", "success"},
                 {"outcome", "FOUND"},
                 {"collection", collection},
                 {"id", node_id},
                 {"properties", nlohmann::json::parse(*result.entity_json)},
                 {"found", true}};
           } catch (const std::exception &) {
             return nlohmann::json{
                 {"status", "error"},
                 {"error_code", "DESERIALIZATION_ERROR"},
                 {"message", "Graph node data could not be decoded"}};
           }
         }

         using Failure = server::TenantEntityOperationService::Failure;
         switch (result.failure) {
         case Failure::InvalidInput:
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "INVALID_GRAPH_IDENTIFIER"},
               {"message", result.message}};
         case Failure::AuthenticationRequired:
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", result.message}};
         case Failure::AuthorizationDenied:
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "ACCESS_DENIED"},
               {"message", result.message}};
         case Failure::TenantUnavailable:
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "TENANT_UNAVAILABLE"},
               {"message", result.message}};
         case Failure::NotFound:
           return nlohmann::json{
               {"status", "success"},
               {"outcome", "NOT_FOUND"},
               {"collection", collection},
               {"id", node_id},
               {"properties", nlohmann::json::object()},
               {"found", false}};
         case Failure::TransactionFailure:
         case Failure::ResultTooLarge:
           return nlohmann::json{
               {"status", "error"},
               {"error_code",
                result.failure == Failure::ResultTooLarge
                    ? "ENTITY_TOO_LARGE"
                    : "STORAGE_ERROR"},
               {"message", result.message}};
         case Failure::None:
           break;
         }
         return nlohmann::json{
             {"status", "error"},
             {"error_code", "STORAGE_ERROR"},
             {"message", "Graph node lookup failed"}};
       }});
}

} // namespace themis::graph
