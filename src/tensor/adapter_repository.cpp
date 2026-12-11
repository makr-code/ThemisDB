/**
 * @file adapter_repository.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 88/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "tensor/adapter_repository.h"
#include "index/ann_frontdoor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace themis {
namespace tensor {

namespace {
[[nodiscard]] bool hasAdapterMetadata(const AdapterMetadata& metadata) {
    return !metadata.author.empty() || !metadata.created_at.empty() ||
           !metadata.description.empty() || metadata.achieved_eps != 0.0f ||
           metadata.max_rank != 0;
}

[[nodiscard]] std::string::size_type adapterDomainSeparator(
    const std::string& rest) {
    for (const std::string_view scoped_prefix :
         {"shard-summary:", "shard:", "package:", "pkg:"}) {
        if (rest.rfind(scoped_prefix, 0) == 0) {
            return rest.find(':', scoped_prefix.size());
        }
    }
    return rest.find(':');
}

/**
 * @brief Mmap Load Fn Mutex.
 * @return Return value.
 * @details Implements mmapLoadFnMutex without additional internal calls.
 */
std::mutex& mmapLoadFnMutex() { static std::mutex m; return m; }
/**
 * @brief Mmap Load Fn Storage.
 * @return Return value.
 * @details Implements mmapLoadFnStorage without additional internal calls.
 */
AdapterRepository::MmapLoadFn& mmapLoadFnStorage() {
    static AdapterRepository::MmapLoadFn fn;
    return fn;
}

/**
 * @brief Exact Similarity Fn Mutex.
 * @return Return value.
 * @details Implements exactSimilarityFnMutex without additional internal calls.
 */
std::mutex& exactSimilarityFnMutex() { static std::mutex m; return m; }
/**
 * @brief Exact Similarity Fn Storage.
 * @return Return value.
 * @details Implements exactSimilarityFnStorage without additional internal calls.
 */
AdapterRepository::ExactSimilarityFn& exactSimilarityFnStorage() {
    static AdapterRepository::ExactSimilarityFn fn;
    return fn;
}

/**
 * @brief Scope Kind For Domain.
 * @param[in] domain Input parameter.
 * @return Return value.
 * @details Calls: rfind().
 */
themis::index::AnnScopeKind scopeKindForDomain(const std::string& domain) {
    if (domain.rfind("pkg:", 0) == 0 || domain.rfind("package:", 0) == 0) {
        return themis::index::AnnScopeKind::Package;
    }
    if (domain.rfind("shard:", 0) == 0 || domain.rfind("shard-summary:", 0) == 0) {
        return themis::index::AnnScopeKind::ShardSummary;
    }
    return themis::index::AnnScopeKind::Adapter;
}
} // namespace

/**
 * @brief static
 * @param[in] fn Input parameter.
 * @details Calls: lk(), mmapLoadFnMutex(), mmapLoadFnStorage(), std::move().
 */
void AdapterRepository::setMmapLoadFn(MmapLoadFn fn) {
    std::lock_guard<std::mutex> lk(mmapLoadFnMutex());
    mmapLoadFnStorage() = std::move(fn);
}

/**
 * @brief static
 * @details Calls: lk(), mmapLoadFnMutex(), mmapLoadFnStorage().
 */
void AdapterRepository::clearMmapLoadFn() {
    std::lock_guard<std::mutex> lk(mmapLoadFnMutex());
    mmapLoadFnStorage() = {};
}

/**
 * @brief static
 * @param[in] fn Input parameter.
 * @details Calls: lk(), exactSimilarityFnMutex(), exactSimilarityFnStorage(), std::move(), std::fprintf().
 */
void AdapterRepository::setExactSimilarityFn(ExactSimilarityFn fn) {
    std::lock_guard<std::mutex> lk(exactSimilarityFnMutex());
    exactSimilarityFnStorage() = std::move(fn);
    try {
        std::fprintf(stderr, "[AR] setExactSimilarityFn called -> stored=%d\n", (exactSimilarityFnStorage() ? 1 : 0));
    } catch (...) {}
}

/**
 * @brief static
 * @details Calls: lk(), exactSimilarityFnMutex(), exactSimilarityFnStorage().
 */
