/**
 * @file query_read_operation.h
 * @brief Bounded, authorized read-query operation owned by the query module.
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

class PolicyEngine;

namespace query {

class QueryEngine;

/// @brief Immutable resource ceiling for one MCP read query.
struct QueryReadLimits {
  /// @brief Maximum number of published result rows.
  std::size_t max_rows = 1000;
  /// @brief Maximum serialized engine-result bytes published by the operation.
  std::size_t max_serialized_result_bytes = 1024 * 1024;
  /// @brief Maximum entries processed by a request-aware fallback full scan.
  std::size_t full_scan_entry_limit = 100000;
  /// @brief Synchronous publication deadline measured from operation entry.
  std::chrono::milliseconds timeout{30000};
};

/// @brief Trusted identity and cooperative stop state for one read query.
struct QueryReadContext {
  /// @brief Verified non-empty principal supplied by authenticated transport.
  std::string principal;
  /// @brief Verified non-empty tenant supplied by authenticated transport.
  std::string tenant_id;
  /// @brief Opaque current credential revision supplied by authenticated transport.
  std::string credential_revision_handle;
  /// @brief Correlation-only trace context; never authorization authority.
  std::string trace_context;
  /// @brief Optional tighter caller deadline.
  std::optional<std::chrono::steady_clock::time_point> deadline;
  /// @brief Cooperative cancellation observed at supported query checkpoints.
  std::stop_token cancellation{};
};

/// @brief Value-owned successful query result.
struct QueryReadResult {
  /// @brief Original caller query, retained for the public MCP response.
  std::string query;
  /// @brief Normalized language selected for execution.
  std::string language;
  /// @brief Effective AQL text for SQL or Cypher execution.
  std::optional<std::string> transpiled_aql;
  /// @brief Exact successful QueryEngine JSON result.
  nlohmann::json results;
};

/// @brief Stable failure categories for bounded read-query execution.
enum class QueryReadErrorCode {
  invalid_request,
  invalid_language,
  invalid_query,
  bind_variables_unsupported,
  tenant_mismatch,
  forbidden,
  provider_unavailable,
  read_only_violation,
  cancelled,
  deadline_exceeded,
  row_limit_exceeded,
  serialized_result_limit_exceeded,
  bounded_execution_unsupported,
  backend_failure
};

/// @brief Explicit non-success read-query result.
struct QueryReadError {
  /// @brief Stable category.
  QueryReadErrorCode code;
  /// @brief Sanitized diagnostic.
  std::string message;
};

/// @brief One query result or one typed error, never both.
struct QueryReadOutcome {
  /// @brief Present only on success.
  std::optional<QueryReadResult> result;
  /// @brief Present only on failure.
  std::optional<QueryReadError> error;

  /**
   * @brief Construct a success outcome.
   * @param value Value-owned successful query result.
   * @return Outcome containing only @p value.
   */
  [[nodiscard]] static QueryReadOutcome success(QueryReadResult value);
  /**
   * @brief Construct a typed failure outcome.
   * @param code Stable failure category.
   * @param message Sanitized diagnostic.
   * @return Outcome containing only the supplied error.
   */
  [[nodiscard]] static QueryReadOutcome failure(QueryReadErrorCode code,
                                                std::string message);
  /**
   * @brief Report whether the outcome is a valid success.
   * @return True only when the result is present and the error is absent.
   */
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Canonical read-only AQL/SQL/Cypher operation for MCP publication.
 * @note The composition root supplies the exact QueryEngine, PolicyEngine and
 *       database tenant identities. The operation performs no provider lookup
 *       and no authentication. Cancellation is cooperative: unsupported query
 *       forms are rejected before execution rather than claimed as interruptible.
 * @note Thread safety: concurrent calls require the retained QueryEngine to
 *       satisfy its concurrent-read contract; policy and operation state are
 *       immutable after construction.
 */
class QueryReadOperation {
public:
  /**
   * @brief Construct a bounded read-query operation.
   * @param query_engine Exact shared host-owned engine; null fails closed.
   * @param policy_engine Exact shared host-owned policy engine; null fails closed.
   * @param database_tenant_id Sole tenant owning the configured database.
   * @param limits Non-zero row, byte, scan and timeout ceilings.
   * @note The engine collaborators and database must remain owned by the process
   *       host for this operation's lifetime.
   */
  QueryReadOperation(std::shared_ptr<QueryEngine> query_engine,
                     std::shared_ptr<PolicyEngine> policy_engine,
                     std::string database_tenant_id,
                     QueryReadLimits limits);

  /**
   * @brief Execute one authorized, bounded read query.
   * @param context Trusted identity snapshot and optional cooperative stop.
   * @param arguments Public query arguments. Identity fields and bind variables
   *        are rejected; only a string `query` and optional `language` are used.
   * @return Exact success shape data or a typed invalid/denied/unavailable,
   *         stopped/resource/backend failure.
   * @note Every explicit collection is authorized before QueryEngine access.
   *       Mutation SQL/AQL and query shapes without request-aware execution
   *       fail before the engine.
   */
  [[nodiscard]] QueryReadOutcome
  execute(const QueryReadContext &context,
          const nlohmann::json &arguments) const;

private:
  std::shared_ptr<QueryEngine> query_engine_;
  std::shared_ptr<PolicyEngine> policy_engine_;
  std::string database_tenant_id_;
  QueryReadLimits limits_;
};

/**
 * @brief Compose the canonical query-read operation from host-owned providers.
 * @param query_engine Exact host-owned QueryEngine identity.
 * @param policy_engine Exact host-owned tenant/collection policy identity.
 * @param database_tenant_id Sole configured database tenant.
 * @param limits Startup-selected bounded execution limits.
 * @return Shared operation retaining the supplied provider identities.
 */
[[nodiscard]] std::shared_ptr<QueryReadOperation>
makeQueryReadOperation(std::shared_ptr<QueryEngine> query_engine,
                       std::shared_ptr<PolicyEngine> policy_engine,
                       std::string database_tenant_id,
                       QueryReadLimits limits = {});

} // namespace query
} // namespace themis
