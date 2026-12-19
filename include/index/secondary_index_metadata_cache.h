/**
 * @file secondary_index_metadata_cache.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <chrono>
#include <shared_mutex>
#include <optional>
#include <mutex>
#include <cstdint>
#include <utility>

namespace themis {

/// @brief Thread-safe metadata cache for one database lifetime.
/// @note Index schema changes must be externally serialized with index writes.
///       An invalidation prevents an older metadata scan from repopulating the
///       cache, but does not stop a write already using an older snapshot.
class SecondaryIndexMetadataCache {
public:
    /// @brief Construct an empty, independent metadata cache.
    SecondaryIndexMetadataCache() = default;
    /// Mirrors SecondaryIndexManager::FulltextConfig — stored here to avoid a
    /// circular include dependency between this header and secondary_index.h.
    struct CachedFulltextConfig {
        bool stemming_enabled   = false;
        std::string language    = "none";
        bool stopwords_enabled  = false;
        std::vector<std::string> stopwords;
        bool normalize_umlauts  = false;
    };

    struct IndexMetadata {
        // Entries are safe for mutation only after strict persistence validation.
        // External/default-constructed entries are deliberately not trusted.
        bool strictly_validated = false;
        std::vector<std::string> regular_indexes;       // Equality indexes
        std::vector<std::string> range_indexes;         // Range indexes
        std::vector<std::string> sparse_indexes;        // Sparse indexes
        std::vector<std::string> geo_indexes;           // Geo indexes
        std::vector<std::string> ttl_indexes;           // TTL indexes
        std::vector<std::string> fulltext_indexes;      // Fulltext indexes
        std::vector<std::string> partial_indexes;       // Partial/filtered indexes (column names)
        
        // Unique constraint tracking
        std::unordered_map<std::string, bool> regular_unique;
        std::unordered_map<std::string, bool> sparse_unique;
        std::unordered_map<std::string, std::string> partial_predicates; // column -> predicate
        std::unordered_map<std::string, bool> partial_unique; // column -> unique flag

        // Precomputed sets for O(1) membership lookup in write-path hot loops.
        // Populated alongside the vectors so callers avoid rebuilding sets on
        // every cache hit.
        std::unordered_set<std::string> regular_indexes_set;
        std::unordered_set<std::string> range_indexes_set;

        // Per-column config/metadata cached to eliminate extra db.get() calls on
        // every insert/upsert in the hot write path (v1.3.5 optimization).
        std::unordered_map<std::string, CachedFulltextConfig> fulltext_configs; // column -> config
        std::unordered_map<std::string, int64_t>              ttl_seconds;      // column -> TTL value
        std::unordered_map<std::string, bool>                 composite_unique; // "c1+c2" -> unique flag
    };

    /// Cache Statistiken
    struct CacheStats {
        size_t total_lookups = 0;
        size_t cache_hits = 0;
        size_t cache_misses = 0;
        double hit_rate() const {
            return total_lookups > 0 ? (100.0 * cache_hits / total_lookups) : 0.0;
        }
    };

    /// Get cached metadata für Tabelle
    /// Returns: IndexMetadata if cached, std::nullopt if cache miss
    std::optional<IndexMetadata> get(std::string_view table) {
        return getWithGeneration(table).first;
    }

    /// @brief Read cached metadata and the current invalidation generation.
    /// @param table Table name, including an empty name if supplied by the caller.
    /// @return Metadata on a valid hit and the generation observed atomically.
    [[nodiscard]] std::pair<std::optional<IndexMetadata>, uint64_t>
    getWithGeneration(std::string_view table) {
        // get() updates cache statistics; therefore it must not run under a
        // shared/read lock while mutating stats_.
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        
        stats_.total_lookups++;
        
        auto it = metadata_cache_.find(std::string(table));
        if (it != metadata_cache_.end()) {
            // Check if cache entry is still valid (TTL-based)
            auto now = std::chrono::steady_clock::now();
            if (now - it->second.timestamp < cache_ttl_) {
                stats_.cache_hits++;
                return {it->second.metadata, generation_};
            }
        }
        
        stats_.cache_misses++;
        return {std::nullopt, generation_};
    }

    /// Set cached metadata für Tabelle
    void set(std::string_view table, const IndexMetadata& metadata) {
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        
        CacheEntry entry;
        entry.metadata = metadata;
        entry.timestamp = std::chrono::steady_clock::now();
        
        metadata_cache_[std::string(table)] = entry;
    }

    /// @brief Publish metadata only if no invalidation occurred since its scan began.
    /// @param table Table whose metadata was scanned.
    /// @param metadata Complete scanned metadata.
    /// @param generation Generation returned by getWithGeneration before the scan.
    /// @return False without mutation if the generation is no longer current.
    [[nodiscard]] bool setIfGeneration(std::string_view table, const IndexMetadata& metadata,
                                       uint64_t generation) {
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        if (generation != generation_) {
            return false;
        }
        metadata_cache_[std::string(table)] = CacheEntry{metadata, std::chrono::steady_clock::now()};
        return true;
    }

    /// Invalidate cache für Tabelle (z.B. nach createIndex/dropIndex)
    void invalidate(std::string_view table) {
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        ++generation_;
        metadata_cache_.erase(std::string(table));
    }

    /// Clear entire cache
    void clear() {
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        ++generation_;
        metadata_cache_.clear();
        stats_.total_lookups = 0;
        stats_.cache_hits = 0;
        stats_.cache_misses = 0;
    }

    /// Get cache statistics
    CacheStats get_stats() const {
        std::shared_lock<std::shared_mutex> lock(cache_mutex_);
        return stats_;
    }

    /// Set cache TTL (default: 60 seconds)
    void set_ttl(std::chrono::seconds ttl) {
        std::unique_lock<std::shared_mutex> lock(cache_mutex_);
        cache_ttl_ = ttl;
    }

private:
    struct CacheEntry {
        IndexMetadata metadata;
        std::chrono::steady_clock::time_point timestamp;
    };

    std::unordered_map<std::string, CacheEntry> metadata_cache_;
    mutable std::shared_mutex cache_mutex_;
    std::chrono::seconds cache_ttl_ = std::chrono::seconds(60);
    uint64_t generation_ = 0;
    mutable CacheStats stats_;
};

} // namespace themis