void AdapterRepository::clearExactSimilarityFn() {
    std::lock_guard<std::mutex> lk(exactSimilarityFnMutex());
    exactSimilarityFnStorage() = {};
}

/**
 * @brief Set Ann Frontdoor.
 * @param[in] frontdoor Input parameter.
 * @details Calls: std::move().
 */
void AdapterRepository::setAnnFrontdoor(std::shared_ptr<index::AnnFrontdoor> frontdoor) {
    std::unique_lock lock(graph_mutex_);
    ann_frontdoor_ = std::move(frontdoor);
}

// ============================================================================
// Constructor
// ============================================================================

AdapterRepository::AdapterRepository(
    std::shared_ptr<storage::ITensorStorageBackend> backend,
    std::string                                     tenant_id)
    : backend_(std::move(backend))
    , tenant_id_(std::move(tenant_id))
{
    if (!backend_) {
        throw std::invalid_argument(
            "AdapterRepository: backend must not be null");
    }
}

// ============================================================================
// makeKey()
// ============================================================================

std::string AdapterRepository::makeKey(const std::string& domain,
                                        const std::string& base_model_id) const {
    return "__adapters__:" + tenant_id_ + ":" + domain + ":" + base_model_id;
}

// ============================================================================
// store()
// ============================================================================

/**
 * @brief Store.
 * @param[in] domain Input parameter.
 * @param[in] base_model_id Identifier of the base model.
 * @param[in] adapter_train Input parameter.
 * @param[in] param Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), serialize(), makeKey(), get(), has_value(), storage::TTTrain::deserialize(), totalParams(), put().
 */
bool AdapterRepository::store(const std::string&      domain,
                               const std::string&      base_model_id,
                               const storage::TTTrain& adapter_train,
                               const AdapterMetadata&  meta) {
    std::lock_guard mutation_lock(mutation_mutex_);
    if (hasAdapterMetadata(meta)) {
        std::fprintf(stderr,
                     "[ThemisDB][WARN] AdapterRepository::store: non-empty "
                     "AdapterMetadata is unsupported by the current storage format.\n");
        return false;
    }
    if (domain.empty() || base_model_id.empty() ||
        !TensorFingerprintGraph::isTrainValid(adapter_train)) {
        return false;
    }

    // Serialise the TTTrain to bytes.
    const std::vector<uint8_t> bytes = adapter_train.serialize();
    if (bytes.empty()) {
        return false;
    }

    const std::string key = makeKey(domain, base_model_id);
    const auto existing_raw = backend_->get(key);
    const bool replacing_existing = existing_raw.has_value();

    std::size_t old_param_bytes = 0;
    std::optional<storage::TTTrain> previous_train;
    if (replacing_existing) {
        previous_train = storage::TTTrain::deserialize(*existing_raw);
        if (previous_train) {
            old_param_bytes = previous_train->totalParams() * sizeof(float);
        }
    }

    if (!backend_->put(key, bytes)) {
        return false;
    }

    std::shared_ptr<TensorFingerprintGraph> graph;
    std::shared_ptr<index::AnnFrontdoor> frontdoor;
    {
        std::shared_lock graph_lock(graph_mutex_);
        graph = fingerprint_graph_;
        frontdoor = ann_frontdoor_;
    }
    if (graph) {
        const auto rollback = [&]() {
            bool graph_restored = true;
            try {
                if (previous_train) {
                    graph_restored = graph->addAdapter(
                        key, *previous_train, domain, base_model_id, tenant_id_);
                } else {
                    (void)graph->removeAdapter(key);
                }
            } catch (...) {
                graph_restored = false;
            }
            const bool backend_restored = existing_raw
                ? backend_->put(key, *existing_raw)
                : backend_->del(key);
            if (!graph_restored || !backend_restored) {
                throw std::runtime_error(
                    "AdapterRepository::store: graph update failed and rollback was incomplete");
            }
        };

        bool graph_updated = false;
        try {
            graph_updated = graph->addAdapter(
                key, adapter_train, domain, base_model_id, tenant_id_);
        } catch (...) {
            const auto update_error = std::current_exception();
            rollback();
            std::rethrow_exception(update_error);
        }
        if (!graph_updated) {
            rollback();
            return false;
        }
    }

    {
        std::unique_lock lock(stats_mutex_);
        if (!replacing_existing) {
            ++stats_.total_adapters;
        }
        if (old_param_bytes <= stats_.total_param_bytes) {
            stats_.total_param_bytes -= old_param_bytes;
        } else {
            stats_.total_param_bytes = 0;
        }
        stats_.total_param_bytes += adapter_train.totalParams() * sizeof(float);
    }

    if (frontdoor) {
        frontdoor->registerScopeKind(key, scopeKindForDomain(domain));
    }
    return true;
}

