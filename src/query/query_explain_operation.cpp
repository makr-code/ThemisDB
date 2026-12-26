/**
 * @file query_explain_operation.cpp
 * @brief Authorized, bounded canonical query planning for MCP.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/query_explain_operation.h"

#include "query_operation_input.h"

#include "query/aql_runner.h"
#include "query/query_engine.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace themis::query {
namespace {

[[nodiscard]] QueryExplainOutcome
stopFailure(const QueryExplainContext &context,
            const std::chrono::steady_clock::time_point &deadline) {
  if (context.cancellation.stop_requested()) {
    return QueryExplainOutcome::failure(QueryExplainErrorCode::cancelled,
                                        "Query plan was cancelled");
  }
  if (std::chrono::steady_clock::now() >= deadline) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::deadline_exceeded,
        "Query plan deadline exceeded");
  }
  return QueryExplainOutcome::success({});
}

} // namespace

QueryExplainOutcome
QueryExplainOutcome::success(QueryExplainResult value) {
  return {std::move(value), std::nullopt};
}

QueryExplainOutcome
QueryExplainOutcome::failure(QueryExplainErrorCode code,
                             std::string message) {
  return {std::nullopt, QueryExplainError{code, std::move(message)}};
}

bool QueryExplainOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

QueryExplainOperation::QueryExplainOperation(
    std::shared_ptr<QueryEngine> query_engine,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id, QueryExplainLimits limits)
    : query_engine_(std::move(query_engine)),
      policy_engine_(std::move(policy_engine)), auth_(std::move(auth)),
      database_tenant_id_(std::move(database_tenant_id)),
      limits_(limits) {}

QueryExplainOutcome
QueryExplainOperation::execute(const QueryExplainContext &context,
                               const nlohmann::json &arguments) const {
  if (!arguments.is_object() || !arguments.contains("query") ||
      !arguments["query"].is_string() ||
      arguments["query"].get_ref<const std::string &>().empty()) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::invalid_request,
        "A non-empty string query is required");
  }
  for (const auto *field :
       {"principal", "principal_id", "tenant", "tenant_id", "user_id",
        "credential_revision_handle", "groups"}) {
    if (arguments.contains(field)) {
      return QueryExplainOutcome::failure(
          QueryExplainErrorCode::invalid_request,
          "Caller identity must come from authenticated MCP context");
    }
  }
  if (arguments.contains("bind_vars")) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::bind_variables_unsupported,
        "MCP query planning does not support bind variables");
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::invalid_request,
        "Trusted MCP principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  if (limits_.max_query_input_bytes == 0 ||
      limits_.max_serialized_plan_bytes == 0 ||
      limits_.timeout <= std::chrono::milliseconds::zero()) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::provider_unavailable,
        "Query explain limits are incomplete");
  }
  if (!query_engine_ || !policy_engine_ || !auth_) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::provider_unavailable,
        "Query, policy or credential provider is unavailable");
  }

  const auto &raw_query =
      arguments["query"].get_ref<const std::string &>();
  if (raw_query.size() > limits_.max_query_input_bytes) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::query_input_limit_exceeded,
        "Query input exceeds the configured byte limit");
  }

  const auto start = std::chrono::steady_clock::now();
  auto deadline = start + limits_.timeout;
  if (context.deadline) {
    deadline = std::min(deadline, *context.deadline);
  }
  auto stopped = stopFailure(context, deadline);
  if (!stopped.succeeded()) {
    return stopped;
  }

  detail::QueryOperationInputOutcome prepared;
  try {
    prepared = detail::prepareQueryOperationInput(arguments, false);
  } catch (const std::exception &) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::backend_failure,
        "Query input preparation failed");
  }
  if (!prepared.succeeded()) {
    auto code = QueryExplainErrorCode::invalid_query;
    if (prepared.error_code ==
        detail::QueryOperationInputErrorCode::invalid_language) {
      code = QueryExplainErrorCode::invalid_language;
    } else if (prepared.error_code ==
               detail::QueryOperationInputErrorCode::read_only_violation) {
      code = QueryExplainErrorCode::invalid_query;
    }
    return QueryExplainOutcome::failure(code, prepared.error_message);
  }
  const auto &input = *prepared.value;

  std::vector<PolicyEngine::TenantCollectionGrant> grants;
  grants.reserve(input.collections.size());
  try {
    for (const auto &collection : input.collections) {
      const auto decision = policy_engine_->authorizeTenantCollection(
          context.principal, context.tenant_id, collection, "read");
      if (!decision.allowed || !decision.grant ||
          decision.grant->principal != context.principal ||
          decision.grant->tenant_id != context.tenant_id ||
          decision.grant->collection != collection ||
          decision.grant->action != "read") {
        return QueryExplainOutcome::failure(
            QueryExplainErrorCode::forbidden,
            "Exact tenant collection read permission denied");
      }
      grants.push_back(*decision.grant);
    }
  } catch (const std::exception &) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::backend_failure,
        "Tenant collection authorization failed");
  }

  std::optional<PolicyEngine::AuthorizationCommitFence> policy_fence;
  try {
    policy_fence =
        policy_engine_->acquireTenantCollectionCommitFence(grants);
  } catch (const std::exception &) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::backend_failure,
        "Tenant collection authorization revalidation failed");
  }
  if (!policy_fence) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::authorization_stale,
        "Tenant collection authorization became stale");
  }

  std::optional<AuthMiddleware::CredentialCommitFence> credential_fence;
  try {
    credential_fence = auth_->acquireCredentialCommitFence(
        {{context.credential_revision_handle, context.principal,
          context.tenant_id, "admin"}});
  } catch (const std::exception &) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::backend_failure,
        "Credential currentness provider failed");
  }
  if (!credential_fence) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::credential_stale,
        "Credential is invalid, stale or lacks MCP administrative access");
  }

  stopped = stopFailure(context, deadline);
  if (!stopped.succeeded()) {
    return stopped;
  }

  try {
    const auto plan = explainAql(input.effective_aql, *query_engine_, false);
    if (!plan) {
      const auto &failure = plan.error();
      if (failure.code() == errors::ErrorCode::ERR_QUERY_PARSE_FAILED ||
          failure.code() == errors::ErrorCode::ERR_QUERY_INVALID_SYNTAX ||
          failure.code() == errors::ErrorCode::ERR_QUERY_INVALID ||
          failure.code() == errors::ErrorCode::ERR_QUERY_INVALID_INPUT) {
        return QueryExplainOutcome::failure(
            QueryExplainErrorCode::invalid_query,
            "Query planner rejected the query: " + failure.message());
      }
      return QueryExplainOutcome::failure(
          QueryExplainErrorCode::backend_failure,
          "Query planner failed: " + failure.message());
    }

    stopped = stopFailure(context, deadline);
    if (!stopped.succeeded()) {
      return stopped;
    }
    if ((*plan).dump().size() > limits_.max_serialized_plan_bytes) {
      return QueryExplainOutcome::failure(
          QueryExplainErrorCode::serialized_plan_limit_exceeded,
          "Serialized query plan exceeds the configured limit");
    }

    return QueryExplainOutcome::success(
        {input.query, input.language, input.transpiled_aql, *plan});
  } catch (const std::exception &) {
    return QueryExplainOutcome::failure(
        QueryExplainErrorCode::backend_failure,
        "Query planner failed");
  }
}

std::shared_ptr<QueryExplainOperation> makeQueryExplainOperation(
    std::shared_ptr<QueryEngine> query_engine,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id, QueryExplainLimits limits) {
  return std::make_shared<QueryExplainOperation>(
      std::move(query_engine), std::move(policy_engine), std::move(auth),
      std::move(database_tenant_id), limits);
}

} // namespace themis::query
