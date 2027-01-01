/**
 * @file cross_domain_read_operation.h
 * @brief Authorized all-or-error relational/vector/graph read operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include "graph/graph_traversal_operation.h"
#include "server/tenant_entity_operation_service.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>
#include <functional>

#include <nlohmann/json.hpp>

namespace themis::server {
class ScopedVectorWriterRegistry;
}
namespace themis { class RocksDBWrapper; }

namespace themis::query {

/// @brief Startup-selected bounds for one cross-domain host read.
struct CrossDomainReadLimits {
  std::size_t max_entity_bytes = 256 * 1024;
  std::size_t max_nodes = 100;
  int max_depth = 1;
};

/// @brief Trusted host identity and request termination state.
struct CrossDomainReadContext {
  std::string principal;
  std::string tenant_id;
  std::string credential_revision_handle;
  std::string trace_context;
  std::optional<std::chrono::steady_clock::time_point> deadline;
  std::stop_token cancellation{};
};

/// @brief Request identities; owner and tenant are intentionally absent.
struct CrossDomainReadRequest {
  std::string collection;
  std::string primary_key;
  int depth = 1;
  std::size_t max_nodes = 100;
};

/// @brief Complete cross-domain value, published only when every domain succeeds.
struct CrossDomainReadResult {
  std::string collection;
  std::string primary_key;
  nlohmann::json entity;
  std::string vector_index_name;
  std::vector<float> vector;
  graph::GraphTraversalResult graph;
};

enum class CrossDomainReadErrorCode {
  invalid_request,
  tenant_mismatch,
  forbidden,
  authorization_stale,
  provider_unavailable,
  provider_temporarily_unavailable,
  not_found,
  cancelled,
  deadline_exceeded,
  limit_exceeded,
  malformed_storage,
  backend_failure
};

struct CrossDomainReadError {
  CrossDomainReadErrorCode code;
  std::string message;
};

struct CrossDomainReadOutcome {
  std::optional<CrossDomainReadResult> result;
  std::optional<CrossDomainReadError> error;

  [[nodiscard]] static CrossDomainReadOutcome success(CrossDomainReadResult value);
  [[nodiscard]] static CrossDomainReadOutcome
  failure(CrossDomainReadErrorCode code, std::string message);
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief One exact authorized relational/vector/graph read.
 *
 * The collection is authorized once, then one RocksDB committed snapshot is
 * captured and used for relational, exact scoped-vector and graph reads.
 * Authorization is revalidated before publication. No global lookup, inferred
 * owner, fallback provider, separate provider snapshot, or partial result is
 * used.
 */
class CrossDomainReadOperation {
public:
  CrossDomainReadOperation(
      std::shared_ptr<RocksDBWrapper> storage,
      std::shared_ptr<server::TenantEntityOperationService> entity_operations,
      std::shared_ptr<server::ScopedVectorWriterRegistry> vector_registry,
      std::shared_ptr<graph::GraphTraversalOperation> graph_operation,
      std::string database_tenant_id,
      CrossDomainReadLimits limits = {});

  [[nodiscard]] CrossDomainReadOutcome
  execute(const CrossDomainReadContext &context,
          const CrossDomainReadRequest &request) const;

private:
  [[nodiscard]] CrossDomainReadOutcome
  executeImpl(const CrossDomainReadContext &context,
              const CrossDomainReadRequest &request) const;
  std::shared_ptr<RocksDBWrapper> storage_;
  std::shared_ptr<server::TenantEntityOperationService> entity_operations_;
  std::shared_ptr<server::ScopedVectorWriterRegistry> vector_registry_;
  std::shared_ptr<graph::GraphTraversalOperation> graph_operation_;
  std::string database_tenant_id_;
  CrossDomainReadLimits limits_;
#ifdef THEMIS_TEST_BUILD
  std::function<void()> test_after_snapshot_;
public:
  void setTestAfterSnapshot(std::function<void()> callback) {
    test_after_snapshot_ = std::move(callback);
  }
#endif
};

} // namespace themis::query
