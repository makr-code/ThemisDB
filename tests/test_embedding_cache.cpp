#include <gtest/gtest.h>
#include "cache/embedding_cache.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "../benchmarks/benchmark_cleanup.h"

#include <filesystem>
#include <fstream>

TEST(EmbeddingCacheIndexRegression, StoresAndFindsIndexedEntries) {
    themis::bench::ScopedBenchmarkDirectory directory(
        std::filesystem::temp_directory_path(), "themis_embedding_cache_test");
    themis::EmbeddingCache::Config config;
    config.cache_dir = directory.path().string();
    config.embedding_dim = 3;
    config.use_vector_index = true;

    {
        themis::EmbeddingCache cache(config);
        ASSERT_TRUE(cache.store("first", {1.0f, 0.0f, 0.0f}, "first metadata"));
        ASSERT_TRUE(cache.store("second", {0.0f, 1.0f, 0.0f}, "second metadata"));

        const auto first = cache.query({1.0f, 0.0f, 0.0f});
        ASSERT_TRUE(first.has_value());
        EXPECT_EQ(first->query_text, "first");
        EXPECT_EQ(first->metadata, "first metadata");
        const auto second = cache.query({0.0f, 1.0f, 0.0f});
        ASSERT_TRUE(second.has_value());
        EXPECT_EQ(second->query_text, "second");
        EXPECT_FALSE(cache.query({0.0f, 0.0f, 1.0f}).has_value());
    }

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = config.cache_dir;
    db_config.create_if_missing = false;
    themis::RocksDBWrapper db(db_config);
    ASSERT_TRUE(db.open());
    EXPECT_TRUE(db.get(themis::KeySchema::makeVectorKey("embedding_cache", "emb_0")).has_value());
    EXPECT_TRUE(db.get(themis::KeySchema::makeVectorKey("embedding_cache", "emb_1")).has_value());
}

TEST(EmbeddingCacheIndexRegression, DatabaseOpenFailureUsesInMemoryFallback) {
    themis::bench::ScopedBenchmarkDirectory directory(
        std::filesystem::temp_directory_path(), "themis_embedding_cache_test");
    const auto blocker = directory.path() / "not_a_directory";
    {
        std::ofstream file(blocker);
        ASSERT_TRUE(file.good());
        file << "block directory creation";
        file.close();
        ASSERT_FALSE(file.fail());
    }

    themis::EmbeddingCache::Config config;
    config.cache_dir = (blocker / "db").string();
    config.embedding_dim = 3;
    config.use_vector_index = true;
    themis::EmbeddingCache cache(config);
    ASSERT_TRUE(cache.store("fallback", {1.0f, 0.0f, 0.0f}, "metadata"));
    const auto result = cache.query({1.0f, 0.0f, 0.0f});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->query_text, "fallback");
    EXPECT_EQ(result->metadata, "metadata");
    EXPECT_FALSE(cache.query({0.0f, 1.0f, 0.0f}).has_value());
}

// Disable embedding cache tests
#if 0
#include "cache/embedding_cache.h"
#include <vector>
#include <thread>
#include <chrono>

using namespace themis::cache;

class EmbeddingCacheTest : public ::testing::Test {
protected:
    void SetUp() override {
        EmbeddingCache::Config config;
        config.max_entries = 100;
        config.ttl_seconds = 3600;
        config.similarity_threshold = 0.95f;
        cache = std::make_unique<EmbeddingCache>(config);
    }

    void TearDown() override {
        cache.reset();
    }

    std::unique_ptr<EmbeddingCache> cache;
};

// ============================================================================
// Basic Functionality Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, StoreAndRetrieve) {
    std::vector<float> embedding = {0.1f, 0.2f, 0.3f, 0.4f};
    std::string query = "test query";
    
    cache->store(query, embedding);
    
    auto result = cache->query(embedding);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->query_text, query);
    EXPECT_EQ(result->embedding.size(), embedding.size());
}

TEST_F(EmbeddingCacheTest, SimilarityMatch) {
    std::vector<float> embedding1 = {0.1f, 0.2f, 0.3f, 0.4f};
    std::vector<float> embedding2 = {0.101f, 0.201f, 0.301f, 0.401f}; // Very similar
    
    cache->store("original query", embedding1);
    
    auto result = cache->query(embedding2);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->query_text, "original query");
}

TEST_F(EmbeddingCacheTest, NoMatchForDissimilar) {
    std::vector<float> embedding1 = {0.1f, 0.2f, 0.3f, 0.4f};
    std::vector<float> embedding2 = {0.9f, 0.8f, 0.7f, 0.6f}; // Very different
    
    cache->store("original query", embedding1);
    
    auto result = cache->query(embedding2);
    EXPECT_FALSE(result.has_value());
}

TEST_F(EmbeddingCacheTest, CacheMiss) {
    std::vector<float> embedding = {0.1f, 0.2f, 0.3f, 0.4f};
    
    auto result = cache->query(embedding);
    EXPECT_FALSE(result.has_value());
}

