/**
 * @file query_read_operation.cpp
 * @brief Bounded, authorized read-query operation owned by the query module.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/query_read_operation.h"

#include "query/aql_parser.h"
#include "query/aql_runner.h"
#include "query/aql_safety_validator.h"
#include "query/aql_translator.h"
#include "query/cypher_parser.h"
#include "query/query_engine.h"
#include "query/request_context.h"
#include "query/sql_parser.h"
#include "server/policy_engine.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <set>
#include <string_view>
#include <utility>

namespace themis::query {
namespace {

[[nodiscard]] std::string trimLower(std::string value) {
  const auto is_space = [](unsigned char ch) {
    return std::isspace(ch) != 0;
  };
  const auto first =
      std::find_if_not(value.begin(), value.end(), is_space);
  const auto last = std::find_if_not(value.rbegin(), value.rend(), is_space)
                        .base();
  if (first >= last) {
    return {};
  }
  value.assign(first, last);
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  return value;
}

[[nodiscard]] std::string upper(std::string_view value) {
  std::string result(value);
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::toupper(ch));
                 });
  return result;
}

[[nodiscard]] std::string normalizedLanguage(std::string language,
                                             const std::string &query) {
  language = trimLower(std::move(language));
  if (language != "auto") {
    return language;
  }
  const auto upper_query = upper(query);
  if (upper_query.find("FOR ") != std::string::npos &&
      upper_query.find("RETURN") != std::string::npos) {
    return "aql";
  }
  if (upper_query.find("SELECT") != std::string::npos) {
    return "sql";
  }
  if (upper_query.find("MATCH") != std::string::npos) {
    return "cypher";
  }
  return "aql";
}

void collectCollections(const nlohmann::json &value,
                        std::set<std::string> &collections) {
  if (value.is_object()) {
    if (value.contains("type") && value["type"].is_string() &&
        value["type"] == "for") {
      if (value.contains("collection") && value["collection"].is_string()) {
        const auto collection = value["collection"].get<std::string>();
        if (!collection.empty()) {
          collections.insert(collection);
        }
      }
    }
    for (const auto &child : value) {
      collectCollections(child, collections);
    }
    return;
  }
  if (value.is_array()) {
    for (const auto &child : value) {
      collectCollections(child, collections);
    }
  }
}

[[nodiscard]] bool stopTokenRequested(const void *state) noexcept {
  const auto *token = static_cast<const std::stop_token *>(state);
  return token != nullptr && token->stop_requested();
}

[[nodiscard]] QueryReadOutcome
stopFailure(const QueryReadContext &context,
            const std::chrono::steady_clock::time_point &deadline) {
  if (context.cancellation.stop_requested()) {
    return QueryReadOutcome::failure(QueryReadErrorCode::cancelled,
                                     "Query was cancelled");
  }
  if (std::chrono::steady_clock::now() >= deadline) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::deadline_exceeded,
        "Query deadline exceeded");
  }
  return QueryReadOutcome::success({});
}

} // namespace

QueryReadOutcome QueryReadOutcome::success(QueryReadResult value) {
  return {std::move(value), std::nullopt};
}

QueryReadOutcome QueryReadOutcome::failure(QueryReadErrorCode code,
                                           std::string message) {
  return {std::nullopt, QueryReadError{code, std::move(message)}};
}

bool QueryReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

QueryReadOperation::QueryReadOperation(
    std::shared_ptr<QueryEngine> query_engine,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::string database_tenant_id, QueryReadLimits limits)
    : query_engine_(std::move(query_engine)),
      policy_engine_(std::move(policy_engine)),
      database_tenant_id_(std::move(database_tenant_id)),
      limits_(limits) {}

QueryReadOutcome
QueryReadOperation::execute(const QueryReadContext &context,
                            const nlohmann::json &arguments) const {
  if (!arguments.is_object() || !arguments.contains("query") ||
      !arguments["query"].is_string() ||
      arguments["query"].get_ref<const std::string &>().empty()) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_request,
        "A non-empty string query is required");
  }
  for (const auto *field :
       {"principal", "principal_id", "tenant", "tenant_id", "user_id",
        "credential_revision_handle", "groups"}) {
    if (arguments.contains(field)) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::invalid_request,
          "Caller identity must come from authenticated MCP context");
    }
  }
  if (arguments.contains("bind_vars")) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::bind_variables_unsupported,
        "MCP query execution does not support bind variables");
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_request,
        "Trusted MCP principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  if (limits_.max_rows == 0 || limits_.max_serialized_result_bytes == 0 ||
      limits_.full_scan_entry_limit == 0 ||
      limits_.timeout <= std::chrono::milliseconds::zero()) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::bounded_execution_unsupported,
        "Query read limits are incomplete");
  }
  if (!query_engine_ || !policy_engine_) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::provider_unavailable,
        "Query provider or policy provider is unavailable");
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

  const auto raw_query =
      arguments["query"].get_ref<const std::string &>();
  const auto requested_language =
      arguments.contains("language") && arguments["language"].is_string()
          ? arguments["language"].get<std::string>()
          : std::string{"aql"};
  const auto language = normalizedLanguage(requested_language, raw_query);
  if (language != "aql" && language != "sql" && language != "cypher") {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_language,
        "Unsupported query language: " + language);
  }
  if (arguments.contains("language") &&
      !arguments["language"].is_string()) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_language,
        "Query language must be a string");
  }

  std::string effective_aql = raw_query;
  if (language == "sql") {
    SQLParser parser;
    const auto parsed = parser.parse(raw_query);
    if (!parsed) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::invalid_query,
          "SQL query cannot be parsed: " + parsed.error().message());
    }
    SQLToAQLTranspiler transpiler;
    const auto transpiled = transpiler.transpile(*parsed);
    if (!transpiled) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::invalid_query,
          "SQL query cannot be translated to AQL: " +
              transpiled.error().message());
    }
    effective_aql = *transpiled;
  } else if (language == "cypher") {
    CypherParser parser;
    const auto parsed = parser.parse(raw_query);
    if (!parsed) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::invalid_query,
          "Cypher query cannot be parsed: " + parsed.error().message());
    }
    CypherToAQLTranspiler transpiler;
    const auto transpiled = transpiler.transpile(*parsed);
    if (!transpiled) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::invalid_query,
          "Cypher query cannot be translated to AQL: " +
              transpiled.error().message());
    }
    effective_aql = *transpiled;
  }

  const AqlSafetyValidator validator;
  if (const auto violation = validator.validate(effective_aql)) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::read_only_violation, violation->message);
  }

  AQLParser parser;
  const auto parsed_aql = parser.parse(effective_aql);
  if (!parsed_aql || !*parsed_aql) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_query,
        parsed_aql ? "AQL query cannot be parsed"
                   : "AQL query cannot be parsed: " +
                         parsed_aql.error().message());
  }
  const auto translation = AQLTranslator::translate(*parsed_aql);
  if (!translation.success) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_query,
        "AQL query cannot be translated: " + translation.error_message);
  }
  if (translation.traversal || translation.vector_geo ||
      translation.content_geo || translation.disjunctive) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::bounded_execution_unsupported,
        "The requested AQL execution shape does not expose complete "
        "cooperative cancellation and bounded-work behavior");
  }

  std::set<std::string> collections;
  collectCollections((*parsed_aql)->toJSON(), collections);
  if (collections.empty()) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::invalid_query,
        "Query must address at least one explicit collection");
  }

  stopped = stopFailure(context, deadline);
  if (!stopped.succeeded()) {
    return stopped;
  }

  std::vector<PolicyEngine::TenantCollectionGrant> grants;
  grants.reserve(collections.size());
  try {
    for (const auto &collection : collections) {
      const auto decision = policy_engine_->authorizeTenantCollection(
          context.principal, context.tenant_id, collection, "read");
      if (!decision.allowed || !decision.grant ||
          decision.grant->principal != context.principal ||
          decision.grant->tenant_id != context.tenant_id ||
          decision.grant->collection != collection ||
          decision.grant->action != "read") {
        return QueryReadOutcome::failure(
            QueryReadErrorCode::forbidden,
            "Exact tenant collection read permission denied");
      }
      grants.push_back(*decision.grant);
    }
  } catch (const std::exception &) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::backend_failure,
        "Tenant collection authorization failed");
  }

  auto policy_fence =
      policy_engine_->acquireTenantCollectionCommitFence(grants);
  if (!policy_fence) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::forbidden,
        "Tenant collection authorization became stale");
  }

  stopped = stopFailure(context, deadline);
  if (!stopped.succeeded()) {
    return stopped;
  }

  RequestContext request(nullptr, deadline, &stopTokenRequested,
                         &context.cancellation);
  request = request.withFullScanEntryLimit(limits_.full_scan_entry_limit);
  StopReason stop_reason = StopReason::None;
  const auto execution = executeAql(
      effective_aql, *query_engine_, request, &stop_reason);
  if (!execution) {
    if (stop_reason == StopReason::Cancelled ||
        execution.error().code() == errors::ErrorCode::ERR_QUERY_CANCELLED) {
      return QueryReadOutcome::failure(QueryReadErrorCode::cancelled,
                                       "Query was cancelled");
    }
    if (stop_reason == StopReason::DeadlineExceeded ||
        execution.error().code() == errors::ErrorCode::ERR_QUERY_TIMEOUT) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::deadline_exceeded,
          "Query deadline exceeded");
    }
    if (execution.error().code() ==
            errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED ||
        execution.error().code() ==
            errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::row_limit_exceeded,
          execution.error().message());
    }
    return QueryReadOutcome::failure(
        QueryReadErrorCode::backend_failure,
        "Query execution failed: " + execution.error().message());
  }

  stopped = stopFailure(context, deadline);
  if (!stopped.succeeded()) {
    return stopped;
  }

  const auto &results = *execution;
  const nlohmann::json *rows = nullptr;
  if (results.is_object() && results.contains("results") &&
      results["results"].is_array()) {
    rows = &results["results"];
  } else if (results.is_array()) {
    rows = &results;
  }
  if (!rows) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::bounded_execution_unsupported,
        "Query result shape does not support row bounds");
  }
  if (rows->size() > limits_.max_rows) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::row_limit_exceeded,
        "Query result row count exceeds the configured limit");
  }
  try {
    if (results.dump().size() > limits_.max_serialized_result_bytes) {
      return QueryReadOutcome::failure(
          QueryReadErrorCode::serialized_result_limit_exceeded,
          "Serialized query result exceeds the configured limit");
    }
  } catch (const std::exception &) {
    return QueryReadOutcome::failure(
        QueryReadErrorCode::backend_failure,
        "Query result could not be serialized");
  }

  return QueryReadOutcome::success(
      {raw_query, language,
       language == "aql"
           ? std::optional<std::string>{}
           : std::optional<std::string>{effective_aql},
       results});
}

std::shared_ptr<QueryReadOperation> makeQueryReadOperation(
    std::shared_ptr<QueryEngine> query_engine,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::string database_tenant_id, QueryReadLimits limits) {
  return std::make_shared<QueryReadOperation>(
      std::move(query_engine), std::move(policy_engine),
      std::move(database_tenant_id), limits);
}

} // namespace themis::query
