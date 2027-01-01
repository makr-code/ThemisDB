/**
 * @file graph_traversal_operation.cpp
 * @brief Authorized bounded graph traversal over GraphIndexManager.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "graph/graph_traversal_operation.h"

#include "index/graph_index.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "storage/base_entity.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <unordered_map>
#include <utility>

namespace themis::graph {
namespace {

constexpr std::size_t kMaxIdentifierBytes = 1024;
constexpr std::size_t kMaxEdgeTypeBytes = 128;
constexpr std::size_t kMaxNodeDocumentBytes = 64 * 1024;

[[nodiscard]] bool validComponent(std::string_view value,
                                  std::size_t maximum_bytes) {
  if (value.empty() || value.size() > maximum_bytes ||
      value.find(':') != std::string_view::npos) {
    return false;
  }
  for (std::size_t index = 0; index < value.size(); ++index) {
    const auto ch = static_cast<unsigned char>(value[index]);
    if (ch < 0x20 || ch == 0x7f) {
      return false;
    }
    if (ch == 0xc2 && index + 1 < value.size()) {
      const auto next = static_cast<unsigned char>(value[index + 1]);
      if (next >= 0x80 && next <= 0x9f) {
        return false;
      }
    }
  }
  return true;
}

[[nodiscard]] GraphTraversalOutcome
stopped(const GraphTraversalContext &context,
        std::chrono::steady_clock::time_point deadline) {
  if (context.cancellation.stop_requested()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::cancelled, "Graph traversal was cancelled");
  }
  if (std::chrono::steady_clock::now() >= deadline) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::deadline_exceeded,
        "Graph traversal deadline exceeded");
  }
  return GraphTraversalOutcome::success({});
}

[[nodiscard]] std::chrono::steady_clock::time_point
operationDeadline(const GraphTraversalContext &context,
                  const GraphTraversalLimits &limits) {
  auto deadline = std::chrono::steady_clock::now() + limits.timeout;
  if (context.deadline) {
    deadline = std::min(deadline, *context.deadline);
  }
  return deadline;
}

[[nodiscard]] GraphTraversalErrorCode
boundedError(GraphIndexManager::BoundedTraversalError error) {
  switch (error) {
  case GraphIndexManager::BoundedTraversalError::None:
    return GraphTraversalErrorCode::backend_failure;
  case GraphIndexManager::BoundedTraversalError::Input:
    return GraphTraversalErrorCode::invalid_request;
  case GraphIndexManager::BoundedTraversalError::MissingStart:
    return GraphTraversalErrorCode::missing_start;
  case GraphIndexManager::BoundedTraversalError::MissingTarget:
    return GraphTraversalErrorCode::missing_target;
  case GraphIndexManager::BoundedTraversalError::WorkLimit:
    return GraphTraversalErrorCode::limit_exceeded;
  case GraphIndexManager::BoundedTraversalError::Deadline:
    return GraphTraversalErrorCode::deadline_exceeded;
  case GraphIndexManager::BoundedTraversalError::Cancelled:
    return GraphTraversalErrorCode::cancelled;
  case GraphIndexManager::BoundedTraversalError::MalformedGraph:
    return GraphTraversalErrorCode::malformed_graph;
  case GraphIndexManager::BoundedTraversalError::StorageFailure:
    return GraphTraversalErrorCode::backend_failure;
  }
  return GraphTraversalErrorCode::backend_failure;
}

[[nodiscard]] GraphTraversalOutcome
providerFailure(const GraphIndexManager::Status &status,
                const GraphTraversalContext &context,
                std::chrono::steady_clock::time_point deadline) {
  if (context.cancellation.stop_requested()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::cancelled, "Graph traversal was cancelled");
  }
  if (std::chrono::steady_clock::now() >= deadline &&
      status.boundedTraversalError() !=
          GraphIndexManager::BoundedTraversalError::WorkLimit) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::deadline_exceeded,
        "Graph traversal deadline exceeded");
  }
  return GraphTraversalOutcome::failure(
      boundedError(status.boundedTraversalError()),
      "Bounded graph provider rejected the traversal");
}

[[nodiscard]] std::optional<nlohmann::json>
decodeNodeProperties(std::string_view node_id,
                     std::string_view serialized) {
  try {
    const auto bytes = std::vector<std::uint8_t>(
        serialized.begin(), serialized.end());
    const auto node = BaseEntity::deserialize(std::string(node_id), bytes);
    if (!node.isParseSuccessful() ||
        node.getFieldAsString("id") != std::string(node_id)) {
      return std::nullopt;
    }
    return nlohmann::json::parse(node.toJson());
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

[[nodiscard]] GraphTraversalOutcome
materializeResult(
    const std::shared_ptr<GraphIndexManager> &graph_index,
    const GraphTraversalContext &context, std::string_view collection,
    std::chrono::steady_clock::time_point deadline,
    const RocksDBWrapper::SnapshotHandle *snapshot,
    const GraphIndexManager::BoundedTraversalResult &provider,
    GraphTraversalResult result) {
  std::unordered_map<std::string, nlohmann::json> properties;
  for (const auto &node : provider.nodes) {
    if (const auto stop = stopped(context, deadline); !stop.succeeded()) {
      return stop;
    }
    const auto read = snapshot
        ? graph_index->readNodeDocument(
              *snapshot, node.vertexId, collection)
        : graph_index->readNodeDocument(node.vertexId, collection);
    if (!read.first.ok) {
      return GraphTraversalOutcome::failure(
          GraphTraversalErrorCode::backend_failure,
          "Graph node document read failed");
    }
    if (!read.second) {
      return GraphTraversalOutcome::failure(
          node.depth == 0 ? GraphTraversalErrorCode::missing_start
                          : GraphTraversalErrorCode::malformed_graph,
          node.depth == 0 ? "Graph start node was not found"
                          : "A traversed graph node document is missing");
    }
    if (read.second->size() > kMaxNodeDocumentBytes) {
      return GraphTraversalOutcome::failure(
          GraphTraversalErrorCode::limit_exceeded,
          "Graph node document exceeds the publication limit");
    }
    const std::string serialized(
        reinterpret_cast<const char *>(read.second->data()),
        read.second->size());
    auto decoded = decodeNodeProperties(node.vertexId, serialized);
    if (!decoded) {
      return GraphTraversalOutcome::failure(
          GraphTraversalErrorCode::malformed_graph,
          "A traversed graph node document is malformed");
    }
    properties.emplace(node.vertexId, std::move(*decoded));
  }

  result.nodes.reserve(provider.nodes.size());
  for (const auto &node : provider.nodes) {
    result.nodes.push_back(
        {node.vertexId, node.depth, node.parentVertexId,
         node.parentEdgeId, properties.at(node.vertexId)});
  }
  result.edges.reserve(provider.edges.size());
  for (const auto &edge : provider.edges) {
    result.edges.push_back(
        {edge.edgeId, edge.fromVertexId, edge.toVertexId, edge.type,
         edge.weight, edge.graphId});
  }
  result.edges_examined = provider.edgesExamined;
  result.hop_count = provider.edges.size();
  return GraphTraversalOutcome::success(std::move(result));
}

} // namespace

GraphTraversalOutcome GraphTraversalOutcome::success(
    GraphTraversalResult value) {
  return {std::move(value), std::nullopt};
}

GraphTraversalOutcome GraphTraversalOutcome::failure(
    GraphTraversalErrorCode code, std::string message) {
  return {std::nullopt,
          GraphTraversalError{code, std::move(message)}};
}

bool GraphTraversalOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

GraphTraversalOperation::GraphTraversalOperation(
    std::shared_ptr<GraphIndexManager> graph_index,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id, GraphTraversalLimits limits)
    : graph_index_(std::move(graph_index)),
      policy_engine_(std::move(policy_engine)),
      auth_(std::move(auth)),
      database_tenant_id_(std::move(database_tenant_id)),
      limits_(limits) {}

GraphTraversalOutcome GraphTraversalOperation::neighbours(
    const GraphTraversalContext &context,
    const GraphNeighboursRequest &request) const {
  return neighboursImpl(context, request, nullptr);
}

GraphTraversalOutcome GraphTraversalOperation::neighbours(
    const GraphTraversalContext &context,
    const GraphNeighboursRequest &request,
    const RocksDBWrapper::SnapshotHandle &snapshot) const {
  return neighboursImpl(context, request, &snapshot);
}

GraphTraversalOutcome GraphTraversalOperation::neighboursImpl(
    const GraphTraversalContext &context,
    const GraphNeighboursRequest &request,
    const RocksDBWrapper::SnapshotHandle *snapshot) const {
  if (!validComponent(request.node_id, kMaxIdentifierBytes) ||
      !validComponent(request.collection, kMaxIdentifierBytes) ||
      request.depth < 1 || request.depth > 5 ||
      request.max_nodes == 0 || request.max_nodes > 1000 ||
      request.edge_types.size() > 1 ||
      (!request.edge_types.empty() &&
       !validComponent(request.edge_types.front(), kMaxEdgeTypeBytes))) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::invalid_request,
        "Invalid graph traversal request");
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::invalid_request,
        "Trusted MCP principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  if (limits_.timeout <= std::chrono::milliseconds::zero() ||
      limits_.max_edges == 0) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::provider_unavailable,
        "Bounded graph execution limits are unavailable");
  }
  if (!graph_index_ || !policy_engine_ || !auth_) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::provider_unavailable,
        "Graph traversal provider is unavailable");
  }

  PolicyEngine::TenantCollectionGrant grant;
  try {
    const auto decision = policy_engine_->authorizeTenantCollection(
        context.principal, context.tenant_id, request.collection, "read");
    if (!decision.allowed || !decision.grant ||
        decision.grant->principal != context.principal ||
        decision.grant->tenant_id != context.tenant_id ||
        decision.grant->collection != request.collection ||
        decision.grant->action != "read") {
      return GraphTraversalOutcome::failure(
          GraphTraversalErrorCode::forbidden,
          "Exact tenant collection graph read permission denied");
    }
    grant = *decision.grant;
  } catch (const std::exception &) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::backend_failure,
        "Graph collection authorization failed");
  }

  auto policy_fence =
      policy_engine_->acquireTenantCollectionCommitFence(grant);
  if (!policy_fence) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::authorization_stale,
        "Graph collection authorization became stale");
  }
  std::optional<AuthMiddleware::CredentialCommitFence> credential_fence;
  try {
    credential_fence = auth_->acquireCredentialCommitFence(
        {{context.credential_revision_handle, context.principal,
          context.tenant_id, "data:read"}});
  } catch (const std::exception &) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::backend_failure,
        "Graph credential authorization failed");
  }
  if (!credential_fence) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::authorization_stale,
        "Graph credential is no longer current");
  }

  const auto deadline = operationDeadline(context, limits_);
  if (const auto stop = stopped(context, deadline); !stop.succeeded()) {
    return stop;
  }

  const auto rootRead = snapshot
      ? graph_index_->readNodeDocument(
            *snapshot, request.node_id, request.collection)
      : graph_index_->readNodeDocument(
            request.node_id, request.collection);
  if (!rootRead.first.ok) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::backend_failure,
        "Graph start node read failed");
  }
  if (!rootRead.second) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::missing_start,
        "Graph start node was not found");
  }
  if (rootRead.second->size() > kMaxNodeDocumentBytes) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::limit_exceeded,
        "Graph start node document exceeds the publication limit");
  }

  const auto timeout = std::chrono::duration_cast<std::chrono::milliseconds>(
      deadline - std::chrono::steady_clock::now());
  if (timeout <= std::chrono::milliseconds::zero()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::deadline_exceeded,
        "Graph traversal deadline exceeded");
  }
  const auto work_meter =
      [&context, deadline](std::size_t, std::size_t) {
        return !context.cancellation.stop_requested() &&
               std::chrono::steady_clock::now() < deadline;
      };
  const auto edge_type =
      request.edge_types.empty()
          ? std::string_view{}
          : std::string_view(request.edge_types.front());
  const auto traversal = snapshot
      ? graph_index_->boundedBfs(
            *snapshot, request.node_id, request.collection, request.depth,
            request.max_nodes, limits_.max_edges, timeout, edge_type,
            work_meter)
      : graph_index_->boundedBfs(
            request.node_id, request.collection, request.depth,
            request.max_nodes, limits_.max_edges, timeout, edge_type,
            work_meter);
  const auto &provider_status = traversal.first;
  const auto &provider = traversal.second;
  if (!provider_status.ok) {
    return providerFailure(provider_status, context, deadline);
  }
  GraphTraversalResult result;
  result.depth_reached = request.depth;
  result.found = true;
  return materializeResult(
      graph_index_, context, request.collection, deadline, snapshot, provider,
      std::move(result));
}

GraphTraversalOutcome GraphTraversalOperation::shortestPath(
    const GraphTraversalContext &context,
    const GraphShortestPathRequest &request) const {
  if (!validComponent(request.from_node, kMaxIdentifierBytes) ||
      !validComponent(request.to_node, kMaxIdentifierBytes) ||
      !validComponent(request.collection, kMaxIdentifierBytes) ||
      request.max_hops < 0 || request.max_hops > 10) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::invalid_request,
        "Invalid graph shortest-path request");
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::invalid_request,
        "Trusted MCP principal, tenant and credential revision are required");
  }
  if (database_tenant_id_.empty() ||
      context.tenant_id != database_tenant_id_) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::tenant_mismatch,
        "Verified tenant does not own this database");
  }
  if (limits_.timeout <= std::chrono::milliseconds::zero() ||
      limits_.max_edges == 0 || limits_.max_shortest_path_vertices == 0) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::provider_unavailable,
        "Bounded graph execution limits are unavailable");
  }
  if (!graph_index_ || !policy_engine_ || !auth_) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::provider_unavailable,
        "Graph traversal provider is unavailable");
  }

  PolicyEngine::TenantCollectionGrant grant;
  try {
    const auto decision = policy_engine_->authorizeTenantCollection(
        context.principal, context.tenant_id, request.collection, "read");
    if (!decision.allowed || !decision.grant ||
        decision.grant->principal != context.principal ||
        decision.grant->tenant_id != context.tenant_id ||
        decision.grant->collection != request.collection ||
        decision.grant->action != "read") {
      return GraphTraversalOutcome::failure(
          GraphTraversalErrorCode::forbidden,
          "Exact tenant collection graph read permission denied");
    }
    grant = *decision.grant;
  } catch (const std::exception &) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::backend_failure,
        "Graph collection authorization failed");
  }

  auto policy_fence =
      policy_engine_->acquireTenantCollectionCommitFence(grant);
  if (!policy_fence) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::authorization_stale,
        "Graph collection authorization became stale");
  }
  std::optional<AuthMiddleware::CredentialCommitFence> credential_fence;
  try {
    credential_fence = auth_->acquireCredentialCommitFence(
        {{context.credential_revision_handle, context.principal,
          context.tenant_id, "data:read"}});
  } catch (const std::exception &) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::backend_failure,
        "Graph credential authorization failed");
  }
  if (!credential_fence) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::authorization_stale,
        "Graph credential is no longer current");
  }

  const auto deadline = operationDeadline(context, limits_);
  if (const auto stop = stopped(context, deadline); !stop.succeeded()) {
    return stop;
  }
  const auto timeout = std::chrono::duration_cast<std::chrono::milliseconds>(
      deadline - std::chrono::steady_clock::now());
  if (timeout <= std::chrono::milliseconds::zero()) {
    return GraphTraversalOutcome::failure(
        GraphTraversalErrorCode::deadline_exceeded,
        "Graph traversal deadline exceeded");
  }
  const auto work_meter =
      [&context, deadline](std::size_t, std::size_t) {
        return !context.cancellation.stop_requested() &&
               std::chrono::steady_clock::now() < deadline;
      };
  const auto [provider_status, provider] = graph_index_->boundedShortestPath(
      request.from_node, request.to_node, request.collection,
      request.max_hops, limits_.max_shortest_path_vertices, limits_.max_edges,
      timeout, {}, work_meter);
  if (!provider_status.ok) {
    return providerFailure(provider_status, context, deadline);
  }

  GraphTraversalResult result;
  result.found = !provider.nodes.empty();
  return materializeResult(
      graph_index_, context, request.collection, deadline, nullptr, provider,
      std::move(result));
}

std::shared_ptr<GraphTraversalOperation> makeGraphTraversalOperation(
    std::shared_ptr<GraphIndexManager> graph_index,
    std::shared_ptr<PolicyEngine> policy_engine,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id, GraphTraversalLimits limits) {
  return std::make_shared<GraphTraversalOperation>(
      std::move(graph_index), std::move(policy_engine), std::move(auth),
      std::move(database_tenant_id), limits);
}

} // namespace themis::graph
