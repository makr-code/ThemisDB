/**
 * @file tensor_index_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 94/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include "tensor/tensor_index.h"
#include "tensor/tensor_mmap_bridge.h"
#include "storage/tensor_router.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis {

// Forward declarations
class RocksDBWrapper;

namespace tensor {

// ============================================================================
// IndexHandle — lightweight descriptor returned by createIndex / getIndex
// ============================================================================

struct IndexHandle {
    std::string tenant_id = {};
    std::string collection = {};
    std::string field = {};
    storage::TensorRouter::Route route; ///< TENSOR_TRAIN, HNSW, or HYBRID
    ITensorIndex* index = nullptr;       ///< Owned by TensorIndexManager

    /**
     * @brief Return an unambiguous registry key for this index scope.
     * @return Length-prefixed tenant, collection, and field identity.
     */
    [[nodiscard]] std::string key() const {
        return "__ttmgr__:" + std::to_string(tenant_id.size()) + ":" + tenant_id +
               ":" + std::to_string(collection.size()) + ":" + collection +
               ":" + std::to_string(field.size()) + ":" + field;
    }
};

// ============================================================================
// TensorIndexManager
// ============================================================================

/**
 * @brief Module-level lifecycle manager for ITensorIndex instances.
 *
 * ### Typical usage
 * ```cpp
 * auto mgr = TensorIndexManager::create(db);
 *
 * // Phase-1: decide routing
 * auto route = mgr->routeFor("tenant1", "llm_weights", "attention_k", 4096, 1e6);
 *
 * // Phase-2: create and use index
 * auto* idx = mgr->createIndex("tenant1", "llm_weights", "attention_k");
 * idx->addFlat(42, vec.data(), 4096);
 * auto results = idx->searchFlat(query.data(), 4096, 10);
 * ```
 */
class TensorIndexManager {
public:
    /// @brief Factory — creates a manager backed by the supplied RocksDB instance.
    static std::shared_ptr<TensorIndexManager>
        create(std::shared_ptr<RocksDBWrapper> db);

    ~TensorIndexManager();

    // ------------------------------------------------------------------
    // Routing decision (delegates to TensorRouter)
    // ------------------------------------------------------------------

    /**
     * @brief Ask the router whether data should use TT, HNSW, or HYBRID.
     *
     * @param tenant_id   Tenant namespace.
     * @param collection  Collection / table name.
     * @param field       Field / column name.
     * @param dim         Vector dimension.
     * @param num_vectors Estimated number of vectors.
     * @return            Routing decision (includes κ compressibility estimate).
     */
    storage::TensorRouter::Route routeFor(const std::string& tenant_id,
                                          const std::string& collection,
                                          const std::string& field,
                                          size_t dim,
                                          size_t num_vectors) const;

    // ------------------------------------------------------------------
    // Index lifecycle
    // ------------------------------------------------------------------

    /**
     * @brief Create (or open existing) TT index for a collection field.
     *
     * Applies the dimension-derived route. Low/moderate-dimensional routes use
     * `HnswTTBridge`; large compressible dimensions use `FlatTensorIndex`.
     * If a data directory is set, the route-specific versioned snapshot is
     * loaded. Corrupt snapshots, populated snapshots incompatible with the
     * configured dimension, and ambiguous legacy layouts cause creation to
     * fail rather than exposing an empty index. Empty snapshots retain the
     * dimension supplied when the index is created.
     *
     * @param tenant_id  Tenant namespace.
     * @param collection Collection / table name.
     * @param field      Field / column name.
     * @param dim        Expected flat-vector dimension. Non-zero values apply
     *                   the manager's dimension-derived route.
     * @param max_rank   Max TT bond dimension for addFlat()/searchFlat();
     *                   0 = uncapped.
     * @param epsilon    TT-SVD relative tolerance; must be finite and in (0, 1).
     * @return Pointer to the ITensorIndex (owned by this manager, valid until
     *         dropIndex()/dropTenantIndexes() or manager destruction), or
     *         nullptr if parameters are invalid or persisted data cannot be
     *         restored. If the index already exists,
     *         the existing instance is returned and @p max_rank / @p epsilon
     *         are ignored.
     * @note Thread-safe. At most 256 creations run concurrently; further
     *       callers spin-yield until a slot is free.
     */
    ITensorIndex* createIndex(const std::string& tenant_id,
                               const std::string& collection,
                               const std::string& field,
                               size_t dim = 0,
                               size_t max_rank = 32,
                               double epsilon = 0.01);

    /**
     * @brief Retrieve an existing index without creating.
     *
     * @return Pointer, or nullptr if not found.
     */
    ITensorIndex* getIndex(const std::string& tenant_id,
                            const std::string& collection,
                            const std::string& field) const;

    /**
     * @brief Drop an index and delete its persisted data.
     *
     * @return true on success; false if not found or persisted-file deletion
     *         failed. On deletion failure the live index remains registered.
     */
    bool dropIndex(const std::string& tenant_id,
                   const std::string& collection,
                   const std::string& field);

    /**
     * @brief Drop all indexes and persisted state belonging to a tenant.
     * @param tenant_id Tenant namespace.
     */
    void dropTenantIndexes(const std::string& tenant_id);

    /**
     * @brief Drop tenant indexes and report whether persistent cleanup succeeded.
     * @param tenant_id Tenant namespace.
     * @return true when file and database state was removed; false when
     *         filesystem or database deletion failed.
     * @throws std::runtime_error if the backing database scan fails.
     * @note Matching database keys are deleted in one atomic WriteBatch, but
     *       filesystem, database, and in-memory cleanup do not share a
     *       transaction. Retry deletion after a reported failure.
     */
    [[nodiscard]] bool tryDropTenantIndexes(const std::string& tenant_id);

