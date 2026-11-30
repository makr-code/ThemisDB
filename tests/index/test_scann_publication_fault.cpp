#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "index/vector_index.h"
#include "index/approximate_radius_search.h"
#include "server/vector_api_handler.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/hkdf_helper.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <random>
#include <string_view>
#include <vector>

namespace {
// Test executable only: GNU linker wrappers arm a one-shot failure on the
// calling thread after the real storage operation has returned successfully.
thread_local bool fail_after_batch_commit = false;
thread_local bool fail_after_put = false;
thread_local bool fail_next_allocation = false;
thread_local bool allocation_failed = false;
}

void* operator new(std::size_t size) {
    if (fail_next_allocation) {
        fail_next_allocation = false;
        allocation_failed = true;
        throw std::bad_alloc();
    }
    if (void* result = std::malloc(size == 0 ? 1 : size)) return result;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }

extern "C" bool __real__ZN6themis14RocksDBWrapper17WriteBatchWrapper6commitEv(
    themis::RocksDBWrapper::WriteBatchWrapper*);
extern "C" bool __wrap__ZN6themis14RocksDBWrapper17WriteBatchWrapper6commitEv(
    themis::RocksDBWrapper::WriteBatchWrapper* batch) {
    const bool committed = __real__ZN6themis14RocksDBWrapper17WriteBatchWrapper6commitEv(batch);
    if (committed && fail_after_batch_commit) {
        fail_after_batch_commit = false;
        fail_next_allocation = true;
    }
    return committed;
}

extern "C" bool __real__ZN6themis14RocksDBWrapper3putESt17basic_string_viewIcSt11char_traitsIcEERKSt6vectorIhSaIhEE(
    themis::RocksDBWrapper*, std::string_view, const std::vector<uint8_t>&);
extern "C" bool __wrap__ZN6themis14RocksDBWrapper3putESt17basic_string_viewIcSt11char_traitsIcEERKSt6vectorIhSaIhEE(
    themis::RocksDBWrapper* db, std::string_view key, const std::vector<uint8_t>& value) {
    const bool committed = __real__ZN6themis14RocksDBWrapper3putESt17basic_string_viewIcSt11char_traitsIcEERKSt6vectorIhSaIhEE(db, key, value);
    if (committed && fail_after_put) {
        fail_after_put = false;
        fail_next_allocation = true;
    }
    return committed;
}

namespace {

TEST(ScannAllocationFault, VectorExtractionPropagatesAllocationFailure) {
    themis::BaseEntity value("one");
    value.setField("embedding", std::vector<float>{1, 0, 0});
    fail_next_allocation = true;
    EXPECT_THROW(value.extractVector("embedding"), std::bad_alloc);
    EXPECT_TRUE(allocation_failed);
    EXPECT_EQ(value.extractVector("embedding"), (std::vector<float>{1, 0, 0}));
    allocation_failed = false;
}

TEST(ScannAllocationFault, FieldCopiesPropagateAllocationFailure) {
    themis::BaseEntity value("one");
    value.setField("embedding", std::vector<float>{1, 0, 0});
    value.setField("text", std::string(128, 'x'));
    value.setField("binary", std::vector<uint8_t>{1, 2, 3});
    for (const char* field : {"embedding", "text", "binary"}) {
        SCOPED_TRACE(field);
        fail_next_allocation = true;
        EXPECT_THROW(value.getField(field), std::bad_alloc);
        EXPECT_TRUE(allocation_failed);
        allocation_failed = false;
        EXPECT_TRUE(value.getField(field).has_value());
    }
}

class ScannPublicationFault : public ::testing::Test {
protected:
    void SetUp() override {
        std::random_device random;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis-scann-publication-fault-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate)) {
                path = candidate;
                break;
            }
        }
        ASSERT_FALSE(path.empty());
        themis::RocksDBWrapper::Config config;
        config.db_path = path.string();
        db = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db->open());
        index = std::make_shared<themis::VectorIndexManager>(*db);
        themis::VectorIndexManager::AdvancedIndexConfig ann;
        ann.enabled = true;
        ann.index_type = themis::VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
        ann.pq_m = 1;
        ASSERT_TRUE(index->setAdvancedIndexConfig(ann).ok);
        ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
        index->setVectorEncryptionEnabled(false);
    }

    void TearDown() override {
        fail_after_batch_commit = false;
        fail_after_put = false;
        fail_next_allocation = false;
        allocation_failed = false;
        index.reset();
        if (db) db->close();
        db.reset();
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    themis::BaseEntity entity() {
        themis::BaseEntity result("one");
        result.setField("embedding", std::vector<float>{1, 0, 0});
        return result;
    }

    void expectInvalidated(const themis::VectorIndexManager::Status& status) {
        EXPECT_TRUE(allocation_failed);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("storage committed"), std::string::npos);
        EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
        EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
        EXPECT_FALSE(index->getStatistics().first.ok);
        EXPECT_FALSE(index->getVectorByPk("one"));
        EXPECT_FALSE(index->saveIndex((path / "snapshot").string()).ok);
        EXPECT_FALSE(index->shutdown().ok);
    }

    std::filesystem::path path;
    std::shared_ptr<themis::RocksDBWrapper> db;
    std::shared_ptr<themis::VectorIndexManager> index;
};

