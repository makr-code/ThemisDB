#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <nlohmann/json.hpp>
#include <rocksdb/env.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/http_server.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace {

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using json = nlohmann::json;
using themis::RocksDBWrapper;

constexpr char kHost[] = "127.0.0.1";

enum class ReadFault {
    IoError,
    Timeout
};

class FaultingRandomAccessFile final : public rocksdb::RandomAccessFile {
public:
    FaultingRandomAccessFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        ReadFault fault,
        const std::atomic<bool>& enabled)
        : delegate_(std::move(delegate)), fault_(fault), enabled_(enabled) {}

    rocksdb::Status Read(
        uint64_t offset,
        size_t bytes,
        rocksdb::Slice* result,
        char* scratch) const override {
        if (!enabled_.load(std::memory_order_acquire)) {
            return delegate_->Read(offset, bytes, result, scratch);
        }
        if (fault_ == ReadFault::IoError) {
            return rocksdb::Status::IOError(
                "sensitive injected entity HTTP I/O failure");
        }
        return rocksdb::Status::TimedOut(
            "sensitive injected entity HTTP timeout");
    }

    rocksdb::Status Prefetch(
        uint64_t offset,
        size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    ReadFault fault_;
    const std::atomic<bool>& enabled_;
};

class EntityReadFaultEnv final : public rocksdb::EnvWrapper {
public:
    explicit EntityReadFaultEnv(ReadFault fault)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), fault_(fault) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<FaultingRandomAccessFile>(
            std::move(*result), fault_, enabled_);
        return rocksdb::Status::OK();
    }

    void enable() noexcept {
        enabled_.store(true, std::memory_order_release);
    }

private:
    ReadFault fault_;
    std::atomic<bool> enabled_{false};
};

uint16_t reservePort() {
    net::io_context context;
    tcp::acceptor acceptor(context, tcp::endpoint(net::ip::make_address(kHost), 0));
    return acceptor.local_endpoint().port();
}

std::filesystem::path makeDatabasePath(std::string_view suffix) {
    return std::filesystem::temp_directory_path() /
        ("themis_entity_read_http_" + std::string(suffix) + "_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         "_" + std::to_string(getpid()));
}

class EntityReadHttpFixture {
public:
    explicit EntityReadHttpFixture(
        std::filesystem::path database_path,
        rocksdb::Env* environment = nullptr)
        : database_path_(std::move(database_path)),
          port_(reservePort()) {
        RocksDBWrapper::Config config;
        config.db_path = database_path_.string();
        config.env = environment;
        config.block_cache_size_mb = 1;
        config.memtable_size_mb = 8;
        config.enable_blobdb = false;
        config.enable_blob_streaming = false;
        storage_ = std::make_shared<RocksDBWrapper>(config);
    }

    ~EntityReadHttpFixture() {
        if (server_) {
            server_->stop();
        }
        if (storage_) {
            storage_->close();
        }
        std::filesystem::remove_all(database_path_);
    }

    void start() {
        ASSERT_TRUE(storage_->open());
        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_ =
            std::make_shared<themis::VectorIndexManager>(*storage_);
        transaction_manager_ =
            std::make_shared<themis::TransactionManager>(
                *storage_, *secondary_index_, *graph_index_, *vector_index_);

        themis::server::HttpServer::Config config;
        config.host = kHost;
        config.port = port_;
        config.num_threads = 2;
        config.trusted_single_tenant_entity_crud = true;
        server_ = std::make_unique<themis::server::HttpServer>(
            config,
            storage_,
            secondary_index_,
            graph_index_,
            vector_index_,
            transaction_manager_);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    http::response<http::string_body> get(std::string_view target) const {
        net::io_context context;
        tcp::resolver resolver(context);
        beast::tcp_stream stream(context);
        stream.connect(resolver.resolve(kHost, std::to_string(port_)));

        http::request<http::string_body> request{
            http::verb::get, std::string(target), 11};
        request.set(http::field::host, kHost);
        request.set(http::field::connection, "close");
        request.prepare_payload();
        http::write(stream, request);

        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        beast::error_code error;
        stream.socket().shutdown(tcp::socket::shutdown_both, error);
        return response;
    }

    const std::shared_ptr<RocksDBWrapper>& storage() const {
        return storage_;
    }

private:
    std::filesystem::path database_path_;
    uint16_t port_;
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> transaction_manager_;
    std::unique_ptr<themis::server::HttpServer> server_;
};

void expectStorageReadFailure(
    const http::response<http::string_body>& response,
    http::status expected) {
    ASSERT_EQ(response.result(), expected) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("error").get<bool>());
    EXPECT_EQ(body.at("status_code"), static_cast<int>(expected));
    EXPECT_EQ(body.at("message"), "Entity storage read failed");
    EXPECT_FALSE(body.contains("success"));
    EXPECT_EQ(response.body().find("sensitive injected entity HTTP"),
              std::string::npos);
}

TEST(EntityReadHttpFaultTest, ClosedStorageReturns503OverHttp) {
    EntityReadHttpFixture fixture(makeDatabasePath("closed"));
    fixture.start();
    ASSERT_TRUE(fixture.storage()->close());

    expectStorageReadFailure(
        fixture.get("/entities/users:closed"),
        http::status::service_unavailable);
}

void expectInjectedReadFailure(ReadFault fault, http::status expected) {
    EntityReadFaultEnv environment(fault);
    EntityReadHttpFixture fixture(
        makeDatabasePath(fault == ReadFault::IoError ? "io" : "timeout"),
        &environment);
    fixture.start();
    ASSERT_TRUE(fixture.storage()->put(
        themis::KeySchema::makeRelationalKey("users", "fault"),
        std::string(2 * 1024 * 1024, 'x')));
    fixture.storage()->flush();
    ASSERT_TRUE(fixture.storage()->close());
    ASSERT_TRUE(fixture.storage()->open());
    environment.enable();

    expectStorageReadFailure(
        fixture.get("/entities/users:fault"), expected);
}

TEST(EntityReadHttpFaultTest, BackendUnavailableReturns503OverHttp) {
    expectInjectedReadFailure(
        ReadFault::IoError, http::status::service_unavailable);
}

TEST(EntityReadHttpFaultTest, BackendTimeoutReturns504OverHttp) {
    expectInjectedReadFailure(
        ReadFault::Timeout, http::status::gateway_timeout);
}

}  // namespace
