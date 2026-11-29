#include <gtest/gtest.h>

#include "index/vector_index.h"
#include "index/vector_auto_buffer.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <vector>

namespace {

themis::BaseEntity entity(const char* pk, const std::vector<float>& vector) {
    themis::BaseEntity result(pk);
    result.setField("embedding", vector);
    return result;
}

class VectorWriteValidation : public ::testing::Test {
protected:
    void SetUp() override {
        path = std::filesystem::temp_directory_path() /
            ("themis-vector-write-validation-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config config;
        config.db_path = path.string();
        db = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db->open());
        index = std::make_unique<themis::VectorIndexManager>(*db);
        ASSERT_TRUE(index->init("docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(index->addEntity(entity("old", {1, 0, 0})).ok);
    }

    void TearDown() override {
        index.reset();
        if (db) db->close();
        db.reset();
        std::filesystem::remove_all(path);
    }

    std::optional<std::vector<uint8_t>> stored(const char* pk) {
        return db->get(themis::KeySchema::makeVectorKey("docs", pk));
    }

    void expectOldUnchanged(const std::vector<uint8_t>& original) {
        ASSERT_EQ(stored("old"), original);
        auto [status, results] = index->searchKnn({1, 0, 0}, 10);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_EQ(results.size(), 1);
        EXPECT_EQ(results[0].pk, "old");
    }

    std::filesystem::path path;
    std::unique_ptr<themis::RocksDBWrapper> db;
    std::unique_ptr<themis::VectorIndexManager> index;
};

TEST_F(VectorWriteValidation, DirectAndExternalWritersRejectInvalidBeforeMutation) {
    const auto original = *stored("old");
    for (const auto& invalid : std::vector<themis::BaseEntity>{
             entity("old", {1, 2}),
             entity("old", {1, 2, 3, 4}),
             entity("old", {1, std::numeric_limits<float>::infinity(), 0}),
             entity("old", {1, std::numeric_limits<float>::quiet_NaN(), 0}),
             themis::BaseEntity("old")}) {
        EXPECT_FALSE(index->addEntity(invalid).ok);
        EXPECT_FALSE(index->updateEntity(invalid).ok);
        auto batch = db->createWriteBatch();
        EXPECT_FALSE(index->addEntity(invalid, *batch).ok);
        EXPECT_FALSE(index->updateEntity(invalid, *batch).ok);
        ASSERT_TRUE(batch->commit());
        auto txn = db->beginTransaction();
        ASSERT_TRUE(txn->isActive());
        EXPECT_FALSE(index->addEntity(invalid, *txn).ok);
        EXPECT_FALSE(index->updateEntity(invalid, *txn).ok);
        ASSERT_TRUE(txn->commit());
        expectOldUnchanged(original);
    }
}

TEST_F(VectorWriteValidation, BatchPreflightDoesNotPartiallyWriteOrDelete) {
    const auto original = *stored("old");
    const auto valid = entity("new", {0, 1, 0});
    const auto invalid = entity("old", {1, 2});
    EXPECT_FALSE(index->addBatch({valid, invalid}).ok);
    EXPECT_FALSE(index->updateBatch({valid, invalid}).ok);
    EXPECT_FALSE(stored("new"));
    expectOldUnchanged(original);

    // Verify the rejected writes remain absent after a real RocksDB reopen.
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("new"));
}

TEST_F(VectorWriteValidation, ValidBatchWritesAllItems) {
    ASSERT_TRUE(index->addBatch({entity("first", {0, 1, 0}),
                                entity("second", {0, 0, 1})}).ok);
    EXPECT_TRUE(stored("first"));
    EXPECT_TRUE(stored("second"));
    auto [status, results] = index->searchKnn({0, 1, 0}, 3);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 3);
    EXPECT_EQ(results[0].pk, "first");
}

TEST_F(VectorWriteValidation, ScannOwnedBatchesAndBufferedFlushRemainCallable) {
    index.reset();
    index = std::make_unique<themis::VectorIndexManager>(*db);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = themis::VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    ASSERT_TRUE(index->setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(index->init("docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(index->isAdvancedIndexEnabled());

    ASSERT_TRUE(index->addBatch({entity("direct", {1, 0, 0})}).ok);
    ASSERT_TRUE(stored("direct"));
    ASSERT_TRUE(index->updateBatch({entity("direct", {0, 1, 0})}).ok);
    ASSERT_TRUE(index->removeBatch({"direct"}).ok);
    EXPECT_FALSE(stored("direct"));

    themis::VectorAutoBufferConfig buffer_config;
    buffer_config.async_flush = false;
    buffer_config.max_vectors_per_buffer = 1000;
    themis::VectorAutoBuffer buffer(index.get(), buffer_config);
    ASSERT_TRUE(buffer.add(entity("buffered", {1, 0, 0})).ok);
    ASSERT_EQ(buffer.flush(), 1);
    ASSERT_TRUE(stored("buffered"));
    ASSERT_TRUE(buffer.update(entity("buffered", {0, 1, 0})).ok);
    ASSERT_EQ(buffer.flush(), 1);
    ASSERT_TRUE(buffer.remove("buffered").ok);
    ASSERT_EQ(buffer.flush(), 1);
    EXPECT_FALSE(stored("buffered"));
    // This compatibility test does not assert ANN/cache consistency.
}

TEST_F(VectorWriteValidation, HnswOwnedBatchesRemainCallable) {
    if (!index->isHnswEnabled()) GTEST_SKIP() << "HNSW not active in this build";
    ASSERT_TRUE(index->addBatch({entity("direct", {1, 0, 0})}).ok);
    ASSERT_TRUE(index->updateBatch({entity("direct", {0, 1, 0})}).ok);
    ASSERT_TRUE(index->removeBatch({"direct"}).ok);
    EXPECT_FALSE(stored("direct"));
}

} // namespace