// ============================================================================
// remove()
// ============================================================================

/**
 * @brief Remove.
 * @param[in] domain Input parameter.
 * @param[in] base_model_id Identifier of the base model.
 * @return True when the operation succeeds.
 * @details Calls: makeKey(), get(), has_value(), del(), lock(), glock(), removeAdapter(), registerScopeKind().
 */
bool AdapterRepository::remove(const std::string& domain,
                                const std::string& base_model_id) {
    std::lock_guard mutation_lock(mutation_mutex_);
    const std::string key = makeKey(domain, base_model_id);
    const auto existing_raw = backend_->get(key);
    if (!existing_raw.has_value()) {
      return false;
    }

    const bool ok = backend_->del(key);
    if (ok) {
        std::size_t old_param_bytes = 0;
        if (const auto old_train = storage::TTTrain::deserialize(*existing_raw)) {
            old_param_bytes = old_train->totalParams() * sizeof(float);
        }
        {
            std::unique_lock lock(stats_mutex_);
            if (stats_.total_adapters > 0) {
              --stats_.total_adapters;
            }
            if (old_param_bytes <= stats_.total_param_bytes) {
                stats_.total_param_bytes -= old_param_bytes;
            } else {
                stats_.total_param_bytes = 0;
            }
        }

        // Deregister fingerprint from the graph (if wired).
        std::shared_ptr<TensorFingerprintGraph> graph;
        std::shared_ptr<index::AnnFrontdoor> frontdoor;
        {
            std::shared_lock glock(graph_mutex_);
            graph = fingerprint_graph_;
            frontdoor = ann_frontdoor_;
        }
        if (graph) {
            graph->removeAdapter(key);
        }

        if (frontdoor) {
            frontdoor->registerScopeKind(key, scopeKindForDomain(domain));
        }
    }
    return ok;
}

// ============================================================================
// loadAdapter()
// ============================================================================

GgmlCoreDescriptor
AdapterRepository::loadAdapter(const std::string& domain,
                                 const std::string& base_model_id) const {
    GgmlCoreDescriptor desc;
    desc.tenant_id      = tenant_id_;
    desc.domain         = domain;
    desc.base_model_id  = base_model_id;
    desc.adapter_key    = makeKey(domain, base_model_id);

    // Delegate to injected mmap-style loader backend when available (BRIDGE_REF #265).
    MmapLoadFn mmap_fn_copy;
    {
        std::lock_guard<std::mutex> lk(mmapLoadFnMutex());
        mmap_fn_copy = mmapLoadFnStorage();
    }
    if (mmap_fn_copy) {
        try {
            auto mapped = mmap_fn_copy(
                tenant_id_, domain, base_model_id, desc.adapter_key, backend_);
            if (mapped.tenant_id.empty()) {
              mapped.tenant_id = tenant_id_;
            }
            if (mapped.domain.empty()) {
              mapped.domain = domain;
            }
            if (mapped.base_model_id.empty()) {
              mapped.base_model_id = base_model_id;
            }
            if (mapped.adapter_key.empty()) {
              mapped.adapter_key = desc.adapter_key;
            }
            if (mapped.valid && !TensorFingerprintGraph::isTrainValid(mapped.train)) {
                throw std::runtime_error(
                    "injected MmapLoadFn returned an invalid tensor train");
            }
            {
                /**
                 * @brief Lock.
                 * @param[in] stats_mutex_ Input parameter.
                 * @return Return value.
                 */
                std::unique_lock lock(stats_mutex_);
                if (mapped.valid) {
                  ++stats_.load_hits;
                }
                else ++stats_.load_misses;
            }
            return mapped;
        } catch (const std::exception& e) {
            std::fprintf(stderr,
                "[ThemisDB][WARN] AdapterRepository::loadAdapter: injected "
                "MmapLoadFn failed (%s); using heap-deserialize fallback.\n",
                e.what());
            // Fail-closed to existing heap-deserialize fallback path below.
        } catch (...) {
            std::fprintf(stderr,
                "[ThemisDB][WARN] AdapterRepository::loadAdapter: injected "
                "MmapLoadFn failed (unknown exception); using heap-deserialize "
                "fallback.\n");
            // Fail-closed to existing heap-deserialize fallback path below.
        }
    }

    // STUB/SIMULATION NOTE (AR-01):
    // Retrieves bytes from the backend and deserialises into desc.train.
    // Production path: mmap() + mlock() for zero-copy page-pinning.
    const auto raw = backend_->get(desc.adapter_key);
    if (!raw.has_value() || raw->empty()) {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock lock(stats_mutex_);
        ++stats_.load_misses;
        return desc;  // valid = false
    }

    auto train_opt = storage::TTTrain::deserialize(*raw);
    if (!train_opt.has_value() ||
        !TensorFingerprintGraph::isTrainValid(*train_opt)) {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock lock(stats_mutex_);
        ++stats_.load_misses;
        return desc;
    }

    std::shared_ptr<index::AnnFrontdoor> frontdoor;
    {
        std::shared_lock graph_lock(graph_mutex_);
        frontdoor = ann_frontdoor_;
    }
    if (frontdoor) {
        frontdoor->registerScopeKind(desc.adapter_key, scopeKindForDomain(domain));
    }

    desc.train = std::move(*train_opt);
    desc.valid = true;

    {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock lock(stats_mutex_);
        ++stats_.load_hits;
    }
    return desc;
}

