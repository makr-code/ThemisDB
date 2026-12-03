#include <gtest/gtest.h>

#include "index/vector_index.h"
#include "index/vector_auto_buffer.h"
#include "index/rotary_embeddings.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "themis/base/interfaces/query_interface.h"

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

class UnsupportedEvaluator final : public themis::IExpressionEvaluator {
public:
    [[nodiscard]] bool evaluate(const std::string&, const void*) const override { return true; }
    [[nodiscard]] std::string get_expression_type() const override { return "unsupported_expression_v1"; }
};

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

TEST_F(VectorWriteValidation, InitializationRejectsInvalidHnswTuning) {
    themis::VectorIndexManager invalid(*db);
    EXPECT_FALSE(invalid.init("invalid-m", 3, themis::VectorIndexManager::Metric::L2,
                              0, 200, 64).ok);
    EXPECT_FALSE(invalid.init("invalid-ef-construction", 3, themis::VectorIndexManager::Metric::L2,
                              16, 0, 64).ok);
    EXPECT_FALSE(invalid.init("invalid-ef-search", 3, themis::VectorIndexManager::Metric::L2,
                              16, 200, 0).ok);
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

TEST_F(VectorWriteValidation, RejectedExternalWritesPreservePreviouslyStagedVectorRecords) {
    const auto key = themis::KeySchema::makeVectorKey("docs", "old");
    const auto staged = entity("old", {0, 1, 0}).serialize();
    const auto replacement = entity("old", {0, 0, 1});
    {
        auto batch = db->createWriteBatch();
        batch->put(key, staged);
        for (const auto& status : {index->addEntity(replacement, *batch),
                                   index->updateEntity(replacement, *batch),
                                   index->removeByPk("old", *batch)}) {
            EXPECT_FALSE(status.ok);
            EXPECT_FALSE(status.write_staged);
        }
        ASSERT_TRUE(batch->commit());
        EXPECT_EQ(stored("old"), staged);
    }
    const auto staged_again = entity("old", {1, 1, 0}).serialize();
    {
        auto txn = db->beginTransaction();
        ASSERT_TRUE(txn->isActive());
        ASSERT_TRUE(txn->put(key, staged_again));
        for (const auto& status : {index->addEntity(replacement, *txn),
                                   index->updateEntity(replacement, *txn),
                                   index->removeByPk("old", *txn)}) {
            EXPECT_FALSE(status.ok);
            EXPECT_FALSE(status.write_staged);
        }
        ASSERT_TRUE(txn->commit());
        EXPECT_EQ(stored("old"), staged_again);
    }
    // Raw writes do not publish to the manager cache.
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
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

TEST_F(VectorWriteValidation, SearchRejectsNonFiniteQueryValues) {
    const std::vector<std::string> whitelist{"old"};
    auto [knn_nan, knn_nan_results] =
        index->searchKnn({1.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f}, 1, &whitelist);
    EXPECT_FALSE(knn_nan.ok);
    EXPECT_TRUE(knn_nan_results.empty());
    EXPECT_NE(knn_nan.message.find("NaN"), std::string::npos);

    auto [knn_inf, knn_inf_results] =
        index->searchKnn({1.0f, std::numeric_limits<float>::infinity(), 0.0f}, 1);
    EXPECT_FALSE(knn_inf.ok);
    EXPECT_TRUE(knn_inf_results.empty());

    auto [radius_nan, radius_nan_results] =
        index->searchKnnRadius({1.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f}, 1.0f);
    EXPECT_FALSE(radius_nan.ok);
    EXPECT_TRUE(radius_nan_results.empty());

    const auto invalid_epsilon =
        index->searchKnnRadius({1.0f, 0.0f, 0.0f}, std::numeric_limits<float>::quiet_NaN());
    EXPECT_FALSE(invalid_epsilon.first.ok);
    EXPECT_TRUE(invalid_epsilon.second.empty());

    std::vector<themis::VectorIndexManager::AttributeFilter> post_filters{
        {"field", "value", themis::VectorIndexManager::AttributeFilter::Op::EQUALS}};
    auto [filtered_nan, filtered_nan_results] =
        index->searchKnnFiltered({1.0f, std::numeric_limits<float>::infinity(), 0.0f}, 1, post_filters);
    EXPECT_FALSE(filtered_nan.ok);
    EXPECT_TRUE(filtered_nan_results.empty());
}

TEST_F(VectorWriteValidation, EvaluatedSearchRejectsUnsupportedEvaluatorType) {
    UnsupportedEvaluator evaluator;
    auto [status, results] = index->searchKnnEvaluated({1.0f, 0.0f, 0.0f}, 1, &evaluator);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(results.empty());
    EXPECT_NE(status.message.find("unsupported evaluator type"), std::string::npos);

    auto [radius_status, radius_results] =
        index->searchKnnRadiusEvaluated({1.0f, 0.0f, 0.0f}, 1.0f, 5, &evaluator);
    EXPECT_FALSE(radius_status.ok);
    EXPECT_TRUE(radius_results.empty());
}

TEST_F(VectorWriteValidation, PreFilteredSearchRequiresSecondaryManagerWhenFiltersProvided) {
    std::vector<themis::VectorIndexManager::AttributeFilterV2> filters{
        themis::VectorIndexManager::AttributeFilterV2::Equals("tag", "news")};
    auto [status, results] = index->searchKnnPreFiltered({1.0f, 0.0f, 0.0f}, 1, filters, nullptr);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(results.empty());
    EXPECT_NE(status.message.find("SecondaryIndexManager is required"), std::string::npos);

    auto [radius_status, radius_results] =
        index->searchKnnRadiusPreFiltered({1.0f, 0.0f, 0.0f}, 1.0f, 5, filters, nullptr);
    EXPECT_FALSE(radius_status.ok);
    EXPECT_TRUE(radius_results.empty());
}

TEST_F(VectorWriteValidation, CustomFieldWritesRejectBeforeMutationEvenWithEmbeddingPresent) {
    const auto original = *stored("old");
    auto replacement = entity("old", {0, 0, 1});
    replacement.setField("custom", std::vector<float>{0, 1, 0});
    auto added = entity("new", {1, 0, 0});
    added.setField("custom", std::vector<float>{0, 1, 0});
    for (const auto& status : {index->addEntity(replacement, "custom"),
                               index->updateEntity(replacement, "custom"),
                               index->addBatch({added, replacement}, "custom"),
                               index->updateBatch({added, replacement}, "custom")}) {
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(status.write_staged);
        EXPECT_NE(status.message.find("embedding"), std::string::npos);
    }
    EXPECT_FALSE(stored("new"));
    expectOldUnchanged(original);
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("new"));
}

TEST_F(VectorWriteValidation, RotatedWritesRejectCustomFieldBeforeRotationOrMutation) {
    index.reset();
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("rotations", 4, themis::VectorIndexManager::Metric::L2).ok);
    themis::RotationConfig rotation{};
    rotation.hidden_dim = 4;
    rotation.num_rotation_pairs = 2;
    ASSERT_TRUE(index->setRotaryEmbeddingConfig(rotation).ok);
    themis::BaseEntity value("rotated");
    value.setField("embedding", std::vector<float>{1, 0, 0, 0});
    value.setField("custom", std::vector<float>{0, 1, 0, 0});
    const auto positional = index->addEntityWithRotation(value, "custom", 1);
    const auto relational = index->addEntityWithRelationalRotation(value, "custom", "edge");
    EXPECT_FALSE(positional.ok);
    EXPECT_FALSE(relational.ok);
    EXPECT_NE(positional.message.find("embedding"), std::string::npos);
    EXPECT_NE(relational.message.find("embedding"), std::string::npos);
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("rotations", "rotated")));
}

