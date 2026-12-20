#include <gtest/gtest.h>
#include <stdexcept>

#include "index/vector_index.h"
#include "index/vector_auto_buffer.h"
#include "index/rotary_embeddings.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "themis/base/interfaces/query_interface.h"
#include "index/detail/vector_ownership_schema.h"

#include <nlohmann/json.hpp>
#include <openssl/sha.h>
#include <rocksdb/utilities/transaction_db.h>

#include <array>
#include <chrono>
#include <algorithm>
#include <barrier>
#include <future>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

themis::BaseEntity entity(const char* pk, const std::vector<float>& vector) {
    themis::BaseEntity result(pk);
    result.setField("embedding", vector);
    return result;
}

themis::BaseEntity ownedEntity(const std::string& pk,
                               const std::vector<float>& vector,
                               const std::string& tenant,
                               const std::string& collection) {
    themis::BaseEntity result(pk);
    result.setField("embedding", vector);
    themis::index::detail::VectorOwnership ownership;
    ownership.tenant_id = tenant;
    ownership.collection = collection;
    ownership.logical_pk = pk;
    const auto encoded = themis::index::detail::encodeVectorOwnership(ownership);
    if (encoded) result.setField("vector_ownership", *encoded);
    return result;
}

themis::VectorGenerationContract generationContract() {
    themis::VectorGenerationContract contract;
    contract.embedding_model_id = "model-a";
    contract.embedding_model_hash = "sha256-model-a";
    contract.embedding_dim = 3;
    contract.chunking_profile_id = "profile-a";
    contract.chunking_profile_hash = "sha256-profile-a";
    contract.index_schema_version = "2.0";
#ifdef THEMIS_HNSW_ENABLED
    contract.ann_backend = "hnsw";
#else
    contract.ann_backend = "brute-force";
#endif
    return contract;
}

std::string testSha256(std::string_view value) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    EXPECT_TRUE(SHA256(
        reinterpret_cast<const unsigned char*>(value.data()), value.size(),
        digest.data()));
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0f]);
    }
    return result;
}

std::filesystem::path scopedSnapshotFile(const std::filesystem::path& directory) {
    return directory / "scoped-ann-snapshot.json";
}