// ============================================================================
// listDomains()
// ============================================================================

std::vector<std::string> AdapterRepository::listDomains() const {
    const std::string prefix = "__adapters__:" + tenant_id_ + ":";
    const auto keys = backend_->listKeys(prefix);

    std::vector<std::string> domains = {};

    domains.reserve(keys.size());

    for (const auto& key : keys) {
        // Key format: __adapters__:<tenant>:<domain>:<base_model_id>
        // Strip the prefix and extract the domain part.
        if (key.size() <= prefix.size()) {
          continue;
        }
        const std::string rest = key.substr(prefix.size());
        const auto sep = adapterDomainSeparator(rest);
        if (sep == std::string::npos) {
          continue;
        }
        domains.push_back(rest.substr(0, sep));
    }

    // Sort and deduplicate.
    std::sort(domains.begin(), domains.end());
    domains.erase(std::unique(domains.begin(), domains.end()), domains.end());
    return domains;
}

// ============================================================================
// listAdapters()
// ============================================================================

std::vector<std::pair<std::string, std::string>>
AdapterRepository::listAdapters() const {
    const std::string prefix = "__adapters__:" + tenant_id_ + ":";
    const auto keys = backend_->listKeys(prefix);

    std::vector<std::pair<std::string, std::string>> result;
    result.reserve(keys.size());

    for (const auto& key : keys) {
        if (key.size() <= prefix.size()) {
            throw std::runtime_error(
                "AdapterRepository::listAdapters: malformed adapter key in tenant namespace");
        }
        const std::string rest = key.substr(prefix.size());
        const auto sep = adapterDomainSeparator(rest);
        if (sep == std::string::npos || sep + 1 >= rest.size()) {
            throw std::runtime_error(
                "AdapterRepository::listAdapters: malformed adapter key in tenant namespace");
        }
        result.emplace_back(rest.substr(0, sep), rest.substr(sep + 1));
    }

    std::sort(result.begin(), result.end());
    return result;
}

std::vector<GgmlCoreDescriptor>
AdapterRepository::loadAdaptersSnapshot() const {
    std::vector<GgmlCoreDescriptor> adapters;
    const AdapterSnapshotLimits limits;
    forEachAdapterSnapshot(
        limits, [&adapters](GgmlCoreDescriptor&& adapter) {
            adapters.push_back(std::move(adapter));
        });
    std::sort(adapters.begin(), adapters.end(),
              [](const auto& lhs, const auto& rhs) {
                  return lhs.adapter_key < rhs.adapter_key;
              });
    return adapters;
}

