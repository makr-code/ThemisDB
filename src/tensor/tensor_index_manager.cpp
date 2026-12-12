/**
 * @file tensor_index_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 93/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "tensor/tensor_index_manager.h"
#include "tensor_index_internal.h"
#include "tensor/hnsw_tt_bridge.h"
#include "tensor/tensor_mmap_bridge.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <shared_mutex>
#include <stdexcept>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace themis {
namespace tensor {

namespace {
[[nodiscard]] std::string encodePathComponent(const std::string& value) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string encoded = "x";
    encoded.reserve(1 + value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(kHex[byte >> 4]);
        encoded.push_back(kHex[byte & 0x0f]);
    }
    return encoded;
}

[[nodiscard]] std::string indexTenantPrefix(const std::string& tenant_id) {
    return "__ttmgr__:" + std::to_string(tenant_id.size()) + ":" + tenant_id + ":";
}

[[nodiscard]] std::string makeLegacyBridgeKey(const std::string& tenant_id,
                                              const std::string& collection,
                                              const std::string& field,
                                              int64_t id) {
    IndexHandle handle;
    handle.tenant_id = tenant_id;
    handle.collection = collection;
    handle.field = field;
    return handle.key() + ":" + std::to_string(id);
}

[[nodiscard]] std::error_code replaceSnapshotAtomically(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination) {
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), destination.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    return {};
#else
    std::error_code error;
    std::filesystem::rename(temporary, destination, error);
    return error;
#endif
}

// Bounded concurrency control for concurrent workload hardening
constexpr size_t kMaxConcurrentCreates = 256;
constexpr size_t kMaxLegacyCacheSize   = 1000;
}

// ============================================================================
// TensorIndexManager — implementation
// ============================================================================

// static factory
std::shared_ptr<TensorIndexManager>
TensorIndexManager::create(std::shared_ptr<RocksDBWrapper> db) {
    return std::shared_ptr<TensorIndexManager>(
        new TensorIndexManager(std::move(db)));
}

TensorIndexManager::TensorIndexManager(std::shared_ptr<RocksDBWrapper> db)
    : db_(std::move(db)) {}

TensorIndexManager::~TensorIndexManager() = default;

// -----------------------------------------------------------------------
// Routing decision
// -----------------------------------------------------------------------

storage::TensorRouter::Route
TensorIndexManager::routeFor(const std::string& /*tenant_id*/,
                              const std::string& /*collection*/,
                              const std::string& /*field*/,
                              size_t dim,
                              size_t num_vectors) const {
    // Use the static heuristic (no TT-SVD pilot; no engine required).
    // κ estimates are dimension-derived following HNSW_FAISS_TT_BOUNDARY_ANALYSIS §3.2:
    //   dim ≥ 4096 → κ ≈ 4.5  (LLM attention, geodata — very compressible)
    //   dim ≥ 1024 → κ ≈ 1.5  (dense embeddings — moderately compressible)
    //   dim  < 1024 → κ ≈ 1.2  (low-dim / sparse — unlikely to compress well)
    storage::TensorRouter::DataProfile p;
    p.dim            = dim;
    p.num_vectors    = num_vectors;
    p.kappa_estimate = (dim >= 4096) ? 4.5 : (dim >= 1024 ? 1.5 : 1.2);
    return storage::TensorRouter::decide(p);
}

// -----------------------------------------------------------------------
// Index lifecycle
// -----------------------------------------------------------------------

/**
 * @brief Create Index.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] collection Input parameter.
 * @param[in] field Input parameter.
 * @param[in] size_t Input parameter.
 * @param[in] size_t Input parameter.
 * @param[in] double Input parameter.
 * @return Pointer to the result.
 * @details Calls: load(), std::this_thread::yield(), fetch_add(), OpGuard(), fetch_sub(), rlock(), find(), key().
 */
