/*
 * ThemisDB | File: test_entity_api_handler_batch.cpp | Version: 0.0.15
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

/**
 * ThemisDB Entity API Handler Batch Operations Unit Tests
 *
 * Tests for the POST /entities/batch endpoint (handleBatch) which supports
 * atomic bulk inserts and deletes via the EntityApiHandler.
 */

#include <gtest/gtest.h>
#include "server/entity_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "server/auth_middleware.h"
#include "storage/key_schema.h"
#include <memory>
#include <string>
#include <filesystem>
#include <ctime>
#include <chrono>
#include <atomic>
#include <rocksdb/env.h>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

using namespace themis;
using namespace themis::server;
using json = nlohmann::json;

class EntityApiBatchTest : public ::testing::Test {
protected:
    void SetUp() override {
#ifdef _WIN32
        GTEST_SKIP() << "Skipping unstable entity batch API tests on Windows";
#endif
        test_db_path_ = std::filesystem::temp_directory_path() /
                       ("themis_batch_test_" + std::to_string(std::time(nullptr)) + "_" + std::to_string(getpid()));
        std::filesystem::create_directories(test_db_path_);

        RocksDBWrapper::Config config;
        config.db_path = test_db_path_.string();
        storage_ = std::make_shared<RocksDBWrapper>(config);
        storage_->open();

        secondary_index_ = std::make_shared<SecondaryIndexManager>(*storage_);
        graph_index_     = std::make_shared<GraphIndexManager>(*storage_);
        vector_index_    = std::make_shared<VectorIndexManager>(*storage_);

        tx_manager_ = std::make_shared<TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);

        key_provider_     = std::make_shared<themis::MockKeyProvider>();
        field_encryption_ = std::make_shared<FieldEncryption>(key_provider_);
        auth_             = std::make_shared<themis::AuthMiddleware>();
    }

    void TearDown() override {
        secondary_index_.reset();
        graph_index_.reset();
        vector_index_.reset();
        tx_manager_.reset();
        storage_.reset();
        std::filesystem::remove_all(test_db_path_);
    }

    EntityApiHandler makeHandler() {
        EntityApiConfig cfg;
        return EntityApiHandler(
            storage_, secondary_index_, graph_index_, tx_manager_,
            field_encryption_, key_provider_, auth_, cfg);
    }

    boost::beast::http::request<boost::beast::http::string_body> makeBatchRequest(
        const std::string& body)
    {
        namespace http = boost::beast::http;
        http::request<http::string_body> req;
        req.method(http::verb::post);
        req.target("/entities/batch");
        req.set(http::field::content_type, "application/json");
        req.body() = body;
        req.prepare_payload();
        return req;
    }

    std::filesystem::path                       test_db_path_;
    std::shared_ptr<RocksDBWrapper>             storage_;
    std::shared_ptr<SecondaryIndexManager>      secondary_index_;
    std::shared_ptr<GraphIndexManager>          graph_index_;
    std::shared_ptr<VectorIndexManager>         vector_index_;
    std::shared_ptr<TransactionManager>         tx_manager_;
    std::shared_ptr<FieldEncryption>            field_encryption_;
    std::shared_ptr<themis::KeyProvider>        key_provider_;
    std::shared_ptr<themis::AuthMiddleware>     auth_;
};

