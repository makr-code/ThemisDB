#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "server/vector_api_handler.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <filesystem>
#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

class VectorBackendContract : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis-vector-backend-contract-" +
                 std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(root_);
        themis::RocksDBWrapper::Config config;
        config.db_path = (root_ / "db").string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
    }

    void TearDown() override {
        index_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        EXPECT_FALSE(error) << error.message();
    }

    std::filesystem::path root_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::VectorIndexManager> index_;
};

TEST_F(VectorBackendContract, FaissBuildAvailabilityIsExplicit) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::HNSW_FLAT;

    const auto configured = index_->setAdvancedIndexConfig(config);
#ifdef THEMIS_HAS_FAISS
    ASSERT_TRUE(configured.ok) << configured.message;
    const auto initialized = index_->init(
        "faiss", 3, themis::VectorIndexManager::Metric::L2);
    ASSERT_TRUE(initialized.ok) << initialized.message;
    ASSERT_TRUE(index_->isAdvancedIndexEnabled());

    themis::BaseEntity entity("one");
    entity.setField("embedding", std::vector<float>{0.0f, 1.0f, 0.0f});
    ASSERT_TRUE(index_->addEntity(entity).ok);
    auto [status, results] = index_->searchKnn(
        {0.0f, 1.0f, 0.0f}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_TRUE(status.complete);
    EXPECT_EQ(status.backend, "faiss");
    EXPECT_FALSE(status.fallback);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");

    themis::server::VectorApiHandler handler(db_, index_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::post, "/vector/search", 11};
    request.set(boost::beast::http::field::content_type, "application/json");
    request.body() =
        R"({"vector":[0.0,1.0,0.0],"k":1})";
    request.prepare_payload();
    const auto response = handler.handleSearch(request);
    EXPECT_EQ(response.result(), boost::beast::http::status::ok)
        << response.body();
#else
    ASSERT_FALSE(configured.ok);
    EXPECT_NE(configured.message.find("THEMIS_HAS_FAISS"), std::string::npos);
    EXPECT_EQ(index_->getSearchBackendName(), "faiss-unavailable");
    EXPECT_FALSE(index_->isAdvancedIndexEnabled());
#endif
}

TEST_F(VectorBackendContract, FaissCudaGpuRequestFailsClosed) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::HNSW_FLAT;
    config.use_gpu = true;
    const auto configured = index_->setAdvancedIndexConfig(config);
    ASSERT_FALSE(configured.ok);
    EXPECT_NE(configured.message.find("primary Vulkan"), std::string::npos);
}