ITensorIndex* TensorIndexManager::createIndex(const std::string& tenant_id,
                                               const std::string& collection,
                                               const std::string& field,
                                               size_t dim,
                                               size_t max_rank,
                                               double epsilon) {
    // Validate before taking a concurrency slot so invalid requests fail fast.
    std::unique_ptr<ITensorIndex> candidate;
    try {
        if (!std::isfinite(epsilon) || epsilon <= 0.0 || epsilon >= 1.0) {
            throw std::invalid_argument(
                "TensorIndexManager::createIndex: epsilon must be finite and in (0, 1)");
        }
        if (dim == 0) {
            candidate = createFlatTensorIndex(max_rank, epsilon);
        } else {
            const storage::TensorRouter::Route route =
                routeFor(tenant_id, collection, field, dim, 1);
            if (route == storage::TensorRouter::Route::TENSOR_TRAIN) {
                candidate = detail::createFlatTensorIndexWithDimension(
                    max_rank, epsilon, dim);
            } else {
                HnswTTConfig config;
                config.max_tt_rank = max_rank;
                config.epsilon = epsilon;
                candidate = std::make_unique<HnswTTBridge>(config, dim);
            }
        }
    } catch (const std::invalid_argument& e) {
        THEMIS_WARN("TensorIndexManager::createIndex: rejected parameters: {}", e.what());
        return nullptr;
    }

    // Bounded concurrency control: wait if too many creates in flight.
    // Check and increment must be one atomic step, otherwise concurrent
    // callers can all observe "below limit" and overshoot it.
    // The registry lookup and insertion must also be serialized so multiple
    // threads requesting the same key receive the same singleton object instead
    // of racing to create and publish distinct instances.
    size_t inflight = pending_operations_.load(std::memory_order_relaxed);
    for (;;) {
        if (inflight >= kMaxConcurrentCreates) {
            std::this_thread::yield();
            inflight = pending_operations_.load(std::memory_order_relaxed);
            continue;
        }
        if (pending_operations_.compare_exchange_weak(inflight, inflight + 1,
                                                      std::memory_order_acquire,
                                                      std::memory_order_relaxed)) {
            break;
        }
    }

    struct OpGuard {
        std::atomic<size_t>& op_count;
        ~OpGuard() { op_count.fetch_sub(1, std::memory_order_release); }
    } op_guard{pending_operations_};

    std::lock_guard persistence_lock(persistence_mutex_);
    IndexHandle h;
    h.tenant_id  = tenant_id;
    h.collection = collection;
    h.field      = field;
    h.route      = dim == 0
        ? storage::TensorRouter::Route::TENSOR_TRAIN
        : routeFor(tenant_id, collection, field, dim, 1);

    std::unique_lock wlock(registry_mutex_);
    auto it = indexes_.find(h.key());
    if (it != indexes_.end()) {
        return it->second.get();
    }

    auto idx = std::move(candidate);

    // Restore only from the unambiguous versioned layout.
    if (!data_dir_.empty()) {
        const std::string path = indexFilePath(h);
        const std::string alternate_path =
            std::filesystem::path(path)
                .replace_extension(h.route == storage::TensorRouter::Route::TENSOR_TRAIN
                                       ? ".htb"
                                       : ".ttidx")
                .string();
        std::error_code ec;
        const bool snapshot_exists = std::filesystem::exists(path, ec);
        if (ec) {
            THEMIS_WARN("TensorIndexManager: could not inspect snapshot '{}': {}",
                        path, ec.message());
            return nullptr;
        }
        ec.clear();
        const bool alternate_exists = std::filesystem::exists(alternate_path, ec);
        if (ec) {
            THEMIS_WARN("TensorIndexManager: could not inspect alternate snapshot '{}': {}",
                        alternate_path, ec.message());
            return nullptr;
        }
        if (alternate_exists) {
            THEMIS_WARN("TensorIndexManager: refusing ambiguous route snapshots '{}' and '{}'; rebuild the index with an explicit route",
                        path, alternate_path);
            return nullptr;
        }
        if (snapshot_exists) {
            if (!idx->load(path)) {
                THEMIS_WARN("TensorIndexManager: refusing to register index after failed restore from '{}'",
                            path);
                return nullptr;
            }
        } else {
            const std::string legacy_path = legacyIndexFilePath(h);
            ec.clear();
            if (std::filesystem::exists(legacy_path, ec)) {
                THEMIS_WARN("TensorIndexManager: refusing ambiguous legacy snapshot '{}'; rebuild the index from source data",
                            legacy_path);
                return nullptr;
            }
            if (ec) {
                THEMIS_WARN("TensorIndexManager: could not inspect legacy snapshot '{}': {}",
                            legacy_path, ec.message());
                return nullptr;
            }
        }
    }

    ITensorIndex* raw = idx.get();
    h.index = raw;
    indexes_.emplace(h.key(), std::move(idx));
    handles_.emplace(h.key(), std::move(h));
    return raw;
}