// ---------------------------------------------------------------------------
// Batch insert: two PUT operations → both entities must be readable afterwards
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, BatchInsertTwoEntities) {
    auto handler = makeHandler();

    json body = {
        {"operations", json::array({
            {{"op","put"}, {"key","users:alice"}, {"blob",R"({"name":"Alice","age":30})"}},
            {{"op","put"}, {"key","users:bob"},   {"blob",R"({"name":"Bob","age":25})"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_TRUE(resp_json["success"].get<bool>());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 2);
    EXPECT_EQ(resp_json["failed"].get<int>(), 0);

    EXPECT_TRUE(storage_->get(KeySchema::makeRelationalKey("users", "alice")).has_value());
    EXPECT_TRUE(storage_->get(KeySchema::makeRelationalKey("users", "bob")).has_value());
}

// ---------------------------------------------------------------------------
// Batch delete: insert an entity first, then delete it via batch
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, BatchDeleteEntity) {
    // Pre-insert an entity using PUT so that there is something to delete
    auto handler = makeHandler();

    {
        namespace http = boost::beast::http;
        http::request<http::string_body> put_req;
        put_req.method(http::verb::put);
        put_req.target("/entities/orders:o1");
        put_req.set(http::field::content_type, "application/json");
        put_req.body() = R"({"key":"orders:o1","blob":"{\"item\":\"widget\"}"})";
        put_req.prepare_payload();
        auto put_resp = handler.handlePut(put_req);
        ASSERT_EQ(put_resp.result(), boost::beast::http::status::created);
    }

    ASSERT_TRUE(storage_->get(KeySchema::makeRelationalKey("orders", "o1")).has_value());

    json body = {
        {"operations", json::array({
            {{"op","delete"}, {"key","orders:o1"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_TRUE(resp_json["success"].get<bool>());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 1);
    EXPECT_EQ(resp_json["failed"].get<int>(), 0);

    EXPECT_FALSE(storage_->get(KeySchema::makeRelationalKey("orders", "o1")).has_value());
}

// ---------------------------------------------------------------------------
// Mixed batch: one insert + one delete succeed atomically
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, MixedBatchPutAndDelete) {
    auto handler = makeHandler();

    // Pre-insert entity to delete
    {
        namespace http = boost::beast::http;
        http::request<http::string_body> put_req;
        put_req.method(http::verb::put);
        put_req.target("/entities/products:old");
        put_req.set(http::field::content_type, "application/json");
        put_req.body() = R"({"key":"products:old","blob":"{\"name\":\"old\"}"})";
        put_req.prepare_payload();
        handler.handlePut(put_req);
    }

    json body = {
        {"operations", json::array({
            {{"op","put"},    {"key","products:new"}, {"blob",R"({"name":"new"})"}},
            {{"op","delete"}, {"key","products:old"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 2);
    EXPECT_EQ(resp_json["failed"].get<int>(), 0);

    EXPECT_TRUE(storage_->get(KeySchema::makeRelationalKey("products", "new")).has_value());
    EXPECT_FALSE(storage_->get(KeySchema::makeRelationalKey("products", "old")).has_value());
}

// ---------------------------------------------------------------------------
// Validation: empty operations array is rejected with 400
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, EmptyOperationsArrayRejected) {
    auto handler = makeHandler();

    json body = {{"operations", json::array()}};
    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::bad_request);
}

// ---------------------------------------------------------------------------
// Validation: missing 'operations' field is rejected with 400
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, MissingOperationsFieldRejected) {
    auto handler = makeHandler();

    auto resp = handler.handleBatch(makeBatchRequest(R"({"data":[]})"));

    EXPECT_EQ(resp.result(), boost::beast::http::status::bad_request);
}

// ---------------------------------------------------------------------------
// Validation: invalid key format (missing colon) reported as per-item error,
//             valid operations in the same batch are still committed
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, InvalidKeyFormatReportedAsError) {
    auto handler = makeHandler();

    json body = {
        {"operations", json::array({
            {{"op","put"}, {"key","nocolon"}, {"blob",R"({"x":1})"}},
            {{"op","put"}, {"key","valid:k1"}, {"blob",R"({"x":2})"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    // One valid, one failed
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 1);
    EXPECT_EQ(resp_json["failed"].get<int>(), 1);
    EXPECT_TRUE(resp_json.contains("errors"));
}

TEST_F(EntityApiBatchTest, InvalidKeyTraversalReportedAsError) {
    auto handler = makeHandler();

    json body = {
        {"operations", json::array({
            {{"op","put"}, {"key","../users:alice"}, {"blob",R"({"x":1})"}},
            {{"op","put"}, {"key","valid:k1"}, {"blob",R"({"x":2})"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 1);
    EXPECT_EQ(resp_json["failed"].get<int>(), 1);
    EXPECT_TRUE(resp_json.contains("errors"));
}

TEST_F(EntityApiBatchTest, InvalidKeyHeaderInjectionReportedAsError) {
    auto handler = makeHandler();

    json body = {
        {"operations", json::array({
            {{"op","delete"}, {"key","users:alice\r\nbad"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 0);
    EXPECT_EQ(resp_json["failed"].get<int>(), 1);
    EXPECT_TRUE(resp_json.contains("errors"));
}

// ---------------------------------------------------------------------------
// Validation: unknown op type is reported as per-item error
// ---------------------------------------------------------------------------
TEST_F(EntityApiBatchTest, UnknownOpTypeReportedAsError) {
    auto handler = makeHandler();

    json body = {
        {"operations", json::array({
            {{"op","update"}, {"key","tbl:k"}, {"blob",R"({})"}}
        })}
    };

    auto resp = handler.handleBatch(makeBatchRequest(body.dump()));

    EXPECT_EQ(resp.result(), boost::beast::http::status::ok);

    auto resp_json = json::parse(resp.body());
    EXPECT_EQ(resp_json["succeeded"].get<int>(), 0);
    EXPECT_EQ(resp_json["failed"].get<int>(), 1);
    EXPECT_TRUE(resp_json.contains("errors"));
}

enum class EntityReadFailureKind { IoError, Timeout, Corruption };

class EntityReadFailureFile final : public rocksdb::RandomAccessFile {
public:
    EntityReadFailureFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        EntityReadFailureKind kind,
        const std::atomic<bool>& fail_reads)
        : delegate_(std::move(delegate)), kind_(kind),
          fail_reads_(fail_reads) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        if (!fail_reads_.load(std::memory_order_acquire)) {
            return delegate_->Read(offset, bytes, result, scratch);
        }
        if (kind_ == EntityReadFailureKind::IoError) {
            return rocksdb::Status::IOError(
                "sensitive entity backend read marker");
        }
        if (kind_ == EntityReadFailureKind::Timeout) {
            return rocksdb::Status::TimedOut(
                "sensitive entity backend timeout marker");
        }
        return rocksdb::Status::Corruption(
            "sensitive entity backend corruption marker");
    }

    rocksdb::Status Prefetch(
        uint64_t offset, size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    EntityReadFailureKind kind_;
    const std::atomic<bool>& fail_reads_;
};

class EntityReadFailureEnv final : public rocksdb::EnvWrapper {
public:
    explicit EntityReadFailureEnv(EntityReadFailureKind kind)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), kind_(kind) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<EntityReadFailureFile>(
            std::move(*result), kind_, fail_reads_);
        return rocksdb::Status::OK();
    }

    void failReads() noexcept {
        fail_reads_.store(true, std::memory_order_release);
    }

private:
    EntityReadFailureKind kind_;
    std::atomic<bool> fail_reads_{false};
};

class EntityApiStorageReadTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_db_path_ = std::filesystem::temp_directory_path() /
            ("themis_entity_read_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()) +
             "_" + std::to_string(getpid()));
        std::filesystem::create_directories(test_db_path_);

        RocksDBWrapper::Config config;
        config.db_path = test_db_path_.string();
        storage_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());

        EntityApiConfig entity_config;
        entity_config.trusted_single_tenant_mode = true;
        handler_ = std::make_unique<EntityApiHandler>(
            storage_, nullptr, nullptr, nullptr, nullptr, nullptr,
            std::make_shared<themis::AuthMiddleware>(), entity_config);
    }

    void TearDown() override {
        handler_.reset();
        storage_.reset();
        std::filesystem::remove_all(test_db_path_);
    }

    http::request<http::string_body> makeGetRequest(const std::string& key) {
        http::request<http::string_body> request;
        request.method(http::verb::get);
        request.target("/entities/" + key);
        request.prepare_payload();
        return request;
    }

    std::filesystem::path test_db_path_;
    std::shared_ptr<RocksDBWrapper> storage_;
    std::unique_ptr<EntityApiHandler> handler_;
};

TEST_F(EntityApiStorageReadTest, ReturnsExistingEntityWithSuccessShape) {
    const std::string key = "users:alice";
    ASSERT_TRUE(storage_->put(
        KeySchema::makeRelationalKey("users", "alice"), R"({"name":"Alice"})"));

    const auto response = handler_->handleGet(makeGetRequest(key));

    EXPECT_EQ(response.result(), http::status::ok);
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("key"), key);
    EXPECT_EQ(body.at("blob"), R"({"name":"Alice"})");
}

TEST_F(EntityApiStorageReadTest, ReturnsNotFoundOnlyForConfirmedMissingEntity) {
    const auto response = handler_->handleGet(makeGetRequest("users:missing"));

    EXPECT_EQ(response.result(), http::status::not_found);
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("error").get<bool>());
    EXPECT_EQ(body.at("status_code"), 404);
    EXPECT_FALSE(body.contains("success"));
}

TEST_F(EntityApiStorageReadTest, ClosedStorageReturnsTypedServiceUnavailableError) {
    ASSERT_TRUE(storage_->close());

    const auto response = handler_->handleGet(makeGetRequest("users:alice"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("error").get<bool>());
    EXPECT_EQ(body.at("status_code"), 503);
    EXPECT_EQ(body.at("message"), "Entity storage read failed");
    EXPECT_FALSE(body.contains("success"));
    EXPECT_EQ(response.body().find("RocksDB"), std::string::npos);
}

TEST_F(EntityApiStorageReadTest, NullStorageReturnsUnavailableWithoutBackendLeak) {
    EntityApiConfig entity_config;
    entity_config.trusted_single_tenant_mode = true;
    EntityApiHandler handler(
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        std::make_shared<themis::AuthMiddleware>(), entity_config);

    const auto response = handler.handleGet(makeGetRequest("users:alice"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("status_code"), 503);
    EXPECT_EQ(body.at("message"), "Entity storage is unavailable");
    EXPECT_EQ(response.body().find("RocksDB"), std::string::npos);
}

struct EntityReadFailureCase {
    EntityReadFailureKind kind;
    http::status status;
};

class EntityApiStorageBackendFailureTest
    : public ::testing::TestWithParam<EntityReadFailureCase> {};

TEST_P(EntityApiStorageBackendFailureTest,
       TypedBackendFailureDoesNotBecomeNotFoundOrLeakDetails) {
    EntityReadFailureEnv env(GetParam().kind);
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_entity_backend_read_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch().count()));

    RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.env = &env;
    config.memtable_size_mb = 8;
    config.block_cache_size_mb = 1;
    config.enable_blobdb = false;
    config.enable_blob_streaming = false;
    auto storage = std::make_shared<RocksDBWrapper>(config);
    ASSERT_TRUE(storage->open());
    ASSERT_TRUE(storage->put(
        KeySchema::makeRelationalKey("users", "alice"),
        std::string(2 * 1024 * 1024, 'x')));
    storage->flush();
    ASSERT_TRUE(storage->close());
    ASSERT_TRUE(storage->open());
    env.failReads();

    EntityApiConfig entity_config;
    entity_config.trusted_single_tenant_mode = true;
    EntityApiHandler handler(
        storage, nullptr, nullptr, nullptr, nullptr, nullptr,
        std::make_shared<themis::AuthMiddleware>(), entity_config);
    http::request<http::string_body> request;
    request.method(http::verb::get);
    request.target("/entities/users:alice");
    request.prepare_payload();

    const auto response = handler.handleGet(request);

    EXPECT_EQ(response.result(), GetParam().status);
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("status_code"), static_cast<int>(GetParam().status));
    EXPECT_EQ(body.at("message"), "Entity storage read failed");
    EXPECT_FALSE(body.contains("success"));
    EXPECT_EQ(response.body().find("sensitive entity backend"),
              std::string::npos);

    storage->close();
    storage.reset();
    std::filesystem::remove_all(path);
}

INSTANTIATE_TEST_SUITE_P(
    IoTimeoutAndCorruption,
    EntityApiStorageBackendFailureTest,
    ::testing::Values(
        EntityReadFailureCase{
            EntityReadFailureKind::IoError,
            http::status::service_unavailable},
        EntityReadFailureCase{
            EntityReadFailureKind::Timeout,
            http::status::gateway_timeout},
        EntityReadFailureCase{
            EntityReadFailureKind::Corruption,
            http::status::internal_server_error}));