// ============================================================================
// LRU Eviction Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, LRUEviction) {
    EmbeddingCache::Config config;
    config.max_entries = 3;
    cache = std::make_unique<EmbeddingCache>(config);
    
    cache->store("query1", {0.1f, 0.2f});
    cache->store("query2", {0.3f, 0.4f});
    cache->store("query3", {0.5f, 0.6f});
    cache->store("query4", {0.7f, 0.8f}); // Should evict query1
    
    auto result1 = cache->query({0.1f, 0.2f});
    EXPECT_FALSE(result1.has_value()); // Evicted
    
    auto result4 = cache->query({0.7f, 0.8f});
    EXPECT_TRUE(result4.has_value()); // Still present
}

// ============================================================================
// TTL Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, TTLExpiration) {
    EmbeddingCache::Config config;
    config.ttl_seconds = 1; // 1 second TTL
    cache = std::make_unique<EmbeddingCache>(config);
    
    std::vector<float> embedding = {0.1f, 0.2f, 0.3f};
    cache->store("test", embedding);
    
    auto result1 = cache->query(embedding);
    EXPECT_TRUE(result1.has_value());
    
    std::this_thread::sleep_for(std::chrono::seconds(2));
    cache->clearExpired();
    
    auto result2 = cache->query(embedding);
    EXPECT_FALSE(result2.has_value()); // Expired
}

// ============================================================================
// Statistics Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, HitMissStatistics) {
    std::vector<float> embedding = {0.1f, 0.2f, 0.3f};
    
    cache->query(embedding); // Miss
    cache->store("test", embedding);
    cache->query(embedding); // Hit
    cache->query(embedding); // Hit
    
    auto stats = cache->getStatistics();
    EXPECT_EQ(stats.hits, 2);
    EXPECT_EQ(stats.misses, 1);
    EXPECT_GT(stats.hit_rate, 0.6); // 2/3
}

TEST_F(EmbeddingCacheTest, CostSavings) {
    std::vector<float> embedding = {0.1f, 0.2f, 0.3f};
    cache->store("test", embedding);
    
    cache->query(embedding); // Hit
    cache->query(embedding); // Hit
    
    auto stats = cache->getStatistics();
    EXPECT_GT(stats.cost_savings, 0.0); // Should have saved some cost
}

// ============================================================================
// Thread Safety Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, ConcurrentAccess) {
    const int num_threads = 10;
    const int ops_per_thread = 100;
    
    std::vector<std::thread> threads;
    
    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([this, i, ops_per_thread]() {
            for (int j = 0; j < ops_per_thread; ++j) {
                std::vector<float> embedding = {
                    static_cast<float>(i) / 100.0f,
                    static_cast<float>(j) / 100.0f
                };
                
                if (j % 2 == 0) {
                    cache->store("query_" + std::to_string(i) + "_" + std::to_string(j), embedding);
                } else {
                    cache->query(embedding);
                }
            }
        });
    }
    
    for (auto& thread : threads) {
        thread.join();
    }
    
    auto stats = cache->getStatistics();
    EXPECT_GT(stats.hits + stats.misses, 0);
}

// ============================================================================
// Edge Cases
// ============================================================================

TEST_F(EmbeddingCacheTest, EmptyEmbedding) {
    std::vector<float> empty_embedding;
    cache->store("empty", empty_embedding);
    
    auto result = cache->query(empty_embedding);
    // Implementation specific - might return true or false
}

TEST_F(EmbeddingCacheTest, LargeEmbedding) {
    std::vector<float> large_embedding(1536, 0.5f); // GPT-3 size
    cache->store("large", large_embedding);
    
    auto result = cache->query(large_embedding);
    EXPECT_TRUE(result.has_value());
}

TEST_F(EmbeddingCacheTest, ClearCache) {
    cache->store("test1", {0.1f, 0.2f});
    cache->store("test2", {0.3f, 0.4f});
    
    cache->clear();
    
    auto result = cache->query({0.1f, 0.2f});
    EXPECT_FALSE(result.has_value());
    
    auto stats = cache->getStatistics();
    EXPECT_EQ(stats.hits, 0);
    EXPECT_EQ(stats.misses, 1); // The query above
}

// ============================================================================
// Metric-Aware Tests
// ============================================================================

TEST_F(EmbeddingCacheTest, CosineMetric) {
    // Normalized vectors for cosine similarity
    std::vector<float> v1 = {1.0f, 0.0f, 0.0f};
    std::vector<float> v2 = {0.99f, 0.1f, 0.0f}; // Very similar direction
    
    cache->store("test", v1);
    auto result = cache->query(v2);
    EXPECT_TRUE(result.has_value()); // Should match with cosine similarity
}

#endif // 0

TEST(EmbeddingCacheDisabled, DISABLED_AllTestsSkipped) {
    GTEST_SKIP() << "Embedding cache tests are currently disabled";
}
