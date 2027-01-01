/**
 * @file graph_traversal_operation.h
 * @brief Typed bounded graph traversal operation for graph-owned MCP endpoints.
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
#include <vector>

#include <nlohmann/json.hpp>
#include "storage/rocksdb_wrapper.h"

namespace themis {

class AuthMiddleware;
class GraphIndexManager;
class PolicyEngine;

namespace graph {

/// @brief Host-selected ceilings for one graph traversal.
struct GraphTraversalLimits {
  /// @brief Maximum synchronous execution time.
  std::chrono::milliseconds timeout{30000};
  /// @brief Maximum adjacency entries examined for one request.
  std::size_t max_edges{65536};
  /// @brief Maximum discovered vertices for bounded shortest path.
  std::size_t max_shortest_path_vertices{4096};
};

/// @brief Trusted identity and cooperative stop state for one traversal.
struct GraphTraversalContext {
  std::string principal; ///< Verified non-empty principal.
  std::string tenant_id; ///< Verified database tenant.
  std::string credential_revision_handle; ///< Opaque current credential revision.
  std::string trace_context; ///< Correlation-only trace context.
  std::optional<std::chrono::steady_clock::time_point> deadline; ///< Optional tighter deadline.
  std::stop_token cancellation{}; ///< Cooperative provider stop token.
};

/// @brief Typed bounded neighbor request.
struct GraphNeighboursRequest {
  std::string node_id; ///< Exact source vertex identifier.
  std::string collection; ///< Exact graph/tenant collection.
  int depth{1}; ///< Provider-enforced BFS depth.
  std::vector<std::string> edge_types; ///< Zero or one exact edge type.
  std::size_t max_nodes{100}; ///< Provider-enforced vertex ceiling.
};

/// @brief Typed bounded shortest-path request.
struct GraphShortestPathRequest {
  std::string from_node; ///< Exact start vertex identifier.
  std::string to_node; ///< Exact target vertex identifier.
  std::string collection; ///< Exact graph/tenant collection.
  int max_hops{10}; ///< Provider-enforced path-edge ceiling.
};

/// @brief One published traversal vertex.
struct GraphTraversalNode {
  std::string id; ///< Exact vertex identifier.
  std::size_t depth{0}; ///< BFS or path depth.
  std::string parent_vertex_id; ///< Exact parent vertex, empty for root.
  std::string parent_edge_id; ///< Exact parent edge, empty for root.
  nlohmann::json properties{nlohmann::json::object()}; ///< Bounded node JSON.
};

/// @brief One exact traversal edge decoded by the bounded provider.
struct GraphTraversalEdge {
  std::string id; ///< Exact decoded edge identifier.
  std::string from; ///< Exact source endpoint.
  std::string to; ///< Exact target endpoint.
  std::string type; ///< Exact optional decoded edge type.
  double weight{1.0}; ///< Decoded edge weight or compatibility default.
  std::string graph_id; ///< Exact decoded graph scope.
};

/// @brief Complete bounded traversal data, never post-truncated.
struct GraphTraversalResult {
  std::vector<GraphTraversalNode> nodes; ///< Complete bounded node records.
  std::vector<GraphTraversalEdge> edges; ///< Complete bounded edge records.
  std::size_t edges_examined{0}; ///< Provider-reported edge candidates.
  std::size_t hop_count{0}; ///< Number of path edges.
  int depth_reached{0}; ///< Requested BFS depth on success.
  bool found{false}; ///< True for neighbors or a discovered target path.
};

/// @brief Stable failure categories exposed by the graph operation.
enum class GraphTraversalErrorCode {
  invalid_request,
  tenant_mismatch,
  forbidden,
  authorization_stale,
  provider_unavailable,
  missing_start,
  missing_target,
  limit_exceeded,
  cancelled,
  deadline_exceeded,
  malformed_graph,
  backend_failure
};

/// @brief Sanitized typed graph-operation failure.
struct GraphTraversalError {
  GraphTraversalErrorCode code; ///< Stable failure category.
  std::string message; ///< Sanitized diagnostic.
};

/// @brief One graph-operation success or failure, never both.
struct GraphTraversalOutcome {
  std::optional<GraphTraversalResult> result; ///< Present only on success.
  std::optional<GraphTraversalError> error; ///< Present only on failure.

  /// @brief Construct a value-owned success outcome.
  [[nodiscard]] static GraphTraversalOutcome
  success(GraphTraversalResult value);
  /// @brief Construct one typed failure outcome.
  [[nodiscard]] static GraphTraversalOutcome
  failure(GraphTraversalErrorCode code, std::string message);
  /// @brief Report true only for a valid result without an error.
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Canonical bounded graph traversal over one host-owned manager.
 * @note Composition supplies the exact GraphIndexManager, PolicyEngine,
 *       AuthMiddleware and database tenant. Provider access is preceded by an
 *       exact tenant/collection grant and retained credential/policy fences.
 *       The operation never invokes MCP tools, QueryEngine or AQL.
 */
class GraphTraversalOperation {
public:
  /**
   * @brief Compose an operation from exact host-owned collaborators.
   * @param graph_index Exact host graph provider.
   * @param policy_engine Exact host tenant/collection policy provider.
   * @param auth Exact host credential provider.
   * @param database_tenant_id Sole tenant owning this host database.
   * @param limits Startup-selected execution ceilings.
   */
  GraphTraversalOperation(std::shared_ptr<GraphIndexManager> graph_index,
                          std::shared_ptr<PolicyEngine> policy_engine,
                          std::shared_ptr<AuthMiddleware> auth,
                          std::string database_tenant_id,
                          GraphTraversalLimits limits = {});

  /// @brief Execute one authorized bounded BFS traversal.
  [[nodiscard]] GraphTraversalOutcome
  neighbours(const GraphTraversalContext &context,
             const GraphNeighboursRequest &request) const;
  [[nodiscard]] GraphTraversalOutcome
  neighbours(const GraphTraversalContext &context,
             const GraphNeighboursRequest &request,
             const RocksDBWrapper::SnapshotHandle &snapshot) const;

  /// @brief Execute one authorized bounded shortest-path traversal.
  [[nodiscard]] GraphTraversalOutcome
  shortestPath(const GraphTraversalContext &context,
               const GraphShortestPathRequest &request) const;

private:
  [[nodiscard]] GraphTraversalOutcome neighboursImpl(
      const GraphTraversalContext &context,
      const GraphNeighboursRequest &request,
      const RocksDBWrapper::SnapshotHandle *snapshot) const;
  std::shared_ptr<GraphIndexManager> graph_index_;
  std::shared_ptr<PolicyEngine> policy_engine_;
  std::shared_ptr<AuthMiddleware> auth_;
  std::string database_tenant_id_;
  GraphTraversalLimits limits_;
};

/// @brief Compose an operation from exact host-owned collaborators.
[[nodiscard]] std::shared_ptr<GraphTraversalOperation>
makeGraphTraversalOperation(std::shared_ptr<GraphIndexManager> graph_index,
                            std::shared_ptr<PolicyEngine> policy_engine,
                            std::shared_ptr<AuthMiddleware> auth,
                            std::string database_tenant_id,
                            GraphTraversalLimits limits = {});

} // namespace graph
} // namespace themis