void rewriteScopedSnapshot(
    const std::filesystem::path& directory,
    nlohmann::json envelope) {
    envelope["payload_sha256"] =
        testSha256(envelope.at("payload").dump());
    std::ofstream output(
        scopedSnapshotFile(directory), std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(output);
    const auto encoded = envelope.dump();
    output.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
    output.close();
    ASSERT_TRUE(output);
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
        if (db) (void)db->close();
        db.reset();
        std::filesystem::remove_all(path);
        std::filesystem::remove_all(path.string() + "-backup");
        std::filesystem::remove_all(path.string() + "-scoped-snapshot");
        std::filesystem::remove_all(path.string() + "-scoped-snapshot-stale");
    }

    std::optional<std::vector<uint8_t>> stored(const char* pk) {
        auto read =
            db->get(themis::KeySchema::makeVectorKey("docs", pk));
        if (!read) {
            throw std::runtime_error(read.error().message());
        }
        return std::move(read.value());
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

TEST_F(VectorWriteValidation,
       FilteredSearchReportsCandidateExhaustionBeforeTopKCompletion) {
    auto near = entity("near", {0.99f, 0.01f, 0.0f});
    near.setField("category", std::string("drop"));
    auto far_a = entity("far-a", {-1.0f, 0.0f, 0.0f});
    far_a.setField("category", std::string("keep"));
    auto far_b = entity("far-b", {-0.9f, 0.1f, 0.0f});
    far_b.setField("category", std::string("keep"));
    ASSERT_TRUE(index->addBatch({near, far_a, far_b}).ok);

    const std::vector<themis::VectorIndexManager::AttributeFilter> filters{
        {"category", "keep",
         themis::VectorIndexManager::AttributeFilter::Op::EQUALS}};
    const auto [status, results] =
        index->searchKnnFiltered({1.0f, 0.0f, 0.0f}, 2, filters, 1);

    EXPECT_TRUE(status.ok);
    EXPECT_FALSE(status.complete);
    EXPECT_LT(results.size(), 2u);
    EXPECT_NE(status.message.find("candidate multiplier exhausted"),
              std::string::npos);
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
    rotation.computeThetaCache();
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
    const auto persisted = db->get(
        themis::KeySchema::makeVectorKey("rotations", "rotated"));
    ASSERT_TRUE(persisted);
    EXPECT_FALSE(persisted.value());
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
    auto [search_status, results] = index->searchKnn({1.0f, -0.5f, 0.0f}, 10);
    ASSERT_TRUE(search_status.ok) << search_status.message;
    ASSERT_EQ(results.size(), 6u);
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
    ASSERT_TRUE(db->del(themis::KeySchema::makeVectorKey("docs", "old")));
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
    const auto config_status = index->setAdvancedIndexConfig(config);
    if (!config_status.ok) {
        EXPECT_NE(config_status.message.find("DiskANN"), std::string::npos);
        return;
    }
    const auto status =
        index->init("docs", 3, themis::VectorIndexManager::Metric::L2);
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

TEST_F(VectorWriteValidation, ScopedNamespacesAreLengthPrefixedAndIsolated) {
    index.reset();
    const themis::VectorNamespaceIdentity first_scope{"tenant:a", "collection"};
    const themis::VectorNamespaceIdentity second_scope{"tenant", "a:collection"};
    themis::VectorIndexManager first(*db);
    themis::VectorIndexManager second(*db);
    ASSERT_TRUE(first.initScoped(first_scope, "shared-index", 3,
                                 themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(second.initScoped(second_scope, "shared-index", 3,
                                  themis::VectorIndexManager::Metric::L2).ok);

    ASSERT_TRUE(first.addEntity(ownedEntity("pk:one", {1, 0, 0},
                                             first_scope.tenant_id,
                                             first_scope.collection)).ok);
    ASSERT_TRUE(second.addEntity(ownedEntity("pk:one", {0, 1, 0},
                                              second_scope.tenant_id,
                                              second_scope.collection)).ok);
    ASSERT_TRUE(first.addEntity(ownedEntity("pk-two", {0, 0, 1},
                                             first_scope.tenant_id,
                                             first_scope.collection)).ok);
    // The logical object name is a separate key component too.
    themis::VectorIndexManager other_index(*db);
    ASSERT_TRUE(other_index.initScoped(first_scope, "shared:index", 3,
                                       themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(other_index.addEntity(ownedEntity("pk:one", {0, 0, 1},
                                                   first_scope.tenant_id,
                                                   first_scope.collection)).ok);
#ifdef THEMIS_HNSW_ENABLED
    EXPECT_TRUE(first.isHnswEnabled());
    EXPECT_TRUE(second.isHnswEnabled());
    EXPECT_TRUE(other_index.isHnswEnabled());
#endif

    std::vector<std::string> physical_keys;
    ASSERT_TRUE(db->scanPrefix("v2:vec:", [&](std::string_view key, std::string_view) {
        physical_keys.emplace_back(key);
        return true;
    }));
    ASSERT_EQ(physical_keys.size(), 4u);
    std::sort(physical_keys.begin(), physical_keys.end());
    EXPECT_EQ(std::unique(physical_keys.begin(), physical_keys.end()), physical_keys.end());

    EXPECT_EQ(first.getVectorByPk("pk:one"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(second.getVectorByPk("pk:one"), (std::vector<float>{0, 1, 0}));
    auto [first_search, first_results] = first.searchKnn({1, 0, 0}, 10);
    auto [second_search, second_results] = second.searchKnn({0, 1, 0}, 10);
    ASSERT_TRUE(first_search.ok) << first_search.message;
    ASSERT_TRUE(second_search.ok) << second_search.message;
    ASSERT_EQ(first_results.size(), 2u);
    ASSERT_EQ(second_results.size(), 1u);
    EXPECT_EQ(first_results.front().pk, "pk:one");
    EXPECT_EQ(second_results.front().pk, "pk:one");

    ASSERT_TRUE(first.removeByPk("pk:one").ok);
    EXPECT_FALSE(first.getVectorByPk("pk:one"));
    EXPECT_EQ(second.getVectorByPk("pk:one"), (std::vector<float>{0, 1, 0}));
    auto [after_delete, remaining] = second.searchKnn({0, 1, 0}, 10);
    ASSERT_TRUE(after_delete.ok) << after_delete.message;
    ASSERT_EQ(remaining.size(), 1u);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("docs", "old")));
}

TEST_F(VectorWriteValidation, ScopedWriterLeaseFencesRawAndPreviouslyStagedWrites) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    const std::string staged_key = "v2:vec:";
    const auto staged_value = entity("staged", {0, 1, 0}).serialize();
    auto staged_batch = db->createWriteBatch();
    staged_batch->put(staged_key, staged_value);
    auto staged_indexed_batch = db->createWriteBatchWithIndex();
    staged_indexed_batch->put(staged_key, staged_value);
    auto staged_transaction = db->beginTransaction();
    ASSERT_TRUE(staged_transaction->isActive());
    ASSERT_TRUE(staged_transaction->put(staged_key, staged_value));

    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "owned", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);

        themis::VectorIndexManager duplicate(*db);
        EXPECT_FALSE(duplicate.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        db->close();
        EXPECT_TRUE(db->isOpen());
        EXPECT_FALSE(db->open());
        EXPECT_TRUE(db->isOpen());

        std::string vector_key;
        std::string manifest_key;
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec:", [&](std::string_view key, std::string_view) {
                if (key.ends_with("owned")) vector_key.assign(key);
                return true;
            }));
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
        ASSERT_FALSE(vector_key.empty());
        ASSERT_FALSE(manifest_key.empty());
        const auto generation_key = manifest_key + ":generation";

        EXPECT_FALSE(db->put(vector_key, staged_value));
        EXPECT_FALSE(db->del(vector_key));
        EXPECT_FALSE(db->put(manifest_key, staged_value));
        EXPECT_FALSE(db->del(manifest_key));
        EXPECT_FALSE(db->put(generation_key, staged_value));
        EXPECT_FALSE(db->del(generation_key));

        auto raw_batch = db->createWriteBatch();
        raw_batch->put(vector_key, staged_value);
        EXPECT_FALSE(raw_batch->commit());

        auto raw_indexed_batch = db->createWriteBatchWithIndex();
        raw_indexed_batch->del(vector_key);
        EXPECT_FALSE(raw_indexed_batch->commit());

        auto raw_transaction = db->beginTransaction();
        ASSERT_TRUE(raw_transaction->isActive());
        EXPECT_FALSE(raw_transaction->put(vector_key, staged_value));
        EXPECT_FALSE(raw_transaction->commit());

        ASSERT_TRUE(scoped.updateEntity(ownedEntity(
            "owned", {0, 1, 0}, scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(scoped.addBatch({ownedEntity(
            "batch", {0, 0, 1}, scope.tenant_id, scope.collection)}).ok);
        ASSERT_TRUE(scoped.updateBatch({ownedEntity(
            "batch", {1, 0, 0}, scope.tenant_id, scope.collection)}).ok);
        ASSERT_TRUE(scoped.removeBatch({"batch"}).ok);
        ASSERT_TRUE(scoped.removeByPk("owned").ok);
        const auto vector_read = db->get(vector_key);
        ASSERT_TRUE(vector_read);
        EXPECT_FALSE(vector_read.value());
        const auto staged_read = db->get(staged_key);
        ASSERT_TRUE(staged_read);
        EXPECT_FALSE(staged_read.value());

        EXPECT_FALSE(staged_batch->commit());
        EXPECT_FALSE(staged_indexed_batch->commit());
        EXPECT_FALSE(staged_transaction->commit());
    }

    const auto staged_read = db->get(staged_key);
    ASSERT_TRUE(staged_read);
    EXPECT_FALSE(staged_read.value());
}

#if __has_include(<rocksdb/utilities/backup_engine.h>)
TEST_F(VectorWriteValidation,
       ScopedBackupRestoreRebuildsExactManifestGeneration) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "backup"};
    const auto contract = generationContract();
    const auto backup_path = path.string() + "-backup";
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
            16, 200, 64, "", contract).ok);
        ASSERT_TRUE(scoped.addBatch({
            ownedEntity("before-a", {1, 0, 0},
                        scope.tenant_id, scope.collection),
            ownedEntity("before-b", {0, 1, 0},
                        scope.tenant_id, scope.collection)}).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) {
                    manifest_key.assign(key);
                }
                return true;
            }));
    }

    ASSERT_TRUE(db->createIncrementalBackup(backup_path));
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
            16, 200, 64, "", contract).ok);
        EXPECT_FALSE(db->restoreFromBackup(backup_path));
        EXPECT_TRUE(db->isOpen());

        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "after-backup", {0, 0, 1},
            scope.tenant_id, scope.collection)).ok);
        EXPECT_EQ(scoped.getVectorCount(), 3u);
    }

    ASSERT_TRUE(db->restoreFromBackup(backup_path));
    ASSERT_TRUE(db->isOpen());

    themis::VectorIndexManager restored(*db);
    ASSERT_TRUE(restored.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", contract).ok);
    EXPECT_EQ(restored.getVectorCount(), 2u);
    EXPECT_TRUE(restored.getVectorByPk("before-a"));
    EXPECT_TRUE(restored.getVectorByPk("before-b"));
    EXPECT_FALSE(restored.getVectorByPk("after-backup"));
    ASSERT_TRUE(restored.rebuildFromStorage().ok);

    const auto manifest_bytes = db->get(manifest_key);
    ASSERT_TRUE(manifest_bytes);
    ASSERT_TRUE(manifest_bytes.value());
    const auto manifest = nlohmann::json::parse(
        std::string(manifest_bytes.value()->begin(),
                    manifest_bytes.value()->end()));
    EXPECT_EQ(manifest.at("schema_version").get<int>(), 2);
    EXPECT_EQ(manifest.at("entry_count").get<uint64_t>(), 2u);
    EXPECT_EQ(manifest.at("content_sha256").get<std::string>().size(), 64u);
    EXPECT_TRUE(db->get(manifest_key + ":generation"));
    auto [status, results] = restored.searchKnn({1, 0, 0}, 10);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 2u);
}
#endif

