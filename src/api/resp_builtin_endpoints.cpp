/**
 * @file resp_builtin_endpoints.cpp
 * @brief Explicit non-domain RESP3 command registrations.
 */

#include "api/resp_builtin_endpoints.h"

#include <utility>

namespace themis::api {
namespace {

std::optional<std::string> add(RespEndpointRegistry &registry,
                               RespEndpoint endpoint) {
  return registry.add(std::move(endpoint));
}

} // namespace

std::optional<std::string>
registerRespBuiltinEndpoints(RespEndpointRegistry &registry,
                             std::shared_ptr<AuthMiddleware> auth) {
  if (!auth) {
    return "RESP AUTH requires the host AuthMiddleware";
  }

  if (auto error =
          add(registry,
              RespEndpoint{"server",
                           "HELLO",
                           2,
                           2,
                           "HELLO 3",
                           {},
                           false,
                           [](const RespCommandInvocation &invocation) {
                             if (invocation.arguments.front() != "3") {
                               return respError(
                                   "NOPROTO",
                                   "only RESP protocol version 3 is supported");
                             }
                             RespCommandResult result;
                             result.kind = RespCommandResult::Kind::Hello;
                             return result;
                           }})) {
    return error;
  }
  if (auto error = add(
          registry,
          RespEndpoint{
              "server", "AUTH", 2, 3, "AUTH [username] bearer-credential",
              "data:read", false,
              [auth](const RespCommandInvocation &invocation) {
                const auto credential = invocation.arguments.size() == 1
                                            ? invocation.arguments.front()
                                            : invocation.arguments.back();
                if (invocation.arguments.size() == 2 &&
                    invocation.arguments.front() != "default") {
                  return respError("WRONGAUTH", "unsupported RESP username");
                }
                if (credential.empty()) {
                  return respError("WRONGAUTH", "invalid credentials");
                }
                const auto decision = auth->authorize(credential, "data:read");
                if (!decision.authorized || decision.user_id.empty() ||
                    decision.tenant_id.empty() ||
                    decision.credential_revision_handle.empty()) {
                  return respError("WRONGAUTH", "invalid credentials");
                }
                RespAuthenticatedIdentity identity{
                    decision.user_id, decision.tenant_id,
                    decision.credential_revision_handle};
                RespCommandResult result = respSimple("OK");
                result.authenticated = std::move(identity);
                return result;
              }})) {
    return error;
  }
  if (auto error = add(
          registry, RespEndpoint{"server",
                                 "PING",
                                 1,
                                 2,
                                 "PING [message]",
                                 {},
                                 false,
                                 [](const RespCommandInvocation &invocation) {
                                   if (invocation.arguments.empty()) {
                                     return respSimple("PONG");
                                   }
                                   return respBulk(std::string(
                                       invocation.arguments.front()));
                                 }})) {
    return error;
  }
  if (auto error =
          add(registry, RespEndpoint{"server",
                                     "QUIT",
                                     1,
                                     1,
                                     "QUIT",
                                     {},
                                     false,
                                     [](const RespCommandInvocation &) {
                                       RespCommandResult result;
                                       result.kind =
                                           RespCommandResult::Kind::Quit;
                                       return result;
                                     }})) {
    return error;
  }
  return std::nullopt;
}

} // namespace themis::api
