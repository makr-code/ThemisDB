/**
 * @file resp_builtin_endpoints.h
 * @brief Explicit built-in command contributions for the RESP3 pilot.
 */
#pragma once

#include "api/resp_endpoint_registry.h"
#include "server/auth_middleware.h"

#include <memory>
#include <optional>
#include <string>

namespace themis::api {

/**
 * @brief Register HELLO, AUTH, PING and QUIT in the supplied host registry.
 * @param registry Borrowed composition-root registry; must not yet be frozen.
 * @param auth Shared host middleware retained by the AUTH handler.
 * @return Empty on success, otherwise a deterministic registration error.
 * @note No global registration occurs. AUTH never accepts a client-selected
 *       principal or tenant and requires the existing `data:read` validator
 *       path while returning the opaque credential revision handle only.
 */
[[nodiscard]] std::optional<std::string>
registerRespBuiltinEndpoints(RespEndpointRegistry &registry,
                             std::shared_ptr<AuthMiddleware> auth);

} // namespace themis::api