#ifndef THEMIS_HNSW_ENABLED
TEST_F(VectorWriteValidation,
       ScopedSnapshotBruteForceSaveReopenAndLoadSameGeneration) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "snapshot-reopen"};
    const auto snapshot_path = path.string() + "-scoped-snapshot";
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
            16, 200, 64, "", generationContract()).ok);
        ASSERT_TRUE(scoped.addBatch({
            ownedEntity("a", {1, 0, 0},
                        scope.tenant_id, scope.collection),
            ownedEntity("b", {0, 1, 0},
                        scope.tenant_id, scope.collection),
        }).ok);
        ASSERT_TRUE(scoped.saveIndex(snapshot_path).ok);
    }

    db->close();
    ASSERT_TRUE(db->open());
    themis::VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
    const auto load = reopened.loadIndex(snapshot_path);
    ASSERT_TRUE(load.ok) << load.message;
    EXPECT_EQ(reopened.getVectorByPk("a"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(reopened.getVectorByPk("b"), (std::vector<float>{0, 1, 0}));
    auto [status, results] = reopened.searchKnn({1, 0, 0}, 2);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 2u);
    EXPECT_EQ(results.front().pk, "a");
}
#endif

#ifdef THEMIS_HNSW_ENABLED
TEST_F(VectorWriteValidation,
       ScopedSnapshotHnswSaveLoadRebuildsActualBackend) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "snapshot-hnsw"};
    const auto snapshot_path = path.string() + "-scoped-snapshot";
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
            16, 200, 64, "", generationContract()).ok);
        ASSERT_TRUE(scoped.isHnswEnabled());
        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "a", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(scoped.saveIndex(snapshot_path).ok);
    }

    themis::VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
    ASSERT_TRUE(reopened.isHnswEnabled());
    const auto load = reopened.loadIndex(snapshot_path);
    ASSERT_TRUE(load.ok) << load.message;
    auto [status, results] = reopened.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().pk, "a");
}
#endif

