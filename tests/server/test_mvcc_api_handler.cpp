/**
 * @file test_mvcc_api_handler.cpp
 * @brief Focused MVCC HTTP failure-identity coverage.
 */

#include "server/http_server.h"
#include "server/mvcc_api_handler.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"

#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <rocksdb/env.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

namespace errors = themis::errors;
using json = nlohmann::json;

enum class ReadFailure {
    None = 0,
    Io = 1,
    Timeout = 2,
    Corruption = 3,
};

class MvccReadFailureFile final : public rocksdb::RandomAccessFile {
public:
    MvccReadFailureFile(
        std::unique_ptr<rocksdb::RandomAccessFile> target,
        std::shared_ptr<std::atomic<ReadFailure>> failure)
        : target_(std::move(target)), failure_(std::move(failure)) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        switch (failure_->load(std::memory_order_acquire)) {
            case ReadFailure::Io:
                return rocksdb::Status::IOError(
                    "sensitive injected mvcc io failure");
            case ReadFailure::Timeout:
                return rocksdb::Status::TimedOut(
                    "sensitive injected mvcc timeout");
            case ReadFailure::Corruption:
                return rocksdb::Status::Corruption(
                    "sensitive injected mvcc corruption");
            case ReadFailure::None:
                break;
        }
        return target_->Read(offset, bytes, result, scratch);
    }

    rocksdb::Status Prefetch(
        uint64_t offset, size_t length) override {
        return target_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> target_;
    std::shared_ptr<std::atomic<ReadFailure>> failure_;
};

class MvccReadFailureEnv final : public rocksdb::EnvWrapper {
public:
    MvccReadFailureEnv(std::shared_ptr<std::atomic<ReadFailure>> failure)
        : EnvWrapper(rocksdb::Env::Default()), failure_(std::move(failure)) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<MvccReadFailureFile>(
            std::move(*result), failure_);
        return status;
    }

private:
    std::shared_ptr<std::atomic<ReadFailure>> failure_;
};

std::uint16_t testProcessPort() {
#ifdef _WIN32
    const auto process = static_cast<std::uint32_t>(_getpid());
#else
    const auto process = static_cast<std::uint32_t>(getpid());
#endif
    return static_cast<std::uint16_t>(24000 + process % 10000);
}

class MvccApiHandlerTest : public ::testing::Test {
protected:
    void SetUp() override {
        failure_ = std::make_shared<std::atomic<ReadFailure>>(ReadFailure::None);
        env_ = std::make_unique<MvccReadFailureEnv>(failure_);
        path_ = std::filesystem::temp_directory_path() /
            ("themis_mvcc_api_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
        std::filesystem::remove_all(path_);

        themis::RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.memtable_size_mb = 8;
        config.block_cache_size_mb = 1;
        config.cache_index_and_filter_blocks = true;
        config.enable_blob_streaming = false;
        config.env = env_.get();
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());

        {
            themis::MVCCStore store(storage_);
            timestamp_ = store.put(
                "present",
                std::vector<std::uint8_t>(2 * 1024 * 1024, 0x5a));
        }
        storage_->flush();
        ASSERT_TRUE(storage_->close());
        ASSERT_TRUE(storage_->open());
    }

