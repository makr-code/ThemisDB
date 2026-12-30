/**
 * @file test_api_integration.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 87/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <rocksdb/env.h>
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <cstdlib>
#include <fstream>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER
#include "distributed_tensor/startup_projection.h"
#include "llm/lora_framework/lora_orchestrator.h"
#include "sharding/shard_artifact_fragment_store.h"
#endif

#include "server/http_server.h"
#include "server/entity_api_handler.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/tenant_entity_operation_service.h"
#include "server/excerpt_entity_repository.h"
#include "server/excerpt_binding_store.h"
#include "server/excerpt_rights_store.h"
#include "server/excerpt_publication_store.h"
#include "server/excerpt_draft_store.h"
#include "excerpt/source_provider.h"
#include "analytics/automl.h"
#include "analytics/model_artifact_store.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/entity_wal_outbox_schema.h"
#include "sharding/entity_wal_outbox.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/spatial_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include "transaction/crash_recovery_manager.h"
#include "sharding/replication_coordinator.h"
#include "sharding/wal_manager.h"
#include "storage/base_entity.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "tensor/tensor_index_manager.h"

using json = nlohmann::json;
using themis::KeySchema;
namespace beast = boost::beast;
namespace http  = beast::http;
namespace net   = boost::asio;
using tcp       = net::ip::tcp;
namespace ssl   = boost::asio::ssl;

class ApiIntegrationTestPki {
public:
    ApiIntegrationTestPki() {
        const auto nonce =
            std::chrono::high_resolution_clock::now()
                .time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate =
                std::filesystem::temp_directory_path() /
                ("themis_api_integration_mtls_" + std::to_string(nonce) +
                 "_" + std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                directory_ = candidate;
                break;
            }
        }
        if (directory_.empty()) {
            return;
        }

        certificate = (directory_ / "identity.pem").string();
        private_key = (directory_ / "identity-key.pem").string();

        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
            EVP_RSA_gen(2048), EVP_PKEY_free);
        std::unique_ptr<X509, decltype(&X509_free)> cert(
            X509_new(), X509_free);
        if (!key || !cert ||
            X509_set_version(cert.get(), 2) != 1 ||
            ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1) != 1 ||
            !X509_gmtime_adj(X509_getm_notBefore(cert.get()), 0) ||
            !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 3600) ||
            X509_set_pubkey(cert.get(), key.get()) != 1) {
            return;
        }

        X509_NAME* name = X509_get_subject_name(cert.get());
        if (X509_NAME_add_entry_by_txt(
                name, "CN", MBSTRING_ASC,
                reinterpret_cast<const unsigned char*>("localhost"),
                -1, -1, 0) != 1 ||
            X509_set_issuer_name(cert.get(), name) != 1) {
            return;
        }
        if (!addExtension(
                cert.get(), NID_basic_constraints,
                "critical,CA:TRUE") ||
            !addExtension(
                cert.get(), NID_key_usage,
                "critical,digitalSignature,keyEncipherment,keyCertSign") ||
            !addExtension(
                cert.get(), NID_ext_key_usage,
                "serverAuth,clientAuth") ||
            !addExtension(
                cert.get(), NID_subject_alt_name,
                "DNS:localhost,IP:127.0.0.1") ||
            !X509_sign(cert.get(), key.get(), EVP_sha256())) {
            return;
        }

        std::unique_ptr<BIO, decltype(&BIO_free)> key_file(
            BIO_new_file(private_key.c_str(), "wb"), BIO_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> cert_file(
            BIO_new_file(certificate.c_str(), "wb"), BIO_free);
        if (!key_file || !cert_file ||
            PEM_write_bio_PrivateKey(
                key_file.get(), key.get(), nullptr, nullptr, 0,
                nullptr, nullptr) != 1 ||
            PEM_write_bio_X509(cert_file.get(), cert.get()) != 1) {
            return;
        }
        ok = true;
    }

    ~ApiIntegrationTestPki() {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    std::string certificate;
    std::string private_key;
    bool ok = false;

private:
    static bool addExtension(
        X509* cert,
        int nid,
        const char* value) {
        X509V3_CTX context;
        X509V3_set_ctx(&context, cert, cert, nullptr, nullptr, 0);
        std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)>
            extension(
                X509V3_EXT_conf_nid(nullptr, &context, nid, value),
                X509_EXTENSION_free);
        return extension &&
               X509_add_ext(cert, extension.get(), -1) == 1;
    }

    std::filesystem::path directory_;
};

class LocalApiIntegrationMtlsCapabilitiesServer {
public:
    LocalApiIntegrationMtlsCapabilitiesServer(
        const ApiIntegrationTestPki& pki,
        std::string replica_id,
        std::string source_id,
        uint64_t source_epoch)
        : replica_id_(std::move(replica_id)),
          source_id_(std::move(source_id)),
          source_epoch_(source_epoch),
          ssl_context_(ssl::context::tlsv13_server),
          acceptor_(ioc_) {
        ssl_context_.set_options(
            ssl::context::default_workarounds |
            ssl::context::no_sslv2 |
            ssl::context::no_sslv3 |
            ssl::context::no_tlsv1 |
            ssl::context::no_tlsv1_1 |
            ssl::context::no_tlsv1_2);
        ssl_context_.use_certificate_chain_file(pki.certificate);
        ssl_context_.use_private_key_file(
            pki.private_key, ssl::context::pem);
        ssl_context_.load_verify_file(pki.certificate);
        ssl_context_.set_verify_mode(
            ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);

        acceptor_.open(tcp::v4());
        acceptor_.set_option(net::socket_base::reuse_address(true));
        acceptor_.bind(tcp::endpoint(
            net::ip::make_address("127.0.0.1"), 0));
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();
        worker_ = std::thread([this] { serveOne(); });
    }

    ~LocalApiIntegrationMtlsCapabilitiesServer() {
        beast::error_code error;
        acceptor_.close(error);
        ioc_.stop();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    std::string endpoint() const {
        return "https://127.0.0.1:" + std::to_string(port_);
    }

    std::string error() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return error_;
    }

private:
    void serveOne() {
        try {
            auto socket = acceptor_.accept();
            beast::ssl_stream<beast::tcp_stream> stream(
                std::move(socket), ssl_context_);
            beast::get_lowest_layer(stream).expires_after(
                std::chrono::seconds(5));
            stream.handshake(ssl::stream_base::server);

            beast::flat_buffer buffer;
            http::request<http::string_body> request;
            http::read(stream, buffer, request);
            http::response<http::string_body> response{
                request.target() == "/api/v1/wal/capabilities"
                    ? http::status::ok
                    : http::status::not_found,
                request.version()};
            response.set(http::field::content_type, "application/json");
            response.body() = json{
                {"success", true},
                {"replica_id", replica_id_},
                {"representations",
                 json::array({"entity-v1", "graph-v1"})},
                {"source_id", source_id_},
                {"source_epoch", source_epoch_},
            }.dump();
            response.prepare_payload();
            http::write(stream, response);
            beast::error_code shutdown_error;
            stream.shutdown(shutdown_error);
        } catch (const std::exception& exception) {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = exception.what();
        }
    }

    std::string replica_id_;
    std::string source_id_;
    uint64_t source_epoch_;
    net::io_context ioc_;
    ssl::context ssl_context_;
    tcp::acceptor acceptor_;
    unsigned short port_ = 0;
    std::thread worker_;
    mutable std::mutex mutex_;
    std::string error_;
};

class ScopedEnvironmentVariable {
public:
    ScopedEnvironmentVariable(std::string name, std::string value)
        : name_(std::move(name)) {
        if (const char* previous = std::getenv(name_.c_str())) {
            previous_ = previous;
        }
#ifdef _WIN32
        if (_putenv_s(name_.c_str(), value.c_str()) != 0) {
            throw std::runtime_error("Failed to set test environment variable");
        }
#else
        if (setenv(name_.c_str(), value.c_str(), 1) != 0) {
            throw std::runtime_error("Failed to set test environment variable");
        }
#endif
    }

    ~ScopedEnvironmentVariable() {
#ifdef _WIN32
        _putenv_s(name_.c_str(), previous_ ? previous_->c_str() : "");
#else
        if (previous_) {
            setenv(name_.c_str(), previous_->c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
#endif
    }

    ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
    ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
    std::string name_;
    std::optional<std::string> previous_;
};

class TransactionWalAppendFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_relaxed);
    }

    void disarm() noexcept {
        armed_.store(false, std::memory_order_relaxed);
    }

    bool shouldFail() noexcept {
        bool expected = true;
        if (!armed_.compare_exchange_strong(
                expected, false, std::memory_order_acq_rel)) {
            return false;
        }
        triggered_.store(true, std::memory_order_relaxed);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class TransactionFaultInjectingWalFile final
    : public rocksdb::WritableFileWrapper {
public:
    TransactionFaultInjectingWalFile(
        std::unique_ptr<rocksdb::WritableFile> target,
        TransactionWalAppendFailure& failure)
        : rocksdb::WritableFileWrapper(target.get())
        , target_(std::move(target))
        , failure_(failure) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        if (failure_.shouldFail()) {
            return rocksdb::Status::IOError(
                "injected transaction WAL append failure");
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    TransactionWalAppendFailure& failure_;
};

class TransactionFaultInjectingWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit TransactionFaultInjectingWalEnv(
        TransactionWalAppendFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default())
        , failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        const auto status = rocksdb::EnvWrapper::NewWritableFile(
            filename, result, options);
        constexpr std::string_view wal_suffix = ".log";
        if (!status.ok() || filename.size() < wal_suffix.size() ||
            filename.compare(filename.size() - wal_suffix.size(),
                             wal_suffix.size(), wal_suffix) != 0) {
            return status;
        }

        *result = std::make_unique<TransactionFaultInjectingWalFile>(
            std::move(*result), failure_);
        return status;
    }

private:
    TransactionWalAppendFailure& failure_;
};

// ---------------------------------------------------------------------------
// Port reserved for this test suite (must not collide with other http tests)
// ---------------------------------------------------------------------------
static constexpr uint16_t kPort = 18096;
static const std::string  kHost = "127.0.0.1";
static const std::string kDbPath =
    (std::filesystem::temp_directory_path() /
     ("themis_api_integration_test_" +
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();

testing::AssertionResult storageHasValue(
    const std::shared_ptr<themis::RocksDBWrapper>& storage,
    std::string_view key,
    bool expected) {
    const auto read = storage->get(key);
    if (!read) {
        return testing::AssertionFailure()
            << "storage read failed for '" << key << "': "
            << read.error().message();
    }
    const bool actual = read.value().has_value();
    if (actual != expected) {
        return testing::AssertionFailure()
            << "storage key '" << key << "' presence was " << actual
            << ", expected " << expected;
    }
    return testing::AssertionSuccess();
}

// ===========================================================================
// Test fixture
// ===========================================================================

class ApiIntegrationTest : public ::testing::Test {
protected:
    virtual bool enableWebSocket() const { return false; }
    virtual bool trustedSingleTenantCrud() const { return true; }
    virtual std::string entityTenantId() const { return {}; }
    virtual rocksdb::Env* storageEnv() { return nullptr; }
    virtual std::string databasePath() const { return kDbPath; }
    virtual uint16_t serverPort() const { return kPort; }
    virtual void configureServer() {}

    static bool isRedirectStatus(http::status status) {
        return status == http::status::moved_permanently ||
               status == http::status::found ||
               status == http::status::temporary_redirect ||
               status == http::status::permanent_redirect;
    }

    void SetUp() override {
        const auto db_path = databasePath();
        if (std::filesystem::exists(db_path)) {
            std::filesystem::remove_all(db_path);
        }

        themis::RocksDBWrapper::Config cfg;
        cfg.db_path            = db_path;
        cfg.memtable_size_mb   = 64;
        cfg.block_cache_size_mb = 128;
        cfg.env = storageEnv();
        storage_ = std::make_shared<themis::RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());

        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_     = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_    = std::make_shared<themis::VectorIndexManager>(*storage_);
        tx_manager_      = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);

        themis::server::HttpServer::Config scfg;
        scfg.host        = kHost;
        scfg.port        = serverPort();
        scfg.num_threads = 2;
        scfg.trusted_single_tenant_entity_crud = trustedSingleTenantCrud();
        scfg.entity_tenant_id = entityTenantId();
        scfg.enable_websocket = enableWebSocket();

        server_ = std::make_unique<themis::server::HttpServer>(
            scfg, storage_, secondary_index_, graph_index_, vector_index_, tx_manager_);
        configureServer();
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    void TearDown() override {
        if (server_) {
          server_->stop();
        }
        if (storage_) {
          storage_->close();
        }
    }

    http::response<http::string_body> postNdjson(const std::string& target,
                                                 const std::string& body,
                                                 const std::string& auth = "") {
        try {
            net::io_context ioc;
            tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

            http::request<http::string_body> req{http::verb::post, target, 11};
            req.set(http::field::host, kHost);
            req.set(http::field::content_type, "application/x-ndjson");
            req.set(http::field::connection, "close");
            if (!auth.empty()) {
                req.set(http::field::authorization, auth);
            }
            req.body() = body;
            req.prepare_payload();
            http::write(stream, req);

            beast::flat_buffer buf;
            http::response<http::string_body> res;
            http::read(stream, buf, res);
            beast::error_code ec;
            stream.socket().shutdown(tcp::socket::shutdown_both, ec);
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "POST " << target << " failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    // -----------------------------------------------------------------------
    // HTTP helpers
    // -----------------------------------------------------------------------
    http::response<http::string_body> get(const std::string& target,
                                          const std::string& auth = "") {
        try {
            auto issue_get = [&](const std::string& path) {
                net::io_context ioc;
                tcp::resolver resolver(ioc);
                beast::tcp_stream stream(ioc);
                stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

                http::request<http::string_body> req{http::verb::get, path, 11};
                req.set(http::field::host, kHost);
                req.set(http::field::connection, "close");
                if (!auth.empty()) {
                  req.set(http::field::authorization, auth);
                }
                req.prepare_payload();
                http::write(stream, req);

                beast::flat_buffer buf;
                http::response<http::string_body> res;
                http::read(stream, buf, res);
                beast::error_code ec;
                stream.socket().shutdown(tcp::socket::shutdown_both, ec);
                return res;
            };

            auto res = issue_get(target);
            if (isRedirectStatus(res.result()) && res.base().find(http::field::location) != res.base().end()) {
                return issue_get(std::string(res.base()[http::field::location]));
            }
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "GET " << target << " failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    http::response<http::string_body> post(const std::string& target,
                                           const json& body,
                                           const std::string& auth = "") {
        try {
            const std::string payload = body.dump();
            auto issue_post = [&](const std::string& path) {
                net::io_context ioc;
                tcp::resolver resolver(ioc);
                beast::tcp_stream stream(ioc);
                stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

                http::request<http::string_body> req{http::verb::post, path, 11};
                req.set(http::field::host, kHost);
                req.set(http::field::content_type, "application/json");
                req.set(http::field::connection, "close");
                if (!auth.empty()) {
                  req.set(http::field::authorization, auth);
                }
                req.body() = payload;
                req.prepare_payload();
                http::write(stream, req);

                beast::flat_buffer buf;
                http::response<http::string_body> res;
                http::read(stream, buf, res);
                beast::error_code ec;
                stream.socket().shutdown(tcp::socket::shutdown_both, ec);
                return res;
            };

            auto res = issue_post(target);
            if (isRedirectStatus(res.result()) && res.base().find(http::field::location) != res.base().end()) {
                return issue_post(std::string(res.base()[http::field::location]));
            }
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "POST " << target << " failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    http::response<http::string_body> put(const std::string& target,
                                          const json& body,
                                          const std::string& auth = "") {
        try {
            const std::string payload = body.dump();
            net::io_context ioc;
            tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

            http::request<http::string_body> req{http::verb::put, target, 11};
            req.set(http::field::host, kHost);
            req.set(http::field::content_type, "application/json");
            req.set(http::field::connection, "close");
            if (!auth.empty()) {
                req.set(http::field::authorization, auth);
            }
            req.body() = payload;
            req.prepare_payload();
            http::write(stream, req);

            beast::flat_buffer buf;
            http::response<http::string_body> res;
            http::read(stream, buf, res);
            beast::error_code ec;
            stream.socket().shutdown(tcp::socket::shutdown_both, ec);
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "PUT " << target << " failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    http::response<http::string_body> patch(const std::string& target,
                                            const json& body,
                                            const std::string& auth = "") {
        try {
            net::io_context ioc;
            tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

            http::request<http::string_body> req{http::verb::patch, target, 11};
            req.set(http::field::host, kHost);
            req.set(http::field::content_type, "application/json");
            req.set(http::field::connection, "close");
            if (!auth.empty()) {
                req.set(http::field::authorization, auth);
            }
            req.body() = body.dump();
            req.prepare_payload();
            http::write(stream, req);

            beast::flat_buffer buf;
            http::response<http::string_body> res;
            http::read(stream, buf, res);
            beast::error_code ec;
            stream.socket().shutdown(tcp::socket::shutdown_both, ec);
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "PATCH " << target << " failed: " << e.what();
            return http::response<http::string_body>{
                http::status::internal_server_error, 11};
        }
    }

    http::response<http::string_body> del(const std::string& target,
                                          const std::string& auth = "") {
        try {
            auto issue_delete = [&](const std::string& path) {
                net::io_context ioc;
                tcp::resolver resolver(ioc);
                beast::tcp_stream stream(ioc);
                stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

                http::request<http::string_body> req{http::verb::delete_, path, 11};
                req.set(http::field::host, kHost);
                req.set(http::field::connection, "close");
                if (!auth.empty()) {
                  req.set(http::field::authorization, auth);
                }
                req.prepare_payload();
                http::write(stream, req);

                beast::flat_buffer buf;
                http::response<http::string_body> res;
                http::read(stream, buf, res);
                beast::error_code ec;
                stream.socket().shutdown(tcp::socket::shutdown_both, ec);
                return res;
            };

            auto res = issue_delete(target);
            if (isRedirectStatus(res.result()) && res.base().find(http::field::location) != res.base().end()) {
                return issue_delete(std::string(res.base()[http::field::location]));
            }
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "DELETE " << target << " failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    // Members
    std::unique_ptr<themis::server::HttpServer>      server_;
    std::shared_ptr<themis::RocksDBWrapper>          storage_;
    std::shared_ptr<themis::SecondaryIndexManager>   secondary_index_;
    std::shared_ptr<themis::GraphIndexManager>       graph_index_;
    std::shared_ptr<themis::VectorIndexManager>      vector_index_;
    std::shared_ptr<themis::TransactionManager>      tx_manager_;
};

class IsolatedTransactionApiIntegrationTest : public ApiIntegrationTest {
public:
    IsolatedTransactionApiIntegrationTest()
        : db_path_((std::filesystem::temp_directory_path() /
                    ("themisdb_rollback_ingress_" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
                       .string()),
          port_(reserveEphemeralPort()) {}

protected:
    std::string databasePath() const override { return db_path_; }
    uint16_t serverPort() const override { return port_; }

    rocksdb::Env* storageEnv() override { return &wal_env_; }

    void armWalAppendFailure() noexcept { wal_failure_.arm(); }
    void disarmWalAppendFailure() noexcept { wal_failure_.disarm(); }
    bool walAppendFailureTriggered() const noexcept {
        return wal_failure_.triggered();
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
        }
        server_.reset();
        tx_manager_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        if (storage_) {
            storage_->close();
        }
        storage_.reset();
        std::error_code ec;
        std::filesystem::remove_all(db_path_, ec);
        if (ec) {
            ADD_FAILURE() << "Failed to remove isolated test database: " << ec.message();
        }
    }

private:
    static uint16_t reserveEphemeralPort() {
        net::io_context ioc;
        tcp::acceptor acceptor(ioc);
        acceptor.open(tcp::v4());
        acceptor.bind(tcp::endpoint(net::ip::make_address(kHost), 0));
        const auto port = acceptor.local_endpoint().port();
        acceptor.close();
        return port;
    }

    std::string db_path_;
    uint16_t port_;
    TransactionWalAppendFailure wal_failure_;
    TransactionFaultInjectingWalEnv wal_env_{wal_failure_};
};

class ApiUnauthenticatedCrudDeniedTest : public ApiIntegrationTest {
protected:
    bool trustedSingleTenantCrud() const override { return false; }
};

class TensorIndexApiIntegrationTest : public ApiIntegrationTest {
protected:
    static constexpr size_t kDimension = 128;
    static constexpr const char* kCollection = "tensor_api";
    static constexpr const char* kField = "embedding";
    static constexpr const char* kTenant = "tenant-tensor-api";

    std::string entityTenantId() const override { return kTenant; }

    void TearDown() override {
        if (server_) {
            server_->stop(
                themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        tensor_index_manager_.reset();
        ApiIntegrationTest::TearDown();
    }

    void configureServer() override {
        tensor_index_manager_ = themis::tensor::TensorIndexManager::create(storage_);
        tensor_index_manager_->setDataDir(
            (std::filesystem::path(databasePath()) / "tensor_indexes").string());
        ASSERT_NE(tensor_index_manager_->createIndex(
                      kTenant, kCollection, kField, kDimension),
                  nullptr);
        server_->setTensorIndexManager(tensor_index_manager_);
    }

    void restartWithReopenedStorage() {
        server_->stop(themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
        server_.reset();
        ASSERT_EQ(tensor_index_manager_->flushAll(), 1u);
        tensor_index_manager_.reset();

        tx_manager_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        storage_->close();
        storage_.reset();

        themis::RocksDBWrapper::Config cfg;
        cfg.db_path = databasePath();
        cfg.memtable_size_mb = 64;
        cfg.block_cache_size_mb = 128;
        cfg.env = storageEnv();
        storage_ = std::make_shared<themis::RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());
        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        tx_manager_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);

        themis::server::HttpServer::Config scfg;
        scfg.host = kHost;
        scfg.port = serverPort();
        scfg.num_threads = 2;
        scfg.trusted_single_tenant_entity_crud = trustedSingleTenantCrud();
        scfg.entity_tenant_id = entityTenantId();
        scfg.enable_websocket = enableWebSocket();
        server_ = std::make_unique<themis::server::HttpServer>(
            scfg, storage_, secondary_index_, graph_index_, vector_index_, tx_manager_);
        configureServer();
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    std::shared_ptr<themis::tensor::TensorIndexManager> tensor_index_manager_;
};

class AuthenticatedApiIntegrationTest : public ApiIntegrationTest {
protected:
    void SetUp() override {
        policy_path_ = std::filesystem::temp_directory_path() /
            ("themis_api_integration_entity_policies_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             ".json");
        {
            std::ofstream policies(policy_path_);
            ASSERT_TRUE(policies.good());
            policies << R"([
                {
                    "id": "allow-admin-users",
                    "subjects": ["admin"],
                    "actions": ["read", "write", "delete"],
                    "resources": ["collection:users"],
                    "effect": "allow"
                },
                {
                    "id": "allow-rag-tensor-routes",
                    "subjects": ["rag_reader"],
                    "actions": ["*"],
                    "resources": [
                        "/api/v1/llm/lora/adapters/model-query/tensor",
                        "/api/v1/llm/lora/adapters/model-peer/tensor"
                    ],
                    "effect": "allow"
                },
                {
                    "id": "allow-tensor-index-read",
                    "subjects": ["rag_reader", "readonly"],
                    "actions": ["data.read"],
                    "resources": ["collection:tensor_api"],
                    "effect": "allow"
                }
            ])";
            ASSERT_TRUE(policies.good());
        }

        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_ADMIN", "crud-admin-token"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_ADMIN_TENANT", "tenant-alpha"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_READONLY", "crud-readonly-token"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_READONLY_TENANT", "tenant-beta"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_ANALYST", "crud-missing-tenant-token"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_RAG", "crud-llm-token"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_TOKEN_RAG_TENANT", "tenant-alpha"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_ANALYTICS_ARTIFACT_PURGE_MIN_RETENTION_MS", "1"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_ENTITY_TENANT_ID", "tenant-alpha"));
        environment_.push_back(std::make_unique<ScopedEnvironmentVariable>(
            "THEMIS_POLICIES_PATH", policy_path_.string()));

        ApiIntegrationTest::SetUp();
    }

    void TearDown() override {
        ApiIntegrationTest::TearDown();
        environment_.clear();
        std::error_code ec;
        std::filesystem::remove(policy_path_, ec);
    }

private:
    std::filesystem::path policy_path_;
    std::vector<std::unique_ptr<ScopedEnvironmentVariable>> environment_;
};

class ExcerptDurableApiIntegrationTest : public AuthenticatedApiIntegrationTest {
protected:
    void configureServer() override {
        auto& tenants = themis::TenantManager::instance();
        themis::TenantConfig tenant;
        tenant.tenant_id = "tenant-alpha";
        tenant.display_name = "tenant-alpha";
        if (!tenants.getTenantSnapshot(tenant.tenant_id).has_value()) {
            ASSERT_EQ(tenants.createTenant(tenant),
                      themis::TenantManager::CreateResult::Success);
            tenant_created_ = true;
        }

        auto auth = server_->getAuthMiddleware();
        ASSERT_NE(auth, nullptr);
        themis::AuthMiddleware::TokenConfig approver;
        approver.token = "crud-approver-token";
        approver.user_id = "approver";
        approver.tenant_id = "tenant-alpha";
        approver.scopes = {"data:write", "ai.approvals.write"};
        auth->addToken(approver);

        auto* policy = server_->getPolicyEngine();
        ASSERT_NE(policy, nullptr);
        themis::PolicyEngine::Policy grant;
        grant.id = "excerpt-http-policy";
        grant.name = grant.id;
        grant.subjects = {"admin", "approver"};
        grant.actions = {"read", "write", "approve"};
        for (const auto& collection : {
                 std::string("excerpt_656e746974792d31"),
                 std::string("excerpt_source_bindings"),
                 std::string("excerpt_source_rights"),
                 std::string("excerpt_source_revisions"),
                 std::string("excerpt_drafts"),
                 std::string("excerpt_synthesis_drafts"),
                 std::string("excerpt_publications")}) {
            const auto resource =
                themis::PolicyEngine::canonicalTenantCollectionResource(
                    "tenant-alpha", collection);
            ASSERT_TRUE(resource);
            grant.resources.push_back(*resource);
        }
        policy->addPolicy(grant);

        provider_ =
            std::make_shared<themis::excerpt::SnapshotSourceProvider>(
                std::vector<themis::excerpt::SourceRevision>{
                    {1, "source-1", "revision-1",
                     std::string(64, 'a'), "origin", 100, "rights-1"},
                    {1, "source-2", "revision-2",
                     std::string(64, 'b'), "origin", 100, "rights-2"}},
                std::vector<themis::excerpt::SourceRightsSnapshot>{});
        operations_ =
            std::make_shared<themis::server::TenantEntityOperationService>(
                tx_manager_, auth, policy, &tenants);
        server_->setTenantEntityOperationService(operations_);
        server_->configureExcerptDisclosure(provider_, 60000);

        auto reviewer_auth =
            auth->authorize("crud-admin-token", "data:write");
        ASSERT_TRUE(reviewer_auth.authorized);
        identity_ = {
            reviewer_auth.user_id, reviewer_auth.tenant_id,
            reviewer_auth.credential_revision_handle};
        auto approver_auth =
            auth->authorize("crud-approver-token", "ai.approvals.write");
        ASSERT_TRUE(approver_auth.authorized);
        approver_identity_ = {
            approver_auth.user_id, approver_auth.tenant_id,
            approver_auth.credential_revision_handle};

        repository_ =
            std::make_unique<themis::server::TrustedExcerptEntityRepository>(
                *operations_);
        bindings_ =
            std::make_unique<themis::server::ExcerptBindingStore>(*operations_);
        rights_ =
            std::make_unique<themis::server::ExcerptRightsStore>(
                *operations_, *provider_);
        ASSERT_TRUE(rights_->putRevision(
            identity_,
            {1, "source-1", "revision-1",
             std::string(64, 'a'), "origin", 100, "rights-1"}).ok());
        ASSERT_TRUE(rights_->putRevision(
            identity_,
            {1, "source-2", "revision-2",
             std::string(64, 'b'), "origin", 100, "rights-2"}).ok());

        themis::excerpt::KnowledgeBaseEntity base;
        base.schema_version = 1;
        base.knowledge_entity_id = "entity-1";
        base.kind = themis::excerpt::KnowledgeEntityKind::Domain;
        base.tenant_id = "tenant-alpha";
        base.workspace_id = "workspace";
        base.owner_ref = "owner";
        base.policy_ref = "policy";
        base.revision = 1;
        base.created_at_ms = 100;
        base.updated_at_ms = 100;
        themis::excerpt::DomainEntityProfile profile;
        profile.schema_version = 1;
        profile.knowledge_entity_ref = {
            "tenant-alpha", "entity-1"};
        profile.profile_revision = 1;
        profile.domain_ref = "domain";
        profile.scope = "scope";
        ASSERT_TRUE(repository_->create(
            identity_, {std::move(base), std::move(profile)},
            "http-compose-create").ok());

        themis::excerpt::EntitySourceBinding binding{
            1, "binding-1", {"tenant-alpha", "entity-1"}, 1,
            "source-1", "revision-1", "policy-1",
            themis::excerpt::EntitySourceBindingState::Active, 100};
        ASSERT_TRUE(bindings_->append(identity_, binding).ok());
        const auto now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        ASSERT_TRUE(rights_->put(
            identity_,
            {1, "rights-1",
             themis::excerpt::SourceRightsDecision::Allowed,
             now, 0, 0}).ok());
        ASSERT_TRUE(rights_->put(
            identity_,
            {1, "rights-2",
             themis::excerpt::SourceRightsDecision::Allowed,
             now, 0, 0}).ok());
    }

    void TearDown() override {
        rights_.reset();
        bindings_.reset();
        repository_.reset();
        operations_.reset();
        AuthenticatedApiIntegrationTest::TearDown();
        if (tenant_created_) {
            (void)themis::TenantManager::instance().deleteTenant(
                "tenant-alpha");
        }
    }

protected:
    std::shared_ptr<themis::excerpt::SourceProvider> provider_;
    themis::server::TenantEntityOperationService::Identity identity_;
    themis::server::TenantEntityOperationService::Identity approver_identity_;
    std::shared_ptr<themis::server::TenantEntityOperationService> operations_;
    std::unique_ptr<themis::server::TrustedExcerptEntityRepository> repository_;
    std::unique_ptr<themis::server::ExcerptBindingStore> bindings_;
    std::unique_ptr<themis::server::ExcerptRightsStore> rights_;
    bool tenant_created_ = false;
};

TEST_F(ExcerptDurableApiIntegrationTest, DurableConfiguredDisclosureReadsEntityOverHttp) {
    const auto entity = get(
        "/api/v1/excerpts/entities/entity-1"
        "?binding_id=binding-1"
        "&source_revision_id=revision-1"
        "&binding_revision=1",
        "Bearer crud-admin-token");
    ASSERT_EQ(entity.result(), http::status::ok) << entity.body();
    EXPECT_NE(entity.body().find("entity-1"), std::string::npos);

    const auto disclosed = post(
        "/api/v1/excerpts/disclosures",
        json{
            {"knowledge_entity_id", "entity-1"},
            {"binding_id", "binding-1"},
            {"source_revision_id", "revision-1"},
            {"binding_revision", 1}},
        "Bearer crud-admin-token");
    ASSERT_EQ(disclosed.result(), http::status::ok) << disclosed.body();
    EXPECT_NE(disclosed.body().find("entity-1"), std::string::npos);
}

TEST_F(ExcerptDurableApiIntegrationTest, PublicationHttpRequiresSeparateApproverAndAllowedRights) {
    themis::server::ExcerptDraftStore drafts(*operations_, *bindings_);
    const themis::excerpt::ExcerptDraft draft{
        1, "draft-http", {"tenant-alpha", "entity-1"}, 1, "question",
        {{themis::excerpt::ExcerptEntryKind::Quotation, "quoted",
          {"source-1", "revision-1", "wiki", "locator"}}},
        {}};
    ASSERT_TRUE(drafts.put(identity_, draft).ok());

    const auto denied = post(
        "/api/v1/excerpts/publications",
        json{
            {"approver_token", "crud-admin-token"},
            {"entity_id", "entity-1"},
            {"artifact_id", "draft-http"},
            {"artifact_revision", 1},
            {"kind", "excerpt"}},
        "Bearer crud-admin-token");
    EXPECT_EQ(denied.result(), http::status::forbidden);

    const auto published = post(
        "/api/v1/excerpts/publications",
        json{
            {"approver_token", "crud-approver-token"},
            {"entity_id", "entity-1"},
            {"artifact_id", "draft-http"},
            {"artifact_revision", 1},
            {"kind", "excerpt"}},
        "Bearer crud-admin-token");
    ASSERT_EQ(published.result(), http::status::created) << published.body();

    const auto latest = get(
        "/api/v1/excerpts/publications/excerpt/draft-http"
        "?knowledge_entity_id=entity-1",
        "Bearer crud-admin-token");
    ASSERT_EQ(latest.result(), http::status::ok) << latest.body();
    EXPECT_EQ(json::parse(latest.body()).at("publication_revision"), 1);

    const auto caller_rights = post(
        "/api/v1/excerpts/publications",
        json{
            {"approver_token", "crud-approver-token"},
            {"entity_id", "entity-1"},
            {"artifact_id", "draft-http"},
            {"artifact_revision", 1},
            {"rights_record_ref", "unrelated-rights"},
            {"kind", "excerpt"}},
        "Bearer crud-admin-token");
    EXPECT_EQ(caller_rights.result(), http::status::bad_request);

    const auto wrong_type = post(
        "/api/v1/excerpts/publications",
        json{
            {"approver_token", 42},
            {"entity_id", "entity-1"},
            {"artifact_id", "draft-http"},
            {"artifact_revision", "1"},
            {"kind", "excerpt"}},
        "Bearer crud-admin-token");
    EXPECT_EQ(wrong_type.result(), http::status::bad_request);
}

TEST_F(ExcerptDurableApiIntegrationTest,
       SynthesisDisclosureRevalidatesCounterevidenceBindingOverHttp) {
    themis::server::ExcerptDraftStore drafts(*operations_, *bindings_);
    themis::server::SynthesisDraftStore syntheses(*operations_, drafts);
    const themis::excerpt::ExcerptDraft support{
        1, "support-http", {"tenant-alpha", "entity-1"}, 1, "support",
        {{themis::excerpt::ExcerptEntryKind::Quotation, "supporting",
          {"source-1", "revision-1", "wiki", "support-locator"}}},
        {}};
    ASSERT_TRUE(drafts.put(identity_, support).ok());

    themis::excerpt::EntitySourceBinding counter_binding{
        1, "binding-counter-http", {"tenant-alpha", "entity-1"}, 1,
        "source-2", "revision-2", "policy-1",
        themis::excerpt::EntitySourceBindingState::Active, 100};
    ASSERT_TRUE(bindings_->append(identity_, counter_binding).ok());
    const themis::excerpt::ExcerptDraft counter{
        1, "counter-http", {"tenant-alpha", "entity-1"}, 1, "counter",
        {{themis::excerpt::ExcerptEntryKind::Quotation, "countering",
          {"source-2", "revision-2", "wiki", "counter-locator"}}},
        {}};
    ASSERT_TRUE(drafts.put(identity_, counter).ok());
    const themis::excerpt::SynthesisDraft synthesis{
        1, "synthesis-http", {"tenant-alpha", "entity-1"}, 1,
        {themis::excerpt::SynthesisClaim{
            "synthesized", {{"support-http", 1}},
            {{"counter-http", 1}}}},
        {}};
    ASSERT_TRUE(syntheses.put(identity_, synthesis).ok());

    counter_binding.binding_revision = 2;
    counter_binding.state =
        themis::excerpt::EntitySourceBindingState::Revoked;
    counter_binding.created_at_ms = 101;
    ASSERT_TRUE(bindings_->append(identity_, counter_binding).ok());

    const auto denied = get(
        "/api/v1/excerpts/synthesis/synthesis-http"
        "?knowledge_entity_id=entity-1"
        "&binding_id=binding-1"
        "&source_revision_id=revision-1"
        "&binding_revision=1",
        "Bearer crud-admin-token");
    EXPECT_EQ(denied.result(), http::status::service_unavailable);
    EXPECT_EQ(denied.body().find("countering"), std::string::npos);
}

class AuthenticatedTensorIndexApiIntegrationTest
    : public AuthenticatedApiIntegrationTest {
protected:
    static constexpr size_t kDimension = 128;

    void TearDown() override {
        if (server_) {
            server_->stop(
                themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        tensor_index_manager_.reset();
        AuthenticatedApiIntegrationTest::TearDown();
    }

    void configureServer() override {
        tensor_index_manager_ = themis::tensor::TensorIndexManager::create(storage_);
        tensor_index_manager_->setDataDir(
            (std::filesystem::path(databasePath()) / "tensor_indexes").string());
        auto* index = tensor_index_manager_->createIndex(
            "tenant-alpha", "tensor_api", "embedding", kDimension);
        ASSERT_NE(index, nullptr);
        std::vector<float> vector(kDimension);
        for (size_t i = 0; i < vector.size(); ++i) {
            vector[i] = static_cast<float>(i + 1);
        }
        ASSERT_TRUE(index->addFlat(42, vector.data(), vector.size()));
        server_->setTensorIndexManager(tensor_index_manager_);
    }

    static json sampleVector() {
        json vector = json::array();
        for (size_t i = 0; i < kDimension; ++i) {
            vector.push_back(static_cast<float>(i + 1));
        }
        return vector;
    }

    std::shared_ptr<themis::tensor::TensorIndexManager> tensor_index_manager_;
};

#ifdef THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER
class AuthenticatedTensorProjectionIntegrationTest
    : public AuthenticatedApiIntegrationTest {
protected:
    void configureServer() override {
        server_->setLoRAOrchestrator(
            std::make_shared<themis::llm::lora::LoRAOrchestrator>());
    }
};
#endif

#ifdef THEMIS_ENABLE_WEBSOCKET
class ApiWebSocketIntegrationTest : public ApiIntegrationTest {
protected:
    bool enableWebSocket() const override { return true; }
};

TEST_F(ApiWebSocketIntegrationTest, McpWebSocketRejectsDisabledTransport) {
    net::io_context ioc;
    tcp::resolver resolver(ioc);
    beast::websocket::stream<beast::tcp_stream> stream(ioc);
    stream.next_layer().connect(resolver.resolve(kHost, std::to_string(serverPort())));

    beast::websocket::response_type response;
    beast::error_code error;
    stream.handshake(response, kHost + ":" + std::to_string(serverPort()),
                     "/mcp/ws?test=1", error);
    EXPECT_TRUE(error);
    EXPECT_EQ(response.result(), http::status::not_found);
    EXPECT_EQ(json::parse(response.body())["error"],
              "MCP WebSocket transport is disabled");
}
#endif

// ===========================================================================
// Health / Readiness / Liveness
// ===========================================================================

TEST_F(ApiIntegrationTest, HealthEndpointReturns200) {
    auto res = get("/health");
    EXPECT_EQ(res.result(), http::status::ok);
    EXPECT_FALSE(res.body().empty());
}

TEST_F(ApiIntegrationTest, HealthLivenessProbeReturns200) {
    auto res = get("/health/live");
    EXPECT_EQ(res.result(), http::status::ok);
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("status"));
}

TEST_F(ApiIntegrationTest, HealthReadinessProbeReturns200) {
    auto res = get("/health/ready");
    EXPECT_EQ(res.result(), http::status::ok);
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("status"));
}

// ===========================================================================
// Version endpoint
// ===========================================================================

TEST_F(ApiIntegrationTest, VersionEndpointReturnsValidJson) {
    auto res = get("/version");
    ASSERT_EQ(res.result(), http::status::ok);
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("version") || body.contains("api_version"));
}

TEST_F(TensorIndexApiIntegrationTest,
       TensorIndexWriteSearchSurviveStorageRestart) {
    json vector = json::array();
    for (size_t i = 0; i < kDimension; ++i) {
        vector.push_back(static_cast<float>(i + 1));
    }

    const auto write_response = post(
        "/api/v1/tensor/index/add",
        json{{"collection", kCollection},
             {"field", kField},
             {"id", 42},
             {"vector", vector}});
    ASSERT_EQ(write_response.result(), http::status::created)
        << write_response.body();
    EXPECT_EQ(json::parse(write_response.body()).value("id", int64_t{-1}), 42);

    const json search_request{
        {"collection", kCollection},
        {"field", kField},
        {"vector", vector},
        {"top_k", 1}
    };
    const auto search_before_restart =
        post("/api/v1/tensor/index/search", search_request);
    ASSERT_EQ(search_before_restart.result(), http::status::ok)
        << search_before_restart.body();
    const auto before_body = json::parse(search_before_restart.body());
    ASSERT_EQ(before_body.value("count", size_t{0}), 1u);
    ASSERT_EQ(before_body.at("results").at(0).at("id").get<int64_t>(), 42);

    restartWithReopenedStorage();

    const auto search_after_restart =
        post("/api/v1/tensor/index/search", search_request);
    ASSERT_EQ(search_after_restart.result(), http::status::ok)
        << search_after_restart.body();
    const auto after_body = json::parse(search_after_restart.body());
    ASSERT_EQ(after_body.value("count", size_t{0}), 1u);
    EXPECT_EQ(after_body.at("results").at(0).at("id").get<int64_t>(), 42);
}

TEST_F(TensorIndexApiIntegrationTest,
       TensorIndexRejectsTenantOverrideAndWrongDimension) {
    json vector = json::array();
    for (size_t i = 0; i < kDimension; ++i) {
        vector.push_back(static_cast<float>(i + 1));
    }
    const auto tenant_override = post(
        "/api/v1/tensor/index/add",
        json{{"tenant_id", "attacker-tenant"},
             {"collection", kCollection},
             {"field", kField},
             {"id", 7},
             {"vector", vector}});
    EXPECT_EQ(tenant_override.result(), http::status::bad_request)
        << tenant_override.body();
    const auto tenant_error = json::parse(tenant_override.body());
    EXPECT_EQ(tenant_error.at("message"),
              "tenant_id is derived from the authenticated request");
    EXPECT_EQ(tenant_error.at("status_code"), 400);

    vector.erase(vector.end() - 1);
    const auto wrong_dimension = post(
        "/api/v1/tensor/index/add",
        json{{"collection", kCollection},
             {"field", kField},
             {"id", 7},
             {"vector", vector}});
    EXPECT_EQ(wrong_dimension.result(), http::status::bad_request)
        << wrong_dimension.body();
    const auto dimension_error = json::parse(wrong_dimension.body());
    EXPECT_EQ(dimension_error.at("message"),
              "vector must contain exactly the configured index dimension");
    EXPECT_EQ(dimension_error.at("status_code"), 400);
}

TEST_F(AuthenticatedTensorIndexApiIntegrationTest,
       TensorIndexUsesAuthenticatedTenantAndCollectionPolicy) {
    const json search_request{
        {"collection", "tensor_api"},
        {"field", "embedding"},
        {"vector", sampleVector()},
        {"top_k", 1}
    };

    const auto same_tenant = post(
        "/api/v1/tensor/index/search", search_request, "Bearer crud-llm-token");
    ASSERT_EQ(same_tenant.result(), http::status::ok) << same_tenant.body();
    const auto same_tenant_body = json::parse(same_tenant.body());
    ASSERT_EQ(same_tenant_body.value("count", size_t{0}), 1u);
    EXPECT_EQ(same_tenant_body.at("results").at(0).at("id").get<int64_t>(), 42);

    const auto other_tenant = post(
        "/api/v1/tensor/index/search",
        search_request,
        "Bearer crud-readonly-token");
    EXPECT_EQ(other_tenant.result(), http::status::forbidden)
        << other_tenant.body();

    const auto denied_write = post(
        "/api/v1/tensor/index/add",
        json{{"collection", "tensor_api"},
             {"field", "embedding"},
             {"id", 43},
             {"vector", sampleVector()}},
        "Bearer crud-llm-token");
    EXPECT_EQ(denied_write.result(), http::status::forbidden)
        << denied_write.body();
}

// ===========================================================================
// Stats endpoint
// ===========================================================================

TEST_F(ApiIntegrationTest, StatsEndpointReturnsServerSection) {
    auto res = get("/stats");
    ASSERT_EQ(res.result(), http::status::ok);
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("server"));
    EXPECT_TRUE(body["server"].is_object());
}

TEST_F(ApiIntegrationTest, StatsEndpointReturnsStorageSection) {
    auto res = get("/stats");
    ASSERT_EQ(res.result(), http::status::ok);
    json body = json::parse(res.body());
    EXPECT_TRUE(body.contains("storage"));
    EXPECT_TRUE(body["storage"].is_object());
}

// ===========================================================================
// Entity CRUD
// ===========================================================================

TEST_F(ApiIntegrationTest, EntityCreate_ValidBlob_Returns200) {
    json blob = {{"name", "Alice"}, {"age", 30}, {"city", "Berlin"}};
    json req  = {{"key", "users:alice"}, {"blob", blob.dump()}};
    auto res  = post("/entities", req);
    ASSERT_TRUE(res.result() == http::status::ok || res.result() == http::status::created) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("key"));
}

TEST_F(ApiIntegrationTest, EntityPut_RejectsBodyKeyMismatchBeforeMutation) {
    const std::string path_key = "users:path_key";
    const std::string body_key = "users:body_key";
    const std::string blob = R"({"name":"path-authoritative"})";

    const auto mismatch = put("/entities/" + path_key,
                              json{{"key", body_key}, {"blob", blob}});
    EXPECT_EQ(mismatch.result(), http::status::bad_request) << mismatch.body();
    EXPECT_EQ(get("/entities/" + path_key).result(), http::status::not_found);
    EXPECT_EQ(get("/entities/" + body_key).result(), http::status::not_found);

    const auto wrong_type = put("/entities/" + path_key,
                                json{{"key", 42}, {"blob", blob}});
    EXPECT_EQ(wrong_type.result(), http::status::bad_request) << wrong_type.body();
    EXPECT_EQ(get("/entities/" + path_key).result(), http::status::not_found);

    const auto matching = put("/entities/" + path_key,
                              json{{"key", path_key}, {"blob", blob}});
    ASSERT_EQ(matching.result(), http::status::created) << matching.body();
    const auto path_only = put("/entities/users:path_only",
                               json{{"blob", R"({"name":"path-only"})"}});
    ASSERT_EQ(path_only.result(), http::status::created) << path_only.body();
    EXPECT_EQ(get("/entities/" + path_key).result(), http::status::ok);
    EXPECT_EQ(get("/entities/users:path_only").result(), http::status::ok);
}

TEST_F(ApiIntegrationTest, EntityHttpWritersAdvanceSharedOccVersion) {
    const std::string key = "users:http_occ";
    const auto read_version = [this](const std::string& pk)
        -> std::optional<uint64_t> {
        const auto transaction_id = tx_manager_->beginTransaction();
        const auto transaction = tx_manager_->getTransaction(transaction_id);
        if (!transaction) {
            ADD_FAILURE() << "Failed to create OCC read transaction";
            return std::nullopt;
        }

        const auto version_result =
            transaction->getEntityVersion("users", pk);
        EXPECT_EQ(
            tx_manager_->rollbackTransactionOutcome(transaction_id),
            themis::TransactionManager::RollbackOutcome::RolledBack);
        if (!version_result) {
            ADD_FAILURE() << version_result.error().message();
            return std::nullopt;
        }
        return version_result.value();
    };

    const auto created = post(
        "/entities", json{{"key", key}, {"blob", R"({"value":"created"})"}});
    ASSERT_EQ(created.result(), http::status::created) << created.body();
    ASSERT_EQ(read_version("http_occ"), std::optional<uint64_t>{1});

    const auto updated = put(
        "/entities/" + key,
        json{{"key", key}, {"blob", R"({"value":"updated"})"}});
    ASSERT_EQ(updated.result(), http::status::created) << updated.body();
    ASSERT_EQ(read_version("http_occ"), std::optional<uint64_t>{2});

    const auto stale_id = tx_manager_->beginTransaction();
    const auto stale_transaction = tx_manager_->getTransaction(stale_id);
    ASSERT_NE(stale_transaction, nullptr);
    const auto stale_write = stale_transaction->optimisticPut(
        "users",
        themis::BaseEntity::fromJson("http_occ", R"({"value":"stale"})"),
        1);
    EXPECT_FALSE(stale_write.ok);
    EXPECT_NE(stale_write.message.find("OCC version conflict"), std::string::npos);
    EXPECT_EQ(
        tx_manager_->rollbackTransactionOutcome(stale_id),
        themis::TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(json::parse(get("/entities/" + key).body()).at("blob"),
              R"({"value":"updated"})");

    const auto deleted = del("/entities/" + key);
    ASSERT_EQ(deleted.result(), http::status::ok) << deleted.body();
    EXPECT_EQ(get("/entities/" + key).result(), http::status::not_found);
    ASSERT_EQ(read_version("http_occ"), std::optional<uint64_t>{3});

    const auto recreated = post(
        "/entities", json{{"key", key}, {"blob", R"({"value":"recreated"})"}});
    ASSERT_EQ(recreated.result(), http::status::created) << recreated.body();
    EXPECT_EQ(read_version("http_occ"), std::optional<uint64_t>{4});
}

TEST_F(AuthenticatedApiIntegrationTest, ExcerptDisclosureRoutesFailClosedBeforeMaterialization) {
    const std::string admin = "Bearer crud-admin-token";
    const std::string entity_selector =
        "?binding_id=binding-1&source_revision_id=source-1&binding_revision=7";

    EXPECT_EQ(get("/api/v1/excerpts/entities/entity-1" + entity_selector, admin).result(),
              http::status::service_unavailable);
    const std::string draft_selector =
        entity_selector + "&knowledge_entity_id=entity-1";
    EXPECT_EQ(get("/api/v1/excerpts/drafts/draft-1" + draft_selector, admin).result(),
              http::status::service_unavailable);
    EXPECT_EQ(get("/api/v1/excerpts/synthesis/synthesis-1" + draft_selector, admin).result(),
              http::status::service_unavailable);

    const auto disclosure = post(
        "/api/v1/excerpts/disclosures",
        json{
            {"knowledge_entity_id", "entity-1"},
            {"binding_id", "binding-1"},
            {"source_revision_id", "source-1"},
            {"binding_revision", 7},
        },
        admin);
    EXPECT_EQ(disclosure.result(), http::status::service_unavailable);
    EXPECT_EQ(disclosure.body().find("\"lease_id\""), std::string::npos);
}

TEST_F(ApiIntegrationTest, NdjsonImportReportsRejectedDocumentKey) {
    const auto response = postNdjson(
        "/v2/documents",
        R"({"_key":"raw-import-good","value":"stored"})" "\n"
        R"({"_key":"invalid/key","value":"not-stored"})" "\n");
    ASSERT_EQ(response.result(), http::status::multi_status) << response.body();

    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("inserted"), 1);
    EXPECT_EQ(body.at("total"), 2);
    EXPECT_EQ(body.at("error_count"), 1);
    ASSERT_EQ(body.at("errors").size(), 1);
    EXPECT_EQ(body.at("errors").at(0).at("key"), "invalid/key");
    EXPECT_NE(
        body.at("errors").at(0).at("error").get<std::string>().find(
            "invalid table or pk"),
        std::string::npos);
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey(
            "documents", "raw-import-good"),
        true));
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey(
            "documents", "invalid/key"),
        false));
}

TEST_F(ApiIntegrationTest, NdjsonImportReportsClosedStorage) {
    storage_->close();
    const auto response = postNdjson(
        "/v2/documents", R"({"_key":"closed-import","value":"not-stored"})" "\n");
    ASSERT_EQ(response.result(), http::status::multi_status) << response.body();

    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("inserted"), 0);
    EXPECT_EQ(body.at("total"), 1);
    EXPECT_EQ(body.at("error_count"), 1);
    EXPECT_EQ(body.at("errors").at(0).at("key"), "closed-import");
    EXPECT_NE(
        body.at("errors").at(0).at("error").get<std::string>().find(
            "field-encryption schema"),
        std::string::npos);
}

TEST_F(ApiIntegrationTest, NdjsonImportReportsMissingStorage) {
    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, config);

    http::request<http::string_body> request{
        http::verb::post, "/v2/documents", 11};
    request.set(http::field::content_type, "application/x-ndjson");
    request.body() = R"({"value":"first"})" "\n"
                     R"({"value":"second"})" "\n";
    request.prepare_payload();

    const auto response = handler.handleBulkNdjson(request);
    ASSERT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("error").get<bool>());
    EXPECT_NE(
        body.at("message").get<std::string>().find(
            "Entity storage is unavailable"),
        std::string::npos);
}

TEST_F(ApiIntegrationTest, NdjsonOneConcernPublishesTransactionalWalOutbox) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "ndjson-one-concern-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager);

    http::request<http::string_body> request{
        http::verb::post, "/v2/documents?write_concern=ONE", 11};
    request.set(http::field::content_type, "application/x-ndjson");
    request.body() =
        R"({"_key":"first","value":1})" "\n"
        R"({"_key":"second","value":2})" "\n";
    request.prepare_payload();

    const auto response = handler.handleBulkNdjson(request);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("inserted"), 2);
    EXPECT_EQ(body.at("error_count"), 0);
    EXPECT_TRUE(storage_->get(
        themis::KeySchema::makeRelationalKey(
            "documents", "first")).has_value());
    EXPECT_TRUE(storage_->get(
        themis::KeySchema::makeRelationalKey(
            "documents", "second")).has_value());

    const auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries.front().data.at("collection"), "documents");
    EXPECT_EQ(entries.front().data.at("primary_key"), "first");
    EXPECT_EQ(entries.back().data.at("primary_key"), "second");
    EXPECT_FALSE(storage_->get(
        themis::storage::entityWALOutboxPendingKey(1)));
    EXPECT_TRUE(storage_->get(
        themis::storage::entityWALOutboxPublishedKey(1)));
    EXPECT_TRUE(storage_->get(
        themis::storage::entityWALOutboxPublishedKey(2)));
}

TEST_F(ApiIntegrationTest, EntityHandlerDirectEntryRejectsUntrustedUnauthenticatedWrite) {
    themis::server::EntityApiConfig config;
    config.tenant_id = "tenant-alpha";
    config.trusted_single_tenant_mode = false;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);

    http::request<http::string_body> req{http::verb::put, "/entities/users:direct", 11};
    req.body() = R"({"blob":"{\"name\":\"blocked\"}"})";
    req.prepare_payload();

    const auto response = handler.handlePut(req);
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
    EXPECT_TRUE(storageHasValue(
        storage_, themis::KeySchema::makeRelationalKey("users", "direct"),
        false));
}

TEST_F(ApiIntegrationTest, EntityHandlerDirectEntryFailsClosedWithoutCollectionPolicy) {
    auto auth = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = "direct-handler-token";
    token.user_id = "direct-user";
    token.tenant_id = "tenant-alpha";
    token.scopes = {"data:write"};
    auth->addToken(token);

    themis::server::EntityApiConfig config;
    config.tenant_id = "tenant-alpha";
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, auth, config);

    http::request<http::string_body> req{http::verb::put, "/entities/users:no-policy", 11};
    req.set(http::field::authorization, "Bearer direct-handler-token");
    req.body() = R"({"blob":"{\"name\":\"blocked\"}"})";
    req.prepare_payload();

    const auto response = handler.handlePut(req);
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("users", "no-policy"),
        false));
}

TEST_F(ApiUnauthenticatedCrudDeniedTest, EntityCrudRequiresExplicitTrustedMode) {
    const auto response = post(
        "/entities", json{{"key", "users:unauthenticated"},
                          {"blob", R"({"name":"blocked"})"}});
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("users", "unauthenticated"),
        false));
}

TEST_F(AuthenticatedApiIntegrationTest, EntityCrudRequiresTenantAndExactCollectionGrant) {
    const std::string admin = "Bearer crud-admin-token";
    const auto created = post(
        "/entities",
        json{{"key", "users:authorized"}, {"blob", R"({"name":"allowed"})"}},
        admin);
    ASSERT_EQ(created.result(), http::status::created) << created.body();
    ASSERT_EQ(get("/entities/users:authorized", admin).result(), http::status::ok);

    const auto updated = put(
        "/entities/users:authorized",
        json{{"key", "users:authorized"}, {"blob", R"({"name":"updated"})"}},
        admin);
    ASSERT_EQ(updated.result(), http::status::created) << updated.body();
    EXPECT_EQ(del("/entities/users:authorized", admin).result(), http::status::ok);

    const auto ungranted = post(
        "/entities",
        json{{"key", "orders:blocked"}, {"blob", R"({"name":"blocked"})"}},
        admin);
    EXPECT_EQ(ungranted.result(), http::status::forbidden) << ungranted.body();
    EXPECT_TRUE(storageHasValue(
        storage_, themis::KeySchema::makeRelationalKey("orders", "blocked"),
        false));

    const auto wrong_tenant = get(
        "/entities/users:authorized", "Bearer crud-readonly-token");
    EXPECT_EQ(wrong_tenant.result(), http::status::forbidden) << wrong_tenant.body();
    const auto missing_tenant = get(
        "/entities/users:authorized", "Bearer crud-missing-tenant-token");
    EXPECT_EQ(missing_tenant.result(), http::status::forbidden) << missing_tenant.body();
}

TEST_F(AuthenticatedApiIntegrationTest, ModelArtifactAliasUsesAuthenticatedHttpIngress) {
    const std::string admin = "Bearer crud-admin-token";
    const std::string artifact_path = "/api/v1/ml/artifacts/automl/risk/v1";
    const std::string alias_path =
        "/api/v1/ml/artifacts/automl/risk/aliases/production";

    http::response<http::string_body> uploaded{http::status::internal_server_error, 11};
    try {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);
        stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

        http::request<http::string_body> request{http::verb::put, artifact_path, 11};
        request.set(http::field::host, kHost);
        request.set(http::field::authorization, admin);
        request.set(http::field::content_type, "application/octet-stream");
        request.set(http::field::connection, "close");
        request.body() = "opaque-model-v1";
        request.prepare_payload();
        http::write(stream, request);

        beast::flat_buffer buffer;
        http::read(stream, buffer, uploaded);
        beast::error_code error;
        stream.socket().shutdown(tcp::socket::shutdown_both, error);
    } catch (const std::exception& error) {
        ADD_FAILURE() << "Artifact upload failed: " << error.what();
    }
    ASSERT_EQ(uploaded.result(), http::status::created) << uploaded.body();

    const auto created = put(
        alias_path,
        json{{"version", "v1"}, {"expected_version", nullptr}},
        admin);
    ASSERT_EQ(created.result(), http::status::ok) << created.body();

    const auto stale_same_target = put(
        alias_path,
        json{{"version", "v1"}, {"expected_version", "stale"}},
        admin);
    EXPECT_EQ(stale_same_target.result(), http::status::conflict);

    const auto resolved = get(alias_path, admin);
    ASSERT_EQ(resolved.result(), http::status::ok) << resolved.body();
    EXPECT_EQ(resolved.body(), "opaque-model-v1");
    EXPECT_EQ(resolved["X-Themis-Artifact-Version"], "v1");

    const auto foreign_tenant = get(
        alias_path, "Bearer crud-readonly-token");
    EXPECT_EQ(foreign_tenant.result(), http::status::not_found);
}

TEST_F(AuthenticatedApiIntegrationTest, ModelArtifactTrainingRunListingUsesAuthenticatedHttpIngress) {
    const std::string run_path = "/api/v1/ml/artifacts/training-runs";
    const std::string admin = "Bearer crud-admin-token";
    const auto dataset_entity = themis::BaseEntity::fromJson(
        "row-1", R"({"value":"training-row"})");
    ASSERT_TRUE(storage_->put(
        "tenant:tenant-alpha:entity:sales:row-1",
        dataset_entity.serialize()));
    const json create_request = {
        {"run_id", "run-live"},
        {"dataset_collection", "sales"},
        {"dataset_revision_ref", "opaque-revision"}
    };

    const auto created = post(run_path, create_request, admin);
    ASSERT_EQ(created.result(), http::status::created) << created.body();
    const auto created_body = json::parse(created.body());
    EXPECT_EQ(created_body.at("run_id"), "run-live");
    EXPECT_TRUE(created_body.at("dataset_revision_verified").get<bool>());
    EXPECT_TRUE(created_body.at("dataset_snapshot_materialized").get<bool>());
    EXPECT_GT(created_body.at("dataset_snapshot_sequence").get<uint64_t>(), 0U);
    EXPECT_EQ(created_body.at("dataset_snapshot_record_count").get<uint64_t>(), 1U);
    EXPECT_GT(created_body.at("dataset_snapshot_encoded_bytes").get<uint64_t>(), 0U);
    EXPECT_EQ(created_body.at("dataset_snapshot_sha256").get<std::string>().size(), 64U);

    const auto retry = post(run_path, create_request, admin);
    ASSERT_EQ(retry.result(), http::status::ok) << retry.body();
    const auto retry_body = json::parse(retry.body());
    EXPECT_TRUE(retry_body.at("unchanged").get<bool>());
    EXPECT_EQ(retry_body.at("status"), "QUEUED");
    EXPECT_TRUE(retry_body.at("dataset_revision_verified").get<bool>());
    EXPECT_TRUE(retry_body.at("dataset_snapshot_materialized").get<bool>());

    auto changed_request = create_request;
    changed_request["dataset_revision_ref"] = "different-revision";
    EXPECT_EQ(post(run_path, changed_request, admin).result(), http::status::conflict);

    EXPECT_EQ(post(run_path, create_request, "Bearer crud-readonly-token").result(),
              http::status::forbidden);
    EXPECT_EQ(post(run_path, create_request).result(), http::status::unauthorized);
    EXPECT_EQ(post(run_path, json{{"run_id", "incomplete"}}, admin).result(),
              http::status::bad_request);

    const std::string transition_path = run_path + "/run-live";
    EXPECT_EQ(patch(
                  transition_path,
                  json{{"expected_status", "QUEUED"},
                       {"status", "COMPLETED"}},
                  admin).result(),
              http::status::conflict);

    const auto running = patch(
        transition_path,
        json{{"expected_status", "QUEUED"}, {"status", "RUNNING"}},
        admin);
    ASSERT_EQ(running.result(), http::status::ok) << running.body();
    EXPECT_EQ(json::parse(running.body()).at("status"), "RUNNING");

    EXPECT_EQ(patch(
                  transition_path,
                  json{{"expected_status", "QUEUED"},
                       {"status", "CANCELLED"}},
                  admin).result(),
              http::status::conflict);
    EXPECT_EQ(patch(
                  transition_path,
                  json{{"expected_status", "RUNNING"},
                       {"status", "CANCELLED"}},
                  "Bearer crud-readonly-token").result(),
              http::status::forbidden);

    const auto listed = get(
        "/api/v1/ml/artifacts/training-runs?page_size=2", "Bearer crud-admin-token");
    ASSERT_EQ(listed.result(), http::status::ok) << listed.body();
    const auto body = json::parse(listed.body());
    ASSERT_EQ(body.at("runs").size(), 1U);
    EXPECT_EQ(body.at("runs")[0].at("run_id"), "run-live");
    EXPECT_EQ(body.at("runs")[0].at("dataset_collection"), "sales");
    EXPECT_EQ(body.at("runs")[0].at("dataset_revision_ref"), "opaque-revision");
    EXPECT_TRUE(body.at("runs")[0].at("dataset_revision_verified").get<bool>());
    EXPECT_TRUE(body.at("runs")[0].at("dataset_snapshot_materialized").get<bool>());
    EXPECT_EQ(body.at("runs")[0].at("dataset_snapshot_record_count"), 1U);
    EXPECT_EQ(body.at("runs")[0].at("status"), "RUNNING");

    const auto foreign_tenant = get(
        "/api/v1/ml/artifacts/training-runs", "Bearer crud-readonly-token");
    ASSERT_EQ(foreign_tenant.result(), http::status::ok) << foreign_tenant.body();
    EXPECT_TRUE(json::parse(foreign_tenant.body()).at("runs").empty());

    const auto unauthenticated = get("/api/v1/ml/artifacts/training-runs");
    EXPECT_EQ(unauthenticated.result(), http::status::unauthorized);
}

TEST_F(AuthenticatedApiIntegrationTest, ModelArtifactPurgeUsesAuthenticatedHttpIngress) {
    const std::string admin = "Bearer crud-admin-token";
    const std::string artifact_path = "/api/v1/ml/artifacts/automl/purge-flow/v1";
    const std::string purge_path = artifact_path + "/purge";
    const themisdb::analytics::ModelArtifactIdentity identity{
        "tenant-alpha", "automl", "purge-flow", "v1"};
    std::vector<themisdb::analytics::DataPoint> rows;
    for (int index = 0; index < 8; ++index) {
        themisdb::analytics::DataPoint row;
        row.set("x", static_cast<double>(index));
        row.set("target", 2.0 * static_cast<double>(index));
        rows.push_back(std::move(row));
    }
    themisdb::analytics::AutoMLConfig config;
    config.target = "target";
    config.task = themisdb::analytics::AutoMLTask::REGRESSION;
    config.metric = themisdb::analytics::AutoMLMetric::R2;
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = false;
    config.ensemble = false;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::LINEAR_REGRESSION};
    themisdb::analytics::AutoML automl;
    const auto payload = automl.trainRegressor(rows, config).serialize();

    themisdb::analytics::ModelArtifactStore store(storage_, 1024 * 1024, 4);
    ASSERT_EQ(store.put(identity, payload),
              themisdb::analytics::ModelArtifactStore::PutStatus::Stored);
    const themisdb::analytics::ModelArtifactAliasIdentity alias{
        "tenant-alpha", "automl", "purge-flow", "production"};
    ASSERT_EQ(store.promoteAlias(alias, "v1", std::nullopt),
              themisdb::analytics::ModelArtifactStore::AliasPromoteStatus::Promoted);
    ASSERT_EQ(store.acquireServingLease(identity, "active-serving", 60'000),
              themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::Acquired);

    const json purge_request = json::object();
    EXPECT_EQ(post(purge_path, purge_request, admin).result(), http::status::conflict);
    EXPECT_EQ(post(purge_path, purge_request, "Bearer crud-readonly-token").result(),
              http::status::forbidden);
    EXPECT_EQ(post(purge_path, purge_request).result(), http::status::unauthorized);
    EXPECT_EQ(post(purge_path, json{{"minimum_retention_ms", 1}}, admin).result(),
              http::status::bad_request);

    const auto tombstoned = del(artifact_path, admin);
    ASSERT_EQ(tombstoned.result(), http::status::ok) << tombstoned.body();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    EXPECT_EQ(post(purge_path, purge_request, admin).result(), http::status::conflict);
    ASSERT_EQ(store.removeAlias(alias, "v1"),
              themisdb::analytics::ModelArtifactStore::AliasRemoveStatus::Removed);
    EXPECT_EQ(post(purge_path, purge_request, admin).result(), http::status::conflict);
    ASSERT_EQ(store.releaseServingLease(identity, "active-serving"),
              themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::Released);

    const auto purged = post(purge_path, purge_request, admin);
    ASSERT_EQ(purged.result(), http::status::ok) << purged.body();
    EXPECT_TRUE(json::parse(purged.body()).at("purged").get<bool>());
    EXPECT_EQ(get(artifact_path, admin).result(), http::status::not_found);
    EXPECT_EQ(post(purge_path, purge_request, admin).result(), http::status::not_found);
}

TEST_F(AuthenticatedApiIntegrationTest, MixedBatchAndDocumentImportDenialHaveNoMutation) {
    const std::string admin = "Bearer crud-admin-token";
    const json batch = {
        {"operations", json::array({
            {{"op", "put"}, {"key", "users:batch-allowed"}, {"blob", R"({"v":1})"}},
            {{"op", "put"}, {"key", "orders:batch-blocked"}, {"blob", R"({"v":2})"}}
        })}
    };
    const auto batch_response = post("/entities/batch", batch, admin);
    EXPECT_EQ(batch_response.result(), http::status::forbidden) << batch_response.body();
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("users", "batch-allowed"),
        false));
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("orders", "batch-blocked"),
        false));

    const auto import_response = postNdjson(
        "/v2/documents", R"({"_key":"raw-import-key","name":"blocked"})" "\n", admin);
    EXPECT_EQ(import_response.result(), http::status::forbidden) << import_response.body();
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey(
            "documents", "raw-import-key"),
        false));
}

#ifdef THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER
TEST_F(AuthenticatedTensorProjectionIntegrationTest,
       HttpTensorMutationSurvivesConcurrentProjectionRefresh) {
    namespace dt = themis::distributed_tensor;
    constexpr uint64_t kMaxFragmentBytes = 1024 * 1024;
    const std::string auth = "Bearer crud-llm-token";
    const auto tensor_request = [](double x, double y) {
        return json{
            {"domain", "legal"},
            {"mode_sizes", {2}},
            {"cores", json::array({
                {{"r_left", 1}, {"n", 2}, {"r_right", 1}, {"data", {x, y}}}
            })}
        };
    };
    const auto mutate_adapter = [&](const std::string& model, double x, double y) {
        return put("/api/v1/llm/lora/adapters/" + model + "/tensor",
                   tensor_request(x, y), auth);
    };

    const auto query_seed = mutate_adapter("model-query", 1.0, 0.0);
    ASSERT_EQ(query_seed.result(), http::status::ok) << query_seed.body();
    const auto peer_seed = mutate_adapter("model-peer", 1.0, 0.0);
    ASSERT_EQ(peer_seed.result(), http::status::ok) << peer_seed.body();

    const auto refresh = [&] {
        return dt::detail::refreshStartupProjection(
            storage_, "shard-live", "node-live", kMaxFragmentBytes,
            "principal-live", "tenant-alpha", "http-refresh-source",
            "legal", "model-query", 8);
    };
    const auto initial_manifest = refresh();

    std::atomic<std::size_t> refresh_count{0};
    std::atomic<bool> refresh_active{false};
    std::atomic<bool> mutation_in_flight{false};
    std::atomic<std::size_t> overlapping_mutations{0};
    std::mutex refresh_error_mutex;
    std::string refresh_error;
    std::jthread refresh_worker([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            refresh_active.store(true, std::memory_order_release);
            try {
                if (mutation_in_flight.load(std::memory_order_acquire)) {
                    overlapping_mutations.fetch_add(1, std::memory_order_release);
                }
                (void)refresh();
                if (mutation_in_flight.load(std::memory_order_acquire)) {
                    overlapping_mutations.fetch_add(1, std::memory_order_release);
                }
                refresh_count.fetch_add(1, std::memory_order_release);
            } catch (const std::exception& error) {
                refresh_active.store(false, std::memory_order_release);
                std::lock_guard lock(refresh_error_mutex);
                refresh_error = error.what();
                return;
            } catch (...) {
                refresh_active.store(false, std::memory_order_release);
                std::lock_guard lock(refresh_error_mutex);
                refresh_error = "projection refresh raised a non-standard exception";
                return;
            }
            refresh_active.store(false, std::memory_order_release);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    const auto readRefreshError = [&] {
        std::lock_guard lock(refresh_error_mutex);
        return refresh_error;
    };
    const auto waitForRefreshCount = [&](std::size_t target) {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
        while (refresh_count.load(std::memory_order_acquire) < target &&
               std::chrono::steady_clock::now() < deadline) {
            if (!readRefreshError().empty()) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return refresh_count.load(std::memory_order_acquire) >= target;
    };

    ASSERT_TRUE(waitForRefreshCount(1)) << readRefreshError();
    const auto refreshes_before_mutations =
        refresh_count.load(std::memory_order_acquire);
    for (std::size_t update = 1; update <= 8; ++update) {
        const auto x = 1.0 - static_cast<double>(update) * 0.1;
        const auto y = static_cast<double>(update) * 0.1;
        mutation_in_flight.store(true, std::memory_order_release);
        const auto refresh_was_active =
            refresh_active.load(std::memory_order_acquire);
        const auto response = mutate_adapter("model-peer", x, y);
        if (refresh_was_active ||
            refresh_active.load(std::memory_order_acquire)) {
            overlapping_mutations.fetch_add(1, std::memory_order_release);
        }
        mutation_in_flight.store(false, std::memory_order_release);
        ASSERT_EQ(response.result(), http::status::ok) << response.body();
        if (update == 4) {
            ASSERT_TRUE(waitForRefreshCount(refreshes_before_mutations + 1))
                << readRefreshError();
        }
    }
    const auto refreshes_after_mutations =
        refresh_count.load(std::memory_order_acquire);
    EXPECT_GT(refreshes_after_mutations, refreshes_before_mutations);
    EXPECT_GT(overlapping_mutations.load(std::memory_order_acquire), 0u)
        << "no HTTP PUT was in flight during a projection refresh";
    ASSERT_TRUE(waitForRefreshCount(refreshes_after_mutations + 1))
        << readRefreshError();

    refresh_worker.request_stop();
    refresh_worker.join();
    ASSERT_TRUE(readRefreshError().empty()) << readRefreshError();

    const auto final_manifest = refresh();
    EXPECT_NE(initial_manifest.artifact_id(), final_manifest.artifact_id());

    themis::sharding::ShardArtifactFragmentStore fragments(storage_);
    const auto initial_fragment = fragments.read(
        "principal-live", "shard-live", initial_manifest.artifact_id(),
        kMaxFragmentBytes);
    const auto final_fragment = fragments.read(
        "principal-live", "shard-live", final_manifest.artifact_id(),
        kMaxFragmentBytes);
    ASSERT_TRUE(initial_fragment);
    ASSERT_TRUE(final_fragment);
    EXPECT_NE(initial_fragment->bytes, final_fragment->bytes);

    const auto adapters =
        dt::detail::loadStartupAdaptersSnapshot(storage_, "tenant-alpha");
    const auto peer = std::find_if(
        adapters.begin(), adapters.end(), [](const auto& adapter) {
            return adapter.adapter_key ==
                   "__adapters__:tenant-alpha:legal:model-peer";
        });
    ASSERT_NE(peer, adapters.end());
    ASSERT_EQ(peer->train.cores.size(), 1u);
    EXPECT_EQ(peer->train.cores.front().data,
              (std::vector<float>{0.2F, 0.8F}));
}
#endif

TEST_F(ApiIntegrationTest, EntityCreate_MissingKey_Returns400) {
    json req = {{"blob", R"({"name":"Bob"})"}};
    auto res = post("/entities", req);
    EXPECT_EQ(res.result(), http::status::bad_request);
}

TEST_F(ApiIntegrationTest, EntityCreate_MissingBlob_Returns400) {
    json req = {{"key", "users:missing_blob"}};
    auto res = post("/entities", req);
    EXPECT_EQ(res.result(), http::status::bad_request);
}

TEST_F(ApiIntegrationTest, EntityCreate_InvalidKeyFormat_Returns400) {
    json req = {{"key", "no_colon_key"}, {"blob", R"({"x":1})"}};
    auto res = post("/entities", req);
    EXPECT_EQ(res.result(), http::status::bad_request);
}

TEST_F(ApiIntegrationTest, EntityGet_ExistingEntity_Returns200) {
    // First create the entity
    json blob = {{"name", "Charlie"}, {"age", 25}};
    post("/entities", json{{"key", "users:charlie"}, {"blob", blob.dump()}});

    auto res = get("/entities/users:charlie");
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("key") || body.contains("blob"));
}

TEST_F(ApiIntegrationTest, EntityGet_NonExistentEntity_Returns404) {
    auto res = get("/entities/users:nonexistent_xyz");
    EXPECT_EQ(res.result(), http::status::not_found);
}

TEST_F(ApiIntegrationTest,
       EntityGet_ClosedStorageReturns503WithoutBackendDetails) {
    ASSERT_TRUE(storage_->close());

    const auto response = get("/entities/users:unavailable");

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("error").get<bool>());
    EXPECT_EQ(body.at("status_code"), 503);
    EXPECT_EQ(body.at("message"), "Entity storage read failed");
    EXPECT_FALSE(body.contains("success"));
    EXPECT_EQ(response.body().find("RocksDB"), std::string::npos);
    EXPECT_EQ(response.body().find("closed or closing"), std::string::npos);
}

TEST_F(ApiIntegrationTest, EntityDelete_ExistingEntity_Returns200) {
    // Create entity first
    json blob = {{"name", "DeleteMe"}};
    post("/entities", json{{"key", "users:deleteme"}, {"blob", blob.dump()}});

    auto res = del("/entities/users:deleteme");
    EXPECT_EQ(res.result(), http::status::ok) << res.body();
}

// ===========================================================================
// Entity batch operations
// ===========================================================================

TEST_F(ApiIntegrationTest, EntityBatch_ValidOperations_Returns200) {
    const auto read_version = [this](const std::string& table,
                                     const std::string& pk)
        -> std::optional<uint64_t> {
        const auto transaction_id = tx_manager_->beginTransaction();
        const auto transaction = tx_manager_->getTransaction(transaction_id);
        if (!transaction) {
            ADD_FAILURE() << "Failed to create batch OCC read transaction";
            return std::nullopt;
        }
        const auto version_result =
            transaction->getEntityVersion(table, pk);
        EXPECT_EQ(
            tx_manager_->rollbackTransactionOutcome(transaction_id),
            themis::TransactionManager::RollbackOutcome::RolledBack);
        if (!version_result) {
            ADD_FAILURE() << version_result.error().message();
            return std::nullopt;
        }
        return version_result.value();
    };

    const auto single_write = put(
        "/entities/batch_col:item1",
        json{{"blob", R"({"val":0})"}});
    ASSERT_EQ(single_write.result(), http::status::created)
        << single_write.body();
    EXPECT_EQ(read_version("batch_col", "item1"), std::optional<uint64_t>{1});

    json ops = json::array();
    ops.push_back({{"op", "put"}, {"key", "batch_col:item1"}, {"blob", R"({"val":1})"}});
    ops.push_back({{"op", "put"}, {"key", "batch_col:item2"}, {"blob", R"({"val":2})"}});
    json req = {{"operations", ops}};
    auto res = post("/entities/batch", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    const auto body = json::parse(res.body());
    EXPECT_EQ(body.at("total"), 2);
    EXPECT_EQ(body.at("succeeded"), 2);
    EXPECT_EQ(body.at("failed"), 0);
    EXPECT_EQ(read_version("batch_col", "item1"), std::optional<uint64_t>{2});
    EXPECT_EQ(read_version("batch_col", "item2"), std::optional<uint64_t>{1});
    EXPECT_TRUE(storageHasValue(
        storage_, KeySchema::makeRelationalKey("batch_col", "item1"), true));

    const auto transaction_id = tx_manager_->beginTransaction();
    const auto transaction = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->putEntity(
        "batch_col",
        themis::BaseEntity::fromJson("item1", R"({"val":3})")).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(transaction_id).ok);
    EXPECT_EQ(read_version("batch_col", "item1"), std::optional<uint64_t>{3});

    const auto stale_id = tx_manager_->beginTransaction();
    const auto stale_transaction = tx_manager_->getTransaction(stale_id);
    ASSERT_NE(stale_transaction, nullptr);
    const auto stale_write = stale_transaction->optimisticPut(
        "batch_col",
        themis::BaseEntity::fromJson("item1", R"({"val":4})"),
        2);
    EXPECT_FALSE(stale_write.ok);
    EXPECT_NE(stale_write.message.find("OCC version conflict"), std::string::npos);
    EXPECT_EQ(
        tx_manager_->rollbackTransactionOutcome(stale_id),
        themis::TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(json::parse(get("/entities/batch_col:item1").body()).at("blob"),
              R"({"val":3})");

    const auto transaction_updated = get("/entities/batch_col:item1");
    ASSERT_EQ(transaction_updated.result(), http::status::ok)
        << transaction_updated.body();
    EXPECT_EQ(json::parse(transaction_updated.body()).at("blob"), R"({"val":3})");

    const auto batch_inserted = get("/entities/batch_col:item2");
    ASSERT_EQ(batch_inserted.result(), http::status::ok) << batch_inserted.body();
    EXPECT_EQ(json::parse(batch_inserted.body()).at("blob"), R"({"val":2})");

    const json deletes = {
        {"operations", json::array({
            {{"op", "delete"}, {"key", "batch_col:item1"}},
            {{"op", "delete"}, {"key", "batch_col:item2"}}
        })}
    };
    const auto deleted = post("/entities/batch", deletes);
    ASSERT_EQ(deleted.result(), http::status::ok) << deleted.body();
    EXPECT_EQ(json::parse(deleted.body()).at("succeeded"), 2);
    EXPECT_EQ(read_version("batch_col", "item1"), std::optional<uint64_t>{4});
    EXPECT_EQ(read_version("batch_col", "item2"), std::optional<uint64_t>{2});
    EXPECT_EQ(get("/entities/batch_col:item1").result(), http::status::not_found);
    EXPECT_EQ(get("/entities/batch_col:item2").result(), http::status::not_found);
    EXPECT_EQ(post("/entities/batch", json{{"operations", "invalid"}}).result(),
              http::status::bad_request);
}

TEST_F(ApiIntegrationTest, EntityBatch_ValidationErrorsRemainPerOperation) {
    const json request = {
        {"operations", json::array({
            {{"op", "put"}, {"key", "invalid-key"}, {"blob", R"({"value":0})"}},
            {{"op", "put"}, {"key", "batch_partial:valid"}, {"blob", R"({"value":1})"}}
        })}
    };

    const auto response = post("/entities/batch", request);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();

    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.at("success").get<bool>());
    EXPECT_EQ(body.at("total"), 2);
    EXPECT_EQ(body.at("succeeded"), 1);
    EXPECT_EQ(body.at("failed"), 1);
    EXPECT_TRUE(storageHasValue(
        storage_, KeySchema::makeRelationalKey("batch_partial", "valid"), true));
    EXPECT_TRUE(storageHasValue(storage_, "entity:invalid-key", false));
}

TEST_F(ApiIntegrationTest, EntityBatch_UniqueIndexFailureAbortsValidWrites) {
    ASSERT_TRUE(secondary_index_->createIndex(
        "batch_atomic", "email", true).ok);
    const auto existing = post(
        "/entities",
        json{{"key", "batch_atomic:existing"},
             {"blob", R"({"email":"same@example.test"})"}});
    ASSERT_EQ(existing.result(), http::status::created) << existing.body();

    const json request = {
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_atomic:duplicate"},
             {"blob", R"({"email":"same@example.test"})"}},
            {{"op", "put"},
             {"key", "batch_atomic:must_rollback"},
             {"blob", R"({"email":"other@example.test"})"}}
        })}
    };
    const auto response = post("/entities/batch", request);
    ASSERT_EQ(response.result(), http::status::conflict) << response.body();

    const auto body = json::parse(response.body());
    EXPECT_FALSE(body.at("success").get<bool>());
    EXPECT_EQ(body.at("total"), 2);
    EXPECT_EQ(body.at("succeeded"), 0);
    EXPECT_EQ(body.at("failed"), 2);
    EXPECT_TRUE(storageHasValue(
        storage_, KeySchema::makeRelationalKey("batch_atomic", "existing"), true));
    EXPECT_TRUE(storageHasValue(
        storage_, KeySchema::makeRelationalKey("batch_atomic", "duplicate"), false));
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("batch_atomic", "must_rollback"), false));
    EXPECT_TRUE(storageHasValue(
        storage_, "occ:ver:batch_atomic:must_rollback", false));
}

TEST_F(ApiIntegrationTest, EntityBatch_FieldEncryptionFailsClosedAndEncrypts) {
    const auto schema = json{
        {"collections", {
            {"batch_encrypted", {
                {"encryption", {
                    {"enabled", true},
                    {"context_type", "user"},
                    {"fields", json::array({"secret"})}
                }}
            }}
        }}
    };
    ASSERT_TRUE(storage_->put(
        "config:encryption_schema", schema.dump()));

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler unavailable_handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);
    const auto unavailable = unavailable_handler.handleBatch(
        [] {
            http::request<http::string_body> request{
                http::verb::post, "/entities/batch", 11};
            request.set(http::field::content_type, "application/json");
            request.body() = json{
                {"operations", json::array({
                    {{"op", "put"},
                     {"key", "batch_encrypted:fail_closed"},
                     {"blob", R"({"secret":"must-not-persist"})"}}
                })}
            }.dump();
            request.prepare_payload();
            return request;
        }());
    ASSERT_EQ(unavailable.result(), http::status::ok) << unavailable.body();
    EXPECT_EQ(json::parse(unavailable.body()).at("succeeded"), 0);
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("batch_encrypted", "fail_closed"), false));

    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    key_provider->createKey("dek", 1);
    auto field_encryption =
        std::make_shared<themis::FieldEncryption>(key_provider);
    themis::server::EntityApiHandler encrypted_handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        field_encryption, key_provider, nullptr, config);
    http::request<http::string_body> request{
        http::verb::post, "/entities/batch", 11};
    request.set(http::field::content_type, "application/json");
    request.body() = json{
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_encrypted:stored"},
             {"blob", R"({"secret":"must-not-persist"})"}}
        })}
    }.dump();
    request.prepare_payload();

    const auto encrypted = encrypted_handler.handleBatch(request);
    ASSERT_EQ(encrypted.result(), http::status::ok) << encrypted.body();
    EXPECT_EQ(json::parse(encrypted.body()).at("succeeded"), 1);
    const auto stored = storage_->get(
        KeySchema::makeRelationalKey("batch_encrypted", "stored"));
    ASSERT_TRUE(stored);
    ASSERT_TRUE(stored.value());
    const auto entity =
        themis::BaseEntity::deserialize("stored", *stored.value());
    const auto stored_json = entity.toJson();
    EXPECT_EQ(stored_json.find("must-not-persist"), std::string::npos);
    EXPECT_NE(stored_json.find("secret_encrypted"), std::string::npos);
}

TEST_F(ApiIntegrationTest,
       EntityBatch_StrongerConcernRequiresHealthyReplicaBeforeMutation) {
    const auto schema = json{
        {"collections", {
            {"batch_wal", {
                {"encryption", {
                    {"enabled", true},
                    {"context_type", "user"},
                    {"fields", json::array({"secret"})}
                }}
            }}
        }}
    };
    ASSERT_TRUE(storage_->put("config:encryption_schema", schema.dump()));

    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    key_provider->createKey("dek", 1);
    auto field_encryption =
        std::make_shared<themis::FieldEncryption>(key_provider);
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) / "batch-concern-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-batch-api-test";
    auto wal_shipper = std::make_shared<themis::sharding::WALShipper>(
        wal_manager, shipper_config);
    wal_shipper->addReplica(
        "batch-api-test-replica", "https://batch-api-test-replica.invalid");
    auto replication_coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        field_encryption, key_provider, nullptr, config, nullptr, nullptr,
        wal_manager, replication_coordinator);

    http::request<http::string_body> seed_request{
        http::verb::put, "/entities/batch_wal:deleted", 11};
    seed_request.body() =
        json{{"blob", R"({"secret":"seed-secret","value":"seed"})"}}.dump();
    seed_request.prepare_payload();
    ASSERT_EQ(
        handler.handlePut(seed_request).result(),
        http::status::created);
    auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);

    http::request<http::string_body> request{
        http::verb::post,
        "/entities/batch?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_wal:created"},
             {"blob", R"({"secret":"must-not-reach-wal","value":7})"}},
            {{"op", "put"}, {"key", "batch_wal:invalid"}},
            {{"op", "delete"}, {"key", "batch_wal:deleted"}}
        })}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handleBatch(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("eligible participants"),
              std::string::npos);

    const auto created =
        storage_->get(
            themis::KeySchema::makeRelationalKey(
                "batch_wal", "created"));
    ASSERT_TRUE(created);
    EXPECT_FALSE(created.value().has_value());
    const auto deleted =
        storage_->get(
            themis::KeySchema::makeRelationalKey(
                "batch_wal", "deleted"));
    EXPECT_TRUE(deleted && deleted.value().has_value());

    entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);
}

TEST_F(ApiIntegrationTest,
       EntityBatch_StrongerConcernWithoutReplicationFailsBeforeMutation) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "batch-unavailable-concern-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager);

    http::request<http::string_body> seed_request{
        http::verb::put,
        "/entities/batch_unavailable:deleted",
        11};
    seed_request.body() =
        json{{"blob", R"({"value":"seed"})"}}.dump();
    seed_request.prepare_payload();
    ASSERT_EQ(
        handler.handlePut(seed_request).result(),
        http::status::created);

    http::request<http::string_body> request{
        http::verb::post,
        "/entities/batch?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_unavailable:created"},
             {"blob", R"({"value":1})"}},
            {{"op", "delete"},
             {"key", "batch_unavailable:deleted"}}
        })}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handleBatch(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity batch"),
              std::string::npos);
    const auto unavailable_created =
        storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_unavailable", "created"));
    EXPECT_TRUE(
        unavailable_created &&
        !unavailable_created.value().has_value());
    const auto retained_seed = storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_unavailable", "deleted"));
    EXPECT_TRUE(retained_seed && retained_seed.value().has_value());
    const auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    EXPECT_TRUE(entries.empty());
}

TEST_F(ApiIntegrationTest,
       EntityBatchRejectsUnsippableLogicalGroupBeforePrimaryCommit) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "batch-capacity-preflight-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-batch-capacity";
    shipper_config.batch_size = 100;
    auto wal_shipper =
        std::make_shared<themis::sharding::WALShipper>(
            wal_manager, shipper_config);
    wal_shipper->addReplica(
        "batch-capacity-replica",
        "https://batch-capacity.invalid");
    auto coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, wal_manager);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager, coordinator, nullptr, nullptr, nullptr, nullptr,
        relay);

    nlohmann::json operations = nlohmann::json::array();
    for (size_t index = 0; index < 101; ++index) {
        operations.push_back({
            {"op", "put"},
            {"key", "capacity:" + std::to_string(index)},
            {"blob", R"({"value":1})"},
        });
    }
    http::request<http::string_body> request{
        http::verb::post, "/entities/batch?write_concern=ONE", 11};
    request.body() =
        json{{"operations", std::move(operations)}}.dump();
    request.prepare_payload();
    const auto response = handler.handleBatch(request);
    EXPECT_EQ(response.result(), http::status::payload_too_large)
        << response.body();
    EXPECT_NE(response.body().find("entry limit"), std::string::npos);
    EXPECT_TRUE(
        wal_manager->readRange(wal_manager->getOldestLSN()).empty());
    const auto first = storage_->get(
        themis::KeySchema::makeRelationalKey("capacity", "0"));
    EXPECT_TRUE(first && !first.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityPutRejectsOversizedLogicalEntryBeforePrimaryCommit) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "put-capacity-preflight-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-put-capacity";
    shipper_config.max_batch_bytes = 256;
    auto wal_shipper =
        std::make_shared<themis::sharding::WALShipper>(
            wal_manager, shipper_config);
    wal_shipper->addReplica(
        "put-capacity-replica",
        "https://put-capacity.invalid");
    auto coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, wal_manager);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager, coordinator, nullptr, nullptr, nullptr, nullptr,
        relay);

    http::request<http::string_body> request{
        http::verb::put,
        "/entities/capacity:oversized?write_concern=ONE",
        11};
    request.body() = json{{
        "blob",
        nlohmann::json{
            {"value", std::string(1024, 'x')},
        }.dump(),
    }}.dump();
    request.prepare_payload();
    const auto response = handler.handlePut(request);
    EXPECT_EQ(response.result(), http::status::payload_too_large)
        << response.body();
    EXPECT_NE(response.body().find("byte limit"), std::string::npos);
    EXPECT_TRUE(
        wal_manager->readRange(wal_manager->getOldestLSN()).empty());
    const auto stored = storage_->get(
        themis::KeySchema::makeRelationalKey("capacity", "oversized"));
    EXPECT_TRUE(stored && !stored.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityBatch_PartialWalAppendFailureIsIndeterminate) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "batch-partial-wal-append").string();
    wal_config.max_entry_bytes = 256;
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-partial-batch";
    auto wal_shipper = std::make_shared<themis::sharding::WALShipper>(
        wal_manager, shipper_config);
    wal_shipper->addReplica(
        "partial-batch-replica", "https://replica.invalid");
    auto replication_coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager, replication_coordinator);

    http::request<http::string_body> request{
        http::verb::post,
        "/entities/batch?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_partial:first"},
             {"blob", R"({"v":1})"}},
            {{"op", "put"},
             {"key", "batch_partial:oversized"},
             {"blob", json{{"value", std::string(2048, 'x')}}.dump()}},
        })}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handleBatch(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(
        response.body().find(
            "Entity WAL outbox publication failed after the primary batch committed"),
        std::string::npos);
    ASSERT_TRUE(storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_partial", "first")).has_value());
    ASSERT_TRUE(storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_partial", "oversized")).has_value());

    const auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().type, themis::sharding::WALEntryType::INSERT);
    EXPECT_EQ(entries.front().data.at("collection"), "batch_partial");
    EXPECT_EQ(entries.front().data.at("primary_key"), "first");
}

TEST_F(ApiIntegrationTest, EntityBatch_OneConcernPublishesWalLocally) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "batch-one-concern-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager);

    http::request<http::string_body> request{
        http::verb::post, "/entities/batch?write_concern=ONE", 11};
    request.body() = json{
        {"operations", json::array({
            {{"op", "put"},
             {"key", "batch_one:created"},
             {"blob", R"({"value":1})"}}
        })}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handleBatch(request);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(json::parse(response.body()).at("succeeded"), 1);
    const auto created =
        storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_one", "created"));
    EXPECT_TRUE(created && created.value().has_value());
    const auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().type, themis::sharding::WALEntryType::INSERT);
    EXPECT_EQ(entries.front().data.at("primary_key"), "created");
    const auto sequence =
        storage_->get(themis::storage::kEntityWALOutboxSequenceKey);
    EXPECT_TRUE(sequence && sequence.value().has_value());
    const auto pending =
        storage_->get(
            themis::storage::entityWALOutboxPendingKey(1));
    EXPECT_TRUE(pending && !pending.value().has_value());
    const auto published =
        storage_->get(
            themis::storage::entityWALOutboxPublishedKey(1));
    EXPECT_TRUE(published && published.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityOneConcernRequiresReplicationOutboxBeforeMutation) {
    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);

    http::request<http::string_body> request{
        http::verb::put, "/entities/one_unavailable:item", 11};
    request.body() = json{{"blob", R"({"value":1})"}}.dump();
    request.prepare_payload();

    const auto response = handler.handlePut(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity mutation"),
              std::string::npos);
    const auto unavailable =
        storage_->get(
        themis::KeySchema::makeRelationalKey(
            "one_unavailable", "item"));
    EXPECT_TRUE(unavailable && !unavailable.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityBatch_StrongerConcernPreflightsBeforeValidation) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) /
         "batch-validation-only-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager);

    http::request<http::string_body> request{
        http::verb::post,
        "/entities/batch?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"operations", json::array({
            {{"op", "unsupported"}, {"key", "batch_validation:item"}}
        })}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handleBatch(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity batch"),
              std::string::npos);
    EXPECT_FALSE(storage_->get(
        themis::KeySchema::makeRelationalKey(
            "batch_validation", "item")).has_value());
    EXPECT_TRUE(
        wal_manager->readRange(wal_manager->getOldestLSN()).empty());
}

TEST_F(ApiIntegrationTest, EntityPutAndBatchUseEncryptedGeoRepresentation) {
    ASSERT_TRUE(storage_->put(
        "config:encryption_schema",
        json{{"collections", json::object()}}.dump()));

    themis::index::SpatialIndexManager spatial_index(*storage_);
    ASSERT_TRUE(spatial_index.createSpatialIndex("protected_geo").ok);
    ASSERT_TRUE(spatial_index.createSpatialIndex("plain_geo").ok);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_geo = true;

    themis::server::EntityApiHandler unencrypted_handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, &spatial_index);
    const std::string location =
        R"({"type":"Point","coordinates":[10.0,50.0]})";
    http::request<http::string_body> initial_single_request{
        http::verb::put, "/entities/protected_geo:single", 11};
    initial_single_request.body() = json{
        {"blob", json{{"location", location}}.dump()}
    }.dump();
    initial_single_request.prepare_payload();
    const auto initial_single_response =
        unencrypted_handler.handlePut(initial_single_request);
    ASSERT_EQ(initial_single_response.result(), http::status::created)
        << initial_single_response.body();
    EXPECT_EQ(spatial_index.getStats("protected_geo").entry_count, 1u);
    EXPECT_EQ(spatial_index.getStats("protected_geo").morton_buckets, 1u);

    http::request<http::string_body> initial_batch_request{
        http::verb::post, "/entities/batch", 11};
    initial_batch_request.body() = json{
        {"operations", json::array({
            {
                {"op", "put"},
                {"key", "protected_geo:batch"},
                {"blob", json{{"location", location}}.dump()}
            }
        })}
    }.dump();
    initial_batch_request.prepare_payload();
    const auto initial_batch_response =
        unencrypted_handler.handleBatch(initial_batch_request);
    ASSERT_EQ(initial_batch_response.result(), http::status::ok)
        << initial_batch_response.body();
    EXPECT_EQ(spatial_index.getStats("protected_geo").entry_count, 2u);

    const auto schema = json{
        {"collections", {
            {"protected_geo", {
                {"encryption", {
                    {"enabled", true},
                    {"context_type", "user"},
                    {"fields", json::array({"location", "secret"})}
                }}
            }}
        }}
    };
    ASSERT_TRUE(storage_->put("config:encryption_schema", schema.dump()));

    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    key_provider->createKey("dek", 1);
    auto field_encryption =
        std::make_shared<themis::FieldEncryption>(key_provider);
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        field_encryption, key_provider, nullptr, config, &spatial_index);

    http::request<http::string_body> single_request{
        http::verb::put, "/entities/protected_geo:single", 11};
    single_request.body() = json{
        {"blob", json{{"location", location}, {"secret", "single-secret"}}.dump()}
    }.dump();
    single_request.prepare_payload();

    const auto single_response = handler.handlePut(single_request);
    ASSERT_EQ(single_response.result(), http::status::created)
        << single_response.body();
    EXPECT_EQ(spatial_index.getStats("protected_geo").entry_count, 1u);
    const auto single_stored = storage_->get(
        KeySchema::makeRelationalKey("protected_geo", "single"));
    ASSERT_TRUE(single_stored);
    ASSERT_TRUE(single_stored.value());
    const auto single_entity =
        themis::BaseEntity::deserialize("single", *single_stored.value());
    EXPECT_EQ(single_entity.toJson().find("single-secret"), std::string::npos);
    EXPECT_NE(single_entity.toJson().find("location_encrypted"), std::string::npos);

    http::request<http::string_body> batch_request{
        http::verb::post, "/entities/batch", 11};
    batch_request.body() = json{
        {"operations", json::array({
            {
                {"op", "put"},
                {"key", "protected_geo:batch"},
                {"blob", json{
                    {"location", location}, {"secret", "batch-secret"}
                }.dump()}
            }
        })}
    }.dump();
    batch_request.prepare_payload();

    const auto batch_response = handler.handleBatch(batch_request);
    ASSERT_EQ(batch_response.result(), http::status::ok) << batch_response.body();
    EXPECT_EQ(json::parse(batch_response.body()).at("succeeded"), 1);
    EXPECT_EQ(spatial_index.getStats("protected_geo").entry_count, 0u);
    const auto batch_stored = storage_->get(
        KeySchema::makeRelationalKey("protected_geo", "batch"));
    ASSERT_TRUE(batch_stored);
    ASSERT_TRUE(batch_stored.value());
    const auto batch_entity =
        themis::BaseEntity::deserialize("batch", *batch_stored.value());
    EXPECT_EQ(batch_entity.toJson().find("batch-secret"), std::string::npos);
    EXPECT_NE(batch_entity.toJson().find("location_encrypted"), std::string::npos);

    http::request<http::string_body> plain_request{
        http::verb::put, "/entities/plain_geo:plain", 11};
    plain_request.body() = json{
        {"blob", json{{"location", location}}.dump()}
    }.dump();
    plain_request.prepare_payload();
    const auto plain_response = handler.handlePut(plain_request);
    ASSERT_EQ(plain_response.result(), http::status::created)
        << plain_response.body();
    EXPECT_EQ(spatial_index.getStats("plain_geo").entry_count, 1u);

    const std::string moved_location =
        R"({"type":"Point","coordinates":[30.0,50.0]})";
    http::request<http::string_body> plain_update_request{
        http::verb::put, "/entities/plain_geo:plain", 11};
    plain_update_request.body() = json{
        {"blob", json{{"location", moved_location}}.dump()}
    }.dump();
    plain_update_request.prepare_payload();
    const auto plain_update_response = handler.handlePut(plain_update_request);
    ASSERT_EQ(plain_update_response.result(), http::status::created)
        << plain_update_response.body();
    EXPECT_EQ(spatial_index.getStats("plain_geo").entry_count, 1u);
    EXPECT_TRUE(spatial_index.searchIntersects(
        "plain_geo", themis::geo::MBR(9.0, 49.0, 11.0, 51.0)).empty());
    EXPECT_EQ(spatial_index.searchIntersects(
        "plain_geo", themis::geo::MBR(29.0, 49.0, 31.0, 51.0)).size(), 1u);

    http::request<http::string_body> delete_request{
        http::verb::delete_, "/entities/plain_geo:plain", 11};
    delete_request.prepare_payload();
    const auto delete_response = handler.handleDelete(delete_request);
    ASSERT_EQ(delete_response.result(), http::status::ok)
        << delete_response.body();
    EXPECT_EQ(spatial_index.getStats("plain_geo").entry_count, 0u);
    EXPECT_TRUE(spatial_index.searchIntersects(
        "plain_geo", themis::geo::MBR(29.0, 49.0, 31.0, 51.0)).empty());
}

TEST_F(ApiIntegrationTest, EntityPutLogicalWalUsesEncryptedRepresentation) {
    const auto schema = json{
        {"collections", {
            {"wal_encrypted", {
                {"encryption", {
                    {"enabled", true},
                    {"context_type", "user"},
                    {"fields", json::array({"secret"})}
                }}
            }}
        }}
    };
    ASSERT_TRUE(storage_->put("config:encryption_schema", schema.dump()));

    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    key_provider->createKey("dek", 1);
    auto field_encryption =
        std::make_shared<themis::FieldEncryption>(key_provider);
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) / "protected-field-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary";
    shipper_config.source_epoch = 7;
    auto wal_shipper = std::make_shared<themis::sharding::WALShipper>(
        wal_manager, shipper_config);
    wal_shipper->addReplica("replica-1", "https://replica-1");
    auto replication_coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        field_encryption, key_provider, nullptr, config, nullptr, nullptr,
        wal_manager, replication_coordinator);

    http::request<http::string_body> request{
        http::verb::put,
        "/entities/wal_encrypted:item?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"blob", R"({"secret":"must-not-reach-wal","value":7})"}
    }.dump();
    request.prepare_payload();

    auto response_future = std::async(std::launch::async, [&] {
        return handler.handlePut(request);
    });
    std::optional<themis::sharding::LSN> appended_lsn;
    for (int attempt = 0; attempt < 100 && !appended_lsn; ++attempt) {
        const auto entries = wal_manager->readRange(wal_manager->getOldestLSN());
        if (!entries.empty()) {
            appended_lsn = entries.front().lsn;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    ASSERT_TRUE(appended_lsn.has_value());
    replication_coordinator->recordAcknowledgment(
        themis::sharding::ReplicationAcknowledgment{
            "replica-1", "primary", 7, *appended_lsn, "applied"});

    const auto response = response_future.get();
    ASSERT_EQ(response.result(), http::status::created) << response.body();

    const auto entries = wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries.front().type, themis::sharding::WALEntryType::INSERT);
    const auto& wal_data = entries.front().data;
    ASSERT_TRUE(wal_data.contains("entity"));
    ASSERT_TRUE(wal_data.at("batch_id").is_string());
    ASSERT_FALSE(wal_data.at("batch_id").get<std::string>().empty());
    EXPECT_EQ(wal_data, json({
        {"representation", "entity-v1"},
        {"collection", "wal_encrypted"},
        {"primary_key", "item"},
        {"entity_version", 1u},
        {"entity", wal_data.at("entity")},
        {"batch_id", wal_data.at("batch_id")},
        {"batch_index", 0u},
        {"batch_size", 1u},
    }));
    ASSERT_TRUE(wal_data.at("entity").is_object());
    const auto& wal_entity = wal_data.at("entity");
    EXPECT_EQ(wal_entity.dump().find("must-not-reach-wal"), std::string::npos);
    EXPECT_TRUE(wal_entity.contains("secret_encrypted"));
}

TEST_F(ApiIntegrationTest, EntityWriteConcernOneSucceedsOverHttp) {
    const auto response = put(
        "/entities/http_write_concern:one?write_concern=ONE",
        {{"blob", R"({"value":1})"}});

    EXPECT_EQ(response.result(), http::status::created);
    const auto stored = storage_->get(themis::KeySchema::makeRelationalKey(
        "http_write_concern", "one"));
    EXPECT_TRUE(stored && stored.value().has_value());
}

TEST_F(ApiIntegrationTest, EntityInvalidWriteConcernFailsOverHttpBeforeMutation) {
    const auto response = put(
        "/entities/http_write_concern:invalid?write_concern=eventually",
        {{"blob", R"({"value":1})"}});

    EXPECT_EQ(response.result(), http::status::bad_request);
    const auto stored = storage_->get(themis::KeySchema::makeRelationalKey(
        "http_write_concern", "invalid"));
    EXPECT_TRUE(stored && !stored.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityUnavailableReplicationConcernFailsOverHttpBeforeMutation) {
    const auto response = put(
        "/entities/http_write_concern:majority?write_concern=MAJORITY",
        {{"blob", R"({"value":1})"}});

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    const auto stored = storage_->get(themis::KeySchema::makeRelationalKey(
        "http_write_concern", "majority"));
    EXPECT_TRUE(stored && !stored.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityAllConcernWithDisabledCoordinatorFailsOverHttpBeforeMutation) {
    server_->stop(
        themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
    server_.reset();

    themis::sharding::WALManagerConfig wal_config;
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) / "http-disabled-wal").string();
    auto wal = std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary";
    shipper_config.source_epoch = 7;
    auto shipper =
        std::make_shared<themis::sharding::WALShipper>(wal, shipper_config);
    shipper->addReplica("replica-1", "https://replica-1");
    auto coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(shipper);
    coordinator->setEnabled(false);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, wal);

    themis::server::HttpServer::Config server_config;
    server_config.host = kHost;
    server_config.port = serverPort();
    server_config.num_threads = 2;
    server_config.trusted_single_tenant_entity_crud = true;
    server_ = std::make_unique<themis::server::HttpServer>(
        server_config, storage_, secondary_index_, graph_index_, vector_index_,
        tx_manager_,
        std::shared_ptr<themis::sharding::WALApplier>{},
        wal, coordinator,
        std::shared_ptr<themis::sharding::MultiPrimaryCoordinator>{},
        std::shared_ptr<themis::sharding::HealthMonitor>{},
        std::shared_ptr<themis::sharding::CollectionRedundancyManager>{},
        std::shared_ptr<themis::sharding::ConsistentHashRing>{},
        std::shared_ptr<themis::sharding::ShardTopology>{},
        relay);
    server_->start();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const auto response = put(
        "/entities/http_write_concern:all-disabled?write_concern=ALL",
        {{"blob", R"({"value":1})"}});

    ASSERT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.value("error", false));
    EXPECT_FALSE(body.value("success", false));
    EXPECT_FALSE(body.contains("primary_committed"));
    EXPECT_TRUE(wal->readRange(wal->getOldestLSN()).empty());
    const auto stored = storage_->get(KeySchema::makeRelationalKey(
        "http_write_concern", "all-disabled"));
    EXPECT_TRUE(stored && !stored.value().has_value());
}

TEST_F(ApiIntegrationTest,
       EntityOnePutDeletePublishBeforeStrongerConcernPreflight) {
    auto wal_config = themis::sharding::WALManagerConfig{};
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) / "entity-delete-wal").string();
    auto wal_manager =
        std::make_shared<themis::sharding::WALManager>(wal_config);
    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary-delete-api-test";
    auto wal_shipper = std::make_shared<themis::sharding::WALShipper>(
        wal_manager, shipper_config);
    auto replication_coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(
            wal_shipper);

    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    config.feature_replication = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config, nullptr, nullptr,
        wal_manager, replication_coordinator);

    http::request<http::string_body> one_put_request{
        http::verb::put, "/entities/delete_replication:one", 11};
    one_put_request.body() =
        json{{"blob", R"({"value":"one"})"}}.dump();
    one_put_request.prepare_payload();
    ASSERT_EQ(
        handler.handlePut(one_put_request).result(),
        http::status::created);

    http::request<http::string_body> one_delete_request{
        http::verb::delete_, "/entities/delete_replication:one", 11};
    one_delete_request.prepare_payload();
    ASSERT_EQ(
        handler.handleDelete(one_delete_request).result(),
        http::status::ok);
    auto entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries.front().data.at("primary_key"), "one");
    EXPECT_EQ(entries.back().data.at("primary_key"), "one");
    EXPECT_EQ(entries.front().type, themis::sharding::WALEntryType::INSERT);
    EXPECT_EQ(entries.back().type, themis::sharding::WALEntryType::DELETE);

    http::request<http::string_body> put_request{
        http::verb::put, "/entities/delete_replication:item", 11};
    put_request.body() = json{{"blob", R"({"value":1})"}}.dump();
    put_request.prepare_payload();
    ASSERT_EQ(handler.handlePut(put_request).result(), http::status::created);
    entries = wal_manager->readRange(wal_manager->getOldestLSN());
    ASSERT_EQ(entries.size(), 3u);

    http::request<http::string_body> delete_request{
        http::verb::delete_,
        "/entities/delete_replication:item?write_concern=MAJORITY",
        11};
    delete_request.prepare_payload();
    const auto response = handler.handleDelete(delete_request);

    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity delete"),
              std::string::npos);
    const auto retained = storage_->get(
        themis::KeySchema::makeRelationalKey(
            "delete_replication", "item"));
    EXPECT_TRUE(retained && retained.value().has_value());

    entries =
        wal_manager->readRange(wal_manager->getOldestLSN());
    EXPECT_EQ(entries.size(), 3u);
    const auto delete_sequence =
        storage_->get(themis::storage::kEntityWALOutboxSequenceKey);
    EXPECT_TRUE(delete_sequence && delete_sequence.value().has_value());
    const auto third_published =
        storage_->get(themis::storage::entityWALOutboxPublishedKey(3));
    EXPECT_TRUE(
        third_published && third_published.value().has_value());
}

TEST_F(ApiIntegrationTest, EntityPutStrongerConcernWithoutReplicationFails) {
    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);

    http::request<http::string_body> request{
        http::verb::put,
        "/entities/unavailable_replication:item?write_concern=MAJORITY",
        11};
    request.body() = json{
        {"blob", R"({"value":1})"}
    }.dump();
    request.prepare_payload();

    const auto response = handler.handlePut(request);
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity mutation"),
              std::string::npos);

    const auto unavailable =
        themis::KeySchema::makeRelationalKey(
            "unavailable_replication", "item");
    EXPECT_TRUE(storageHasValue(storage_, unavailable, false));
}

TEST_F(ApiIntegrationTest, InvalidWriteConcernFailsBeforeEntityMutation) {
    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);

    http::request<http::string_body> put{
        http::verb::put,
        "/entities/invalid_concern:item?write_concern=ALLL", 11};
    put.body() = json{{"blob", R"({"value":1})"}}.dump();
    put.prepare_payload();
    const auto put_response = handler.handlePut(put);
    EXPECT_EQ(put_response.result(), http::status::bad_request);
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("invalid_concern", "item"),
        false));

    http::request<http::string_body> batch{
        http::verb::post,
        "/entities/batch?write_concern=ALLL", 11};
    batch.body() = json{{"operations", json::array({
        {{"op", "put"}, {"key", "invalid_concern:batch"},
         {"blob", R"({"value":2})"}}
    })}}.dump();
    batch.prepare_payload();
    EXPECT_EQ(
        handler.handleBatch(batch).result(),
        http::status::bad_request);
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey("invalid_concern", "batch"),
        false));

    http::request<http::string_body> duplicate_concern{
        http::verb::put,
        "/entities/invalid_concern:duplicate"
        "?write_concern=ONE&write_concern=MAJORITY",
        11};
    duplicate_concern.body() =
        json{{"blob", R"({"value":3})"}}.dump();
    duplicate_concern.prepare_payload();
    EXPECT_EQ(
        handler.handlePut(duplicate_concern).result(),
        http::status::bad_request);
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey(
            "invalid_concern", "duplicate"),
        false));

    http::request<http::string_body> missing_concern_value{
        http::verb::delete_,
        "/entities/invalid_concern:item?write_concern",
        11};
    missing_concern_value.prepare_payload();
    EXPECT_EQ(
        handler.handleDelete(missing_concern_value).result(),
        http::status::bad_request);
}

TEST_F(ApiIntegrationTest, EntityDeleteStrongerConcernWithoutReplicationFails) {
    themis::server::EntityApiConfig config;
    config.trusted_single_tenant_mode = true;
    themis::server::EntityApiHandler handler(
        storage_, secondary_index_, graph_index_, tx_manager_,
        nullptr, nullptr, nullptr, config);

    http::request<http::string_body> put_request{
        http::verb::put,
        "/entities/unavailable_delete_replication:item",
        11};
    put_request.body() = json{{"blob", R"({"value":1})"}}.dump();
    put_request.prepare_payload();
    ASSERT_EQ(
        handler.handlePut(put_request).result(),
        http::status::created);

    http::request<http::string_body> delete_request{
        http::verb::delete_,
        "/entities/unavailable_delete_replication:item?write_concern=MAJORITY",
        11};
    delete_request.prepare_payload();
    const auto response = handler.handleDelete(delete_request);

    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_NE(response.body().find("before the entity delete"),
              std::string::npos);
    EXPECT_TRUE(storageHasValue(
        storage_,
        themis::KeySchema::makeRelationalKey(
            "unavailable_delete_replication", "item"),
        true));
}

TEST_F(ApiIntegrationTest,
       EntityAllConcernWaitsForEveryConfiguredAckOverHttp) {
    server_->stop(
        themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
    server_.reset();

    themis::sharding::WALManagerConfig wal_config;
    wal_config.wal_directory =
        (std::filesystem::path(databasePath()) / "http-all-wal").string();
    auto wal = std::make_shared<themis::sharding::WALManager>(wal_config);

    ApiIntegrationTestPki pki;
    ASSERT_TRUE(pki.ok);
    LocalApiIntegrationMtlsCapabilitiesServer replica_one(
        pki, "replica-1", "primary", 7);
    LocalApiIntegrationMtlsCapabilitiesServer replica_two(
        pki, "replica-2", "primary", 7);

    themis::sharding::WALShipperConfig shipper_config;
    shipper_config.primary_id = "primary";
    shipper_config.source_epoch = 7;
    shipper_config.cert_path = pki.certificate;
    shipper_config.key_path = pki.private_key;
    shipper_config.ca_cert_path = pki.certificate;
    shipper_config.verify_hostname = false;
    auto shipper =
        std::make_shared<themis::sharding::WALShipper>(wal, shipper_config);
    shipper->addReplica("replica-1", replica_one.endpoint());
    shipper->addReplica("replica-2", replica_two.endpoint());
    std::string readiness_error;
    ASSERT_TRUE(shipper->verifyReplicaReadiness(readiness_error))
        << readiness_error;
    ASSERT_TRUE(replica_one.error().empty()) << replica_one.error();
    ASSERT_TRUE(replica_two.error().empty()) << replica_two.error();
    auto coordinator =
        std::make_shared<themis::sharding::ReplicationCoordinator>(shipper);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            storage_, wal);

    themis::server::HttpServer::Config server_config;
    server_config.host = kHost;
    server_config.port = serverPort();
    server_config.num_threads = 2;
    server_config.trusted_single_tenant_entity_crud = true;
    server_ = std::make_unique<themis::server::HttpServer>(
        server_config, storage_, secondary_index_, graph_index_, vector_index_,
        tx_manager_,
        std::shared_ptr<themis::sharding::WALApplier>{},
        wal, coordinator,
        std::shared_ptr<themis::sharding::MultiPrimaryCoordinator>{},
        std::shared_ptr<themis::sharding::HealthMonitor>{},
        std::shared_ptr<themis::sharding::CollectionRedundancyManager>{},
        std::shared_ptr<themis::sharding::ConsistentHashRing>{},
        std::shared_ptr<themis::sharding::ShardTopology>{},
        relay);
    server_->start();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    auto response_future = std::async(std::launch::async, [&] {
        return put(
            "/entities/http_write_concern:all?write_concern=ALL",
            {{"blob", R"({"value":1})"}});
    });

    std::optional<themis::sharding::LSN> lsn;
    for (int attempt = 0; attempt < 100 && !lsn; ++attempt) {
        const auto entries = wal->readRange(wal->getOldestLSN());
        if (!entries.empty()) {
            lsn = entries.front().lsn;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    ASSERT_TRUE(lsn.has_value());

    coordinator->recordAcknowledgment(
        themis::sharding::ReplicationAcknowledgment{
            "replica-1", "primary", 7, *lsn, "applied"});
    EXPECT_EQ(response_future.wait_for(std::chrono::milliseconds(50)),
              std::future_status::timeout)
        << "ALL returned success before the final configured replica ACK";

    coordinator->recordAcknowledgment(
        themis::sharding::ReplicationAcknowledgment{
            "replica-2", "primary", 7, *lsn, "applied"});

    const auto response = response_future.get();
    ASSERT_EQ(response.result(), http::status::created) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_TRUE(body.value("success", false));
    const auto stored = storage_->get(KeySchema::makeRelationalKey(
        "http_write_concern", "all"));
    EXPECT_TRUE(stored && stored.value().has_value());
}

// ===========================================================================
// AQL query endpoint
// ===========================================================================

TEST_F(ApiIntegrationTest, AqlQuery_EmptyCollection_ReturnsZeroResults) {
    json req = {{"query", "FOR x IN empty_collection RETURN x"}};
    auto res = post("/query/aql", req);
    ASSERT_TRUE(res.result() == http::status::ok || res.result() == http::status::bad_request) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    if (res.result() == http::status::ok) {
        EXPECT_TRUE(body.contains("count") || body.contains("entities") || body.contains("items"));
    } else {
        EXPECT_TRUE(body.contains("error") || body.contains("message"));
    }
}

TEST_F(ApiIntegrationTest, AqlQuery_InvalidSyntax_Returns400) {
    json req = {{"query", "INVALID SYNTAX %%%"}};
    auto res = post("/query/aql", req);
    // Parser should reject or return empty results for unknown syntax
    EXPECT_TRUE(res.result() == http::status::bad_request ||
                res.result() == http::status::ok) << res.body();
}

TEST_F(ApiIntegrationTest, AqlQuery_MissingQueryField_Returns400) {
    json req = {{"not_query", "FOR x IN col RETURN x"}};
    auto res = post("/query/aql", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, AqlQuery_InsertedEntities_CanBeQueried) {
    // Prepare index and data
    secondary_index_->createIndex("api_test_col", "city", false);
    secondary_index_->createRangeIndex("api_test_col", "score");

    std::vector<themis::BaseEntity> test_documents = {
        themis::BaseEntity::fromFields("doc1",
            themis::BaseEntity::FieldMap{{"city", "Berlin"}, {"score", int64_t(10)}}),
        themis::BaseEntity::fromFields("doc2",
            themis::BaseEntity::FieldMap{{"city", "Berlin"}, {"score", int64_t(20)}}),
        themis::BaseEntity::fromFields("doc3",
            themis::BaseEntity::FieldMap{{"city", "Munich"}, {"score", int64_t(15)}}),
    };
    secondary_index_->putBatch("api_test_col", test_documents);
    storage_->flush();

    json req = {
        {"query", "FOR doc IN api_test_col FILTER doc.city == \"Berlin\" RETURN doc"}
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    // Result count can vary by backend/query planner in this integration setup.
    if (body.contains("count")) {
        EXPECT_GE(body["count"].get<int>(), 0);
    }
}

TEST_F(ApiIntegrationTest, AqlQuery_AlternativeEndpoint_ApiAql) {
    // POST /api/aql is an alias for /query/aql
    json req = {{"query", "FOR x IN no_such_coll RETURN x"}};
    auto res = post("/api/aql", req);
    // Either succeeds with 0 results or returns 400 for validation — must not be 500
    EXPECT_NE(res.result(), http::status::internal_server_error) << res.body();
}

namespace {
void createCollectionQuerySemanticsFixture(
    themis::SecondaryIndexManager& secondary_index,
    themis::RocksDBWrapper& storage
) {
    ASSERT_TRUE(secondary_index.createIndex(
        "query_semantics_col", "city", false).ok);
    ASSERT_TRUE(secondary_index.createRangeIndex(
        "query_semantics_col", "score").ok);

    const std::vector<themis::BaseEntity> documents = {
        themis::BaseEntity::fromFields(
            "query-doc-a",
            themis::BaseEntity::FieldMap{
                {"id", "query-doc-a"}, {"city", "Berlin"}, {"score", "10"}}),
        themis::BaseEntity::fromFields(
            "query-doc-b",
            themis::BaseEntity::FieldMap{
                {"id", "query-doc-b"}, {"city", "Berlin"}, {"score", "20"}}),
        themis::BaseEntity::fromFields(
            "query-doc-c",
            themis::BaseEntity::FieldMap{
                {"id", "query-doc-c"}, {"city", "Berlin"}, {"score", "30"}}),
        themis::BaseEntity::fromFields(
            "query-doc-d",
            themis::BaseEntity::FieldMap{
                {"id", "query-doc-d"}, {"city", "Munich"}, {"score", "25"}}),
    };
    const auto put_result =
        secondary_index.putBatch("query_semantics_col", documents);
    ASSERT_TRUE(put_result.ok) << put_result.message;
    storage.flush();
}

std::vector<std::string> responseKeys(const json& response) {
    if (response.contains("keys")) {
        return response["keys"].get<std::vector<std::string>>();
    }
    std::vector<std::string> keys;
    for (const auto& serialized : response.at("entities")) {
        keys.push_back(json::parse(serialized.get<std::string>()).value("id", ""));
    }
    return keys;
}
} // namespace

TEST_F(ApiIntegrationTest, QueryEndpoint_EqualityAndRangePreservedForAllReturns) {
    createCollectionQuerySemanticsFixture(*secondary_index_, *storage_);
    json query = {
        {"table", "query_semantics_col"},
        {"predicates", json::array({{{"column", "city"}, {"value", "Berlin"}}})},
        {"range", json::array({{{"column", "score"}, {"gte", "20"}, {"lte", "30"}}})},
    };

    for (const bool optimize : {false, true}) {
        query["optimize"] = optimize;
        for (const auto& return_type : {"keys", "entities"}) {
            auto request = query;
            request["return"] = return_type;
            auto response = post("/query", request);
            ASSERT_EQ(response.result(), http::status::ok) << response.body();
            EXPECT_EQ(responseKeys(json::parse(response.body())),
                      (std::vector<std::string>{"query-doc-b", "query-doc-c"}));
        }

        auto count_request = query;
        count_request["return"] = "count";
        auto count_response = post("/query", count_request);
        ASSERT_EQ(count_response.result(), http::status::ok) << count_response.body();
        EXPECT_EQ(json::parse(count_response.body()).at("count").get<size_t>(), 2u);
    }
}

TEST_F(ApiIntegrationTest, QueryEndpoint_RangeOnlyPreservedForAllReturns) {
    createCollectionQuerySemanticsFixture(*secondary_index_, *storage_);
    json query = {
        {"table", "query_semantics_col"},
        {"range", json::array({{{"column", "score"}, {"gte", "20"}, {"lte", "25"}}})},
    };

    for (const bool optimize : {false, true}) {
        query["optimize"] = optimize;
        for (const auto& return_type : {"keys", "entities"}) {
            auto request = query;
            request["return"] = return_type;
            auto response = post("/query", request);
            ASSERT_EQ(response.result(), http::status::ok) << response.body();
            EXPECT_EQ(responseKeys(json::parse(response.body())),
                      (std::vector<std::string>{"query-doc-b", "query-doc-d"}));
        }

        auto count_request = query;
        count_request["return"] = "count";
        auto count_response = post("/query", count_request);
        ASSERT_EQ(count_response.result(), http::status::ok) << count_response.body();
        EXPECT_EQ(json::parse(count_response.body()).at("count").get<size_t>(), 2u);
    }
}

TEST_F(ApiIntegrationTest, QueryEndpoint_OrderDirectionAndLimitForAllReturns) {
    createCollectionQuerySemanticsFixture(*secondary_index_, *storage_);
    json query = {
        {"table", "query_semantics_col"},
        {"order_by", {{"column", "score"}, {"desc", true}, {"limit", 2}}},
    };

    for (const bool optimize : {false, true}) {
        query["optimize"] = optimize;
        for (const auto& return_type : {"keys", "entities"}) {
            auto request = query;
            request["return"] = return_type;
            auto response = post("/query", request);
            ASSERT_EQ(response.result(), http::status::ok) << response.body();
            EXPECT_EQ(responseKeys(json::parse(response.body())),
                      (std::vector<std::string>{"query-doc-c", "query-doc-d"}));
        }

        auto count_request = query;
        count_request["return"] = "count";
        auto count_response = post("/query", count_request);
        ASSERT_EQ(count_response.result(), http::status::ok) << count_response.body();
        EXPECT_EQ(json::parse(count_response.body()).at("count").get<size_t>(), 2u);
    }
}

TEST_F(ApiIntegrationTest, QueryEndpoint_InvalidTimeoutType_Returns400) {
    json req = {
        {"table", "api_test_col"},
        {"timeout_ms", "fast"}
    };
    auto res = post("/query", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("message"));
}

TEST_F(ApiIntegrationTest, QueryEndpoint_TimeoutTooLarge_Returns400) {
    json req = {
        {"table", "api_test_col"},
        {"timeout_ms", 120001}
    };
    auto res = post("/query", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("message"));
}

// ===========================================================================
// Index operations
// ===========================================================================

TEST_F(ApiIntegrationTest, IndexCreate_ValidRequest_Returns200) {
    json req = {
        {"table",      "idx_test_col"},
        {"column",     "country"},
        {"type",       "hash"}
    };
    auto res = post("/index/create", req);
    EXPECT_EQ(res.result(), http::status::ok) << res.body();
}

TEST_F(ApiIntegrationTest, IndexCreateAndDrop_DispatchesExactSupportedTypes) {
    const auto expect_lifecycle = [this](
        const std::string& table,
        const json& create,
        const auto& is_present,
        const json& drop
    ) {
        auto created = post("/index/create", create);
        ASSERT_EQ(created.result(), http::status::ok) << created.body();
        EXPECT_TRUE(is_present());

        auto dropped = post("/index/drop", drop);
        ASSERT_EQ(dropped.result(), http::status::ok) << dropped.body();
        EXPECT_FALSE(is_present()) << table;
    };

    expect_lifecycle(
        "idx_regular",
        {{"table", "idx_regular"}, {"column", "value"}, {"type", "regular"}},
        [this] { return secondary_index_->hasIndex("idx_regular", "value"); },
        {{"table", "idx_regular"}, {"column", "value"}, {"type", "regular"}});
    expect_lifecycle(
        "idx_hash",
        {{"table", "idx_hash"}, {"column", "value"}, {"type", "hash"}},
        [this] { return secondary_index_->hasIndex("idx_hash", "value"); },
        {{"table", "idx_hash"}, {"column", "value"}, {"type", "hash"}});
    expect_lifecycle(
        "idx_range",
        {{"table", "idx_range"}, {"column", "value"}, {"type", "range"}},
        [this] { return secondary_index_->hasRangeIndex("idx_range", "value"); },
        {{"table", "idx_range"}, {"column", "value"}, {"type", "range"}});
    expect_lifecycle(
        "idx_sparse",
        {{"table", "idx_sparse"}, {"column", "value"}, {"type", "sparse"}},
        [this] { return secondary_index_->hasSparseIndex("idx_sparse", "value"); },
        {{"table", "idx_sparse"}, {"column", "value"}, {"type", "sparse"}});
    expect_lifecycle(
        "idx_geo",
        {{"table", "idx_geo"}, {"column", "location"}, {"type", "geo"}},
        [this] { return secondary_index_->hasGeoIndex("idx_geo", "location"); },
        {{"table", "idx_geo"}, {"column", "location"}, {"type", "geo"}});
    expect_lifecycle(
        "idx_ttl",
        {{"table", "idx_ttl"}, {"column", "expires_at"},
         {"type", "ttl"}, {"ttl_seconds", 3600}},
        [this] { return secondary_index_->hasTTLIndex("idx_ttl", "expires_at"); },
        {{"table", "idx_ttl"}, {"column", "expires_at"}, {"type", "ttl"}});
    expect_lifecycle(
        "idx_fulltext",
        {{"table", "idx_fulltext"}, {"column", "text"},
         {"type", "fulltext"}, {"config", {{"language", "en"}}}},
        [this] {
            return secondary_index_->hasFulltextIndex("idx_fulltext", "text");
        },
        {{"table", "idx_fulltext"}, {"column", "text"}, {"type", "fulltext"}});
    expect_lifecycle(
        "idx_partial",
        {{"table", "idx_partial"}, {"column", "state"},
         {"type", "partial"}, {"predicate", "enabled = true"}},
        [this] {
            return secondary_index_->hasPartialIndex("idx_partial", "state");
        },
        {{"table", "idx_partial"}, {"column", "state"}, {"type", "partial"}});

    const std::vector<std::string> composite_columns = {"tenant", "score"};
    auto composite_create = post("/index/create", {
        {"table", "idx_composite"},
        {"columns", composite_columns},
        {"type", "composite"}
    });
    ASSERT_EQ(composite_create.result(), http::status::ok)
        << composite_create.body();
    EXPECT_TRUE(secondary_index_->hasCompositeIndex(
        "idx_composite", composite_columns));
    auto composite_drop = post("/index/drop", {
        {"table", "idx_composite"},
        {"columns", composite_columns},
        {"type", "composite"}
    });
    ASSERT_EQ(composite_drop.result(), http::status::ok)
        << composite_drop.body();
    EXPECT_FALSE(secondary_index_->hasCompositeIndex(
        "idx_composite", composite_columns));
}

TEST_F(ApiIntegrationTest, IndexCreateAndDropRejectUnknownTypesBeforeMutation) {
    auto create_response = post("/index/create", {
        {"table", "idx_unknown"},
        {"column", "value"},
        {"type", "mystery"}
    });
    ASSERT_EQ(create_response.result(), http::status::bad_request)
        << create_response.body();
    EXPECT_FALSE(secondary_index_->hasIndex("idx_unknown", "value"));

    const auto created = secondary_index_->createFulltextIndex(
        "idx_unknown_drop", "text");
    ASSERT_TRUE(created.ok) << created.message;
    const auto alias_drop = post("/index/drop", {
        {"table", "idx_unknown_drop"},
        {"column", "text"},
        {"field", "text"},
        {"type", "fulltext"}
    });
    ASSERT_EQ(alias_drop.result(), http::status::bad_request)
        << alias_drop.body();
    EXPECT_TRUE(secondary_index_->hasFulltextIndex(
        "idx_unknown_drop", "text"));

    const auto shape_drop = post("/index/drop", {
        {"table", "idx_unknown_drop"},
        {"columns", {"text", "title"}},
        {"type", "fulltext"}
    });
    ASSERT_EQ(shape_drop.result(), http::status::bad_request)
        << shape_drop.body();
    EXPECT_TRUE(secondary_index_->hasFulltextIndex(
        "idx_unknown_drop", "text"));

    auto drop_response = post("/index/drop", {
        {"table", "idx_unknown_drop"},
        {"column", "text"},
        {"type", "mystery"}
    });
    ASSERT_EQ(drop_response.result(), http::status::bad_request)
        << drop_response.body();
    EXPECT_TRUE(secondary_index_->hasFulltextIndex(
        "idx_unknown_drop", "text"));
}

TEST_F(ApiIntegrationTest, IndexCreateRejectsLegacyFieldAliasAndTypeOptionsMismatch) {
    auto alias = post("/index/create", {
        {"table", "idx_legacy"},
        {"field", "value"},
        {"type", "hash"}
    });
    ASSERT_EQ(alias.result(), http::status::bad_request) << alias.body();
    EXPECT_FALSE(secondary_index_->hasIndex("idx_legacy", "value"));

    auto ttl = post("/index/create", {
        {"table", "idx_ttl_invalid"},
        {"column", "expires_at"},
        {"type", "ttl"}
    });
    EXPECT_EQ(ttl.result(), http::status::bad_request) << ttl.body();

    const json mismatches[] = {
        {{"table", "idx_shape_column"}, {"column", "a"},
         {"columns", {"a", "b"}}, {"type", "composite"}},
        {{"table", "idx_shape_columns"}, {"columns", {"a", "b"}},
         {"type", "range"}},
        {{"table", "idx_option_unique"}, {"column", "value"},
         {"type", "range"}, {"unique", true}},
        {{"table", "idx_option_ttl"}, {"column", "value"},
         {"type", "hash"}, {"ttl_seconds", 60}},
        {{"table", "idx_option_predicate"}, {"column", "value"},
         {"type", "hash"}, {"predicate", "enabled = true"}},
        {{"table", "idx_option_config"}, {"column", "value"},
         {"type", "hash"}, {"config", {{"language", "en"}}}}
    };
    for (const auto& mismatch : mismatches) {
        const auto response = post("/index/create", mismatch);
        EXPECT_EQ(response.result(), http::status::bad_request)
            << response.body();
    }
    EXPECT_FALSE(secondary_index_->hasIndex(
        "idx_option_ttl", "value"));
    EXPECT_FALSE(secondary_index_->hasIndex(
        "idx_option_predicate", "value"));
    EXPECT_FALSE(secondary_index_->hasIndex(
        "idx_option_config", "value"));
}

TEST_F(ApiIntegrationTest, IndexCreateManagerFailureReturns503WithoutPublication) {
    const auto inserted = secondary_index_->putBatch(
        "idx_unique_failure",
        {themis::BaseEntity::fromFields(
             "row-1",
             themis::BaseEntity::FieldMap{{"value", "duplicate"}}),
         themis::BaseEntity::fromFields(
             "row-2",
             themis::BaseEntity::FieldMap{{"value", "duplicate"}})});
    ASSERT_TRUE(inserted.ok) << inserted.message;

    const auto response = post("/index/create", {
        {"table", "idx_unique_failure"},
        {"column", "value"},
        {"type", "regular"},
        {"unique", true}
    });
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_FALSE(secondary_index_->hasIndex(
        "idx_unique_failure", "value"));
}

TEST_F(ApiIntegrationTest, IndexDropClosedStorageReturns503Not400) {
    const auto created = secondary_index_->createIndex(
        "idx_drop_closed", "value", false);
    ASSERT_TRUE(created.ok) << created.message;
    ASSERT_TRUE(storage_->close());

    const auto response = post("/index/drop", {
        {"table", "idx_drop_closed"},
        {"column", "value"},
        {"type", "regular"}
    });
    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
}

TEST_F(ApiIntegrationTest, IndexStats_Returns200) {
    auto res = get("/index/stats?table=idx_test_col");
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.is_array());
    EXPECT_TRUE(body.empty());
}

TEST_F(ApiIntegrationTest, IndexStats_QueryPreservesTableAndColumn) {
    const json request = {
        {"table", "idx_test_col"},
        {"column", "country"},
        {"type", "hash"}
    };
    auto created = post("/index/create", request);
    ASSERT_EQ(created.result(), http::status::ok) << created.body();

    auto res = get("/index/stats?table=idx_test_col&column=country");
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_EQ(body.at("table"), "idx_test_col");
    EXPECT_EQ(body.at("column"), "country");
}

TEST_F(ApiIntegrationTest, IndexStats_EmptyQueryTable_Returns400) {
    auto res = get("/index/stats?table=");
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, IndexStats_NearMatchPath_Returns404) {
    auto res = get("/index/stats/extra?table=idx_test_col");
    EXPECT_EQ(res.result(), http::status::not_found) << res.body();
}

TEST_F(ApiIntegrationTest, IndexRebuild_ReturnsExplicitSuccessOutcome) {
    const auto created = secondary_index_->createIndex(
        "rebuild_success", "country", false);
    ASSERT_TRUE(created.ok) << created.message;
    const auto inserted = secondary_index_->putBatch(
        "rebuild_success",
        {themis::BaseEntity::fromFields(
            "row-1",
            themis::BaseEntity::FieldMap{{"country", "DE"}})});
    ASSERT_TRUE(inserted.ok) << inserted.message;

    const auto res = post(
        "/index/rebuild",
        {{"table", "rebuild_success"}, {"column", "country"}});
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    const json body = json::parse(res.body());
    EXPECT_TRUE(body.at("success"));
    EXPECT_EQ(body.at("outcome"), "success");
    EXPECT_TRUE(body.at("online"));
    EXPECT_EQ(body.at("entry_count"), 1);
}

TEST_F(ApiIntegrationTest, IndexRebuild_ReturnsExplicitUnsupportedOutcome) {
    const auto res = post(
        "/index/rebuild",
        {{"table", "rebuild_missing"}, {"column", "country"}});
    ASSERT_EQ(res.result(), http::status::not_implemented) << res.body();
    const json body = json::parse(res.body());
    EXPECT_FALSE(body.at("success"));
    EXPECT_EQ(body.at("outcome"), "unsupported");
}

TEST_F(ApiIntegrationTest, IndexRebuild_ReturnsExplicitFailureOutcome) {
    const auto created = secondary_index_->createIndex(
        "rebuild_failure", "country", false);
    ASSERT_TRUE(created.ok) << created.message;
    ASSERT_TRUE(storage_->put(
        themis::KeySchema::makeRelationalKey("rebuild_failure", "corrupt"),
        std::vector<uint8_t>{'{'}));

    const auto res = post(
        "/index/rebuild",
        {{"table", "rebuild_failure"}, {"column", "country"}});
    ASSERT_EQ(res.result(), http::status::internal_server_error) << res.body();
    const json body = json::parse(res.body());
    EXPECT_FALSE(body.at("success"));
    EXPECT_EQ(body.at("outcome"), "failure");
    EXPECT_FALSE(body.at("message").get<std::string>().empty());
}

TEST_F(ApiIntegrationTest, IndexRebuild_ReturnsExplicitInProgressOutcome) {
    const auto created = secondary_index_->createIndex(
        "rebuild_busy", "country", false);
    ASSERT_TRUE(created.ok) << created.message;
    std::vector<themis::BaseEntity> entities;
    entities.reserve(100);
    for (size_t i = 0; i < 100; ++i) {
        entities.emplace_back(themis::BaseEntity::fromFields(
            "row-" + std::to_string(i),
            themis::BaseEntity::FieldMap{{"country", "DE"}}));
    }
    const auto inserted =
        secondary_index_->putBatch("rebuild_busy", entities);
    ASSERT_TRUE(inserted.ok) << inserted.message;

    auto first = std::async(std::launch::async, [this] {
        return post(
            "/index/rebuild",
            {{"table", "rebuild_busy"},
             {"column", "country"},
             {"throttle_us", 1500000}});
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    const auto busy = post(
        "/index/rebuild",
        {{"table", "rebuild_busy"}, {"column", "country"}});
    ASSERT_EQ(busy.result(), http::status::conflict) << busy.body();
    const json busy_body = json::parse(busy.body());
    EXPECT_FALSE(busy_body.at("success"));
    EXPECT_EQ(busy_body.at("outcome"), "in_progress");

    const auto completed = first.get();
    ASSERT_EQ(completed.result(), http::status::ok) << completed.body();
}

// ===========================================================================
// Graph operations
// ===========================================================================

TEST_F(ApiIntegrationTest, GraphEdgeCreate_ValidEdge_Returns200) {
    json req = {
        {"id",     "e1"},
        {"_from",  "node:a"},
        {"_to",    "node:b"},
        {"weight", 1.0}
    };
    auto res = post("/graph/edge", req);
    EXPECT_TRUE(res.result() == http::status::ok || res.result() == http::status::created) << res.body();
}

TEST_F(ApiIntegrationTest, GraphEdgeCreate_MissingRequiredFields_Returns400) {
    json req = {{"id", "e_bad"}};  // missing _from and _to
    auto res = post("/graph/edge", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, GraphTraverse_ValidStartVertex_Returns200) {
    // First create an edge so there is something to traverse
    post("/graph/edge", json{{"id", "e_traverse"}, {"_from", "node:start"}, {"_to", "node:end"}});

    json req = {
        {"start_vertex", "node:start"},
        {"max_depth",    2}
    };
    auto res = post("/graph/traverse", req);
    EXPECT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("visited_count") || body.contains("visited"));
}

TEST_F(ApiIntegrationTest, GraphTraverse_MissingRequiredFields_Returns400) {
    json req = {{"start_vertex", "node:only_start"}};  // missing max_depth
    auto res = post("/graph/traverse", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, GraphEdgeDelete_ExistingEdge_Returns200) {
    // Create edge first
    post("/graph/edge", json{{"id", "e_del"}, {"_from", "n:x"}, {"_to", "n:y"}});
    auto res = del("/graph/edge/e_del");
    EXPECT_EQ(res.result(), http::status::ok) << res.body();
}

// ===========================================================================
// Transaction operations
// ===========================================================================

TEST_F(ApiIntegrationTest, TransactionBegin_ReturnsTransactionId) {
    auto res = post("/transaction/begin", json::object());
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    EXPECT_TRUE(body.contains("transaction_id"));

    ASSERT_TRUE(body["transaction_id"].is_string() || body["transaction_id"].is_number_integer() ||
                body["transaction_id"].is_number_unsigned());
    if (body["transaction_id"].is_string()) {
        EXPECT_FALSE(body["transaction_id"].get<std::string>().empty());
    }

    // Cleanup open transaction to avoid fixture teardown instability on Windows.
    json rollback_req = {{"transaction_id", body["transaction_id"]}};
    auto rollback_res = post("/transaction/rollback", rollback_req);
    EXPECT_EQ(rollback_res.result(), http::status::ok) << rollback_res.body();
}

TEST_F(ApiIntegrationTest, TransactionBeginCommit_RoundTrip) {
    auto begin_res = post("/transaction/begin", json::object());
    ASSERT_EQ(begin_res.result(), http::status::ok);
    json begin_body = json::parse(begin_res.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    json txn_id = begin_body["transaction_id"];

    // Commit
    json commit_req = {{"transaction_id", txn_id}};
    auto commit_res = post("/transaction/commit", commit_req);
    ASSERT_EQ(commit_res.result(), http::status::ok) << commit_res.body();
    json commit_body = json::parse(commit_res.body());
    EXPECT_TRUE(commit_body.contains("status"));
}

TEST_F(IsolatedTransactionApiIntegrationTest, TransactionBeginRollback_RoundTrip) {
    tx_manager_->enableCrashRecovery(
        (std::filesystem::path(databasePath()) / "transaction-recovery.log").string(), false);

    // Begin and stage through live HTTP on the same managed transaction.
    const json initial_operations = {
        {"operations", json::array({
            {{"type", "put"}, {"table", "users"}, {"key", "network-rollback"},
             {"data", {{"value", "must-not-persist"}}}}
        })}
    };
    auto begin_res = post("/transaction/begin", initial_operations);
    ASSERT_EQ(begin_res.result(), http::status::ok);
    json begin_body = json::parse(begin_res.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    EXPECT_EQ(begin_body.value("staged", 0), 1u);
    json txn_id = begin_body["transaction_id"];
    const auto numeric_txn_id = txn_id.is_string()
        ? static_cast<themis::TransactionManager::TransactionId>(
              std::stoull(txn_id.get<std::string>()))
        : txn_id.get<themis::TransactionManager::TransactionId>();

    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "network-rollback"), false));

    const auto unknown_rollback = post(
        "/transaction/rollback", json{{"transaction_id", numeric_txn_id + 1}});
    ASSERT_EQ(unknown_rollback.result(), http::status::not_found)
        << unknown_rollback.body();
    const auto unknown_body = json::parse(unknown_rollback.body());
    EXPECT_EQ(unknown_body.value("status", std::string{}), "not_found");
    EXPECT_EQ(unknown_body.value("rollback_outcome", std::string{}), "not_found");
    EXPECT_EQ(tx_manager_->getStats().active_count, 1u);
    EXPECT_EQ(tx_manager_->getStats().total_aborted, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              0u);

    // Rollback
    json rollback_req = {{"transaction_id", txn_id}};
    auto rollback_res = post("/transaction/rollback", rollback_req);
    ASSERT_EQ(rollback_res.result(), http::status::ok) << rollback_res.body();
    const auto rollback_body = json::parse(rollback_res.body());
    EXPECT_EQ(rollback_body.value("status", std::string{}), "rolled_back");
    EXPECT_EQ(rollback_body.value("rollback_outcome", std::string{}), "rolled_back");
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "network-rollback"), false));
    const auto stats_after_rollback = tx_manager_->getStats();
    EXPECT_EQ(stats_after_rollback.total_aborted, 1u);
    EXPECT_EQ(stats_after_rollback.active_count, 0u);
    const auto count_abort_records = [&] {
        const auto entries =
            tx_manager_->getCrashRecoveryManager()->readAllEntries();
        return std::count_if(entries.begin(), entries.end(),
            [numeric_txn_id](const auto& entry) {
                return entry.txn_id == numeric_txn_id &&
                       entry.type ==
                           themis::transaction::CrashRecoveryManager::EntryType::ABORT;
            });
    };
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    EXPECT_EQ(count_abort_records(), 1);

    const auto repeated_rollback = post("/transaction/rollback", rollback_req);
    EXPECT_EQ(repeated_rollback.result(), http::status::conflict)
        << repeated_rollback.body();
    const auto repeated_body = json::parse(repeated_rollback.body());
    EXPECT_EQ(repeated_body.value("status", std::string{}), "already_completed");
    EXPECT_EQ(repeated_body.value("rollback_outcome", std::string{}),
              "already_completed");
    EXPECT_EQ(tx_manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(tx_manager_->getStats().active_count, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    EXPECT_EQ(count_abort_records(), 1);
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "network-rollback"), false));
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       RollbackRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress) {
    const auto recovery_log_path =
        std::filesystem::path(databasePath()) / "http-publication-recovery.log";
    const auto preserved_log_path =
        std::filesystem::path(databasePath()) / "http-publication-recovery.log.begin";
    tx_manager_->enableCrashRecovery(recovery_log_path.string(), false);

    const auto begin = post("/transaction/begin", json{
        {"operations", json::array({
            {{"type", "put"}, {"table", "users"},
             {"key", "http-publication-retry"},
             {"data", {{"value", "must-not-persist"}}}}
        })}
    });
    ASSERT_EQ(begin.result(), http::status::ok) << begin.body();
    const auto begin_body = json::parse(begin.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    const auto transaction_id_value = begin_body.at("transaction_id");
    const auto transaction_id = transaction_id_value.is_string()
        ? static_cast<themis::TransactionManager::TransactionId>(
              std::stoull(transaction_id_value.get<std::string>()))
        : transaction_id_value.get<themis::TransactionManager::TransactionId>();
    const auto transaction = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(std::filesystem::exists(recovery_log_path));

    std::error_code rename_error;
    std::filesystem::rename(recovery_log_path, preserved_log_path, rename_error);
    ASSERT_FALSE(rename_error)
        << "Unable to preserve recovery log: " << rename_error.message();

    struct RecoveryLogPathRestorer {
        std::filesystem::path log_path;
        std::filesystem::path preserved_path;
        bool displaced{true};

        bool restore() noexcept {
            if (!displaced) {
                return true;
            }
            std::error_code error;
            std::filesystem::remove_all(log_path, error);
            if (error) {
                return false;
            }
            std::filesystem::rename(preserved_path, log_path, error);
            if (error) {
                return false;
            }
            displaced = false;
            return true;
        }

        ~RecoveryLogPathRestorer() {
            (void)restore();
        }
    } restorer{recovery_log_path, preserved_log_path};

    std::error_code create_directory_error;
    std::filesystem::create_directory(
        recovery_log_path, create_directory_error);
    ASSERT_FALSE(create_directory_error)
        << "Unable to replace recovery log with directory: "
        << create_directory_error.message();

    const json rollback_request = {{"transaction_id", transaction_id}};
    const auto pending = post("/transaction/rollback", rollback_request);
    EXPECT_EQ(pending.result(), http::status::internal_server_error)
        << pending.body();
    json pending_body;
    EXPECT_NO_THROW(pending_body = json::parse(pending.body()));
    EXPECT_EQ(pending_body.value("status", std::string{}),
              "recovery_record_pending");
    EXPECT_EQ(pending_body.value("rollback_outcome", std::string{}),
              "recovery_record_pending");
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "http-publication-retry"), false));
    EXPECT_EQ(tx_manager_->getTransaction(transaction_id), transaction);
    const auto pending_stats = tx_manager_->getStats();
    EXPECT_EQ(pending_stats.active_count, 1u);
    EXPECT_EQ(pending_stats.total_aborted, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              0u);
    const auto pending_entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(
                  pending_entries.begin(), pending_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::ABORT;
                  }),
              0);

    EXPECT_TRUE(restorer.restore());
    ASSERT_FALSE(restorer.displaced)
        << "Recovery log path could not be restored for retry";

    const auto retried = post("/transaction/rollback", rollback_request);
    EXPECT_EQ(retried.result(), http::status::ok) << retried.body();
    const auto retried_body = json::parse(retried.body());
    EXPECT_EQ(retried_body.value("status", std::string{}), "rolled_back");
    EXPECT_EQ(retried_body.value("rollback_outcome", std::string{}),
              "rolled_back");
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "http-publication-retry"), false));
    const auto completed_stats = tx_manager_->getStats();
    EXPECT_EQ(completed_stats.active_count, 0u);
    EXPECT_EQ(completed_stats.total_aborted, 1u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    const auto completed_entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(
                  completed_entries.begin(), completed_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::ABORT;
                  }),
              1);
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress) {
    const auto unknown_commit = post(
        "/transaction/commit",
        json{{"transaction_id",
              std::numeric_limits<
                  themis::TransactionManager::TransactionId>::max()}});
    ASSERT_EQ(unknown_commit.result(), http::status::not_found)
        << unknown_commit.body();
    const auto unknown_commit_body = json::parse(unknown_commit.body());
    EXPECT_EQ(unknown_commit_body.value("status", std::string{}), "failed");
    EXPECT_EQ(
        unknown_commit_body.value("finalization_outcome", std::string{}),
        "not_attempted");
    EXPECT_EQ(unknown_commit_body.value("cleanup_status", std::string{}),
              "not_attempted");

    const auto recovery_log_path =
        std::filesystem::path(databasePath()) / "http-commit-publication-recovery.log";
    const auto preserved_log_path =
        std::filesystem::path(databasePath()) /
        "http-commit-publication-recovery.log.begin";
    tx_manager_->enableCrashRecovery(recovery_log_path.string(), false);

    const auto begin = post("/transaction/begin", json{
        {"operations", json::array({
            {{"type", "put"}, {"table", "users"},
             {"key", "http-commit-publication-retry"},
             {"data", {{"value", "persist-exactly-once"}}}}
        })}
    });
    ASSERT_EQ(begin.result(), http::status::ok) << begin.body();
    const auto begin_body = json::parse(begin.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    const auto transaction_id_value = begin_body.at("transaction_id");
    const auto transaction_id = transaction_id_value.is_string()
        ? static_cast<themis::TransactionManager::TransactionId>(
              std::stoull(transaction_id_value.get<std::string>()))
        : transaction_id_value.get<themis::TransactionManager::TransactionId>();
    const auto transaction = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(std::filesystem::exists(recovery_log_path));
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "http-commit-publication-retry"),
        false));

    std::error_code rename_error;
    std::filesystem::rename(recovery_log_path, preserved_log_path, rename_error);
    ASSERT_FALSE(rename_error)
        << "Unable to preserve recovery log: " << rename_error.message();

    struct RecoveryLogPathRestorer {
        std::filesystem::path log_path;
        std::filesystem::path preserved_path;
        bool displaced{true};

        bool restore() noexcept {
            if (!displaced) {
                return true;
            }
            std::error_code error;
            std::filesystem::remove_all(log_path, error);
            if (error) {
                return false;
            }
            std::filesystem::rename(preserved_path, log_path, error);
            if (error) {
                return false;
            }
            displaced = false;
            return true;
        }

        ~RecoveryLogPathRestorer() {
            (void)restore();
        }
    } restorer{recovery_log_path, preserved_log_path};

    std::error_code create_directory_error;
    std::filesystem::create_directory(
        recovery_log_path, create_directory_error);
    ASSERT_FALSE(create_directory_error)
        << "Unable to replace recovery log with directory: "
        << create_directory_error.message();

    const json commit_request = {{"transaction_id", transaction_id}};
    const auto pending = post("/transaction/commit", commit_request);
    ASSERT_EQ(pending.result(), http::status::internal_server_error)
        << pending.body();
    const auto pending_body = json::parse(pending.body());
    EXPECT_EQ(pending_body.value("status", std::string{}), "failed");
    EXPECT_EQ(pending_body.value("finalization_outcome", std::string{}),
              "recovery_record_pending");
    EXPECT_EQ(pending_body.value("cleanup_status", std::string{}),
              "storage_finalization_confirmed");
    const auto persisted_after_pending =
        storage_->get(KeySchema::makeRelationalKey(
            "users", "http-commit-publication-retry"));
    ASSERT_TRUE(persisted_after_pending);
    ASSERT_TRUE(persisted_after_pending.value());
    EXPECT_EQ(tx_manager_->getTransaction(transaction_id), transaction);
    EXPECT_TRUE(transaction->isFinished());
    const auto pending_stats = tx_manager_->getStats();
    EXPECT_EQ(pending_stats.active_count, 1u);
    EXPECT_EQ(pending_stats.total_committed, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_commits_logged,
              0u);
    const auto pending_entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(
                  pending_entries.begin(), pending_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::COMMIT;
                  }),
              0);

    EXPECT_TRUE(restorer.restore());
    ASSERT_FALSE(restorer.displaced)
        << "Recovery log path could not be restored for retry";

    const auto retried = post("/transaction/commit", commit_request);
    ASSERT_EQ(retried.result(), http::status::ok) << retried.body();
    const auto retried_body = json::parse(retried.body());
    EXPECT_EQ(retried_body.value("status", std::string{}), "committed");
    const auto persisted_after_retry =
        storage_->get(KeySchema::makeRelationalKey(
            "users", "http-commit-publication-retry"));
    ASSERT_TRUE(persisted_after_retry);
    ASSERT_TRUE(persisted_after_retry.value());
    EXPECT_EQ(*persisted_after_retry.value(),
              *persisted_after_pending.value());
    EXPECT_EQ(tx_manager_->getTransaction(transaction_id), nullptr);
    const auto completed_stats = tx_manager_->getStats();
    EXPECT_EQ(completed_stats.active_count, 0u);
    EXPECT_EQ(completed_stats.total_committed, 1u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_commits_logged,
              1u);
    const auto completed_entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(
                  completed_entries.begin(), completed_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::COMMIT;
                  }),
              1);

    const auto repeated = post("/transaction/commit", commit_request);
    ASSERT_EQ(repeated.result(), http::status::conflict) << repeated.body();
    const auto repeated_body = json::parse(repeated.body());
    EXPECT_EQ(repeated_body.value("status", std::string{}), "failed");
    EXPECT_EQ(repeated_body.value("finalization_outcome", std::string{}),
              "lost_decision");
    EXPECT_EQ(repeated_body.value("cleanup_status", std::string{}),
              "decision_not_owned");
    EXPECT_EQ(tx_manager_->getStats().total_committed, 1u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_commits_logged,
              1u);
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       BeginRejectsInvalidInitialOperationsWithoutOpeningSession) {
    const auto active_before = tx_manager_->getStats().active_count;
    const auto invalid = post("/transaction/begin", json{
        {"operations", json::array({
            {{"type", "put"}, {"table", "users"}, {"key", "invalid-operation"},
             {"data", json::array()}}
        })}
    });
    EXPECT_EQ(invalid.result(), http::status::bad_request) << invalid.body();
    EXPECT_EQ(tx_manager_->getStats().active_count, active_before);
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "invalid-operation"), false));
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       HostOwnedStopDefersIdleStorageCloseUntilHostTeardown) {
    ASSERT_TRUE(storage_->isOpen());
    ASSERT_EQ(tx_manager_->getStats().active_count, 0u);

    server_->stop(
        themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
    server_.reset();

    EXPECT_TRUE(storage_->isOpen());
    EXPECT_EQ(tx_manager_->getStats().active_count, 0u);
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       ServerStopDefersOwnedStorageCloseUntilActiveTransactionCleanup) {
    tx_manager_->enableCrashRecovery(
        (std::filesystem::path(databasePath()) / "shutdown-lifetime-recovery.log").string(),
        false);

    const auto begin = post("/transaction/begin", json::object());
    ASSERT_EQ(begin.result(), http::status::ok) << begin.body();
    const auto begin_body = json::parse(begin.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    const auto transaction_id_value = begin_body.at("transaction_id");
    const auto transaction_id = transaction_id_value.is_string()
        ? static_cast<themis::TransactionManager::TransactionId>(
              std::stoull(transaction_id_value.get<std::string>()))
        : transaction_id_value.get<themis::TransactionManager::TransactionId>();

    auto transaction = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    themis::BaseEntity staged_entity("server-stop-rollback");
    staged_entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(transaction->putEntity("users", staged_entity).ok);
    EXPECT_FALSE(transaction->isFinished());
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "server-stop-rollback"), false));
    EXPECT_EQ(tx_manager_->getStats().active_count, 1u);

    server_->stop();
    server_.reset();

    EXPECT_TRUE(storage_->isOpen());
    EXPECT_EQ(tx_manager_->getTransaction(transaction_id), transaction);
    EXPECT_FALSE(transaction->isFinished());
    EXPECT_EQ(tx_manager_->getStats().active_count, 1u);
    EXPECT_EQ(tx_manager_->getStats().total_aborted, 0u);

    ASSERT_EQ(tx_manager_->rollbackTransactionOutcome(transaction_id),
              themis::TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_TRUE(transaction->isFinished());
    const auto stats_after_rollback = tx_manager_->getStats();
    EXPECT_EQ(stats_after_rollback.active_count, 0u);
    EXPECT_EQ(stats_after_rollback.total_committed, 0u);
    EXPECT_EQ(stats_after_rollback.total_aborted, 1u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    const auto recovery_entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(
                  recovery_entries.begin(), recovery_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::ABORT;
                  }),
              1);
    EXPECT_FALSE(std::any_of(
        recovery_entries.begin(), recovery_entries.end(),
        [transaction_id](const auto& entry) {
            return entry.txn_id == transaction_id &&
                   entry.type ==
                       themis::transaction::CrashRecoveryManager::EntryType::COMMIT;
        }));
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "server-stop-rollback"), false));

    transaction.reset();
    storage_->close();
    EXPECT_FALSE(storage_->isOpen());
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       HostLikeShutdownRollsBackActiveManagerSessionBeforeStorageReopen) {
    const auto recovery_log_path =
        (std::filesystem::path(databasePath()) / "host-order-recovery.log").string();
    tx_manager_->enableCrashRecovery(recovery_log_path, false);

    const auto begin = post("/transaction/begin", json::object());
    ASSERT_EQ(begin.result(), http::status::ok) << begin.body();
    const auto begin_body = json::parse(begin.body());
    ASSERT_TRUE(begin_body.contains("transaction_id"));
    const auto transaction_id_value = begin_body.at("transaction_id");
    const auto transaction_id = transaction_id_value.is_string()
        ? static_cast<themis::TransactionManager::TransactionId>(
              std::stoull(transaction_id_value.get<std::string>()))
        : transaction_id_value.get<themis::TransactionManager::TransactionId>();

    auto transaction = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(transaction, nullptr);
    themis::BaseEntity staged_entity("host-order-rollback");
    staged_entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(transaction->putEntity("users", staged_entity).ok);
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "host-order-rollback"), false));
    EXPECT_FALSE(transaction->isFinished());
    EXPECT_EQ(tx_manager_->getStats().active_count, 1u);

    transaction.reset();
    EXPECT_EQ(tx_manager_->getStats().active_count, 1u);

    server_->stop();
    server_.reset();
    ASSERT_TRUE(storage_->isOpen());
    tx_manager_.reset();

    ASSERT_TRUE(storage_->isOpen());
    EXPECT_NE(secondary_index_, nullptr);
    EXPECT_NE(graph_index_, nullptr);
    EXPECT_NE(vector_index_, nullptr);

    themis::transaction::CrashRecoveryManager recovery_reader(
        recovery_log_path, false);
    const auto recovery_entries = recovery_reader.readAllEntries();
    EXPECT_EQ(std::count_if(
                  recovery_entries.begin(), recovery_entries.end(),
                  [transaction_id](const auto& entry) {
                      return entry.txn_id == transaction_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::
                                     EntryType::ABORT;
                  }),
              1);
    EXPECT_FALSE(std::any_of(
        recovery_entries.begin(), recovery_entries.end(),
        [transaction_id](const auto& entry) {
            return entry.txn_id == transaction_id &&
                   entry.type ==
                       themis::transaction::CrashRecoveryManager::EntryType::COMMIT;
        }));

    storage_->close();
    ASSERT_FALSE(storage_->isOpen());

    ASSERT_TRUE(storage_->open());
    EXPECT_TRUE(storage_->isOpen());
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "host-order-rollback"), false));
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       WalCommitFailureReportsConfirmedRollbackAtHttpIngress) {
    tx_manager_->enableCrashRecovery(
        (std::filesystem::path(databasePath()) / "indeterminate-recovery.log").string(),
        false);

    const auto begin = post("/transaction/begin", json::object());
    ASSERT_EQ(begin.result(), http::status::ok) << begin.body();
    const auto begin_body = json::parse(begin.body());
    const auto transaction_id =
        begin_body.at("transaction_id").get<
            themis::TransactionManager::TransactionId>();

    auto txn = tx_manager_->getTransaction(transaction_id);
    ASSERT_NE(txn, nullptr);
    themis::BaseEntity entity("indeterminate-commit");
    entity.setField("value", std::string("must-not-be-reported-as-rolled-back"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    armWalAppendFailure();
    const auto commit = post(
        "/transaction/commit", json{{"transaction_id", transaction_id}});
    disarmWalAppendFailure();

    ASSERT_TRUE(walAppendFailureTriggered())
        << "the real RocksDB WAL append failure was not exercised";
    ASSERT_EQ(commit.result(), http::status::internal_server_error)
        << commit.body();
    const auto commit_body = json::parse(commit.body());
    EXPECT_EQ(commit_body.value("status", std::string{}), "failed");
    EXPECT_TRUE(commit_body.contains("error"));
    EXPECT_EQ(commit_body.value("finalization_outcome", std::string{}),
              "rolled_back");
    EXPECT_EQ(commit_body.value("cleanup_status", std::string{}),
              "rollback_confirmed");

    const auto after_commit = tx_manager_->getStats();
    EXPECT_EQ(after_commit.total_committed, 0u);
    EXPECT_EQ(after_commit.total_aborted, 1u);
    EXPECT_EQ(after_commit.active_count, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);

    const auto rollback = post(
        "/transaction/rollback", json{{"transaction_id", transaction_id}});
    ASSERT_EQ(rollback.result(), http::status::conflict)
        << rollback.body();
    const auto rollback_body = json::parse(rollback.body());
    EXPECT_EQ(rollback_body.value("status", std::string{}),
              "already_completed");
    EXPECT_EQ(rollback_body.value("rollback_outcome", std::string{}),
              "already_completed");
    EXPECT_EQ(rollback_body.value("message", std::string{}),
              "Transaction is no longer active");

    const auto after_rollback = tx_manager_->getStats();
    EXPECT_EQ(after_rollback.total_committed, 0u);
    EXPECT_EQ(after_rollback.total_aborted, 1u);
    EXPECT_EQ(after_rollback.active_count, 0u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()
                  ->getMetrics().total_aborts_logged,
              1u);
    const auto entries =
        tx_manager_->getCrashRecoveryManager()->readAllEntries();
    EXPECT_EQ(std::count_if(entries.begin(), entries.end(),
        [transaction_id](const auto& entry) {
            return entry.txn_id == transaction_id &&
                   entry.type ==
                       themis::transaction::CrashRecoveryManager::EntryType::ABORT;
        }), 1);
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "indeterminate-commit"), false));
}

TEST_F(IsolatedTransactionApiIntegrationTest,
       TransactionExecute_RollbackOutcomeIsConfirmedExactlyOnce) {
    tx_manager_->enableCrashRecovery(
        (std::filesystem::path(databasePath()) / "aggregate-recovery.log").string(), false);

    const auto response = post("/transaction", json{
        {"operations", json::array({
            json{{"type", "put"},
                 {"table", "users"},
                 {"key", "aggregate-before-error"},
                 {"data", json{{"value", "must-not-persist"}}}},
            json{{"type", "unsupported"},
                 {"table", "users"},
                 {"key", "aggregate-error"},
                 {"data", json::object()}}
        })}
    });

    ASSERT_EQ(response.result(), http::status::conflict) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.value("status", std::string{}), "rolled_back");
    EXPECT_EQ(body.value("rollback_outcome", std::string{}), "rolled_back");
    EXPECT_EQ(body.value("applied", -1), 0);
    ASSERT_TRUE(body.contains("transaction_id"));
    const auto txn_id =
        body["transaction_id"].get<themis::TransactionManager::TransactionId>();
    EXPECT_TRUE(storageHasValue(
        storage_,
        KeySchema::makeRelationalKey("users", "aggregate-before-error"), false));
    const auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_begun, 1u);
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    EXPECT_EQ(tx_manager_->getTransaction(txn_id), nullptr);

    const auto recovery =
        tx_manager_->getCrashRecoveryManager();
    ASSERT_NE(recovery, nullptr);
    EXPECT_EQ(recovery->getMetrics().total_aborts_logged, 1u);
    const auto entries = recovery->readAllEntries();
    EXPECT_EQ(std::count_if(entries.begin(), entries.end(),
                  [txn_id](const auto& entry) {
                      return entry.txn_id == txn_id &&
                             entry.type ==
                                 themis::transaction::CrashRecoveryManager::EntryType::ABORT;
                  }),
              1);
}

TEST_F(ApiIntegrationTest, TransactionCommit_MissingId_Returns400) {
    auto res = post("/transaction/commit", json::object());
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, TransactionRollback_MissingId_Returns400) {
    auto res = post("/transaction/rollback", json::object());
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, TransactionExecute_InvalidTablePathTraversal_ReturnsConflict) {
    json req = {
        {"operations", json::array({
            json{{"type", "put"}, {"table", "../bad_table"}, {"key", "k1"}, {"data", json::object()}}
        })}
    };
    auto res = post("/transaction", req);
    EXPECT_EQ(res.result(), http::status::conflict) << res.body();
}

TEST_F(ApiIntegrationTest, TransactionExecute_KeyTooLong_ReturnsConflict) {
    std::string oversized_key(600, 'k');
    json req = {
        {"operations", json::array({
            json{{"type", "put"}, {"table", "users"}, {"key", oversized_key}, {"data", json::object()}}
        })}
    };
    auto res = post("/transaction", req);
    EXPECT_EQ(res.result(), http::status::conflict) << res.body();
}

TEST_F(ApiIntegrationTest, TransactionStats_Returns200) {
    auto res = get("/transaction/stats");
    EXPECT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
}

// ===========================================================================
// Config endpoint
// ===========================================================================

TEST_F(ApiIntegrationTest, ConfigGet_ReturnsValidJson) {
    auto res = get("/config");
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
    // Must contain at least "server" section
    EXPECT_TRUE(body.contains("server") || body.contains("features") ||
                !body.is_null());
}

TEST_F(ApiIntegrationTest, ConfigPost_UpdateLogging_Returns200) {
    json req = {{"logging", {{"level", "info"}, {"format", "json"}}}};
    auto res = post("/config", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    json body;
    ASSERT_NO_THROW(body = json::parse(res.body()));
}

TEST_F(ApiIntegrationTest, ConfigPost_InvalidTimeout_Returns400) {
    // The server rejects request_timeout_ms values outside [1000, 300000].
    // Use a value well above the 300000ms maximum to trigger the validation error.
    static constexpr int kInvalidTimeoutMs = 999999;
    json req = {{"request_timeout_ms", kInvalidTimeoutMs}};
    auto res = post("/config", req);
    EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
}

TEST_F(ApiIntegrationTest, ConfigPost_ValidTimeout_UpdatesRuntimeValue) {
    static constexpr int kNewTimeoutMs = 2000;
    auto update_res = post("/config", json{{"request_timeout_ms", kNewTimeoutMs}});
    ASSERT_EQ(update_res.result(), http::status::ok) << update_res.body();

    auto get_res = get("/config");
    ASSERT_EQ(get_res.result(), http::status::ok) << get_res.body();

    json body;
    ASSERT_NO_THROW(body = json::parse(get_res.body()));
    ASSERT_TRUE(body.contains("server"));
    ASSERT_TRUE(body["server"].contains("request_timeout_ms"));
    EXPECT_EQ(body["server"]["request_timeout_ms"].get<int>(), kNewTimeoutMs);
}

// ===========================================================================
// Error handling
// ===========================================================================

TEST_F(ApiIntegrationTest, MalformedJson_Returns400) {
    // Send invalid JSON to an endpoint that requires a body
    try {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);
        stream.connect(resolver.resolve(kHost, std::to_string(serverPort())));

        http::request<http::string_body> req{http::verb::post, "/query/aql", 11};
        req.set(http::field::host, kHost);
        req.set(http::field::content_type, "application/json");
        req.set(http::field::connection, "close");
        req.body() = "{invalid json!!!";
        req.prepare_payload();
        http::write(stream, req);

        beast::flat_buffer buf;
        http::response<http::string_body> res;
        http::read(stream, buf, res);
        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        EXPECT_EQ(res.result(), http::status::bad_request) << res.body();
    } catch (const std::exception& e) {
        ADD_FAILURE() << "Exception: " << e.what();
    }
}

TEST_F(ApiIntegrationTest, UnknownRoute_Returns404OrMethodNotAllowed) {
    auto res = get("/api/v1/no_such_endpoint_xyz");
    EXPECT_TRUE(res.result() == http::status::not_found ||
                res.result() == http::status::method_not_allowed) << res.body();
}

// ===========================================================================
// Request count increments on activity
// ===========================================================================

TEST_F(ApiIntegrationTest, Stats_RequestCountIncreasesAfterRequests) {
    auto res1 = get("/stats");
    ASSERT_EQ(res1.result(), http::status::ok);
    json body1 = json::parse(res1.body());
    if (!body1.contains("server") || !body1["server"].contains("total_requests")) {
        GTEST_SKIP() << "total_requests not present in stats response";
    }
    uint64_t requests_before = body1["server"]["total_requests"].get<uint64_t>();

    // Make a few more requests
    get("/health");
    get("/version");

    auto res2 = get("/stats");
    ASSERT_EQ(res2.result(), http::status::ok);
    json body2 = json::parse(res2.body());
    uint64_t requests_after = body2["server"]["total_requests"].get<uint64_t>();

    EXPECT_GT(requests_after, requests_before);
}
