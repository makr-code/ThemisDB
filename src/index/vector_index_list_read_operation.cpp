/**
 * @file vector_index_list_read_operation.cpp
 * @brief Authorized MCP publication of host-owned scoped vector identities.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/vector_index_list_read_operation.h"

#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_writer_registry.h"

#include <utility>
#include <vector>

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
  return VectorIndexListReadOutcome::success(
      {nlohmann::json::array()});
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
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth, std::string database_tenant_id)
    : registry_(std::move(registry)),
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
  if (!registry_ || !policy_engine_ || !auth_) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::provider_unavailable,
        "Scoped vector registry, policy or credential provider is unavailable");
  }

  if (requested_collection &&
      !PolicyEngine::canonicalTenantCollectionResource(
          context.tenant_id, *requested_collection)) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::invalid_request,
        "Collection filter is invalid for the verified tenant");
  }

  auto authorize_collection =
      [this, &context](std::string_view collection)
      -> std::optional<PolicyEngine::TenantCollectionGrant> {
    const auto decision = policy_engine_->authorizeTenantCollection(
        context.principal, context.tenant_id, collection, "read");
    if (!decision.allowed || !decision.grant ||
        decision.grant->principal != context.principal ||
        decision.grant->tenant_id != context.tenant_id ||
        decision.grant->collection != collection ||
        decision.grant->action != "read") {
      return std::nullopt;
    }
    return *decision.grant;
  };

  std::vector<server::ScopedVectorWriterBinding> bindings;
  std::vector<PolicyEngine::TenantCollectionGrant> grants;
  try {
    if (requested_collection) {
      const auto grant = authorize_collection(*requested_collection);
      if (!grant) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::forbidden,
            "Exact tenant collection read permission denied");
      }
      const auto binding = registry_->lookup(
          context.tenant_id, *requested_collection);
      if (!binding) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::provider_unavailable,
            "No scoped vector manager is configured for the collection");
      }
      grants.push_back(*grant);
      bindings.push_back(*binding);
    } else {
      const auto tenant_bindings =
          registry_->listForTenant(context.tenant_id);
      if (tenant_bindings.empty()) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::provider_unavailable,
            "No scoped vector managers are configured for the verified tenant");
      }
      bindings.reserve(tenant_bindings.size());
      grants.reserve(tenant_bindings.size());
      for (const auto &binding : tenant_bindings) {
        if (binding.tenant_id != context.tenant_id ||
            !PolicyEngine::canonicalTenantCollectionResource(
                context.tenant_id, binding.collection)) {
          return VectorIndexListReadOutcome::failure(
              VectorIndexListReadErrorCode::inconsistent,
              "Scoped vector registry returned an invalid tenant binding");
        }
        const auto grant = authorize_collection(binding.collection);
        if (!grant) {
          continue;
        }
        grants.push_back(*grant);
        bindings.push_back(binding);
      }
      if (bindings.empty()) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::forbidden,
            "No registered scoped vector collection is authorized");
      }
    }
  } catch (const std::exception &) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::backend_failure,
        "Tenant collection authorization or registry snapshot failed");
  }

  const auto policy_fence =
      policy_engine_->acquireTenantCollectionCommitFence(grants);
  if (!policy_fence) {
    return VectorIndexListReadOutcome::failure(
        VectorIndexListReadErrorCode::authorization_stale,
        "Tenant collection authorization became stale");
  }
  const auto credential_fence = auth_->acquireCredentialCommitFence(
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

  nlohmann::json indexes = nlohmann::json::array();
  try {
    for (const auto &binding : bindings) {
      if (!binding.manager ||
          binding.tenant_id != context.tenant_id ||
          binding.collection.empty() ||
          binding.logical_index_name.empty()) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::provider_unavailable,
            "Scoped vector registry contains an unavailable binding");
      }

      const auto scope = binding.manager->getNamespaceIdentity();
      const auto object_name = binding.manager->getObjectName();
      const auto dimension = binding.manager->getDimension();
      const auto metric = binding.manager->getMetric();
      const auto metric_name = metricName(metric);
      if (!scope) {
        if (object_name.empty() && dimension <= 0) {
          return VectorIndexListReadOutcome::failure(
              VectorIndexListReadErrorCode::uninitialized,
              "Vector index manager is not initialized");
        }
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::unscoped,
            "Legacy or unscoped manager cannot be registry-published");
      }
      if (scope->tenant_id != binding.tenant_id ||
          scope->collection != binding.collection ||
          object_name != binding.logical_index_name) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::inconsistent,
            "Registry binding does not match the manager identity");
      }
      if (scope->tenant_id != database_tenant_id_ ||
          object_name.empty() || dimension <= 0 || !metric_name) {
        return VectorIndexListReadOutcome::failure(
            VectorIndexListReadErrorCode::inconsistent,
            "Vector index manager identity is inconsistent");
      }

      const auto vector_count = binding.manager->getVectorCount();
      stopped = stopFailure(context);
      if (!stopped.succeeded()) {
        return stopped;
      }
      indexes.push_back(
          {{"name", object_name},
           {"collection", scope->collection},
           {"dimension", dimension},
           {"metric", *metric_name},
           {"vector_count", vector_count},
           {"status", "initialized"}});
    }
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

  return VectorIndexListReadOutcome::success({std::move(indexes)});
}

std::shared_ptr<VectorIndexListReadOperation>
makeVectorIndexListReadOperation(
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id) {
  return std::make_shared<VectorIndexListReadOperation>(
      std::move(registry), std::move(policy_engine), std::move(auth),
      std::move(database_tenant_id));
}

} // namespace themis::index
