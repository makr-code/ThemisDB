/**
 * @file cross_domain_read_operation.cpp
 * @brief Canonical all-or-error host read across relational, vector and graph.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query/cross_domain_read_operation.h"

#include "index/vector_index.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <algorithm>
#include <utility>

namespace themis::query {
namespace {

[[nodiscard]] bool validBoundedComponent(std::string_view value) {
  return KeySchema::isValidNamespaceComponent(value) && value.size() <= 1024;
}

[[nodiscard]] CrossDomainReadOutcome
entityFailure(const server::TenantEntityOperationService::Result &result) {
  using Failure = server::TenantEntityOperationService::Failure;
  switch (result.failure) {
  case Failure::InvalidInput:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::invalid_request, result.message);
  case Failure::AuthenticationRequired:
  case Failure::AuthorizationDenied:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::forbidden, result.message);
  case Failure::TenantUnavailable:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure, result.message);
  case Failure::TransactionFailure:
    return CrossDomainReadOutcome::failure(
        result.message.find("malformed") != std::string::npos ||
                result.message.find("corrupt") != std::string::npos
            ? CrossDomainReadErrorCode::malformed_storage
            : CrossDomainReadErrorCode::backend_failure,
        result.message);
  case Failure::NotFound:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::not_found, result.message);
  case Failure::ResultTooLarge:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::limit_exceeded, result.message);
  case Failure::None:
    break;
  }
  return CrossDomainReadOutcome::failure(
      CrossDomainReadErrorCode::backend_failure,
      "Relational provider returned an invalid outcome");
}

[[nodiscard]] CrossDomainReadOutcome
graphFailure(const graph::GraphTraversalOutcome &outcome) {
  using Code = graph::GraphTraversalErrorCode;
  switch (outcome.error->code) {
  case Code::invalid_request:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::invalid_request, outcome.error->message);
  case Code::tenant_mismatch:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::tenant_mismatch, outcome.error->message);
  case Code::forbidden:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::forbidden, outcome.error->message);
  case Code::authorization_stale:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::authorization_stale, outcome.error->message);
  case Code::provider_unavailable:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::provider_unavailable,
        outcome.error->message);
  case Code::missing_start:
  case Code::missing_target:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::not_found, outcome.error->message);
  case Code::limit_exceeded:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::limit_exceeded, outcome.error->message);
  case Code::cancelled:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::cancelled, outcome.error->message);
  case Code::deadline_exceeded:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::deadline_exceeded, outcome.error->message);
  case Code::malformed_graph:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::malformed_storage, outcome.error->message);
  case Code::backend_failure:
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure, outcome.error->message);
  }
  return CrossDomainReadOutcome::failure(
      CrossDomainReadErrorCode::backend_failure,
      "Graph provider returned an invalid outcome");
}

} // namespace

CrossDomainReadOutcome
CrossDomainReadOutcome::success(CrossDomainReadResult value) {
  return {std::move(value), std::nullopt};
}

CrossDomainReadOutcome
CrossDomainReadOutcome::failure(CrossDomainReadErrorCode code,
                                std::string message) {
  return {std::nullopt,
          CrossDomainReadError{code, std::move(message)}};
}

bool CrossDomainReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

CrossDomainReadOperation::CrossDomainReadOperation(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<server::TenantEntityOperationService> entity_operations,
    std::shared_ptr<server::ScopedVectorWriterRegistry> vector_registry,
    std::shared_ptr<graph::GraphTraversalOperation> graph_operation,
    std::string database_tenant_id,
    CrossDomainReadLimits limits)
    : storage_(std::move(storage)),
      entity_operations_(std::move(entity_operations)),
      vector_registry_(std::move(vector_registry)),
      graph_operation_(std::move(graph_operation)),
      database_tenant_id_(std::move(database_tenant_id)),
      limits_(limits) {}

CrossDomainReadOutcome CrossDomainReadOperation::execute(
    const CrossDomainReadContext &context,
    const CrossDomainReadRequest &request) const {
  try {
    return executeImpl(context, request);
  } catch (const std::exception&) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure,
        "Cross-domain read provider failed");
  } catch (...) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure,
        "Cross-domain read provider failed");
  }
}

CrossDomainReadOutcome CrossDomainReadOperation::executeImpl(
    const CrossDomainReadContext &context,
    const CrossDomainReadRequest &request) const {
  if (!validBoundedComponent(request.collection) ||
      !validBoundedComponent(request.primary_key) ||
      request.depth < 1 || request.depth > limits_.max_depth ||
      request.max_nodes == 0 || request.max_nodes > limits_.max_nodes) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::invalid_request,
        "Invalid cross-domain read request");
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::invalid_request,
        "Trusted principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  if (limits_.max_entity_bytes == 0 || limits_.max_nodes == 0 ||
      limits_.max_depth <= 0 || !storage_ || !entity_operations_ ||
      !vector_registry_ || !graph_operation_) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::provider_unavailable,
        "A cross-domain provider is unavailable");
  }

  const server::TenantEntityOperationService::Identity identity{
      context.principal, context.tenant_id,
      context.credential_revision_handle};
  server::TenantEntityOperationService::Result authorization_failure;
  auto authorization = entity_operations_->prepareReadAuthorization(
      identity, request.collection, authorization_failure);
  if (!authorization) {
    return entityFailure(authorization_failure);
  }
  const auto vector_binding = vector_registry_->lookup(
      context.tenant_id, request.collection);
  if (!vector_binding || !vector_binding->manager ||
      vector_binding->tenant_id != context.tenant_id ||
      vector_binding->collection != request.collection ||
      !vector_binding->manager->getNamespaceIdentity() ||
      vector_binding->manager->getNamespaceIdentity()->tenant_id !=
          context.tenant_id ||
      vector_binding->manager->getNamespaceIdentity()->collection !=
          request.collection) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::provider_unavailable,
        "Exact scoped vector provider is unavailable");
  }

  if (context.cancellation.stop_requested()) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::cancelled,
        "Cross-domain read was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::deadline_exceeded,
        "Cross-domain read deadline exceeded");
  }

  auto snapshot = storage_->createSnapshot();
  if (!snapshot) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure,
        "Common committed snapshot could not be established");
  }
#ifdef THEMIS_TEST_BUILD
  if (test_after_snapshot_) {
    test_after_snapshot_();
  }
#endif

  const auto entity_key =
      "rel:tenant:" + context.tenant_id + ":" + request.collection + ":" +
      request.primary_key;
  const auto entity_bytes = storage_->getChecked(
      snapshot.value(), entity_key, limits_.max_entity_bytes);
  if (!entity_bytes) {
    if (entity_bytes.error().code() ==
        errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED) {
      return CrossDomainReadOutcome::failure(
          CrossDomainReadErrorCode::limit_exceeded,
          entity_bytes.error().message());
    }
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure,
        "Relational snapshot read failed");
  }
  if (!entity_bytes.value()) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::not_found,
        "Tenant entity was not found");
  }
  std::string entity_json;
  try {
    const auto entity = BaseEntity::deserialize(
        request.primary_key, *entity_bytes.value());
    entity_json = entity.toJson();
  } catch (const std::exception&) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::malformed_storage,
        "Relational entity content is malformed");
  }

  const auto vector = vector_binding->manager->readVectorByPk(
      snapshot.value(), request.primary_key);
  if (!vector.first.ok) {
    if (vector.first.failure_kind ==
        VectorIndexManager::Status::FailureKind::publication_pending) {
      return CrossDomainReadOutcome::failure(
          CrossDomainReadErrorCode::provider_temporarily_unavailable,
          "Exact scoped vector provider is awaiting a transaction decision");
    }
    if (vector.first.failure_kind !=
        VectorIndexManager::Status::FailureKind::none &&
        (vector.first.message.find("decode") != std::string::npos ||
         vector.first.message.find("invalid") != std::string::npos ||
         vector.first.message.find("malformed") != std::string::npos)) {
      return CrossDomainReadOutcome::failure(
          CrossDomainReadErrorCode::malformed_storage,
          vector.first.message);
    }
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::backend_failure,
        vector.first.message);
  }
  if (!vector.second) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::not_found,
        "Exact scoped vector was not found");
  }

  const auto graph = graph_operation_->neighbours(
      {context.principal, context.tenant_id,
       context.credential_revision_handle, context.trace_context,
       context.deadline, context.cancellation},
      {request.primary_key, request.collection, request.depth, {},
       request.max_nodes},
      snapshot.value());
  if (!graph.succeeded()) {
    return graphFailure(graph);
  }

  // Revalidate the original authorization only after the entity and graph
  // operations have released their own publication fences. Holding nested
  // copies of the same non-recursive policy/credential fences self-deadlocks.
  // A change from the operation-entry snapshot discards every provider value.
  auto publication_lease =
      entity_operations_->acquireReadPublicationLease(*authorization);
  if (!publication_lease) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::authorization_stale,
        "Cross-domain read authorization became stale");
  }

  nlohmann::json entity_value;
  try {
    entity_value = nlohmann::json::parse(entity_json);
  } catch (const nlohmann::json::exception &) {
    return CrossDomainReadOutcome::failure(
        CrossDomainReadErrorCode::malformed_storage,
        "Relational entity JSON is malformed");
  }
  return CrossDomainReadOutcome::success(
      {request.collection, request.primary_key, std::move(entity_value),
       vector_binding->logical_index_name, *vector.second,
       std::move(*graph.result)});
}

} // namespace themis::query
