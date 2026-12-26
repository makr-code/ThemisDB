/**
 * @file query_explain_operation.h
 * @brief Authorized, bounded canonical query planning for MCP.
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

namespace query {

class QueryEngine;

/// @brief Server-owned limits for one synchronous MCP explain request.
struct QueryExplainLimits {
  /// @brief Maximum UTF-8 byte count in the original query string.
  std::size_t max_query_input_bytes = 1024 * 1024;
  /// @brief Maximum serialized bytes of the real planner JSON.
  std::size_t max_serialized_plan_bytes = 1024 * 1024;
  /// @brief Maximum wall time for operation entry plus post-planner publication.
  std::chrono::milliseconds timeout{30000};
};

/// @brief Trusted MCP identity and cooperative publication stop state.
struct QueryExplainContext {
  std::string principal; ///< Verified authenticated principal.
  std::string tenant_id; ///< Verified tenant owning the database.
  std::string credential_revision_handle; ///< Opaque current credential revision.
  std::string trace_context; ///< Correlation only; never authorization authority.
  std::optional<std::chrono::steady_clock::time_point> deadline;
  std::stop_token cancellation{};
};

/// @brief Value-owned successful explain result.
struct QueryExplainResult {
  std::string query; ///< Original caller query.
  std::string language; ///< Strictly normalized planner input language.
  std::optional<std::string> transpiled_aql; ///< Effective AQL for SQL/Cypher.
  nlohmann::json plan; ///< Exact JSON returned by the real QueryPlanVisualizer.
};

/// @brief Stable failure categories for canonical MCP planning.
enum class QueryExplainErrorCode {
  invalid_request,
  invalid_language,
  invalid_query,
  bind_variables_unsupported,
  tenant_mismatch,
  forbidden,
  authorization_stale,
  provider_unavailable,
  credential_stale,
  cancelled,
  deadline_exceeded,
  query_input_limit_exceeded,
  serialized_plan_limit_exceeded,
  backend_failure
};

/// @brief Explicit failed planner publication.
struct QueryExplainError {
  QueryExplainErrorCode code;
  std::string message;
};

/// @brief One successful plan or one typed error, never both.
struct QueryExplainOutcome {
  std::optional<QueryExplainResult> result;
  std::optional<QueryExplainError> error;

  /// @brief Construct a successful planner publication.
  [[nodiscard]] static QueryExplainOutcome success(QueryExplainResult value);
  /// @brief Construct a typed failed planner publication.
  [[nodiscard]] static QueryExplainOutcome
  failure(QueryExplainErrorCode code, std::string message);
  /// @return True only when exactly one successful result is present.
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Canonical bounded AQL planner operation for AQL/SQL/Cypher MCP input.
 *
 * The composition root supplies the exact host-owned `QueryEngine`,
 * `PolicyEngine`, credential-currentness provider and database tenant. Every
 * explicit collection is authorized and fenced before the planner. The only
 * planner call is `explainAql(effective_aql, engine, false)`.
 *
 * The underlying planner is synchronous and is not interruptible. Cancellation
 * and deadline are checked immediately before dispatch and after it returns;
 * no claim is made that a running planner call can be stopped.
 */
class QueryExplainOperation {
public:
  /**
   * @brief Construct a canonical explain operation.
   * @param query_engine Exact shared host-owned engine; null fails closed.
   * @param policy_engine Exact shared tenant/collection policy provider.
   * @param auth Exact shared credential-currentness provider.
   * @param database_tenant_id Sole configured database tenant.
   * @param limits Non-zero startup-selected byte and timeout ceilings.
   * @note All collaborators must remain owned by the host for this object's
   *       lifetime.
   */
  QueryExplainOperation(std::shared_ptr<QueryEngine> query_engine,
                        std::shared_ptr<PolicyEngine> policy_engine,
                        std::shared_ptr<AuthMiddleware> auth,
                        std::string database_tenant_id,
                        QueryExplainLimits limits);

  /**
   * @brief Produce one real, authorized query plan.
   * @param context Trusted MCP identity, current credential revision and stop.
   * @param arguments Preserved `query` plus optional `language` MCP arguments.
   * @return Exact planner JSON or an explicit typed failure.
   * @note Bind variables and caller-selected identity are rejected. Planning is
   *       never performed when any exact collection authorization fails.
   */
  [[nodiscard]] QueryExplainOutcome
  execute(const QueryExplainContext &context,
          const nlohmann::json &arguments) const;

private:
  std::shared_ptr<QueryEngine> query_engine_;
  std::shared_ptr<PolicyEngine> policy_engine_;
  std::shared_ptr<AuthMiddleware> auth_;
  std::string database_tenant_id_;
  QueryExplainLimits limits_;
};

/**
 * @brief Compose the canonical explain operation from exact host providers.
 * @param query_engine Exact host-owned QueryEngine identity.
 * @param policy_engine Exact shared policy identity.
 * @param auth Exact host credential-currentness identity.
 * @param database_tenant_id Sole configured database tenant.
 * @param limits Startup-selected query/plan/time ceilings.
 * @return Shared operation retaining the supplied provider identities.
 */
[[nodiscard]] std::shared_ptr<QueryExplainOperation>
makeQueryExplainOperation(std::shared_ptr<QueryEngine> query_engine,
                          std::shared_ptr<PolicyEngine> policy_engine,
                          std::shared_ptr<AuthMiddleware> auth,
                          std::string database_tenant_id,
                          QueryExplainLimits limits = {});

} // namespace query
} // namespace themis
