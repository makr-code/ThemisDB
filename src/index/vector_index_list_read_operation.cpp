/**
 * @file vector_index_list_read_operation.cpp
 * @brief Authorized MCP publication of one host-owned vector index identity.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/vector_index_list_read_operation.h"

#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"

#include <utility>

namespace themis::index {
namespace {

[[nodiscard]] VectorIndexListReadOutcome
stopFailure(const VectorIndexListReadContext &context) {
  if (context.cancellation.stop_requested()) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::cancelled,
        "Vector index list was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::deadline_exceeded,
        "Vector index list deadline exceeded");
  }
  return VectorIndexListReadOutcome::success({});
}

[[nodiscard]] std::optional<const char *>
metricName(VectorIndexManager::Metric metric) {
  switch (metric) {
  case VectorIndexManager::Metric::L2:
    return "l2";
  case VectorIndexManager::Metric::COSINE:
    return "cosine";
  case VectorIndexManager::Metric::DOT:
    return "dot";
  }
  return std::nullopt;
}

} // namespace

VectorIndexListReadOutcome
VectorIndexListReadOutcome::success(VectorIndexListReadResult value) {
  return {std::move(value), std::nullopt};
}

VectorIndexListReadOutcome VectorIndexListReadOutcome::failure(
    VectorIndexListReadErrorCode code, std::string message) {
  return {std::nullopt,
          VectorIndexListReadError{code, std::move(message)}};
}

bool VectorIndexListReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

VectorIndexListReadOperation::VectorIndexListReadOperation(
    std::shared_ptr<VectorIndexManager> vector_index,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth, std::string database_tenant_id)
    : vector_index_(std::move(vector_index)),
      policy_engine_(std::move(policy_engine)), auth_(std::move(auth)),
      database_tenant_id_(std::move(database_tenant_id)) {}

VectorIndexListReadOutcome VectorIndexListReadOperation::read(
    const VectorIndexListReadContext &context,
    const nlohmann::json &arguments) const {
  if (!arguments.is_object()) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::invalid_request,
        "Vector index list arguments must be an object");
  }
  for (const auto *field :
       {"principal", "principal_id", "tenant", "tenant_id", "user_id",
        "credential_revision_handle", "groups"}) {
    if (arguments.contains(field)) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::invalid_request,
          "Caller identity must come from authenticated MCP context");
    }
  }

  std::optional<std::string> requested_collection;
  if (arguments.contains("collection")) {
    if (!arguments["collection"].is_string() ||
        arguments["collection"].get_ref<const std::string &>().empty()) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::invalid_request,
          "Collection filter must be a non-empty string when supplied");
    }
    requested_collection =
        arguments["collection"].get<std::string>();
  }

  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::invalid_request,
        "Trusted MCP principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  auto stopped = stopFailure(context);
  if (!stopped.succeeded()) {
    return stopped;
  }
  if (!vector_index_ || !policy_engine_ || !auth_) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::provider_unavailable,
        "Vector index, policy or credential provider is unavailable");
  }

  std::optional<VectorNamespaceIdentity> initial_scope;
  if (!requested_collection) {
    initial_scope = vector_index_->getNamespaceIdentity();
    if (!initial_scope) {
      if (vector_index_->getObjectName().empty() &&
          vector_index_->getDimension() <= 0) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::uninitialized,
            "Vector index manager is not initialized");
      }
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::unscoped,
          "Legacy or unscoped vector manager cannot be network-published");
    }
    if (initial_scope->tenant_id != database_tenant_id_ ||
        initial_scope->tenant_id != context.tenant_id) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::tenant_mismatch,
          "Vector index manager tenant does not match the verified database");
    }
    if (!PolicyEngine::canonicalTenantCollectionResource(
            context.tenant_id, initial_scope->collection)) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::inconsistent,
          "Vector index manager has an invalid scoped collection");
    }
    requested_collection = initial_scope->collection;
  } else if (!PolicyEngine::canonicalTenantCollectionResource(
                 context.tenant_id, *requested_collection)) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::invalid_request,
        "Collection filter is invalid for the verified tenant");
  }

  PolicyEngine::TenantCollectionGrantDecision decision;
  try {
    decision = policy_engine_->authorizeTenantCollection(
        context.principal, context.tenant_id, *requested_collection, "read");
  } catch (const std::exception &) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::backend_failure,
        "Tenant collection authorization failed");
  }
  if (!decision.allowed || !decision.grant ||
      decision.grant->principal != context.principal ||
      decision.grant->tenant_id != context.tenant_id ||
      decision.grant->collection != *requested_collection ||
      decision.grant->action != "read") {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::forbidden,
        "Exact tenant collection read permission denied");
  }

  auto policy_fence =
      policy_engine_->acquireTenantCollectionCommitFence(*decision.grant);
  if (!policy_fence) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::authorization_stale,
        "Tenant collection authorization became stale");
  }
  auto credential_fence = auth_->acquireCredentialCommitFence(
      {AuthMiddleware::CredentialFenceRequirement{
          context.credential_revision_handle, context.principal,
          context.tenant_id, "data:read"}});
  if (!credential_fence) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::credential_stale,
        "Credential is invalid, stale or lacks data:read");
  }

  stopped = stopFailure(context);
  if (!stopped.succeeded()) {
    return stopped;
  }

  try {
    const auto scope = vector_index_->getNamespaceIdentity();
    const auto object_name = vector_index_->getObjectName();
    const auto dimension = vector_index_->getDimension();
    const auto metric = vector_index_->getMetric();
    const auto metric_name = metricName(metric);

    if (!scope) {
      if (object_name.empty() && dimension <= 0) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::uninitialized,
            "Vector index manager is not initialized");
      }
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::unscoped,
          "Legacy or unscoped vector manager cannot be network-published");
    }
    if (initial_scope && *initial_scope != *scope) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::inconsistent,
          "Vector index manager scope changed during authorization");
    }
    if (scope->tenant_id != database_tenant_id_ ||
        scope->tenant_id != context.tenant_id) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::tenant_mismatch,
          "Vector index manager tenant does not match the verified database");
    }
    if (!PolicyEngine::canonicalTenantCollectionResource(
            scope->tenant_id, scope->collection) ||
        object_name.empty() || dimension <= 0 || !metric_name) {
      return VectorIndexListReadOutcome::failure(
          VectorIndexListReadErrorCode::inconsistent,
          "Vector index manager identity is inconsistent");
    }

    const auto vector_count = vector_index_->getVectorCount();
    stopped = stopFailure(context);
    if (!stopped.succeeded()) {
      return stopped;
    }
    if (requested_collection != scope->collection) {
      return VectorIndexListReadOutcome::success(
          {nlohmann::json::array()});
    }

    const nlohmann::json indexes = nlohmann::json::array({
        {{"name", object_name},
         {"collection", scope->collection},
         {"dimension", dimension},
         {"metric", *metric_name},
         {"vector_count", vector_count},
         {"status", "initialized"}}});
    return VectorIndexListReadOutcome::success({indexes});
  } catch (const std::runtime_error &) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::inconsistent,
        "Vector index manager cache state is inconsistent");
  } catch (const std::exception &) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::backend_failure,
        "Vector index manager metadata read failed");
  } catch (...) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::backend_failure,
        "Vector index manager metadata read failed");
  }
}

std::shared_ptr<VectorIndexListReadOperation>
makeVectorIndexListReadOperation(
    std::shared_ptr<VectorIndexManager> vector_index,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id) {
  return std::make_shared<VectorIndexListReadOperation>(
      std::move(vector_index), std::move(policy_engine), std::move(auth),
      std::move(database_tenant_id));
}

} // namespace themis::index
