/**
 * @file llm_response_cache.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <optional>
#include <chrono>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <memory>
#include <functional>
#include "llm_plugin_interface.h"

// Forward declarations
namespace themis {
class VectorIndexManager;
class RocksDBWrapper;

namespace llm {
class EmbeddedLLM;
namespace monitoring {
class LLMMetricsCollector;
}
}
}

namespace themis {
namespace llm {

/**
 * Semantic prompt cache. This API has no tenant, model, adapter, generation
 * or authorization partition: embedding identifiers in prompts does not
 * enforce isolation. Callers must provide isolation externally.
 */
class LLMResponseCache {
public:
    struct Config {
        float similarity_threshold = 0.90f;  // 90% similarity required for match
        uint32_t ttl_seconds = 3600;         // 1 hour TTL
        size_t max_entries = 10000;          // Max cached responses
        // Cache storage directory.  Empty string = in-memory mode (no RocksDB).
        // Set explicitly to a writable path to enable persistent caching.
        std::string cache_dir;
        size_t embedding_dim = 384;          // Embedding dimension (default: 384 for small models)
        bool use_vector_index = true;        // Use HNSW for fast lookup
        RocksDBWrapper* db_ptr = nullptr;    // Optional: External RocksDB instance (pointer exchange)
        EmbeddedLLM* llm_ptr = nullptr;      // Optional: LLM instance for real embeddings (pointer exchange)
        std::function<std::vector<float>(const std::string&)> embedding_fn = nullptr; // Optional: Custom embedding function
    };

    struct CacheStatistics {
        std::atomic<size_t> hits{0};
        std::atomic<size_t> misses{0};
        std::atomic<size_t> total_entries{0};
        std::atomic<double> avg_lookup_time_ms{0.0};
        
        double getHitRate() const {
            size_t h = hits.load();
            size_t m = misses.load();
            if (h + m == 0) {
              return 0.0;
            }
            return static_cast<double>(h) / (h + m);
        }
        
        // Default constructor
        CacheStatistics() : hits(0), misses(0), total_entries(0), avg_lookup_time_ms(0) {}
        
        // Explicitly define copy constructor to handle atomic members
        CacheStatistics(const CacheStatistics& other)
            : hits(other.hits.load(std::memory_order_relaxed)),
              misses(other.misses.load(std::memory_order_relaxed)),
              total_entries(other.total_entries.load(std::memory_order_relaxed)),
              avg_lookup_time_ms(other.avg_lookup_time_ms.load(std::memory_order_relaxed)) {}
        
        CacheStatistics& operator=(const CacheStatistics& other) {
            hits.store(other.hits.load(std::memory_order_relaxed), std::memory_order_relaxed);
            misses.store(other.misses.load(std::memory_order_relaxed), std::memory_order_relaxed);
            total_entries.store(other.total_entries.load(std::memory_order_relaxed), std::memory_order_relaxed);
            avg_lookup_time_ms.store(other.avg_lookup_time_ms.load(std::memory_order_relaxed), std::memory_order_relaxed);
            return *this;
        }
    };

    /**
     * @brief LLMResponse Cache.
     * @param[in] cache_name Name of the cache.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit LLMResponseCache(const std::string& cache_name, const Config& config);
    ~LLMResponseCache();  // Must be defined in .cpp where VectorIndexManager is complete

    // Non-copyable, moveable
    LLMResponseCache(const LLMResponseCache&) = delete;
    LLMResponseCache& operator=(const LLMResponseCache&) = delete;
    LLMResponseCache(LLMResponseCache&&) noexcept = default;
    LLMResponseCache& operator=(LLMResponseCache&&) noexcept = default;

    /**
     * @brief Put.
     * @param[in] prompt Input parameter.
     * @param[in] response Input parameter.
     */
    void put(const std::string& prompt, const InferenceResponse& response);

    /**
     * @brief Get.
     * @param[in] prompt Input parameter.
     * @return Return value.
     */
    std::optional<InferenceResponse> get(const std::string& prompt);

    /**
     * @brief Return only the response stored for the exact supplied key.
     * @param[in] key Exact cache identity; semantic similarity is not consulted.
     * @return Cached response when the key and TTL both match; otherwise nullopt.
     * @note Use this method when callers have constructed an authorization,
     *       policy, provider and generation identity boundary.
     */
    std::optional<InferenceResponse> getExact(const std::string& key);

    /**
     * @brief Invalidate.
     * @param[in] pattern Input parameter.
     * @return Return value.
     */
    size_t invalidate(const std::string& pattern);

    /**
     * @brief Clear.
     */
    void clear();

    /**
     * @brief Return access control statistics.
     * @return Access control statistics.
     */
    CacheStatistics getStatistics() const;

    /**
     * @brief Set Metrics Collector.
     * @param[in,out] collector Input/output parameter.
     * @details Implements setMetricsCollector without additional internal calls.
     */
    void setMetricsCollector(monitoring::LLMMetricsCollector* collector) {
        metrics_collector_ = collector;
    }

private:
    struct CachedEntry {
        std::string prompt;
        InferenceResponse response;
        std::chrono::system_clock::time_point timestamp;
        std::vector<float> embedding;
    };

    std::string cache_name_;
    Config config_;
    mutable CacheStatistics stats_;
    
    // Metrics collection (optional)
    monitoring::LLMMetricsCollector* metrics_collector_ = nullptr;

    // Real semantic cache implementation using VectorIndexManager (pointer exchange pattern)
    std::unique_ptr<RocksDBWrapper> owned_db_;      // Owned DB if no external DB provided
    std::unique_ptr<VectorIndexManager> vector_index_; // ThemisDB's HNSW vector index
    
    // Map from prompt hash to cached response
    std::unordered_map<std::string, CachedEntry> response_store_;
    mutable std::mutex cache_mutex_;

    /**
     * @brief Generate Embedding.
     * @param[in] prompt Input parameter.
     * @return Return value.
     */
    std::vector<float> generateEmbedding(const std::string& prompt) const;
    
    /**
     * @brief Generate Simple Embedding.
     * @param[in] prompt Input parameter.
     * @return Return value.
     */
    std::vector<float> generateSimpleEmbedding(const std::string& prompt) const;

    /**
     * @brief Is Expired.
     * @param[in] entry Input parameter.
     * @return True when the operation succeeds.
     */
    bool isExpired(const CachedEntry& entry) const;
};

} // namespace llm
} // namespace themis