TEST_F(VectorWriteValidation,
       ScopedSnapshotRejectsStaleGenerationAndLeavesManagerAvailable) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "snapshot-stale"};
    const auto snapshot_path = path.string() + "-scoped-snapshot-stale";
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
    ASSERT_TRUE(scoped.addEntity(ownedEntity(
        "record", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
    ASSERT_TRUE(scoped.saveIndex(snapshot_path).ok);
    ASSERT_TRUE(scoped.updateEntity(ownedEntity(
        "record", {0, 1, 0}, scope.tenant_id, scope.collection)).ok);

    const auto load = scoped.loadIndex(snapshot_path);
    EXPECT_FALSE(load.ok);
    EXPECT_NE(load.message.find("does not match"), std::string::npos);
    EXPECT_EQ(scoped.getVectorByPk("record"), (std::vector<float>{0, 1, 0}));
    auto [status, results] = scoped.searchKnn({0, 1, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().pk, "record");
}

TEST_F(VectorWriteValidation,
       ScopedSnapshotRejectsContractAndManifestCorruptionWithoutMutation) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "snapshot-corrupt"};
    const auto snapshot_path = path.string() + "-scoped-snapshot";
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
    ASSERT_TRUE(scoped.addEntity(ownedEntity(
        "record", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
    ASSERT_TRUE(scoped.saveIndex(snapshot_path).ok);

    std::ifstream input(scopedSnapshotFile(snapshot_path));
    ASSERT_TRUE(input);
    const auto original_envelope = nlohmann::json::parse(input);
    auto envelope = original_envelope;
    envelope["payload"]["generation_contract"]["embedding_model_id"] = "other";
    rewriteScopedSnapshot(snapshot_path, envelope);
    EXPECT_FALSE(scoped.loadIndex(snapshot_path).ok);
    EXPECT_EQ(scoped.getVectorByPk("record"), (std::vector<float>{1, 0, 0}));

    rewriteScopedSnapshot(snapshot_path, original_envelope);
    std::string manifest_key;
    ASSERT_TRUE(db->scanPrefix(
        "v2:vec-meta:", [&](std::string_view key, std::string_view) {
            if (!key.ends_with(":generation")) manifest_key.assign(key);
            return true;
        }));
    const auto manifest_bytes = db->get(manifest_key);
    ASSERT_TRUE(manifest_bytes);
    ASSERT_TRUE(manifest_bytes.value());
    auto manifest = nlohmann::json::parse(*manifest_bytes.value());
    manifest["entry_count"] = 99;
    const auto encoded = manifest.dump();
    ASSERT_TRUE(db->getRawDB()->Put(
        rocksdb::WriteOptions{}, manifest_key, encoded).ok());

    EXPECT_FALSE(scoped.loadIndex(snapshot_path).ok);
    EXPECT_EQ(scoped.getVectorByPk("record"), (std::vector<float>{1, 0, 0}));
    auto [status, results] = scoped.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
}

TEST_F(VectorWriteValidation, ScopedSnapshotTargetIsNeverOverwritten) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "snapshot-overwrite"};
    const auto snapshot_path = path.string() + "-scoped-snapshot";
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
    ASSERT_TRUE(scoped.saveIndex(snapshot_path).ok);
    std::ifstream before(scopedSnapshotFile(snapshot_path), std::ios::binary);
    const std::string original(
        (std::istreambuf_iterator<char>(before)),
        std::istreambuf_iterator<char>());
    ASSERT_TRUE(scoped.addEntity(ownedEntity(
        "record", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
    const auto second = scoped.saveIndex(snapshot_path);
    EXPECT_FALSE(second.ok);
    std::ifstream after(scopedSnapshotFile(snapshot_path), std::ios::binary);
    const std::string preserved(
        (std::istreambuf_iterator<char>(after)),
        std::istreambuf_iterator<char>());
    EXPECT_EQ(preserved, original);
}

TEST_F(VectorWriteValidation, ScopedManifestBindsIdentityDimensionAndMetric) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
        ASSERT_FALSE(manifest_key.empty());
        const auto stored = db->get(manifest_key);
        ASSERT_TRUE(stored);
        ASSERT_TRUE(stored.value().has_value());
        const std::string value(
            stored.value()->begin(), stored.value()->end());
        const auto expected = nlohmann::json{
            {"format", "themis.scoped-vector-namespace"},
            {"schema_version", 2},
            {"tenant_id", "tenant"},
            {"collection", "collection"},
            {"logical_index", "docs"},
            {"dimension", 3},
            {"metric", "L2"},
            {"entry_count", 0},
            {"content_sha256",
             "e3b0c44298fc1c149afbf4c8996fb924"
             "27ae41e4649b934ca495991b7852b855"},
            {"generation_contract", nlohmann::json{
                {"embedding_model_id", ""},
                {"embedding_model_hash", ""},
                {"embedding_dim", 3},
                {"chunking_profile_id", ""},
                {"chunking_profile_hash", ""},
                {"index_schema_version", "2.0"},
#ifdef THEMIS_HNSW_ENABLED
                {"ann_backend", "hnsw"},
#else
                {"ann_backend", "brute-force"},
#endif
            }},
        }.dump();
        EXPECT_EQ(value, expected);
    }

    themis::VectorIndexManager wrong_dimension(*db);
    EXPECT_FALSE(wrong_dimension.initScoped(
        scope, "docs", 4, themis::VectorIndexManager::Metric::L2).ok);

    themis::VectorIndexManager reopened(*db);
    EXPECT_TRUE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedGenerationContractRequiresCompleteIdentity) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "contract"};
    auto partial = generationContract();
    partial.chunking_profile_hash.clear();

    themis::VectorIndexManager rejected(*db);
    EXPECT_FALSE(rejected.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", partial).ok);
    bool persisted = false;
    ASSERT_TRUE(db->scanPrefix(
        "v2:vec-meta:", [&](std::string_view, std::string_view) {
            persisted = true;
            return true;
        }));
    EXPECT_FALSE(persisted);

    themis::VectorIndexManager initialized(*db);
    ASSERT_TRUE(initialized.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", generationContract()).ok);
}

TEST_F(VectorWriteValidation, ScopedGenerationContractMismatchFailsClosed) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "contract-mismatch"};
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
            16, 200, 64, "", generationContract()).ok);
    }

    auto mismatch = generationContract();
    mismatch.embedding_model_hash = "sha256-model-b";
    themis::VectorIndexManager reopened(*db);
    EXPECT_FALSE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2,
        16, 200, 64, "", mismatch).ok);
}

