/**
 * @file resp_entity_read_endpoint.h
 * @brief Explicit module contribution for RESP GET entity reads.
 */
#pragma once

#include "api/resp_endpoint_registry.h"
#include "server/tenant_entity_operation_service.h"

#include <memory>
#include <optional>
#include <string>

namespace themis::server {

/**
 * @brief Register the single tenant-bound RESP GET operation.
 * @param registry Borrowed registry in mutable composition phase.
 * @param operations Shared host-owned entity operation provider. It must
 *        outlive the registry snapshot and listener callbacks.
 * @param max_result_bytes Positive response cap.
 * @return Empty on success or a deterministic registration error.
 * @note GET arguments are only collection and primary key. Principal, tenant
 *       and credential revision come exclusively from the authenticated
 *       invocation supplied by AuthMiddleware. Denials do not invoke a
 * provider.
 */
[[nodiscard]] std::optional<std::string> registerRespEntityReadEndpoint(
    api::RespEndpointRegistry &registry,
    std::shared_ptr<TenantEntityOperationService> operations,
    std::size_t max_result_bytes);

} // namespace themis::server