TEST_F(ScannPublicationFault, BatchAllocationFailureAfterCommitInvalidatesManager) {
    const std::vector<themis::BaseEntity> entities{entity()};
    fail_after_batch_commit = true;
    const auto status = index->addBatch(entities);
    expectInvalidated(status);
}

TEST_F(ScannPublicationFault, DirectAllocationFailureAfterCommitInvalidatesManager) {
    const auto value = entity();
    fail_after_put = true;
    const auto status = index->addEntity(value);
    expectInvalidated(status);
}

TEST_F(ScannPublicationFault, FlatBatchAllocationFailureAfterCommitInvalidatesManager) {
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    themis::BaseEntity old("old");
    old.setField("embedding", std::vector<float>{0, 1, 0});
    ASSERT_TRUE(index->addEntity(old).ok);
    const std::vector<themis::BaseEntity> entities{entity()};
    fail_after_batch_commit = true;
    const auto status = index->addBatch(entities);
    EXPECT_TRUE(allocation_failed);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("storage committed"), std::string::npos);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
    EXPECT_FALSE(index->getStatistics().first.ok);
    EXPECT_FALSE(index->computeCentroid().first.ok);
    EXPECT_FALSE(index->computeVariance().first.ok);
    EXPECT_FALSE(index->findOutliers(2.0f).first.ok);
    EXPECT_THROW(index->getVectorCount(), std::runtime_error);
    themis::vector::ApproximateRadiusSearch radius(*index);
    EXPECT_FALSE(radius.estimateResultCount(
        {1, 0, 0}, 1.0f, themis::vector::ApproximateRadiusSearch::Metric::L2));
    EXPECT_FALSE(index->getVectorByPk("one"));
    EXPECT_FALSE(index->saveIndex((path / "snapshot").string()).ok);
    EXPECT_FALSE(index->addBatch({entity()}).ok);
    EXPECT_FALSE(index->shutdown().ok);
}

TEST_F(ScannPublicationFault, FlatDirectAllocationFailureAfterCommitInvalidatesManager) {
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    const auto value = entity();
    fail_after_put = true;
    const auto status = index->addEntity(value);
    EXPECT_TRUE(allocation_failed);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("storage committed"), std::string::npos);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
    EXPECT_FALSE(index->getStatistics().first.ok);
    EXPECT_THROW(index->getVectorCount(), std::runtime_error);
    EXPECT_FALSE(index->getVectorByPk("one"));
    EXPECT_FALSE(index->addEntity(value).ok);
    EXPECT_FALSE(index->init("other", 3, themis::VectorIndexManager::Metric::L2).ok);
    EXPECT_FALSE(index->shutdown().ok);
}

TEST_F(ScannPublicationFault, RadiusEstimateReportsSamplingFailure) {
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(index->addEntity(entity()).ok);
    db->close();
    themis::vector::ApproximateRadiusSearch radius(*index);
    EXPECT_FALSE(radius.estimateResultCount(
        {1, 0, 0}, 1.0f, themis::vector::ApproximateRadiusSearch::Metric::L2));
    ASSERT_TRUE(db->open());
}

TEST_F(ScannPublicationFault, ExternalBatchMutationsAreRejectedBeforeStaging) {
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(index->addBatch({entity()}).ok);
    auto batch = db->createWriteBatch();
    batch->put("sentinel:batch", std::vector<uint8_t>{'b'});
    const auto add = index->addEntity(entity(), *batch);
    const auto update = index->updateEntity(entity(), *batch);
    const auto remove = index->removeByPk("one", *batch);
    for (const auto& status : {add, update, remove}) {
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(status.write_staged);
        EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    }
    EXPECT_FALSE(allocation_failed);
    ASSERT_TRUE(batch->commit());
    EXPECT_TRUE(db->get("sentinel:batch"));
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "new")));
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
}