TEST_F(VectorWriteValidation, ScopedCommitGenerationTracksAtomicMutationBatches) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
        ASSERT_FALSE(manifest_key.empty());
        const auto generationValue = [&]() {
            const auto stored = db->get(manifest_key + ":generation");
            EXPECT_TRUE(stored);
            return stored && stored.value()
                ? std::string(stored.value()->begin(), stored.value()->end())
                : std::string{};
        };
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:0");
        EXPECT_FALSE(scoped.addEntity(ownedEntity(
            "invalid", {1, 0}, scope.tenant_id, scope.collection)).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:0");

        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "direct", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:1");
        ASSERT_TRUE(scoped.updateEntity(ownedEntity(
            "direct", {0, 1, 0}, scope.tenant_id, scope.collection)).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:2");
        ASSERT_TRUE(scoped.addBatch({
            ownedEntity("batch-a", {0, 0, 1}, scope.tenant_id, scope.collection),
            ownedEntity("batch-b", {1, 1, 0}, scope.tenant_id, scope.collection)}).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:3");
        ASSERT_TRUE(scoped.updateBatch({
            ownedEntity("batch-a", {0, 1, 1}, scope.tenant_id, scope.collection)}).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:4");
        ASSERT_TRUE(scoped.removeByPk("batch-b").ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:5");
        ASSERT_TRUE(scoped.removeBatch({"direct", "batch-a"}).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:6");

        ASSERT_TRUE(scoped.addBatch({}).ok);
        ASSERT_TRUE(scoped.updateBatch({}).ok);
        ASSERT_TRUE(scoped.removeBatch({}).ok);
        EXPECT_EQ(generationValue(), "themis.scoped-vector-generation:v1:6");
    }

    db->close();
    ASSERT_TRUE(db->open());
    themis::VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.initScoped(scope, "docs", 3,
                                    themis::VectorIndexManager::Metric::L2).ok);
    auto [search_status, results] = reopened.searchKnn({1, 0, 0}, 10);
    ASSERT_TRUE(search_status.ok) << search_status.message;
    EXPECT_TRUE(results.empty());
}

TEST_F(VectorWriteValidation, ScopedManifestTracksCountAndDigestOnMutation) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "content-manifest"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
        ASSERT_FALSE(manifest_key.empty());

        ASSERT_TRUE(scoped.addBatch({
            ownedEntity("a", {1, 0, 0}, scope.tenant_id, scope.collection),
            ownedEntity("b", {0, 1, 0}, scope.tenant_id, scope.collection),
        }).ok);
        const auto added_bytes = db->get(manifest_key);
        ASSERT_TRUE(added_bytes);
        ASSERT_TRUE(added_bytes.value());
        const auto added = nlohmann::json::parse(*added_bytes.value());
        EXPECT_EQ(added["entry_count"].get<uint64_t>(), 2u);
        const auto added_digest = added["content_sha256"].get<std::string>();
        EXPECT_EQ(added_digest.size(), 64u);

        ASSERT_TRUE(scoped.removeByPk("a").ok);
        const auto removed_bytes = db->get(manifest_key);
        ASSERT_TRUE(removed_bytes);
        ASSERT_TRUE(removed_bytes.value());
        const auto removed = nlohmann::json::parse(*removed_bytes.value());
        EXPECT_EQ(removed["entry_count"].get<uint64_t>(), 1u);
        EXPECT_NE(removed["content_sha256"].get<std::string>(), added_digest);
    }

    themis::VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedStartupRejectsCountAndDigestMutation) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "manifest-corruption"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "record", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(manifest_key.empty());

    const auto count_bytes = db->get(manifest_key);
    ASSERT_TRUE(count_bytes);
    ASSERT_TRUE(count_bytes.value());
    auto count_manifest = nlohmann::json::parse(*count_bytes.value());
    count_manifest["entry_count"] = 2;
    auto encoded = count_manifest.dump();
    ASSERT_TRUE(db->put(
        manifest_key,
        std::vector<uint8_t>(encoded.begin(), encoded.end())));
    {
        themis::VectorIndexManager wrong_count(*db);
        EXPECT_FALSE(wrong_count.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    }

    count_manifest["entry_count"] = 1;
    count_manifest["content_sha256"] =
        "0000000000000000000000000000000000000000000000000000000000000000";
    encoded = count_manifest.dump();
    ASSERT_TRUE(db->put(
        manifest_key,
        std::vector<uint8_t>(encoded.begin(), encoded.end())));
    themis::VectorIndexManager wrong_digest(*db);
    EXPECT_FALSE(wrong_digest.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedRebuildRejectsMutatedManifest) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "rebuild-manifest"};
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(scoped.addEntity(ownedEntity(
        "record", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);

    std::string manifest_key;
    ASSERT_TRUE(db->scanPrefix(
        "v2:vec-meta:", [&](std::string_view key, std::string_view) {
            if (!key.ends_with(":generation")) manifest_key.assign(key);
            return true;
        }));
    ASSERT_FALSE(manifest_key.empty());
    const auto manifest_bytes = db->get(manifest_key);
    ASSERT_TRUE(manifest_bytes);
    ASSERT_TRUE(manifest_bytes.value());
    auto manifest = nlohmann::json::parse(*manifest_bytes.value());
    manifest["entry_count"] = 2;
    const auto encoded = manifest.dump();
    ASSERT_TRUE(db->getRawDB()->Put(
        rocksdb::WriteOptions{}, manifest_key, encoded).ok());

    EXPECT_FALSE(scoped.rebuildFromStorage().ok);
    auto [status, results] = scoped.searchKnn({1, 0, 0}, 10);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(results.empty());
}

TEST_F(VectorWriteValidation, ScopedSchemaV1WithGenerationFailsClosed) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "v1-reopen"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(manifest_key.empty());
    const auto manifest_bytes = db->get(manifest_key);
    ASSERT_TRUE(manifest_bytes);
    ASSERT_TRUE(manifest_bytes.value());
    auto manifest = nlohmann::json::parse(*manifest_bytes.value());
    manifest["schema_version"] = 1;
    const auto encoded = manifest.dump();
    ASSERT_TRUE(db->put(
        manifest_key,
        std::vector<uint8_t>(encoded.begin(), encoded.end())));
    ASSERT_TRUE(db->get(manifest_key + ":generation"));

    themis::VectorIndexManager reopened(*db);
    EXPECT_FALSE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedStartupRejectsMissingOrMalformedGeneration) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(manifest_key.empty());
    const auto generation_key = manifest_key + ":generation";
    ASSERT_TRUE(db->del(generation_key));

    themis::VectorIndexManager missing(*db);
    EXPECT_FALSE(missing.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);

    const std::string malformed = "themis.scoped-vector-generation:v1:01";
    ASSERT_TRUE(db->put(generation_key,
                        std::vector<uint8_t>(malformed.begin(), malformed.end())));
    themis::VectorIndexManager invalid(*db);
    EXPECT_FALSE(invalid.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);

    const std::string unsupported = "themis.scoped-vector-generation:v2:0";
    ASSERT_TRUE(db->put(generation_key,
                        std::vector<uint8_t>(unsupported.begin(), unsupported.end())));
    themis::VectorIndexManager unknown_version(*db);
    EXPECT_FALSE(unknown_version.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedStartupRejectsOrphanGenerationWithoutRecords) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(manifest_key.empty());
    ASSERT_TRUE(db->del(manifest_key));

    themis::VectorIndexManager reopened(*db);
    const auto status = reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find(
                  "generation record exists without a namespace manifest"),
              std::string::npos);
}

