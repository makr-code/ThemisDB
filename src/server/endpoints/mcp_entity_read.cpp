/**
 * @file mcp_entity_read.cpp
 * @brief Entity-module MCP adapter for TenantEntityOperationService reads.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/mcp_entity_read_endpoint.h"

#include "server/mcp_server.h"
#include "server/tenant_entity_operation_service.h"

#include <cstddef>
#include <exception>
#include <string>
#include <utility>

namespace themis::server {

void registerMcpEntityReadEndpoint(
    McpServer &server,
    std::shared_ptr<TenantEntityOperationService> operations) {
  server.registerMcpToolEndpoint(
      {"entity",
       "entity.read",
       "v1",
       "get_entity",
       "Retrieve an entity by key",
       {{"type", "object"},
        {"properties",
         {{"collection", {{"type", "string"}}},
          {"key", {{"type", "string"},
                   {"description", "Unqualified entity primary key"}}}}},
        {"required", {"collection", "key"}}},
       "data:read",
       "tenant-collection:argument.collection",
       true,
       [&server, operations = std::move(operations)](
           const nlohmann::json &args) {
         if (!args.is_object()) {
           return nlohmann::json{
               {"status", "error"}, {"error_code", "INVALID_INPUT"},
               {"message", "Tool arguments must be an object"}};
         }
         if (!args.contains("collection") ||
             !args["collection"].is_string() ||
             args["collection"].get_ref<const std::string &>().empty()) {
           return nlohmann::json{
               {"status", "error"}, {"error_code", "COLLECTION_REQUIRED"},
               {"message", "An exact collection is required"}};
         }
         if (!args.contains("key") || !args["key"].is_string()) {
           return nlohmann::json{
               {"status", "error"}, {"error_code", "INVALID_ENTITY_KEY"},
               {"message",
                "key must be an unqualified entity primary key"}};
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
               {"status", "error"}, {"error_code", "AUTHENTICATION_REQUIRED"},
               {"message", "Verified tenant identity is required"}};
         }

         constexpr std::size_t kMaxEntityBytes = 1024 * 1024;
         const auto collection = args["collection"].get<std::string>();
         const auto key = args["key"].get<std::string>();
         const TenantEntityOperationService::Identity operation_identity{
             identity->principal, identity->tenant_id,
             identity->credential_revision_handle};
         TenantEntityOperationService::Result result;
         try {
           result = operations->read(operation_identity, collection, key,
                                     kMaxEntityBytes);
         } catch (const std::exception &) {
           return nlohmann::json{
               {"status", "error"}, {"error_code", "STORAGE_ERROR"},
               {"message", "Entity storage read failed"}};
         }
         if (result.ok()) {
           if (!result.entity_json) {
             return nlohmann::json{
                 {"status", "success"}, {"outcome", "NOT_FOUND"},
                 {"collection", collection}, {"key", key}, {"found", false}};
           }
           try {
             return nlohmann::json{
                 {"status", "success"}, {"outcome", "FOUND"},
                 {"collection", collection}, {"key", key},
                 {"value", nlohmann::json::parse(*result.entity_json)},
                 {"found", true}};
           } catch (const std::exception &) {
             return nlohmann::json{
                 {"status", "error"},
                 {"error_code", "DESERIALIZATION_ERROR"},
                 {"message", "Entity data could not be decoded"}};
           }
         }

         using Failure = TenantEntityOperationService::Failure;
         switch (result.failure) {
         case Failure::InvalidInput:
           return nlohmann::json{{"status", "error"},
                                 {"error_code", "INVALID_INPUT"},
                                 {"message", result.message}};
         case Failure::AuthenticationRequired:
           return nlohmann::json{{"status", "error"},
                                 {"error_code", "AUTHENTICATION_REQUIRED"},
                                 {"message", result.message}};
         case Failure::AuthorizationDenied:
           return nlohmann::json{{"status", "error"},
                                 {"error_code", "ACCESS_DENIED"},
                                 {"message", result.message}};
         case Failure::TenantUnavailable:
           return nlohmann::json{{"status", "error"},
                                 {"error_code", "TENANT_UNAVAILABLE"},
                                 {"message", result.message}};
         case Failure::NotFound:
           return nlohmann::json{
               {"status", "success"}, {"outcome", "NOT_FOUND"},
               {"collection", collection}, {"key", key}, {"found", false}};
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
         return nlohmann::json{{"status", "error"},
                               {"error_code", "STORAGE_ERROR"},
                               {"message", "Entity lookup failed"}};
       }});
}

} // namespace themis::server
