/**
 * @file vector_index_list_read_operation.h
 * @brief Authorized MCP publication of tenant-visible scoped vector identities.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

#include <nlohmann/json.hpp>

namespace themis {

class AuthMiddleware;
class PolicyEngine;
class VectorIndexManager;

namespace server {
class ScopedVectorWriterRegistry;
}

namespace index {

/// @brief Authenticated identity and cancellation state for one list request.
struct VectorIndexListReadContext {
  /// @brief Verified principal supplied only by authenticated MCP transport.
  std::string principal;
  /// @brief Verified tenant supplied only by authenticated MCP transport.
  std::string tenant_id;
  /// @brief Opaque live credential revision supplied by authenticated transport.
  std::string credential_revision_handle;
  /// @brief Correlation-only context; never used as authorization authority.
  std::string trace_context;
  /// @brief Optional publication deadline checked around provider access.
  std::optional<std::chrono::steady_clock::time_point> deadline;
  /// @brief Cooperative cancellation checked before and after provider access.
  std::stop_token cancellation{};
};

/// @brief Value-owned successful vector-index list.
struct VectorIndexListReadResult {
  /// @brief Exact authorized manager identity entries visible to the tenant.
  nlohmann::json indexes;
};

/// @brief Stable vector-index publication failure categories.
enum class VectorIndexListReadErrorCode {
  invalid_request,
  tenant_mismatch,
  forbidden,
  authorization_stale,
  credential_stale,
  provider_unavailable,
  uninitialized,
  unscoped,
  inconsistent,
  cancelled,
  deadline_exceeded,
  backend_failure
};

/// @brief Explicit non-success vector-index list result.
struct VectorIndexListReadError {
  /// @brief Stable failure category.
  VectorIndexListReadErrorCode code;
  /// @brief Sanitized diagnostic safe for MCP publication.
  std::string message;
};

/// @brief One result or one typed error, never both.
struct VectorIndexListReadOutcome {
  /// @brief Present only on success.
  std::optional<VectorIndexListReadResult> result;
  /// @brief Present only on failure.
  std::optional<VectorIndexListReadError> error;

  /**
   * @brief Construct a valid list success.
   * @param value Value-owned authorized manager results.
   * @return Outcome containing only the result.
   */
  [[nodiscard]] static VectorIndexListReadOutcome
  success(VectorIndexListReadResult value);
  /**
   * @brief Construct a typed list failure.
   * @param code Stable failure category.
   * @param message Sanitized publication diagnostic.
   * @return Outcome containing only the error.
   */
  [[nodiscard]] static VectorIndexListReadOutcome
  failure(VectorIndexListReadErrorCode code, std::string message);
  /**
   * @brief Report whether the outcome is a valid success.
   * @return True only when one result and no error are present.
   */
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Publishes authorized scoped vector identities from the host registry.
 *
 * The operation performs no provider discovery or authentication. The host
 * registry supplies only bindings for the verified tenant. An explicit
 * collection is policy-authorized before lookup and manager access. Without a
 * filter, each tenant-local binding is authorized before its manager is
 * inspected, and denied collections are omitted without cross-tenant
 * disclosure. Legacy or unscoped managers are never used as fallback.
 *
 * @note Policy and credential fences remain held through value construction.
 *       Retained managers must remain host-owned and configuration-stable for
 *       the operation lifetime.
 */
class VectorIndexListReadOperation {
public:
  /**
   * @brief Construct one canonical operation from exact host-owned providers.
   * @param registry Exact host-owned scoped manager registry; null fails closed.
   * @param policy_engine Exact shared tenant/collection policy identity;
   *        null fails closed.
   * @param auth Exact shared credential-currentness provider; null fails closed.
   * @param database_tenant_id Sole tenant owning the configured database.
   * @note All shared dependencies must outlive the operation and returned work.
   */
  VectorIndexListReadOperation(
      std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
      std::shared_ptr<PolicyEngine> policy_engine,
      std::shared_ptr<AuthMiddleware> auth,
      std::string database_tenant_id);

  /**
   * @brief Read exact authorized manager identities.
   * @param context Authenticated principal, tenant, credential revision and
   *        optional cancellation/deadline state.
   * @param arguments Public MCP arguments. Only an optional string collection
   *        is accepted; identity-bearing arguments are rejected.
   * @return Authorized initialized manager identities, or an explicit
   *         invalid, mismatch, denied, stale, unavailable, uninitialized,
   *         unscoped, inconsistent, cancelled or backend failure.
   * @note An unavailable or empty registry and inconsistent manager state
   *       never produce empty success. Denied bindings are omitted from an
   *       omitted-filter tenant snapshot; an explicit denied filter fails.
   */
  [[nodiscard]] VectorIndexListReadOutcome
  read(const VectorIndexListReadContext &context,
       const nlohmann::json &arguments) const;

private:
  std::shared_ptr<server::ScopedVectorWriterRegistry> registry_;
  std::shared_ptr<PolicyEngine> policy_engine_;
  std::shared_ptr<AuthMiddleware> auth_;
  std::string database_tenant_id_;
};

/**
 * @brief Compose the canonical vector-index list operation.
 * @param registry Exact host-owned scoped manager registry.
 * @param policy_engine Exact host-owned policy provider.
 * @param auth Exact host-owned credential provider.
 * @param database_tenant_id Sole tenant configured for the host database.
 * @return Shared operation retaining all supplied identities.
 */
[[nodiscard]] std::shared_ptr<VectorIndexListReadOperation>
makeVectorIndexListReadOperation(
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id);

} // namespace index
} // namespace themis