TEST_F(VectorWriteValidation, ScopedInitRejectsRecordsWithoutManifest) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "durable", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
    }

    ASSERT_TRUE(db->scanPrefix(
        "v2:vec-meta:", [&](std::string_view key, std::string_view) {
            if (!key.ends_with(":generation")) manifest_key.assign(key);
            return true;
        }));
    ASSERT_FALSE(manifest_key.empty());
    ASSERT_TRUE(db->del(manifest_key));

    themis::VectorIndexManager reopened(*db);
    EXPECT_FALSE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorWriteValidation, ScopedStartupRejectsCorruptManifest) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string manifest_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(scoped.addEntity(ownedEntity(
            "durable", {1, 0, 0}, scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec-meta:", [&](std::string_view key, std::string_view) {
                if (!key.ends_with(":generation")) manifest_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(manifest_key.empty());
    ASSERT_TRUE(db->put(manifest_key, "{malformed"));

    themis::VectorIndexManager reopened(*db);
    EXPECT_FALSE(reopened.initScoped(
        scope, "docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    auto [search_status, results] = reopened.searchKnn({1, 0, 0}, 10);
    EXPECT_FALSE(search_status.ok);
    EXPECT_TRUE(results.empty());
}

TEST_F(VectorWriteValidation, ScopedWritesRequireExactOwnerTuple) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(scope, "owned", 3,
                                  themis::VectorIndexManager::Metric::L2).ok);

    auto missing = entity("missing-owner", {1, 0, 0});
    auto wrong_scope = ownedEntity("wrong-owner", {0, 1, 0}, "other-tenant", "collection");
    auto wrong_pk = ownedEntity("wrong-pk", {0, 0, 1}, "tenant", "collection");
    auto encoded_wrong_pk = themis::index::detail::VectorOwnership{};
    encoded_wrong_pk.tenant_id = "tenant";
    encoded_wrong_pk.collection = "collection";
    encoded_wrong_pk.logical_pk = "different-pk";
    const auto wrong_pk_metadata = themis::index::detail::encodeVectorOwnership(encoded_wrong_pk);
    ASSERT_TRUE(wrong_pk_metadata);
    wrong_pk.setField("vector_ownership", *wrong_pk_metadata);
    auto malformed = entity("malformed-owner", {1, 1, 0});
    malformed.setField("vector_ownership", std::string("TVOWN-invalid"));

    EXPECT_FALSE(scoped.addEntity(missing).ok);
    EXPECT_FALSE(scoped.addEntity(wrong_scope).ok);
    EXPECT_FALSE(scoped.addEntity(wrong_pk).ok);
    EXPECT_FALSE(scoped.addEntity(malformed).ok);
    EXPECT_EQ(scoped.getVectorCount(), 0u);
    const auto missing_owner_read = db->get(
        themis::KeySchema::makeVectorKey("owned", "missing-owner"));
    ASSERT_TRUE(missing_owner_read);
    EXPECT_FALSE(missing_owner_read.value());
    const auto wrong_owner_read = db->get(
        themis::KeySchema::makeVectorKey("owned", "wrong-owner"));
    ASSERT_TRUE(wrong_owner_read);
    EXPECT_FALSE(wrong_owner_read.value());
}

TEST_F(VectorWriteValidation, ScopedNamespaceRejectsEncodedVectorRepresentations) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string persisted_key;
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);

        auto encrypted = ownedEntity("encrypted", {1, 0, 0}, scope.tenant_id, scope.collection);
        encrypted.setField("embedding_encrypted", std::string("unsupported"));
        auto quantized = ownedEntity("quantized", {0, 1, 0}, scope.tenant_id, scope.collection);
        quantized.setField("embedding_q", std::vector<uint8_t>{1, 2, 3});
        quantized.setField("embedding_scale", 1.0);
        auto compressed = ownedEntity("compressed", {0, 0, 1}, scope.tenant_id, scope.collection);
        compressed.setField("compression_method", std::string("delta_varint"));
        compressed.setField("embedding_varint", std::vector<uint8_t>{1, 2, 3});

        EXPECT_FALSE(scoped.addEntity(encrypted).ok);
        EXPECT_FALSE(scoped.addEntity(quantized).ok);
        EXPECT_FALSE(scoped.addEntity(compressed).ok);
        EXPECT_EQ(scoped.getVectorCount(), 0u);

        ASSERT_TRUE(scoped.addEntity(ownedEntity("persisted", {1, 0, 0},
                                                  scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(db->scanPrefix(
            "v2:vec:", [&](std::string_view key, std::string_view) {
                if (key.ends_with("persisted")) persisted_key.assign(key);
                return true;
            }));
    }
    ASSERT_FALSE(persisted_key.empty());

    auto malformed = ownedEntity("persisted", {1, 0, 0}, scope.tenant_id, scope.collection);
    malformed.setField("embedding_q", std::vector<uint8_t>{1, 2, 3});
    malformed.setField("embedding_scale", 1.0);
    ASSERT_TRUE(db->put(persisted_key, malformed.serialize()));

    themis::VectorIndexManager reopened(*db);
    const auto reopen_status = reopened.initScoped(scope, "docs", 3,
                                                   themis::VectorIndexManager::Metric::L2);
    EXPECT_FALSE(reopen_status.ok);
    auto [search_status, results] = reopened.searchKnn({1, 0, 0}, 10);
    EXPECT_FALSE(search_status.ok);
    EXPECT_TRUE(results.empty());
}

TEST_F(VectorWriteValidation, ScopedReopenRecoversOnlyValidatedV2Records) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    const auto legacy = entity("legacy-only", {0, 1, 0}).serialize();
    ASSERT_TRUE(db->put(themis::KeySchema::makeVectorKey("docs", "legacy-only"), legacy));
    const auto legacy_v2_name = entity("legacy-v2-name", {0, 0, 1}).serialize();
    ASSERT_TRUE(db->put(themis::KeySchema::makeVectorKey("v2", "legacy-v2-name"),
                        legacy_v2_name));
    {
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(scoped.addEntity(ownedEntity("durable", {1, 0, 0},
                                                 scope.tenant_id, scope.collection)).ok);
        auto [status, results] = scoped.searchKnn({1, 0, 0}, 10);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].pk, "durable");
        EXPECT_FALSE(scoped.getVectorByPk("legacy-only"));
        EXPECT_FALSE(scoped.getVectorByPk("legacy-v2-name"));
    }

    db->close();
    ASSERT_TRUE(db->open());
    themis::VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.initScoped(scope, "docs", 3,
                                    themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(reopened.rebuildFromStorage().ok);
    EXPECT_EQ(reopened.getVectorByPk("durable"), (std::vector<float>{1, 0, 0}));
    EXPECT_FALSE(reopened.getVectorByPk("legacy-only"));
    EXPECT_FALSE(reopened.getVectorByPk("legacy-v2-name"));
    auto [status, results] = reopened.searchKnn({1, 0, 0}, 10);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "durable");
    ASSERT_TRUE(reopened.removeByPk("durable").ok);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("docs", "legacy-only")));
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("v2", "legacy-v2-name")));
}