TEST_F(VectorWriteValidation, ScalarBufferQuantizationPreservesDimensionForAddAndUpdate) {
    int number = 0;
    for (const auto mode : {themis::VectorAutoBufferConfig::Compression::Quantization_Int8,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int16}) {
        SCOPED_TRACE(static_cast<int>(mode));
        themis::VectorAutoBufferConfig config;
        config.async_flush = false;
        config.compression = mode;
        themis::VectorAutoBuffer buffer(index.get(), config);
        const auto pk = "quantized" + std::to_string(number++);
        themis::BaseEntity value(pk);
        value.setField("embedding", std::vector<float>{1.0f, -0.5f, 0.0f});
        ASSERT_TRUE(buffer.add(value).ok);
        size_t flushed = 0;
        const auto add = buffer.flushWithStatus(flushed);
        ASSERT_TRUE(add.ok) << add.message;
        EXPECT_EQ(flushed, 1u);
        auto vector = index->getVectorByPk(pk);
        ASSERT_TRUE(vector);
        ASSERT_EQ(vector->size(), 3u);
        EXPECT_NEAR((*vector)[1], -0.5f, 0.005f);
        value.setField("embedding", std::vector<float>{2.0f, -1.0f, 0.5f});
        ASSERT_TRUE(buffer.update(value).ok);
        const auto update = buffer.flushWithStatus(flushed);
        ASSERT_TRUE(update.ok) << update.message;
        EXPECT_EQ(flushed, 1u);
        vector = index->getVectorByPk(pk);
        ASSERT_TRUE(vector);
        ASSERT_EQ(vector->size(), 3u);
        EXPECT_NEAR((*vector)[1], -1.0f, 0.01f);
    }
}