void AdapterRepository::forEachAdapterSnapshot(
    const AdapterSnapshotLimits& limits,
    const std::function<void(GgmlCoreDescriptor&&)>& visitor) const {
    if (!visitor) {
        throw std::invalid_argument("AdapterRepository snapshot visitor is empty");
    }
    const auto minimum_decoded_bytes = sizeof(storage::TTTrain);
    if (limits.max_decoded_bytes < minimum_decoded_bytes ||
        limits.max_decoded_record_bytes < minimum_decoded_bytes ||
        limits.max_decoded_record_bytes > limits.max_decoded_bytes) {
        throw std::invalid_argument("invalid decoded adapter snapshot limits");
    }

    const std::string prefix = "__adapters__:" + tenant_id_ + ":";
    std::size_t decoded_bytes = 0;
    backend_->visitPrefixSnapshot(
        prefix, limits.storage,
        [&](std::string_view key, std::span<const uint8_t> raw) {
            if (key.size() <= prefix.size()) {
                throw std::runtime_error(
                    "AdapterRepository::loadAdaptersSnapshot: malformed adapter key");
            }
            const std::string_view rest_view = key.substr(prefix.size());
            const std::string rest(rest_view.data(), rest_view.size());
            const auto sep = adapterDomainSeparator(rest);
            if (sep == std::string::npos || sep == 0 || sep + 1 >= rest.size()) {
                throw std::runtime_error(
                    "AdapterRepository::loadAdaptersSnapshot: malformed adapter key");
            }
            if (raw.empty()) {
                throw std::runtime_error(
                    "AdapterRepository::loadAdaptersSnapshot: adapter record is empty");
            }

            const auto remaining_decoded_bytes =
                limits.max_decoded_bytes - decoded_bytes;
            const auto record_decoded_limit =
                std::min(limits.max_decoded_record_bytes,
                         remaining_decoded_bytes);
            auto train = storage::TTTrain::deserialize(
                raw, record_decoded_limit);
            if (!train || !TensorFingerprintGraph::isTrainValid(*train)) {
                throw std::runtime_error(
                    "AdapterRepository::loadAdaptersSnapshot: adapter record is "
                    "corrupt, invalid, or exceeds its decoded-byte budget");
            }
            const auto train_bytes = train->decodedStorageBytes();
            if (!train_bytes || *train_bytes > remaining_decoded_bytes) {
                throw std::runtime_error(
                    "AdapterRepository::loadAdaptersSnapshot: decoded tenant "
                    "snapshot exceeds its byte budget");
            }

            GgmlCoreDescriptor descriptor;
            descriptor.adapter_key.assign(key.data(), key.size());
            descriptor.tenant_id = tenant_id_;
            descriptor.domain = rest.substr(0, sep);
            descriptor.base_model_id = rest.substr(sep + 1);
            descriptor.train = std::move(*train);
            descriptor.valid = true;
            decoded_bytes += *train_bytes;
            visitor(std::move(descriptor));
        });
}

// ============================================================================
// setFingerprintGraph()
// ============================================================================

/**
 * @brief Set Fingerprint Graph.
 * @param[in] graph Input parameter.
 * @details Calls: lock(), std::move().
 */