TEST_F(VectorWriteValidation, ScopedManagerRemainsAvailableWhenRawMutationIsFenced) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    themis::VectorIndexManager scoped(*db);
    ASSERT_TRUE(scoped.initScoped(scope, "docs", 3,
                                  themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(scoped.addEntity(ownedEntity("durable", {1, 0, 0},
                                             scope.tenant_id, scope.collection)).ok);
    auto [initial_status, initial_results] = scoped.searchKnn({1, 0, 0}, 10);
    ASSERT_TRUE(initial_status.ok) << initial_status.message;
    ASSERT_EQ(initial_results.size(), 1u);

    std::string physical_key;
    size_t records = 0;
    ASSERT_TRUE(db->scanPrefix("v2:vec:", [&](std::string_view key, std::string_view) {
        physical_key.assign(key);
        ++records;
        return true;
    }));
    ASSERT_EQ(records, 1u);

    const auto wrong_owner = ownedEntity("durable", {1, 0, 0},
                                         "other-tenant", scope.collection);
    EXPECT_FALSE(db->put(physical_key, wrong_owner.serialize()));

    const auto rebuild_status = scoped.rebuildFromStorage();
    ASSERT_TRUE(rebuild_status.ok) << rebuild_status.message;
    auto [search_status, results] = scoped.searchKnn({1, 0, 0}, 10);
    ASSERT_TRUE(search_status.ok) << search_status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "durable");
}

