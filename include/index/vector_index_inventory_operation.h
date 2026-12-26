/**
 * @file vector_index_inventory_operation.h
 * @brief Explicitly authorized global vector-index inventory operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace themis {

class AuthMiddleware;

namespace server {
class ScopedVectorWriterRegistry;
}

namespace utils {
class AuditLogger;
}

namespace index {

/// @brief Exact credential capability required by the global operation.
inline constexpr std::string_view kVectorIndexInventoryScope =
    "vector:index:inventory";

/// @brief Authenticated context for the global administrative inventory.
struct VectorIndexInventoryContext {
  std::string principal; ///< Verified authenticated principal.
  std::string tenant_id; ///< Verified tenant identity, used for cursor binding.
  std::string credential_revision_handle; ///< Opaque live credential revision.
  std::string trace_context; ///< Correlation-only transport context.
  std::optional<std::chrono::steady_clock::time_point> deadline; ///< Optional deadline.
  std::stop_token cancellation{}; ///< Cooperative cancellation token.
};

/// @brief Truthful source completeness published for one captured generation.
enum class VectorIndexInventoryCompleteness {
  complete,
  partial,
  failed
};

/// @brief One successful complete or explicitly partial inventory page.
struct VectorIndexInventoryResult {
  /// @brief Complete or explicitly partial publication state.
  VectorIndexInventoryCompleteness completeness{
      VectorIndexInventoryCompleteness::failed};
  std::uint64_t source_generation = 0; ///< Captured registry generation.
  nlohmann::json indexes = nlohmann::json::array(); ///< Paged valid entries.
  nlohmann::json issues = nlohmann::json::array(); ///< Explicit partial issues.
  std::string next_cursor; ///< Opaque continuation, empty on the final page.
};

/// @brief Stable global inventory failure categories.
enum class VectorIndexInventoryErrorCode {
  invalid_request,
  forbidden,
  credential_stale,
  provider_unavailable,
  source_failed,
  source_generation_mismatch,
  cursor_unknown,
  cursor_expired,
  cursor_binding_stale,
  cursor_limit_exceeded,
  cancelled,
  deadline_exceeded,
  backend_failure
};

/// @brief Explicit failed inventory publication.
struct VectorIndexInventoryError {
  VectorIndexInventoryErrorCode code; ///< Stable failed-publication category.
  std::string message; ///< Sanitized client diagnostic.
  std::optional<std::uint64_t> source_generation; ///< Bound generation, when known.
};

/// @brief One complete/partial result or one failed result.
struct VectorIndexInventoryOutcome {
  std::optional<VectorIndexInventoryResult> result; ///< Present only on success.
  std::optional<VectorIndexInventoryError> error; ///< Present only on failure.

  /// @brief Construct a complete or partial success.
  [[nodiscard]] static VectorIndexInventoryOutcome
  success(VectorIndexInventoryResult value);
  /// @brief Construct an explicit failed result.
  [[nodiscard]] static VectorIndexInventoryOutcome failure(
      VectorIndexInventoryErrorCode code,
      std::string message,
      std::optional<std::uint64_t> source_generation = std::nullopt);
  /// @brief Return true when exactly one result is present.
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Publishes a global inventory from the host-owned scoped registry.
 *
 * The operation is distinct from `vector_index_list`. It requires the exact
 * `vector:index:inventory` credential capability and never authorizes
 * tenant/collection subsets from tenant policies. The MCP host separately
 * supplies its existing administrative network admission. Registry access is
 * after the capability fence. Each source snapshot is generation-bound and
 * only complete or explicitly partial pages are successful.
 *
 * Continuation cursors are opaque in-memory handles owned by this operation.
 * They are bound to principal, tenant, credential revision and source
 * generation, expire on a bounded deadline and enforce one outstanding cursor.
 * The cursor carries its fixed limit; callers cannot choose an offset or change
 * that limit on continuation.
 */
class VectorIndexInventoryOperation {
public:
  /**
   * @param registry Exact host-owned scoped registry; no fallback provider.
   * @param auth Credential-currentness provider for the inventory capability.
   * @param audit_logger Optional host audit sink; audit entries omit all
   *        cross-tenant index details.
   * @param maximum_page_size Server-owned upper bound for caller page limits.
   * @param cursor_ttl Lifetime of the sole outstanding continuation cursor.
   */
  VectorIndexInventoryOperation(
      std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
      std::shared_ptr<AuthMiddleware> auth,
      std::shared_ptr<utils::AuditLogger> audit_logger = {},
      std::size_t maximum_page_size = 100,
      std::chrono::seconds cursor_ttl = std::chrono::seconds{60});

  /**
   * @brief Read one generation-bound complete or partial page.
   * @param context Trusted MCP identity, credential revision and stop state.
   * @param arguments Object containing optional initial `limit` or `cursor`.
   * @return One successful page or an explicit failed publication.
   */
  [[nodiscard]] VectorIndexInventoryOutcome
  read(const VectorIndexInventoryContext& context,
       const nlohmann::json& arguments) const;

private:
  struct State;

  void audit(const VectorIndexInventoryContext& context,
             std::optional<std::uint64_t> source_generation,
             VectorIndexInventoryCompleteness completeness,
             std::size_t entry_count,
             std::size_t issue_count,
             bool continuation) const noexcept;

  [[nodiscard]] VectorIndexInventoryOutcome
  fail(const VectorIndexInventoryContext& context,
       VectorIndexInventoryErrorCode code,
       std::string message,
       std::optional<std::uint64_t> source_generation = std::nullopt,
       bool continuation = false) const noexcept;

  std::shared_ptr<server::ScopedVectorWriterRegistry> registry_;
  std::shared_ptr<AuthMiddleware> auth_;
  std::shared_ptr<utils::AuditLogger> audit_logger_;
  std::size_t maximum_page_size_;
  std::chrono::seconds cursor_ttl_;
  std::shared_ptr<State> state_;
};

/**
 * @brief Compose the global inventory operation from exact host providers.
 * @param registry Host-owned scoped registry.
 * @param auth Host credential-currentness provider.
 * @param audit_logger Optional detail-free audit sink.
 * @param maximum_page_size Server-owned initial page limit.
 * @param cursor_ttl Operation-owned cursor expiry.
 * @return Shared global inventory operation.
 */
[[nodiscard]] std::shared_ptr<VectorIndexInventoryOperation>
makeVectorIndexInventoryOperation(
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<AuthMiddleware> auth,
    std::shared_ptr<utils::AuditLogger> audit_logger = {},
    std::size_t maximum_page_size = 100,
    std::chrono::seconds cursor_ttl = std::chrono::seconds{60});

} // namespace index
} // namespace themis
