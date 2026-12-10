// Copyright 2026 ThemisDB Team
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "distributed_tensor/local_projection_publisher.h"
#include "storage/tensor_network_storage_engine.h"
#include "tensor/adapter_repository.h"
#include "tensor/tensor_fingerprint_graph.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace themis::distributed_tensor::detail {

// Host validates configuration and principal/tenant binding before calling.
/// @brief Loads the tenant adapter set from one RocksDB point-in-time snapshot.
/// @param db Open database wrapper whose lifetime covers graph construction and publication.
/// @param tenant_id Tenant scope; only matching adapter records are returned.
/// @return One tenant-filtered snapshot, or an empty snapshot if no tenant adapters exist.
/// @throws std::runtime_error if the backend rejects snapshot loading or a record is invalid.
/// @note This function is an internal startup helper. Callers must validate principal/tenant
///       authorization before invocation and keep the database open until publication completes.
inline std::vector<tensor::GgmlCoreDescriptor> loadStartupAdaptersSnapshot(
    const std::shared_ptr<RocksDBWrapper>& db, const std::string& tenant_id) {
    auto backend = std::make_shared<storage::RocksDBTensorBackend>(db);
    tensor::AdapterRepository repository(backend, tenant_id);
    return repository.loadAdaptersSnapshot();
}

// The database remains open throughout synchronous graph construction and publication.
/// @brief Builds and publishes a startup tensor projection from one captured adapter snapshot.
/// @param db Open database wrapper; it must remain alive for the complete synchronous operation.
/// @param shard_id Local shard identifier.
/// @param node_id Local node identifier.
/// @param max_fragment_bytes Maximum encoded artifact fragment size.
/// @param principal_id Verified RPC principal.
/// @param tenant_id Verified tenant scope.
/// @param source_id Operator-supplied source snapshot label.
/// @param domain Adapter domain used for graph projection.
/// @param model Query base model identifier.
/// @param top_k Maximum projected candidate count; must be greater than zero and bounded by the caller.
/// @param adapters Adapter snapshot previously returned by loadStartupAdaptersSnapshot().
/// @return Manifest for the atomically committed startup projection.
/// @throws std::runtime_error for invalid snapshot members, graph construction failures, or publication failure.
/// @note Graph construction and publication use only the supplied snapshot and do not re-read source adapters.
inline ArtifactManifest publishStartupProjection(
    const std::shared_ptr<RocksDBWrapper>& db, const std::string& shard_id,
    const std::string& node_id, uint64_t max_fragment_bytes,
    const std::string& principal_id, const std::string& tenant_id,
    const std::string& source_id, const std::string& domain,
    const std::string& model, std::size_t top_k,
    const std::vector<tensor::GgmlCoreDescriptor>& adapters) {
    tensor::TensorFingerprintGraph graph;
    for (const auto& adapter : adapters) {
        if (!adapter.valid || adapter.tenant_id != tenant_id ||
            !graph.addAdapter(adapter.adapter_key, adapter.train, adapter.domain,
                              adapter.base_model_id, adapter.tenant_id)) {
            throw std::runtime_error(
                "unable to construct a validated tenant adapter snapshot");
        }
    }
    LocalProjectionPublisher publisher(db, shard_id, node_id, max_fragment_bytes);
    return publisher.publishFromGraph(
        graph, principal_id, tenant_id, source_id, domain, model, top_k);
}

/// @brief Builds and publishes directly from a bounded tenant snapshot visitor.
/// @param db Open database wrapper kept alive until publication completes.
/// @param shard_id Local shard identifier.
/// @param node_id Local node identifier.
/// @param max_fragment_bytes Maximum encoded artifact fragment size.
/// @param principal_id Verified RPC principal.
/// @param tenant_id Verified tenant scope.
/// @param source_id Operator-supplied source snapshot label.
/// @param domain Adapter domain used for graph projection.
/// @param model Query base model identifier.
/// @param top_k Maximum projected candidate count.
/// @param limits Bounded storage and decoded-train limits with optional stop token.
/// @return Manifest for the atomically committed projection.
/// @throws std::runtime_error if snapshot reading, validation, graph construction,
///         or publication fails. No publication occurs from an incomplete snapshot.
/// @note Only one serialized adapter record and its decoded train are materialized
///       at a time. The logical decoded-byte limits exclude allocator overhead
///       and graph-derived metadata, so they are not an RSS ceiling.
inline ArtifactManifest publishStartupProjectionFromRepository(
    const std::shared_ptr<RocksDBWrapper>& db, const std::string& shard_id,
    const std::string& node_id, uint64_t max_fragment_bytes,
    const std::string& principal_id, const std::string& tenant_id,
    const std::string& source_id, const std::string& domain,
    const std::string& model, std::size_t top_k,
    const tensor::AdapterSnapshotLimits& limits = {}) {
    auto backend = std::make_shared<storage::RocksDBTensorBackend>(db);
    tensor::AdapterRepository repository(backend, tenant_id);
    tensor::TensorFingerprintGraph graph;
    repository.forEachAdapterSnapshot(
        limits, [&](tensor::GgmlCoreDescriptor&& adapter) {
            if (!adapter.valid || adapter.tenant_id != tenant_id ||
                !graph.addAdapter(adapter.adapter_key, adapter.train, adapter.domain,
                                  adapter.base_model_id, adapter.tenant_id)) {
                throw std::runtime_error(
                    "unable to construct a validated tenant adapter snapshot");
            }
        });
    if (limits.storage.stop_token.stop_requested()) {
        throw std::runtime_error(
            "startup tensor projection refresh cancelled before publication");
    }
    LocalProjectionPublisher publisher(db, shard_id, node_id, max_fragment_bytes);
    return publisher.publishFromGraph(
        graph, principal_id, tenant_id, source_id, domain, model, top_k);
}

/// @brief Loads a fresh tenant snapshot and synchronously publishes the current projection.
/// @param db Open database wrapper kept alive for snapshot, graph, and publication.
/// @param shard_id Local shard identifier.
/// @param node_id Local node identifier.
/// @param max_fragment_bytes Maximum encoded artifact fragment size.
/// @param principal_id Verified RPC principal.
/// @param tenant_id Verified tenant scope.
/// @param source_id Operator-supplied source snapshot label.
/// @param domain Adapter domain used for graph projection.
/// @param model Query base model identifier.
/// @param top_k Maximum projected candidate count.
/// @param limits Bounded storage and decoded-train limits with optional stop token.
/// @return Manifest for the atomically published current snapshot.
/// @throws std::runtime_error if snapshot loading or publication fails.
/// @note This helper deliberately performs one new point-in-time snapshot and does
///       not retain adapter state between refresh cycles.
inline ArtifactManifest refreshStartupProjection(
      const std::shared_ptr<RocksDBWrapper>& db, const std::string& shard_id,
      const std::string& node_id, uint64_t max_fragment_bytes,
      const std::string& principal_id, const std::string& tenant_id,
      const std::string& source_id, const std::string& domain,
      const std::string& model, std::size_t top_k,
      const tensor::AdapterSnapshotLimits& limits = {}) {
    return publishStartupProjectionFromRepository(
        db, shard_id, node_id, max_fragment_bytes, principal_id, tenant_id,
        source_id, domain, model, top_k, limits);
}

}  // namespace themis::distributed_tensor::detail