#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
TEST_F(VectorBackendContract, EmptyCacheCorruptRecordFailsManagerAndDirectHttp) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    ASSERT_TRUE(index_->init(
        "corrupt-record", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(db_->put(
        themis::KeySchema::makeVectorKey("corrupt-record", "bad"),
        std::vector<uint8_t>{0xc1, 0x00}));
    ASSERT_EQ(index_->getVectorCount(), 0u);

    auto secondary =
        std::make_shared<themis::SecondaryIndexManager>(*db_);
    ASSERT_TRUE(secondary->createIndex(
        "corrupt-record", "kind", true).ok);
    themis::BaseEntity indexed("bad");
    indexed.setField("kind", "wanted");
    ASSERT_TRUE(secondary->put("corrupt-record", indexed).ok);

    auto [status, results] =
        index_->searchKnn({1.0f, 0.0f, 0.0f}, 1);
    EXPECT_FALSE(status.ok);
    EXPECT_FALSE(status.complete);
    EXPECT_TRUE(results.empty());
    EXPECT_NE(status.message.find("candidate decode failed"),
              std::string::npos);

    themis::server::VectorApiHandler handler(db_, index_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::post, "/vector/search", 11};
    request.set(
        boost::beast::http::field::content_type, "application/json");
    request.body() = R"({"vector":[1.0,0.0,0.0],"k":1})";
    request.prepare_payload();
    const auto response = handler.handleSearch(request);
    EXPECT_EQ(response.result(),
              boost::beast::http::status::internal_server_error)
        << response.body();
    const auto body = nlohmann::json::parse(response.body());
    EXPECT_EQ(body.at("error"), true);
    EXPECT_FALSE(body.contains("results"));

    themis::server::VectorApiHandler filtered_handler(
        db_, index_, nullptr, nullptr, nullptr, secondary);
    request.body() =
        R"({"vector":[1.0,0.0,0.0],"k":1,"filter":{"kind":"wanted"}})";
    request.prepare_payload();
    const auto filtered_response = filtered_handler.handleSearch(request);
    EXPECT_EQ(filtered_response.result(),
              boost::beast::http::status::internal_server_error)
        << filtered_response.body();
    const auto filtered_body =
        nlohmann::json::parse(filtered_response.body());
    EXPECT_EQ(filtered_body.at("error"), true);
    EXPECT_FALSE(filtered_body.contains("results"));
}

TEST_F(VectorBackendContract, EmptyCacheDecryptionFailureFailsManagerAndDirectHttp) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    ASSERT_TRUE(index_->init(
        "decrypt-failure", 3, themis::VectorIndexManager::Metric::L2).ok);

    auto keys = std::make_shared<themis::MockKeyProvider>();
    keys->createKey("vector_embeddings", 1);
    const auto encryption =
        std::make_shared<themis::FieldEncryption>(keys);
    themis::EncryptedField<std::vector<float>>::setFieldEncryption(
        encryption);
    struct ResetEncryption {
        ~ResetEncryption() {
            themis::EncryptedField<std::vector<float>>::setFieldEncryption(
                nullptr);
        }
    } reset_encryption;
    themis::EncryptedField<std::vector<float>> valid_encrypted;
    valid_encrypted.encrypt(
        std::vector<float>{1.0f, 0.0f, 0.0f},
        "vector_embeddings");
    auto corrupt_blob =
        themis::EncryptedBlob::fromBase64(valid_encrypted.toBase64());
    ASSERT_FALSE(corrupt_blob.ciphertext.empty());
    corrupt_blob.ciphertext.front() ^= 0x40;

    themis::BaseEntity encrypted("bad");
    encrypted.setField(
        "embedding_encrypted", corrupt_blob.toBase64());
    ASSERT_TRUE(db_->put(
        themis::KeySchema::makeVectorKey("decrypt-failure", "bad"),
        encrypted.serialize()));
    ASSERT_EQ(index_->getVectorCount(), 0u);

    auto [status, results] =
        index_->searchKnn({1.0f, 0.0f, 0.0f}, 1);
    EXPECT_FALSE(status.ok);
    EXPECT_FALSE(status.complete);
    EXPECT_TRUE(results.empty());
    EXPECT_NE(status.message.find("decryption failed"),
              std::string::npos);

    themis::server::VectorApiHandler handler(db_, index_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::post, "/vector/search", 11};
    request.set(
        boost::beast::http::field::content_type, "application/json");
    request.body() = R"({"vector":[1.0,0.0,0.0],"k":1})";
    request.prepare_payload();
    const auto response = handler.handleSearch(request);
    EXPECT_EQ(response.result(),
              boost::beast::http::status::internal_server_error)
        << response.body();
    const auto body = nlohmann::json::parse(response.body());
    EXPECT_EQ(body.at("error"), true);
    EXPECT_FALSE(body.contains("results"));
}
#endif

class VectorSstFailureContract : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis-vector-sst-failure-" +
                 std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config config;
        config.db_path = root_.string();
        config.enable_blobdb = false;
        config.block_cache_size_mb = 8;
        config.level0_file_num_compaction_trigger = 100;
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_shared<themis::VectorIndexManager>(*db_);
        ASSERT_TRUE(index_->init(
            "sst-failure", 3, themis::VectorIndexManager::Metric::L2).ok);

        uint32_t rng = 0x9e3779b9;
        for (int i = 0; i < 192; ++i) {
            std::string payload(2048, ' ');
            for (auto& ch : payload) {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                ch = static_cast<char>('!' + rng % 90);
            }
            const auto pk = "pk-" + std::to_string(i);
            themis::BaseEntity entity(pk);
            entity.setField(
                "embedding",
                std::vector<float>{
                    static_cast<float>(i + 1), 1.0f,
                    static_cast<float>(i % 7)});
            entity.setField("payload", payload);
            ASSERT_TRUE(db_->put(
                themis::KeySchema::makeVectorKey("sst-failure", pk),
                entity.serialize()));
        }
        db_->flush();
        std::vector<std::filesystem::path> files;
        for (const auto& entry :
             std::filesystem::directory_iterator(root_)) {
            if (entry.path().extension() == ".sst") {
                files.push_back(entry.path());
            }
        }
        ASSERT_EQ(files.size(), 1u);
        const auto size = std::filesystem::file_size(files.front());
        ASSERT_GT(size, 100000u);
        db_->close();
        std::fstream file(
            files.front(),
            std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file.seekg(static_cast<std::streamoff>(size / 2));
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file.good());
        byte ^= 0x7f;
        file.seekp(static_cast<std::streamoff>(size / 2));
        file.write(&byte, 1);
        file.flush();
        ASSERT_TRUE(file.good());
        file.close();
        ASSERT_TRUE(db_->open());
    }

    void TearDown() override {
        index_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        EXPECT_FALSE(error) << error.message();
    }

    std::filesystem::path root_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::VectorIndexManager> index_;
};