    void TearDown() override {
        if (server_) {
            server_->stop(
                themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        if (storage_) {
            storage_->close();
        }
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    httplib::Response directGet(
        std::string path,
        std::optional<std::uint64_t> timestamp = std::nullopt) {
        themis::server::MvccApiHandler handler(storageStore());
        httplib::Request request;
        request.path = std::move(path);
        std::smatch matches;
        static const std::regex key_path(
            R"(/api/v1/mvcc/keys/([^/]+)(?:/versions)?)");
        if (!std::regex_search(request.path, matches, key_path)) {
            ADD_FAILURE() << "invalid MVCC test path: " << request.path;
            return {};
        }
        request.matches = matches;
        if (timestamp) {
            request.params.emplace("timestamp", std::to_string(*timestamp));
        }
        httplib::Response response;
        handler.handleGetKey(request, response);
        return response;
    }

    httplib::Response directListVersions() {
        themis::server::MvccApiHandler handler(storageStore());
        httplib::Request request;
        request.path = "/api/v1/mvcc/keys/present/versions";
        std::smatch matches;
        static const std::regex key_path(
            R"(/api/v1/mvcc/keys/([^/]+)/versions)");
        if (!std::regex_search(request.path, matches, key_path)) {
            ADD_FAILURE() << "invalid MVCC version test path";
            return {};
        }
        request.matches = matches;
        httplib::Response response;
        handler.handleListVersions(request, response);
        return response;
    }

    void startHttpServer() {
        auto secondary =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        auto graph = std::make_shared<themis::GraphIndexManager>(*storage_);
        auto vector = std::make_shared<themis::VectorIndexManager>(*storage_);
        auto transactions = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary, *graph, *vector);
        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = testProcessPort();
        config.num_threads = 2;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary, graph, vector, transactions);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    int httpGet(const std::string& path, std::string& body) {
        httplib::Client client("127.0.0.1", testProcessPort());
        client.set_connection_timeout(5, 0);
        client.set_read_timeout(5, 0);
        const auto response = client.Get(path);
        EXPECT_TRUE(response) << "request failed: " << path;
        if (!response) {
            return 0;
        }
        body = response->body;
        return response->status;
    }

    std::shared_ptr<themis::MVCCStore> storageStore() {
        return std::make_shared<themis::MVCCStore>(storage_);
    }

    void expectPublicFailure(
        const httplib::Response& response, int status) const {
        EXPECT_EQ(response.status, status);
        EXPECT_EQ(json::parse(response.body).at("status"), status);
        EXPECT_EQ(json::parse(response.body).contains("value"), false);
        EXPECT_EQ(response.body.find("sensitive injected"), std::string::npos);
        EXPECT_EQ(response.body.find("RocksDB"), std::string::npos);
    }

    void expectPublicHttpFailure(
        int actual_status, const std::string& body, int expected_status) const {
        EXPECT_EQ(actual_status, expected_status);
        EXPECT_EQ(json::parse(body).at("status"), expected_status);
        EXPECT_EQ(json::parse(body).contains("value"), false);
        EXPECT_EQ(body.find("sensitive injected"), std::string::npos);
        EXPECT_EQ(body.find("RocksDB"), std::string::npos);
    }

    std::filesystem::path path_;
    std::shared_ptr<std::atomic<ReadFailure>> failure_;
    std::unique_ptr<MvccReadFailureEnv> env_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::unique_ptr<themis::server::HttpServer> server_;
    themis::HLCTimestamp timestamp_{0};
};

TEST_F(MvccApiHandlerTest, DirectReadsReserve404ForConfirmedAbsence) {
    expectPublicFailure(
        directGet("/api/v1/mvcc/keys/missing"), 404);
    expectPublicFailure(
        directGet("/api/v1/mvcc/keys/present", 0), 404);
}

TEST_F(MvccApiHandlerTest, DirectReadsRetainSuccessShape) {
    const auto latest = directGet("/api/v1/mvcc/keys/present");
    EXPECT_EQ(latest.status, 200);
    EXPECT_EQ(json::parse(latest.body).at("key"), "present");
    EXPECT_TRUE(json::parse(latest.body).contains("value"));

    const auto snapshot =
        directGet("/api/v1/mvcc/keys/present", timestamp_.value);
    EXPECT_EQ(snapshot.status, 200);
    EXPECT_EQ(json::parse(snapshot.body).at("timestamp"), timestamp_.value);
    EXPECT_TRUE(json::parse(snapshot.body).contains("value"));
}

TEST_F(MvccApiHandlerTest, DirectReadsPreserveTypedStorageFailures) {
    const std::vector<std::pair<ReadFailure, int>> failures{
        {ReadFailure::Io, 503},
        {ReadFailure::Timeout, 504},
        {ReadFailure::Corruption, 500},
    };
    for (const auto& [failure, status] : failures) {
        SCOPED_TRACE(static_cast<int>(failure));
        failure_->store(failure, std::memory_order_release);
        expectPublicFailure(
            directGet("/api/v1/mvcc/keys/present"), status);
        expectPublicFailure(
            directGet("/api/v1/mvcc/keys/present", timestamp_.value), status);
        expectPublicFailure(directListVersions(), status);
    }
}

TEST_F(MvccApiHandlerTest, DirectReadsPreserveUnavailableStorage) {
    ASSERT_TRUE(storage_->close());

    expectPublicFailure(
        directGet("/api/v1/mvcc/keys/present"), 503);
    expectPublicFailure(
        directGet("/api/v1/mvcc/keys/present", timestamp_.value), 503);
    expectPublicFailure(directListVersions(), 503);
}

TEST_F(MvccApiHandlerTest, HttpReadsReserve404ForConfirmedAbsence) {
    startHttpServer();

    std::string body;
    expectPublicHttpFailure(
        httpGet("/api/v1/mvcc/keys/missing", body), body, 404);
    expectPublicHttpFailure(
        httpGet("/api/v1/mvcc/keys/present?timestamp=0", body), body, 404);
}

TEST_F(MvccApiHandlerTest, HttpReadsRetainSuccessShape) {
    startHttpServer();

    std::string body;
    EXPECT_EQ(
        httpGet("/api/v1/mvcc/keys/present?timestamp=" +
                    std::to_string(timestamp_.value),
                body),
        200);
    EXPECT_EQ(json::parse(body).at("key"), "present");
    EXPECT_EQ(json::parse(body).at("timestamp"), timestamp_.value);
    EXPECT_TRUE(json::parse(body).contains("value"));
}

TEST_F(MvccApiHandlerTest, HttpReadsPreserveUnavailableStorage) {
    startHttpServer();
    ASSERT_TRUE(storage_->close());

    std::string body;
    expectPublicHttpFailure(
        httpGet("/api/v1/mvcc/keys/present", body), body, 503);
    expectPublicHttpFailure(
        httpGet("/api/v1/mvcc/keys/present?timestamp=" +
                    std::to_string(timestamp_.value),
                body),
        body, 503);
    expectPublicHttpFailure(
        httpGet("/api/v1/mvcc/keys/present/versions", body), body, 503);
}

TEST_F(MvccApiHandlerTest, HttpReadsPreserveTypedStorageFailures) {
    startHttpServer();
    const std::vector<std::pair<ReadFailure, int>> failures{
        {ReadFailure::Io, 503},
        {ReadFailure::Timeout, 504},
        {ReadFailure::Corruption, 500},
    };
    for (const auto& [failure, status] : failures) {
        SCOPED_TRACE(static_cast<int>(failure));
        failure_->store(failure, std::memory_order_release);
        std::string body;
        expectPublicHttpFailure(
            httpGet("/api/v1/mvcc/keys/present", body), body, status);
        expectPublicHttpFailure(
            httpGet("/api/v1/mvcc/keys/present?timestamp=" +
                        std::to_string(timestamp_.value),
                    body),
            body, status);
        expectPublicHttpFailure(
            httpGet("/api/v1/mvcc/keys/present/versions", body),
            body, status);
    }
}

}  // namespace