TEST_F(VectorWriteValidation, BufferRejectsCustomFieldAndRetainsPreviouslyQueuedWrites) {
    for (const auto mode : {themis::VectorAutoBufferConfig::Compression::None,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int8,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int16,
                            themis::VectorAutoBufferConfig::Compression::ProductQuantization}) {
        SCOPED_TRACE(static_cast<int>(mode));
        themis::VectorAutoBufferConfig config;
        config.async_flush = false;
        config.compression = mode;
        themis::VectorAutoBuffer buffer(index.get(), config);
        auto value = entity("buffered", {1, 0, 0});
        value.setField("custom", std::vector<float>{1, 2, 3});
        ASSERT_TRUE(buffer.add(value).ok);
        config.vector_field = "custom";
        buffer.setConfig(config);
        const auto add = buffer.add(value);
        const auto update = buffer.update(value);
        EXPECT_FALSE(add.ok);
        EXPECT_FALSE(update.ok);
        EXPECT_NE(add.message.find("not enqueued"), std::string::npos);
        EXPECT_NE(update.message.find("not enqueued"), std::string::npos);
        size_t flushed = 99;
        EXPECT_FALSE(buffer.flushWithStatus(flushed).ok);
        EXPECT_EQ(flushed, 0u);
        EXPECT_EQ(buffer.getStats().current_buffer_size, 1u);
        config.vector_field = "embedding";
        buffer.setConfig(config);
        ASSERT_TRUE(buffer.flushWithStatus(flushed).ok);
        EXPECT_EQ(flushed, 1u);
        EXPECT_EQ(index->getVectorByPk("buffered"), (std::vector<float>{1, 0, 0}));
    }
}

#ifndef THEMIS_HNSW_ENABLED
TEST_F(VectorWriteValidation, DefaultFieldIsReadableAfterReopen) {
    ASSERT_TRUE(index->addEntity(entity("direct", {1.0f, -0.5f, 0.0f})).ok);
    int number = 0;
    for (const auto mode : {themis::VectorAutoBufferConfig::Compression::None,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int8,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int16,
                            themis::VectorAutoBufferConfig::Compression::ProductQuantization}) {
        themis::VectorAutoBufferConfig config;
        config.async_flush = false;
        config.compression = mode;
        themis::VectorAutoBuffer buffer(index.get(), config);
        const auto pk = "reopen" + std::to_string(number++);
        themis::BaseEntity value(pk);
        value.setField("embedding", std::vector<float>{1.0f, -0.5f, 0.0f});
        ASSERT_TRUE(buffer.add(value).ok);
        size_t flushed = 0;
        ASSERT_TRUE(buffer.flushWithStatus(flushed).ok);
        ASSERT_EQ(flushed, 1u);
    }
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    for (const auto& pk : {"direct", "reopen0", "reopen1", "reopen2", "reopen3"}) {
        const auto value = index->getVectorByPk(pk);
        ASSERT_TRUE(value) << pk;
        ASSERT_EQ(value->size(), 3u);
        EXPECT_NEAR((*value)[1], -0.5f, 0.005f);
    }
    // Full-scan KNN is not asserted: its current prefix does not match vector keys.
}
#else
TEST_F(VectorWriteValidation, HnswStillRejectsReopenWithoutVerifiedGeneration) {
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    index = std::make_unique<themis::VectorIndexManager>(*db);
    const auto status = index->init("docs", 3, themis::VectorIndexManager::Metric::L2);
    EXPECT_FALSE(status.ok);
}
#endif

TEST_F(VectorWriteValidation, ScalarBufferQuantizationDoesNotMaskInvalidInputs) {
    for (const auto mode : {themis::VectorAutoBufferConfig::Compression::Quantization_Int8,
                            themis::VectorAutoBufferConfig::Compression::Quantization_Int16}) {
        for (const auto invalid : {std::numeric_limits<float>::quiet_NaN(),
                                   std::numeric_limits<float>::infinity()}) {
            themis::VectorAutoBufferConfig config;
            config.async_flush = false;
            config.compression = mode;
            themis::VectorAutoBuffer buffer(index.get(), config);
            ASSERT_TRUE(buffer.add(entity("invalid", {1.0f, invalid, 2.0f})).ok);
            size_t flushed = 0;
            EXPECT_FALSE(buffer.flushWithStatus(flushed).ok);
            EXPECT_EQ(flushed, 0u);
            EXPECT_FALSE(stored("invalid"));
        }
    }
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

TEST_F(VectorWriteValidation, DiskannInitializationFailsClosedWhenConfigurationIsInvalid) {
    index.reset();
    index = std::make_unique<themis::VectorIndexManager>(*db);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = themis::VectorIndexManager::AdvancedIndexConfig::Type::DISKANN;
    config.diskann_index_path.clear();
    ASSERT_TRUE(index->setAdvancedIndexConfig(config).ok);
    const auto status = index->init("docs", 3, themis::VectorIndexManager::Metric::L2);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("DiskANN"), std::string::npos);
}

TEST_F(VectorWriteValidation, HnswOwnedBatchesRemainCallable) {
    if (!index->isHnswEnabled()) GTEST_SKIP() << "HNSW not active in this build";
    ASSERT_TRUE(index->addBatch({entity("direct", {1, 0, 0})}).ok);
    ASSERT_TRUE(index->updateBatch({entity("direct", {0, 1, 0})}).ok);
    ASSERT_TRUE(index->removeBatch({"direct"}).ok);
    EXPECT_FALSE(stored("direct"));
}

} // namespace