    // ------------------------------------------------------------------
    // Introspection
    // ------------------------------------------------------------------

    /// List all (tenant, collection, field) triples managed.
    std::vector<IndexHandle> listIndexes() const;

    /// List indexes for a specific tenant.
    std::vector<IndexHandle> listIndexes(const std::string& tenant_id) const;

    /// Aggregate statistics across all TT indexes.
    TensorIndexStats aggregateStats() const;

    // ------------------------------------------------------------------
    // Zero-Copy GGML bridge integration point
    // ------------------------------------------------------------------

    /**
     * @brief Pin TT-core pages in RAM and return an RAII bridge object.
     *
     * Each TT-core for the requested vector is placed into a dedicated
     * `mmap(MAP_ANONYMOUS|MAP_PRIVATE)` region and locked via `mlock()`.
     * The returned `TensorMmapBridge` owns all regions; its destructor
     * calls `munlock()` + `munmap()` automatically.
     *
     * Clients should store the bridge object alive as long as any pointer
     * from `bridge->slices()` is being used (e.g. by a GGML graph node).
     * The lookup and copy are serialized against manager drop operations;
     * the returned bridge remains valid after its source index is dropped.
     *
     * @param tenant_id   Tenant namespace.
     * @param collection  Collection name.
     * @param field       Field name.
     * @param id          Vector ID.
     * @return            Owning bridge; nullptr if the index or vector does not
     *                    exist.
     *
     * @note STUB #176 — currently uses MAP_ANONYMOUS + memcpy.
     *   Real zero-copy (MAP_SHARED on RocksDB SST pages) is deferred to
     *   Q1 2027 (see `src/tensor/FUTURE_ENHANCEMENTS.md`).
     */
    [[nodiscard]] std::unique_ptr<TensorMmapBridge>
        mapCores(const std::string& tenant_id,
                 const std::string& collection,
                 const std::string& field,
                 int64_t id) const;

    /**
     * @brief Raw-pointer variant (kept for backward compatibility).
     *
     * Prefer `mapCores()` for new code. This legacy helper now builds on
     * `mapCores()` internally and caches a pinned bridge per vector ID so
     * returned pointers remain valid independently of index mutation.
     *
     * @param tenant_id Tenant namespace.
     * @param collection Collection / table name.
     * @param field Field / column name.
     * @param id Vector ID.
     * @return Borrowed TT-core pointers paired with their byte lengths, or an
     *         empty vector when the vector is missing or has no mapped slices.
     * @note Pointers are backed by this manager's legacy bridge cache. Cache
     *       eviction or manager destruction invalidates them; prefer mapCores()
     *       when an explicit owning lifetime is required.
     * @deprecated Use mapCores() instead.
     *
     * @note Legacy compatibility path:
     * returns raw pointers but keeps the underlying mmap bridge cached so
     * pointer data remains stable across index mutations.
     */
    [[deprecated("Use mapCores() for safe mmap-pinned TT-core access (stub #277 resolved)")]]
    std::vector<std::pair<const float*, size_t>>
        ggmlCorePtrs(const std::string& tenant_id,
                     const std::string& collection,
                     const std::string& field,
                     int64_t id) const;

    // ------------------------------------------------------------------
    // File-based persistence
    // ------------------------------------------------------------------

    /**
     * @brief Configure the directory used to persist index files.
     *
     * When set, `createIndex()` restores a Flat TT index from
     * `<data_dir>/v2/<tenant>/<collection>/<field>.ttidx` or a hybrid HNSW-TT
     * index from the `.htb` sibling. `dropIndex()` removes the matching route
     * file. Components are encoded independently,
     * so punctuation and tenant boundaries cannot alias. Snapshots from the
     * previous flat layout are not migrated because their scope cannot be
     * established safely; rebuild those indexes from source data.
     * Call `flushAll()` to atomically replace all in-memory index snapshots.
     *
     * @param dir  Absolute or relative base path; snapshot subdirectories are
     *             created by `flushAll()`.
     */
    void setDataDir(const std::string& dir);

    /**
     * @brief Save all currently loaded indexes to their respective files.
     *
     * Returns the number of indexes successfully saved.
     */
    size_t flushAll();

private:
    explicit TensorIndexManager(std::shared_ptr<RocksDBWrapper> db);

    /// Derive the versioned, collision-free path for an index.
    std::string indexFilePath(const IndexHandle& handle) const;
    /// Locate an old flat-layout snapshot only to reject unsafe implicit restore.
    std::string legacyIndexFilePath(const IndexHandle& handle) const;
    /// Return the versioned directory containing all snapshots for a tenant.
    std::string tenantDataDir(const std::string& tenant_id) const;

    std::shared_ptr<RocksDBWrapper> db_;
    std::string                     data_dir_;

    // Serializes restore, atomic snapshot replacement, data-dir changes and drops.
    mutable std::mutex persistence_mutex_;
    mutable std::shared_mutex registry_mutex_;
    std::unordered_map<std::string, std::unique_ptr<ITensorIndex>> indexes_;
    std::unordered_map<std::string, IndexHandle>                    handles_;

    mutable std::mutex legacy_bridge_mutex_;
    mutable std::unordered_map<std::string, std::shared_ptr<TensorMmapBridge>> legacy_bridge_cache_;
    
    // Concurrent workload hardening (Block A1)
    mutable std::atomic<size_t> pending_operations_{0};  ///< Track in-flight index creation operations
};

} // namespace tensor
} // namespace themis