TEST_F(ScannPublicationFault, ExternalTransactionMutationsAreRejectedBeforeStaging) {
    index = std::make_unique<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(index->addBatch({entity()}).ok);
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    ASSERT_TRUE(txn->put("sentinel:txn", std::vector<uint8_t>{'t'}));
    const auto add = index->addEntity(entity(), *txn);
    const auto update = index->updateEntity(entity(), *txn);
    const auto remove = index->removeByPk("one", *txn);
    for (const auto& status : {add, update, remove}) {
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(status.write_staged);
        EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    }
    EXPECT_FALSE(allocation_failed);
    ASSERT_TRUE(txn->commit());
    EXPECT_TRUE(db->get("sentinel:txn"));
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "new")));
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
}

TEST_F(ScannPublicationFault, HttpBatchReportsPostCommitPublicationFailure) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"first","vector":[0,1,0]},{"pk":"one","vector":[1,0,0]}]})";
    req.prepare_payload();
    fail_after_batch_commit = true;
    const auto response = handler.handleBatchInsert(req);
    EXPECT_TRUE(allocation_failed);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "first")));
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
}

TEST_F(ScannPublicationFault, HttpBatchCommitFailureDoesNotPublishCache) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(index->addBatch({entity()}).ok);
    auto lock = db->beginTransaction();
    ASSERT_TRUE(lock->isActive());
    ASSERT_TRUE(lock->getForUpdate(themis::KeySchema::makeVectorKey("fault", "one")));
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[0,1,0]},{"pk":"new","vector":[0,0,1]}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_FALSE(index->getVectorByPk("new"));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "new")));
    lock->rollback();
}

TEST_F(ScannPublicationFault, HttpBatchStillCommitsValidItemsAfterInvalidInput) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
#ifdef THEMIS_HNSW_ENABLED
    ASSERT_TRUE(index->isHnswEnabled());
#endif
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"bad","vector":[1,0]},{"pk":"one","vector":[1,0,0]}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::ok);
    const auto result = nlohmann::json::parse(response.body());
    EXPECT_EQ(result.at("inserted"), 1);
    EXPECT_EQ(result.at("errors"), 1);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "bad")));
}

TEST_F(ScannPublicationFault, HttpBatchRejectsMalformedEncryptionSchema) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[1,0,0],"fields":{"secret":"private"}}]})";
    req.prepare_payload();
    for (const std::string_view schema : {
             "{invalid",
             R"({"collections":[]})",
             R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":"secret"}}}})",
             R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":[42]}}}})",
             R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":[]}}}})",
             R"({"collections":{"fault":{"fields":{"secret":{"encrypt":"yes"}}}}})",
             R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":["embedding"]}}}})"}) {
        SCOPED_TRACE(schema);
        ASSERT_TRUE(db->put("config:encryption_schema", schema));
        const auto response = handler.handleBatchInsert(req);
        EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
        EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
        EXPECT_FALSE(index->getVectorByPk("one"));
    }
}

TEST_F(ScannPublicationFault, HttpBatchRejectsUnreadableEncryptionSchema) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[1,0,0]}]})";
    req.prepare_payload();
    db->close();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->getVectorByPk("one"));
}

TEST_F(ScannPublicationFault, HttpBatchIgnoresFieldsFromDisabledModernPolicy) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db->put("config:encryption_schema", std::string_view(
        R"({"collections":{"fault":{"encryption":{"enabled":false,"fields":["embedding"]},"fields":{"other":{"encrypt":false}}}}})")));
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[1,0,0]}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::ok);
    EXPECT_TRUE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
}

TEST_F(ScannPublicationFault, HttpBatchRejectsSq8PreparationWithoutPartialWrite) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db->put("config:vector", std::string_view(
        R"({"encryption_enabled":false,"quantization":"sq8"})")));
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"first","vector":[0,1,0]},{"pk":"small","vector":[1e-37,0,0]}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "first")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "small")));
    EXPECT_FALSE(index->getVectorByPk("first"));
}

