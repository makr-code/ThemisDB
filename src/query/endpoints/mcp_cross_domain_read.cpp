/**
 * @file mcp_cross_domain_read.cpp
 * @brief MCP adapter for all-or-error cross-domain host reads.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/cross_domain_read_endpoints.h"

#include "query/cross_domain_read_operation.h"
#include "server/mcp_server.h"

#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>

namespace themis::query {
namespace {

[[nodiscard]] const char *errorCode(CrossDomainReadErrorCode code) {
  switch (code) {
  case CrossDomainReadErrorCode::invalid_request:
    return "CROSS_DOMAIN_READ_INVALID";
  case CrossDomainReadErrorCode::tenant_mismatch:
    return "MCP_TENANT_MISMATCH";
  case CrossDomainReadErrorCode::forbidden:
    return "CROSS_DOMAIN_READ_ACCESS_DENIED";
  case CrossDomainReadErrorCode::authorization_stale:
    return "CROSS_DOMAIN_READ_AUTHORIZATION_STALE";
  case CrossDomainReadErrorCode::provider_unavailable:
    return "CROSS_DOMAIN_PROVIDER_UNAVAILABLE";
  case CrossDomainReadErrorCode::provider_temporarily_unavailable:
    return "CROSS_DOMAIN_PROVIDER_TEMPORARILY_UNAVAILABLE";
  case CrossDomainReadErrorCode::not_found:
    return "CROSS_DOMAIN_RECORD_NOT_FOUND";
  case CrossDomainReadErrorCode::cancelled:
    return "CROSS_DOMAIN_READ_CANCELLED";
  case CrossDomainReadErrorCode::deadline_exceeded:
    return "CROSS_DOMAIN_READ_DEADLINE_EXCEEDED";
  case CrossDomainReadErrorCode::limit_exceeded:
    return "CROSS_DOMAIN_READ_LIMIT_EXCEEDED";
  case CrossDomainReadErrorCode::malformed_storage:
    return "CROSS_DOMAIN_STORAGE_CORRUPTION";
  case CrossDomainReadErrorCode::backend_failure:
    return "CROSS_DOMAIN_READ_FAILED";
  }
  return "CROSS_DOMAIN_READ_FAILED";
}

[[nodiscard]] nlohmann::json failure(const CrossDomainReadOutcome &outcome) {
  return {{"status", "error"},
          {"error_code", errorCode(outcome.error->code)},
          {"message", outcome.error->message}};
}

} // namespace

void registerCrossDomainReadMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<CrossDomainReadOperation> operation) {
  server.registerMcpToolEndpoint(
      {"cross_domain_read",
       "cross_domain.read",
       "v1",
       "entity",
       "Read one exact relational entity, scoped vector, and graph subtree",
       {{"type", "object"},
        {"properties",
         {{"collection", {{"type", "string"}}},
          {"primary_key", {{"type", "string"}}},
          {"depth", {{"type", "integer"}, {"minimum", 1}, {"maximum", 5}}},
          {"max_nodes",
           {{"type", "integer"}, {"minimum", 1}, {"maximum", 1000}}}}},
        {"required", {"collection", "primary_key"}}},
       "data:read",
       "tenant-collection:cross_domain.read",
       true,
       [&server, operation = std::move(operation)](
           const nlohmann::json &arguments) {
         if (!operation) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "CROSS_DOMAIN_PROVIDER_UNAVAILABLE"},
               {"message", "Cross-domain provider is unavailable"}};
         }
         const auto identity = server.currentMcpTrustedContext();
         if (!identity) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified MCP identity is required"}};
         }
         if (!arguments.is_object() ||
             !arguments.contains("collection") ||
             !arguments.at("collection").is_string() ||
             !arguments.contains("primary_key") ||
             !arguments.at("primary_key").is_string()) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "CROSS_DOMAIN_READ_INVALID"},
               {"message", "collection and primary_key strings are required"}};
         }
         for (const auto *owner_field :
              {"principal", "principal_id", "tenant", "tenant_id",
               "user_id", "credential_revision_handle", "owner"}) {
           if (arguments.contains(owner_field)) {
             return nlohmann::json{
                 {"status", "error"},
                 {"error_code", "CROSS_DOMAIN_READ_INVALID"},
                 {"message",
                  "Identity and ownership must come from authenticated context"}};
           }
         }
         const auto readInteger = [&arguments](
                                      std::string_view name,
                                      std::int64_t fallback,
                                      std::int64_t &value) {
           value = fallback;
           if (!arguments.contains(std::string(name))) {
             return true;
           }
           const auto &candidate = arguments.at(std::string(name));
           if (!candidate.is_number_integer() && !candidate.is_number_unsigned()) {
             return false;
           }
           if (candidate.is_number_unsigned()) {
             const auto unsigned_value = candidate.get<std::uint64_t>();
             if (unsigned_value >
                 static_cast<std::uint64_t>(
                     std::numeric_limits<std::int64_t>::max())) {
               return false;
             }
             value = static_cast<std::int64_t>(unsigned_value);
           } else {
             value = candidate.get<std::int64_t>();
           }
           return true;
         };
         std::int64_t depth = 1;
         std::int64_t max_nodes = 100;
         if (!readInteger("depth", 1, depth) ||
             !readInteger("max_nodes", 100, max_nodes) ||
             depth < 1 || depth > 5 || max_nodes < 1 ||
             max_nodes > 1000) {
           return nlohmann::json{
               {"status", "error"},
               {"error_code", "CROSS_DOMAIN_READ_INVALID"},
               {"message", "depth or max_nodes is invalid"}};
         }

         const auto outcome = operation->execute(
             {identity->principal, identity->tenant_id,
              identity->credential_revision_handle,
              identity->trace_context, std::nullopt, std::stop_token{}},
             {arguments.at("collection").get<std::string>(),
              arguments.at("primary_key").get<std::string>(),
              static_cast<int>(depth), static_cast<std::size_t>(max_nodes)});
         if (!outcome.succeeded()) {
           return failure(outcome);
         }

         const auto &result = *outcome.result;
         nlohmann::json nodes = nlohmann::json::array();
         for (const auto &node : result.graph.nodes) {
           nodes.push_back(
               {{"id", node.id},
                {"depth", node.depth},
                {"parent_vertex_id", node.parent_vertex_id},
                {"parent_edge_id", node.parent_edge_id},
                {"properties", node.properties}});
         }
         nlohmann::json edges = nlohmann::json::array();
         for (const auto &edge : result.graph.edges) {
           edges.push_back(
               {{"id", edge.id},
                {"from", edge.from},
                {"to", edge.to},
                {"type", edge.type},
                {"weight", edge.weight},
                {"graph_id", edge.graph_id}});
         }
         return nlohmann::json{
             {"status", "success"},
             {"collection", result.collection},
             {"primary_key", result.primary_key},
             {"entity", result.entity},
             {"vector",
              {{"index", result.vector_index_name},
               {"embedding", result.vector}}},
             {"graph",
              {{"nodes", std::move(nodes)},
               {"edges", std::move(edges)},
               {"edges_examined", result.graph.edges_examined},
               {"hop_count", result.graph.hop_count},
               {"depth_reached", result.graph.depth_reached}}}};
       }});
}

} // namespace themis::query