#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
TEST_F(VectorSstFailureContract,
       EmptyCacheIteratorFailureIsNotACompleteFallback) {
    ASSERT_EQ(index_->getVectorCount(), 0u);
    size_t visited = 0;
    const auto scan = db_->scanPrefix(
        themis::KeySchema::makeVectorKey("sst-failure", ""),
        [&](std::string_view, std::string_view) {
            ++visited;
            return true;
        });
    ASSERT_FALSE(scan);
    EXPECT_GT(visited, 0u);

    const auto [status, results] =
        index_->searchKnn({1.0f, 1.0f, 1.0f}, 4);
    EXPECT_FALSE(status.ok);
    EXPECT_FALSE(status.complete);
    EXPECT_TRUE(results.empty());
    EXPECT_NE(status.message.find("storage scan failed"),
              std::string::npos);

    themis::server::VectorApiHandler handler(db_, index_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::post, "/vector/search", 11};
    request.set(
        boost::beast::http::field::content_type, "application/json");
    request.body() = R"({"vector":[1.0,1.0,1.0],"k":4})";
    request.prepare_payload();
    const auto response = handler.handleSearch(request);
    EXPECT_EQ(response.result(),
              boost::beast::http::status::internal_server_error)
        << response.body();
    const auto body = nlohmann::json::parse(response.body());
    EXPECT_EQ(body.at("error"), true);
    EXPECT_FALSE(body.contains("results"));
}
#endif

#ifdef THEMIS_HAS_FAISS
TEST_F(VectorBackendContract, FaissIvfIsPendingUntilBoundedTrainingSetIsReady) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::IVF_FLAT;
    config.nlist = 1;
    config.nprobe = 1;
    config.train_size = 40;
    ASSERT_TRUE(index_->setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(index_->init(
        "faiss-ivf", 3, themis::VectorIndexManager::Metric::L2).ok);

    themis::BaseEntity first("ivf-0");
    first.setField("embedding", std::vector<float>{0.0f, 1.0f, 0.0f});
    ASSERT_TRUE(index_->addEntity(first).ok);
    auto pending = index_->searchKnn({0.0f, 1.0f, 0.0f}, 1);
    ASSERT_FALSE(pending.first.ok);
    EXPECT_NE(pending.first.message.find("pending training"),
              std::string::npos);

    for (size_t i = 1; i < 40; ++i) {
        themis::BaseEntity entity("ivf-" + std::to_string(i));
        entity.setField(
            "embedding",
            std::vector<float>{
                static_cast<float>(i), 1.0f, static_cast<float>(i % 3)});
        ASSERT_TRUE(index_->addEntity(entity).ok)
            << "entity " << i;
    }
    const auto [status, results] =
        index_->searchKnn({0.0f, 1.0f, 0.0f}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(status.backend, "faiss");
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "ivf-0");
}
#endif

TEST_F(VectorBackendContract, DiskAnnBuildAndRuntimeAvailabilityAreExplicit) {
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::DISKANN;
    config.diskann_index_path = (root_ / "diskann" / "graph.bin").string();
    const auto configured = index_->setAdvancedIndexConfig(config);
#ifndef THEMIS_ENABLE_DISKANN
    ASSERT_FALSE(configured.ok);
    EXPECT_NE(configured.message.find("THEMIS_ENABLE_DISKANN"),
              std::string::npos);
    EXPECT_EQ(index_->getSearchBackendName(), "diskann-unavailable");
    EXPECT_FALSE(index_->isAdvancedIndexEnabled());
#else
    ASSERT_TRUE(configured.ok) << configured.message;
    const auto initialized = index_->init(
        "diskann", 3, themis::VectorIndexManager::Metric::L2);
    ASSERT_FALSE(initialized.ok);
    EXPECT_NE(initialized.message.find("runtime initialization"),
              std::string::npos);
    EXPECT_FALSE(index_->isAdvancedIndexEnabled());
#endif
}

#ifdef THEMIS_ENABLE_DISKANN
TEST_F(VectorBackendContract, DiskAnnAvailableRuntimeIsUsedByManagerAndHttp) {
    const auto diskann_dir = root_ / "diskann-ready";
    std::filesystem::create_directories(diskann_dir);
    index_ = std::make_shared<themis::VectorIndexManager>(*db_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::DISKANN;
    config.diskann_index_path =
        (diskann_dir / "graph.bin").string();
    ASSERT_TRUE(index_->setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(index_->init(
        "diskann-ready", 3, themis::VectorIndexManager::Metric::L2).ok);

    themis::BaseEntity entity("disk-one");
    entity.setField("embedding", std::vector<float>{0.0f, 1.0f, 0.0f});
    ASSERT_TRUE(index_->addEntity(entity).ok);
    const auto [status, results] =
        index_->searchKnn({0.0f, 1.0f, 0.0f}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(status.backend, "diskann");
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "disk-one");

    themis::server::VectorApiHandler handler(db_, index_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::post, "/vector/search", 11};
    request.set(boost::beast::http::field::content_type, "application/json");
    request.body() = R"({"vector":[0.0,1.0,0.0],"k":1})";
    request.prepare_payload();
    const auto response = handler.handleSearch(request);
    EXPECT_EQ(response.result(), boost::beast::http::status::ok)
        << response.body();
}
#endif

}  // namespace