TEST_F(ScannPublicationFault, HttpBatchRejectsVectorEncryptionWithoutPartialWrite) {
    class FailSecondKeyLookup : public themis::MockKeyProvider {
    public:
        std::vector<uint8_t> getKey(const std::string& id) override {
            if (++lookups == 2) throw std::runtime_error("injected key lookup failure");
            return themis::MockKeyProvider::getKey(id);
        }
        int lookups = 0;
    };
    struct ResetEncryption {
        ~ResetEncryption() {
            themis::EncryptedField<std::vector<float>>::setFieldEncryption(nullptr);
        }
    } reset;
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    index->setVectorEncryptionEnabled(true);
    auto keys = std::make_shared<FailSecondKeyLookup>();
    keys->createKey("vector_embeddings", 1);
    themis::EncryptedField<std::vector<float>>::setFieldEncryption(
        std::make_shared<themis::FieldEncryption>(keys));
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"first","vector":[0,1,0]},{"pk":"second","vector":[1,0,0]}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(keys->lookups, 2);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "first")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "second")));
    EXPECT_FALSE(index->getVectorByPk("first"));
}

TEST_F(ScannPublicationFault, HttpBatchRejectsMissingMetadataEncryptionProvider) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db->put("config:encryption_schema", std::string_view(
        R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":["secret"]}}}})")));
    themis::server::VectorApiHandler handler(db, index, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[1,0,0],"fields":{"secret":"private"}}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->getVectorByPk("one"));
}

TEST_F(ScannPublicationFault, HttpBatchRejectsMetadataKeyFailureWithoutPartialWrite) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db->put("config:encryption_schema", std::string_view(
        R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":["secret"]}}}})")));
    auto keys = std::make_shared<themis::MockKeyProvider>();
    auto encryption = std::make_shared<themis::FieldEncryption>(keys);
    themis::server::VectorApiHandler handler(db, index, nullptr, encryption, keys);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"first","vector":[0,1,0]},{"pk":"one","vector":[1,0,0],"fields":{"secret":"private"}}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), boost::beast::http::status::internal_server_error);
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "first")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeVectorKey("fault", "one")));
    EXPECT_FALSE(index->getVectorByPk("first"));
}

TEST_F(ScannPublicationFault, HttpBatchEncryptsConfiguredMetadata) {
    index = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("fault", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db->put("config:encryption_schema", std::string_view(
        R"({"collections":{"fault":{"encryption":{"enabled":true,"fields":["secret"]},"fields":{"other":{"encrypt":true}}}}})")));
    auto keys = std::make_shared<themis::MockKeyProvider>();
    keys->createKey("dek", 1);
    auto encryption = std::make_shared<themis::FieldEncryption>(keys);
    themis::server::VectorApiHandler handler(db, index, nullptr, encryption, keys);
    boost::beast::http::request<boost::beast::http::string_body> req{
        boost::beast::http::verb::post, "/vector/batch_insert", 11};
    req.body() = R"({"items":[{"pk":"one","vector":[1,0,0],"fields":{"secret":"private","other":"protected"}}]})";
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    ASSERT_EQ(response.result(), boost::beast::http::status::ok);
    const auto stored = db->get(themis::KeySchema::makeVectorKey("fault", "one"));
    ASSERT_TRUE(stored);
    const auto entity = themis::BaseEntity::deserialize("one", *stored);
    const auto plaintext = entity.getField("secret");
    ASSERT_TRUE(plaintext);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(*plaintext));
    const auto encoded = entity.getFieldAsString("secret_encrypted");
    ASSERT_TRUE(encoded);
    const auto blob = themis::EncryptedBlob::fromJson(nlohmann::json::parse(*encoded));
    const std::string user = "anonymous";
    const std::vector<uint8_t> salt(user.begin(), user.end());
    const auto derived = themis::utils::HKDFHelper::derive(keys->getKey("dek"), salt, "field:secret", 32);
    EXPECT_EQ(encryption->decryptWithKey(blob, derived), "private");
    const auto other = entity.getField("other");
    ASSERT_TRUE(other);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(*other));
    const auto other_encoded = entity.getFieldAsString("other_encrypted");
    ASSERT_TRUE(other_encoded);
    const auto other_blob = themis::EncryptedBlob::fromJson(nlohmann::json::parse(*other_encoded));
    const auto other_key = themis::utils::HKDFHelper::derive(keys->getKey("dek"), salt, "field:other", 32);
    EXPECT_EQ(encryption->decryptWithKey(other_blob, other_key), "protected");
}

} // namespace