ITensorIndex* TensorIndexManager::getIndex(const std::string& tenant_id,
                                             const std::string& collection,
                                             const std::string& field) const {
    IndexHandle probe;
    probe.tenant_id  = tenant_id;
    probe.collection = collection;
    probe.field      = field;

    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(registry_mutex_);
    auto it = indexes_.find(probe.key());
    return (it != indexes_.end()) ? it->second.get() : nullptr;
}

/**
 * @brief Drop Index.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] collection Input parameter.
 * @param[in] field Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), erase(), key(), empty(), indexFilePath(), std::filesystem::remove(), THEMIS_WARN(), message().
 */
bool TensorIndexManager::dropIndex(const std::string& tenant_id,
                                    const std::string& collection,
                                    const std::string& field) {
    IndexHandle probe;
    probe.tenant_id  = tenant_id;
    probe.collection = collection;
    probe.field      = field;

    std::lock_guard persistence_lock(persistence_mutex_);
    {
        std::unique_lock lock(registry_mutex_);
        auto it = indexes_.find(probe.key());
        if (it == indexes_.end()) {
            return false;
        }
        auto handle_it = handles_.find(probe.key());
        if (handle_it != handles_.end()) {
            probe.route = handle_it->second.route;
        }

        if (!data_dir_.empty()) {
            const std::string legacy_path = legacyIndexFilePath(probe);
            std::error_code ec;
            if (std::filesystem::exists(legacy_path, ec)) {
                THEMIS_WARN("TensorIndexManager: refusing index drop while ambiguous legacy snapshot '{}' remains",
                            legacy_path);
                return false;
            }
            if (ec) {
                THEMIS_WARN("TensorIndexManager: could not inspect legacy snapshot '{}': {}",
                            legacy_path, ec.message());
                return false;
            }

            const std::string path = indexFilePath(probe);
            ec.clear();
            std::filesystem::remove(path, ec);
            if (ec) {
                THEMIS_WARN("TensorIndexManager: could not remove index file '{}': {}",
                            path, ec.message());
                return false;
            }
            const std::string alternate_path =
                std::filesystem::path(path)
                    .replace_extension(probe.route ==
                                               storage::TensorRouter::Route::TENSOR_TRAIN
                                           ? ".htb"
                                           : ".ttidx")
                    .string();
            ec.clear();
            std::filesystem::remove(alternate_path, ec);
            if (ec) {
                THEMIS_WARN("TensorIndexManager: could not remove alternate index file '{}': {}",
                            alternate_path, ec.message());
                return false;
            }
        }

        indexes_.erase(it);
        handles_.erase(probe.key());
    }

    {
        std::lock_guard<std::mutex> lock(legacy_bridge_mutex_);
        const std::string prefix = probe.key() + ":";
        for (auto it = legacy_bridge_cache_.begin(); it != legacy_bridge_cache_.end();) {
            if (it->first.rfind(prefix, 0) == 0) {
                it = legacy_bridge_cache_.erase(it);
            } else {
                ++it;
            }
        }
    }

    return true;
}

