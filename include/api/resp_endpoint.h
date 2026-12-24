/**
 * @file resp_endpoint.h
 * @brief Typed RESP command registration and invocation contracts.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace themis::api {

/// @brief Opaque identity verified by the host authentication middleware.
struct RespAuthenticatedIdentity {
  std::string principal;
  std::string tenant_id;
  std::string credential_revision_handle;
};

/**
 * @brief One immutable RESP command invocation.
 * @note Arguments are binary-safe views into parser-owned storage. Handlers
 *       must not retain them. Authentication identity is supplied only by the
 *       listener after successful AuthMiddleware validation.
 */
struct RespCommandInvocation {
  std::string_view command;
  std::vector<std::string_view> arguments;
  std::optional<RespAuthenticatedIdentity> identity;
  std::size_t max_result_bytes = 0;
};

/**
 * @brief Typed protocol result returned by one command registration.
 *
 * Exactly one success value or protocol error is represented. `authenticated`
 * is set only by AUTH and is never derived from client-supplied identity data.
 */
struct RespCommandResult {
  enum class Kind { SimpleString, BulkString, Null, Hello, Error, Quit };

  Kind kind = Kind::Error;
  std::string value;
  std::string error_code;
  std::optional<RespAuthenticatedIdentity> authenticated;
};

using RespCommandHandler =
    std::function<RespCommandResult(const RespCommandInvocation &)>;

/**
 * @brief One explicit RESP command contribution.
 *
 * The owner module and required scope are metadata, not an authorization
 * shortcut. Registration never creates a provider and grants no access.
 */
struct RespEndpoint {
  std::string owner_module;
  std::string command;
  std::size_t minimum_arity = 0;
  std::size_t maximum_arity = 0;
  std::string argument_schema;
  std::string required_scope;
  bool requires_authentication = false;
  RespCommandHandler handler;
};

/**
 * @brief Create a simple-string success.
 * @param value Bounded, non-CRLF-sanitized logical value.
 * @return Result encoded as a RESP simple string by the listener.
 */
[[nodiscard]] RespCommandResult respSimple(std::string value);

/**
 * @brief Create a binary-safe bulk-string success.
 * @param value Exact binary-safe payload; the caller transfers ownership.
 * @return Bulk result subject to the listener result-limit configuration.
 */
[[nodiscard]] RespCommandResult respBulk(std::string value);

/**
 * @brief Create a confirmed missing-value null response.
 * @return Result with no value payload.
 */
[[nodiscard]] RespCommandResult respNull();

/**
 * @brief Create a RESP protocol error with no success payload.
 * @param error_code Stable protocol error token without separators.
 * @param message Bounded diagnostic text; CR/LF are sanitized by encoding.
 * @return Error result. The listener never interprets this as an operation
 * value.
 */
[[nodiscard]] RespCommandResult respError(std::string error_code,
                                          std::string message);

} // namespace themis::api