void AdapterRepository::setFingerprintGraph(
        std::shared_ptr<TensorFingerprintGraph> graph) {
    std::lock_guard mutation_lock(mutation_mutex_);
    {
        std::unique_lock graph_lock(graph_mutex_);
        fingerprint_graph_.reset();
    }
    if (!graph) {
        return;
    }

    TensorFingerprintGraph validated_graph;
    std::size_t hydrated_adapters = 0;
    std::size_t hydrated_param_bytes = 0;
    const AdapterSnapshotLimits limits;
    forEachAdapterSnapshot(
        limits, [&](GgmlCoreDescriptor&& adapter) {
            std::size_t params = 0;
            for (const auto& core : adapter.train.cores) {
                if (core.data.size() >
                    std::numeric_limits<std::size_t>::max() - params) {
                    throw std::runtime_error(
                        "AdapterRepository::setFingerprintGraph: adapter parameter count overflows");
                }
                params += core.data.size();
            }
            if (params >
                std::numeric_limits<std::size_t>::max() / sizeof(float)) {
                throw std::runtime_error(
                    "AdapterRepository::setFingerprintGraph: adapter parameter size overflows");
            }
            const std::size_t bytes = params * sizeof(float);
            if (bytes > std::numeric_limits<std::size_t>::max() -
                            hydrated_param_bytes) {
                throw std::runtime_error(
                    "AdapterRepository::setFingerprintGraph: aggregate parameter size overflows");
            }

            if (!validated_graph.addAdapter(
                    adapter.adapter_key, adapter.train, adapter.domain,
                    adapter.base_model_id, tenant_id_)) {
                throw std::runtime_error(
                    "AdapterRepository::setFingerprintGraph: graph rejected a valid persisted adapter");
            }
            hydrated_param_bytes += bytes;
            ++hydrated_adapters;
        });

    if (!graph->replaceTenantEntries(tenant_id_, validated_graph)) {
        throw std::runtime_error(
            "AdapterRepository::setFingerprintGraph: graph rejected tenant replacement");
    }

    {
        std::unique_lock stats_lock(stats_mutex_);
        stats_.total_adapters = hydrated_adapters;
        stats_.total_param_bytes = hydrated_param_bytes;
    }

    std::unique_lock graph_lock(graph_mutex_);
    fingerprint_graph_ = std::move(graph);
}

// ============================================================================
// findSimilarAdapters()
// ============================================================================

std::vector<SimilarityResult>
AdapterRepository::findSimilarAdapters(const std::string& domain,
                                        const std::string& base_model_id,
                                        std::size_t        k) const {
    if (k == 0 || domain.empty() || base_model_id.empty()) {
        return {};
    }

    const std::string key = makeKey(domain, base_model_id);
    std::shared_ptr<TensorFingerprintGraph> graph;
    std::shared_ptr<index::AnnFrontdoor> frontdoor;
    {
        std::shared_lock graph_lock(graph_mutex_);
        graph = fingerprint_graph_;
        frontdoor = ann_frontdoor_;
    }

    // Delegate to injected exact-similarity backend when available (BRIDGE_REF #266).
    ExactSimilarityFn exact_fn_copy;
    {
        std::lock_guard<std::mutex> lk(exactSimilarityFnMutex());
        exact_fn_copy = exactSimilarityFnStorage();
    }
    if (exact_fn_copy) {
        try {
            auto results = exact_fn_copy(key, k, backend_);
            if (frontdoor) {
                index::AnnQueryContext context;
                context.scope_id = key;
                context.dataset_size = results.size();
                context.hot_tier = true;
                (void)frontdoor->planRetrieval(context);
            }
            return results;
        } catch (const std::exception& e) {
            std::fprintf(stderr,
                "[ThemisDB][WARN] AdapterRepository::findSimilarAdapters: "
                "injected ExactSimilarityFn failed (%s); using fingerprint "
                "fallback.\n",
                e.what());
            // Fail-closed to fingerprint-graph path below.
        } catch (...) {
            std::fprintf(stderr,
                "[ThemisDB][WARN] AdapterRepository::findSimilarAdapters: "
                "injected ExactSimilarityFn failed (unknown exception); using "
                "fingerprint fallback.\n");
            // Fail-closed to fingerprint-graph path below.
        }
    }

    // STUB/SIMULATION NOTE (AR-02 / BRIDGE_REF #266):
    // Delegates to TensorFingerprintGraph::findSimilar() which uses
    // column-mean fingerprint cosine similarity (not full TT inner-product).
    if (!graph) {
        return {};
    }

    if (frontdoor) {
        frontdoor->registerScopeKind(key, scopeKindForDomain(domain));
        index::AnnQueryContext context;
        context.scope_id = key;
        context.dataset_size = graph->size();
        context.hot_tier = true;
        (void)frontdoor->planRetrieval(context);
    }

    return graph->findSimilar(key, k);
}

// ============================================================================
// stats()
// ============================================================================

AdapterRepository::RepositoryStats
AdapterRepository::stats() const noexcept {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(stats_mutex_);
    return stats_;
}

} // namespace tensor
} // namespace themis

