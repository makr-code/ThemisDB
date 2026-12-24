/**
 * @file resp_entity_read.cpp
 * @brief RESP GET module contribution over TenantEntityOperationService.
 */

#include "server/resp_entity_read_endpoint.h"

#include <utility>

namespace themis::server {

std::optional<std::string> registerRespEntityReadEndpoint(
    api::RespEndpointRegistry &registry,
    std::shared_ptr<TenantEntityOperationService> operations,
    std::size_t max_result_bytes) {
  if (!operations || max_result_bytes == 0) {
    return "RESP GET requires a host entity provider and positive result cap";
  }
  return registry.add(api::RespEndpoint{
      "server.entity", "GET", 3, 3, "GET <collection> <primary-key>",
      "data:read", true,
      [operations = std::move(operations),
       max_result_bytes](const api::RespCommandInvocation &invocation) {
        if (!invocation.identity) {
          return api::respError("NOAUTH", "authentication required");
        }
        const TenantEntityOperationService::Identity identity{
            invocation.identity->principal, invocation.identity->tenant_id,
            invocation.identity->credential_revision_handle};
        auto result =
            operations->read(identity, invocation.arguments.at(0),
                             invocation.arguments.at(1), max_result_bytes);
        if (result.failure == TenantEntityOperationService::Failure::NotFound ||
            (result.ok() && !result.entity_json)) {
          return api::respNull();
        }
        if (!result.ok()) {
          switch (result.failure) {
          case TenantEntityOperationService::Failure::AuthenticationRequired:
          case TenantEntityOperationService::Failure::AuthorizationDenied:
          case TenantEntityOperationService::Failure::TenantUnavailable:
            return api::respError("NOPERM", "entity read was denied");
          case TenantEntityOperationService::Failure::InvalidInput:
            return api::respError("WRONGARG",
                                  "invalid collection or primary key");
          case TenantEntityOperationService::Failure::ResultTooLarge:
            return api::respError("LIMIT",
                                  "entity result exceeds configured limit");
          default:
            return api::respError("TRYAGAIN", "entity read failed");
          }
        }
        return api::respBulk(std::move(*result.entity_json));
      }});
}

} // namespace themis::server