/**
 * @brief Drop Tenant Indexes.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: lock(), begin(), end(), substr(), size(), erase(),
 *          scanPrefixChecked(), createWriteBatch(), emplace_back().
 */
void TensorIndexManager::dropTenantIndexes(const std::string& tenant_id) {
    (void)tryDropTenantIndexes(tenant_id);
}

bool TensorIndexManager::tryDropTenantIndexes(const std::string& tenant_id) {
    std::lock_guard persistence_lock(persistence_mutex_);
    const std::string prefix = indexTenantPrefix(tenant_id);
    std::vector<std::string> to_del;

    if (!data_dir_.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(data_dir_, ec) && !ec) {
            for (const auto& entry : std::filesystem::directory_iterator(data_dir_, ec)) {
                if (ec) {
                    break;
                }
                if (entry.path().extension() == ".ttidx") {
                    THEMIS_WARN("TensorIndexManager: refusing tenant drop while unscoped legacy snapshot '{}' remains",
                                entry.path().string());
                    return false;
                }
            }
        }
        if (ec) {
            THEMIS_WARN("TensorIndexManager: could not inspect data directory '{}': {}",
                        data_dir_, ec.message());
            return false;
        }
    }

    // Purge persisted TT data from RocksDB when a backing store is available.
    // Two key prefixes are cleaned up:
    //   __ttmgr__:<tenant-length>:<tenant>: — index handle / metadata rows
    //   __ttidx__:<tenant>:  — serialised core rows (key schema §TTI)
    if (db_) {
        const std::string idx_prefix = "__ttidx__:" + tenant_id + ":";

        for (const auto& pfx : {prefix, idx_prefix}) {
            const auto scan = db_->scanPrefixChecked(
                pfx, [&](std::string_view key, std::string_view) -> bool {
                    to_del.emplace_back(key);
                    return true;
                });
            if (!scan) {
                throw std::runtime_error(
                    "TensorIndexManager::tryDropTenantIndexes: failed to scan "
                    "tenant index keys: " + scan.error().context());
            }
        }
        std::sort(to_del.begin(), to_del.end());
        to_del.erase(std::unique(to_del.begin(), to_del.end()), to_del.end());
    }

    if (!data_dir_.empty()) {
        const std::string tenant_dir = tenantDataDir(tenant_id);
        std::error_code ec;
        std::filesystem::remove_all(tenant_dir, ec);
        if (ec) {
            THEMIS_WARN("TensorIndexManager: could not remove tenant snapshot directory '{}': {}",
                        tenant_dir, ec.message());
            return false;
        }
    }

    {
        std::unique_lock lock(registry_mutex_);
        for (auto it = indexes_.begin(); it != indexes_.end();) {
            if (it->first.rfind(prefix, 0) == 0) {
                handles_.erase(it->first);
                it = indexes_.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool deleted = true;
    if (db_ && !to_del.empty()) {
        auto batch = db_->createWriteBatch();
        if (!batch) {
            deleted = false;
        } else {
            for (const auto& key : to_del) {
                batch->del(key);
            }
            deleted = batch->commit();
        }
        if (!deleted) {
            THEMIS_WARN("TensorIndexManager: failed to atomically remove {} tenant index database keys",
                        to_del.size());
        }
    }

    {
        std::lock_guard<std::mutex> lock(legacy_bridge_mutex_);
        const std::string bridge_prefix = prefix;
        for (auto it = legacy_bridge_cache_.begin(); it != legacy_bridge_cache_.end();) {
            if (it->first.rfind(bridge_prefix, 0) == 0) {
                it = legacy_bridge_cache_.erase(it);
            } else {
                ++it;
            }
        }
        return deleted;
    }
}

// -----------------------------------------------------------------------
// Introspection
// -----------------------------------------------------------------------

std::vector<IndexHandle> TensorIndexManager::listIndexes() const {
    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(registry_mutex_);
    std::vector<IndexHandle> out = {};

    out.reserve(handles_.size());
    for (const auto& [k, h] : handles_) {
      out.push_back(h);
    }
    return out;
}

std::vector<IndexHandle>
TensorIndexManager::listIndexes(const std::string& tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(registry_mutex_);
    const std::string prefix = indexTenantPrefix(tenant_id);
    std::vector<IndexHandle> out = {};

    for (const auto& [k, h] : handles_) {
        if (k.substr(0,prefix.size()) == prefix) {
          out.push_back(h);
        }
    }
    return out;
}

TensorIndexStats TensorIndexManager::aggregateStats() const {
    /**
     * @brief Lock.
     * @param[in] registry_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(registry_mutex_);
    TensorIndexStats agg = {};
    if (indexes_.empty()) {
      return agg;
    }

    for (const auto& [k, idx] : indexes_) {
        auto s = idx->stats();
        agg.num_vectors      += s.num_vectors;
        agg.storage_bytes    += s.storage_bytes;
        agg.total_searches   += s.total_searches;
        agg.avg_tt_rank      += s.avg_tt_rank;
        agg.avg_compress_ratio += s.avg_compress_ratio;
    }
    size_t n = indexes_.size();
    agg.avg_tt_rank       /= n;
    agg.avg_compress_ratio /= static_cast<double>(n);
    return agg;
}

// -----------------------------------------------------------------------
// File-based persistence
// -----------------------------------------------------------------------

/**
 * @brief Set Data Dir.
 * @param[in] dir Input parameter.
 * @details Implements setDataDir without additional internal calls.
 */
void TensorIndexManager::setDataDir(const std::string& dir) {
    std::lock_guard persistence_lock(persistence_mutex_);
    data_dir_ = dir;
}

std::string TensorIndexManager::tenantDataDir(const std::string& tenant_id) const {
    return (std::filesystem::path(data_dir_) / "v2" /
            encodePathComponent(tenant_id)).string();
}

std::string TensorIndexManager::indexFilePath(const IndexHandle& handle) const {
    const char* extension =
        handle.route == storage::TensorRouter::Route::TENSOR_TRAIN
            ? ".ttidx"
            : ".htb";
    const auto path = std::filesystem::path(tenantDataDir(handle.tenant_id)) /
                      encodePathComponent(handle.collection) /
                      (encodePathComponent(handle.field) + extension);
    return path.string();
}

std::string TensorIndexManager::legacyIndexFilePath(const IndexHandle& handle) const {
    const std::string old_key = "__ttmgr__:" + handle.tenant_id + ":" +
                                handle.collection + ":" + handle.field;
    std::string escaped;
    escaped.reserve(old_key.size());
    for (const char c : old_key) {
        escaped += (c == ':' || c == '/' || c == '\\') ? '_' : c;
    }
    const char* extension =
        handle.route == storage::TensorRouter::Route::TENSOR_TRAIN
            ? ".ttidx"
            : ".htb";
    return (std::filesystem::path(data_dir_) / (escaped + extension)).string();
}

/**
 * @brief Flush All.
 * @return Return value.
 * @details Calls: lock(), reserve(), size(), emplace_back(), get(), indexFilePath(), save(), THEMIS_WARN().
 */
size_t TensorIndexManager::flushAll() {
    std::lock_guard persistence_lock(persistence_mutex_);
    if (data_dir_.empty()) {
        return 0;
    }

    // Snapshot key→index pairs under read lock so I/O runs without holding it.
    std::vector<std::pair<std::string, ITensorIndex*>> snapshot;
    {
        std::shared_lock lock(registry_mutex_);
        snapshot.reserve(indexes_.size());
        for (const auto& [k, idx] : indexes_) {
            snapshot.emplace_back(k, idx.get());
        }
    }

    size_t saved = 0;
    static std::atomic<std::uint64_t> temporary_id{0};
    for (const auto& [key, idx] : snapshot) {
        const auto path = std::filesystem::path(indexFilePath(handles_.at(key)));
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            THEMIS_WARN("TensorIndexManager::flushAll(): could not create directory for '{}': {}",
                        path.string(), ec.message());
            continue;
        }

        auto temporary = path;
        temporary += ".tmp-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(temporary_id.fetch_add(1, std::memory_order_relaxed));
        if (idx->save(temporary.string())) {
            ec = replaceSnapshotAtomically(temporary, path);
            if (!ec) {
                ++saved;
                continue;
            }
        } else {
            ec = std::make_error_code(std::errc::io_error);
        }

        std::error_code cleanup_error;
        std::filesystem::remove(temporary, cleanup_error);
        if (cleanup_error) {
            THEMIS_WARN("TensorIndexManager::flushAll(): could not remove temporary snapshot '{}': {}",
                        temporary.string(), cleanup_error.message());
        }
        if (ec) {
            THEMIS_WARN("TensorIndexManager::flushAll(): failed to save '{}': {}",
                        path.string(), ec.message());
        }
    }
    return saved;
}

// -----------------------------------------------------------------------
// mapCores() — Phase 3 mmap-pinned TT-core bridge (TIM-01, BRIDGE_REF #176)
// -----------------------------------------------------------------------

std::unique_ptr<TensorMmapBridge>
TensorIndexManager::mapCores(const std::string& tenant_id,
                              const std::string& collection,
                              const std::string& field,
                              int64_t id) const {
    std::lock_guard persistence_lock(persistence_mutex_);
    auto* idx = getIndex(tenant_id, collection, field);
    if (!idx) {
      return nullptr;
    }

    const storage::TTTrain* train = idx->get(id);
    if (!train) {
      return nullptr;
    }

    return TensorMmapBridge::buildFromTrain(*train);
}

// -----------------------------------------------------------------------
// ggmlCorePtrs() — raw-pointer legacy bridge (kept for backward compat)
//
// Legacy compatibility path:
// preserve raw-pointer API while internally pinning cores through a cached
// TensorMmapBridge per vector ID.
// -----------------------------------------------------------------------

std::vector<std::pair<const float*, size_t>>
TensorIndexManager::ggmlCorePtrs(const std::string& tenant_id,
                                  const std::string& collection,
                                  const std::string& field,
                                  int64_t id) const {
    auto bridge = mapCores(tenant_id, collection, field, id);
    if (!bridge) return {};

    std::vector<std::pair<const float*, size_t>> ptrs;
    ptrs.reserve(bridge->slices().size());
    for (const auto& slice : bridge->slices()) {
        if (!slice.data || slice.bytes == 0) {
            continue;
        }
        ptrs.emplace_back(slice.data, slice.bytes);
    }

    if (!ptrs.empty()) {
        /**
         * @brief Lock.
         * @param[in] legacy_bridge_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(legacy_bridge_mutex_);
        
        // Capacity guard for legacy bridge cache: when usage exceeds 90%,
        // evict arbitrary entries from the unordered_map until back to 50%.
        const size_t threshold_evict = (kMaxLegacyCacheSize * 9) / 10;
        if (legacy_bridge_cache_.size() >= threshold_evict) {
            // Evict 50% of entries to restore breathing room
            const size_t target_size = kMaxLegacyCacheSize / 2;
            while (legacy_bridge_cache_.size() > target_size) {
                auto it = legacy_bridge_cache_.begin();
                if (it != legacy_bridge_cache_.end()) {
                    legacy_bridge_cache_.erase(it);
                }
            }
        }
        
        legacy_bridge_cache_[makeLegacyBridgeKey(tenant_id, collection, field, id)] =
            std::shared_ptr<TensorMmapBridge>(std::move(bridge));
    }

    return ptrs;
}

} // namespace tensor
} // namespace themis