TEST_F(VectorWriteValidation, ScopedRecoveryFailsClosedOnWrongPersistedOwner) {
    index.reset();
    const themis::VectorNamespaceIdentity scope{"tenant", "collection"};
    std::string ownedKey;
    {
        themis::VectorIndexManager writer(*db);
        ASSERT_TRUE(writer.initScoped(scope, "docs", 3,
                                      themis::VectorIndexManager::Metric::L2).ok);
        ASSERT_TRUE(writer.addEntity(ownedEntity("good", {1, 0, 0},
                                                 scope.tenant_id, scope.collection)).ok);
        ASSERT_TRUE(writer.addEntity(ownedEntity("corrupt", {0, 1, 0},
                                                 scope.tenant_id, scope.collection)).ok);
    }
    ASSERT_TRUE(db->scanPrefix("v2:vec:", [&](std::string_view key, std::string_view) {
        if (key.size() >= 8 && key.substr(key.size() - 4) == "good" &&
            static_cast<unsigned char>(key[key.size() - 8]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 7]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 6]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 5]) == 4) {
            ownedKey.assign(key);
        }
        return true;
    }));
    // Locate the exact persisted key without interpreting any key delimiters.
    ASSERT_FALSE(ownedKey.empty());
    const auto bad_owner = ownedEntity("corrupt", {0, 1, 0}, "other-tenant", "collection");

    // Replace the v2 value directly while retaining its exact physical key.
    std::string corruptKey;
    ASSERT_TRUE(db->scanPrefix("v2:vec:", [&](std::string_view key, std::string_view) {
        if (key.size() >= 11 && key.substr(key.size() - 7) == "corrupt" &&
            static_cast<unsigned char>(key[key.size() - 11]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 10]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 9]) == 0 &&
            static_cast<unsigned char>(key[key.size() - 8]) == 7) {
            corruptKey.assign(key);
        }
        return true;
    }));
    ASSERT_FALSE(corruptKey.empty());
    ASSERT_TRUE(db->put(corruptKey, bad_owner.serialize()));

    themis::VectorIndexManager reopened(*db);
    const auto status = reopened.initScoped(scope, "docs", 3,
                                            themis::VectorIndexManager::Metric::L2);
    EXPECT_FALSE(status.ok);
    auto [search_status, results] = reopened.searchKnn({1, 0, 0}, 10);
    EXPECT_FALSE(search_status.ok);
    EXPECT_TRUE(results.empty());
}

TEST_F(VectorWriteValidation, ActiveScopedLeaseRejectsLifecycleInvalidation) {
    const auto checkpoint_dir =
        path.parent_path() /
        (path.filename().string() + "-lease-checkpoint");
    ASSERT_TRUE(db->put(
        "lease-control",
        std::vector<uint8_t>{'b', 'e', 'f', 'o', 'r', 'e'}));
    ASSERT_TRUE(db->createCheckpoint(checkpoint_dir.string()));

    {
        const themis::VectorNamespaceIdentity scope{
            "tenant", "collection"};
        themis::VectorIndexManager scoped(*db);
        ASSERT_TRUE(scoped.initScoped(
            scope, "docs", 3,
            themis::VectorIndexManager::Metric::L2).ok);

        const auto close_result = db->close();
        EXPECT_FALSE(close_result);
        EXPECT_EQ(close_result.error().code(),
                  themis::errors::ErrorCode::ERR_STORAGE_INVALID_STATE);
        EXPECT_TRUE(db->isOpen());
        EXPECT_FALSE(db->open());
        EXPECT_TRUE(db->isOpen());
        EXPECT_FALSE(db->createCheckpoint(
            (path.parent_path() /
             (path.filename().string() + "-lease-checkpoint-denied")).string()));
        EXPECT_FALSE(db->restoreFromCheckpoint(checkpoint_dir.string()));
        EXPECT_FALSE(db->createIncrementalBackup(
            (path.parent_path() /
             (path.filename().string() + "-lease-backup-denied")).string()));

        const auto read = db->getString("lease-control");
        ASSERT_TRUE(read);
        ASSERT_TRUE(read.value());
        EXPECT_EQ(*read.value(), "before");
    }

    ASSERT_TRUE(db->close());
    EXPECT_FALSE(db->isOpen());
    std::error_code ignored;
    std::filesystem::remove_all(checkpoint_dir, ignored);
}

TEST_F(VectorWriteValidation,
       ScopedLeaseAcquisitionAndCloseHaveAtomicOutcome) {
    constexpr size_t kIterations = 32;
    for (size_t iteration = 0; iteration < kIterations; ++iteration) {
        if (!db->isOpen()) {
            ASSERT_TRUE(db->open());
        }
        const themis::VectorNamespaceIdentity scope{
            "tenant-" + std::to_string(iteration),
            "collection-" + std::to_string(iteration)};
        auto manager = std::make_unique<themis::VectorIndexManager>(*db);
        std::barrier start(2);

        auto acquisition = std::async(std::launch::async, [&] {
            start.arrive_and_wait();
            return manager->initScoped(
                scope, "docs", 3,
                themis::VectorIndexManager::Metric::L2);
        });
        auto closing = std::async(std::launch::async, [&] {
            start.arrive_and_wait();
            return db->close();
        });

        const auto init_result = acquisition.get();
        const auto close_result = closing.get();

        if (init_result.ok) {
            ASSERT_FALSE(close_result)
                << "close succeeded after acquiring the same scoped lease";
            EXPECT_EQ(close_result.error().code(),
                      themis::errors::ErrorCode::ERR_STORAGE_INVALID_STATE);
            EXPECT_TRUE(db->isOpen());
            manager.reset();
            ASSERT_TRUE(db->close());
        } else {
            ASSERT_TRUE(close_result)
                << "neither close nor lease acquisition established ownership";
            EXPECT_FALSE(db->isOpen());
            manager.reset();
            ASSERT_TRUE(db->open());
        }
    }
}

} // namespace
