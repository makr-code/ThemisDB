#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast/http.hpp>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "plugins/saga_audit_provider.h"
#include "security/pki_key_provider.h"
#include "server/http_server.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/audit_logger.h"

namespace themis::server {
struct ServerAuthorizationTestAccess {
    static std::uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }
};
} // namespace themis::server

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = asio::ip::tcp;

class TestSagaAuditProvider final
    : public themis::plugins::ISagaAuditProvider {
public:
    themis::plugins::SagaAuditHttpResult list_result{
        200, {{"batches", nlohmann::json::array()}, {"status", "empty"}}};
    themis::plugins::SagaAuditHttpResult detail_result{
        200, {{"batch_id", "batch-1"}, {"verified", true}}};
    themis::plugins::SagaAuditHttpResult verify_result{
        200, {{"batch_id", "batch-1"}, {"verified", true}}};
    themis::plugins::SagaAuditHttpResult flush_result{
        200, {{"status", "empty"}}};
    int throw_list = 0;

    std::uint32_t contractVersion() const noexcept override {
        return themis::plugins::kSagaAuditProviderContractVersion;
    }

    themis::plugins::SagaAuditHttpResult listBatches() override {
        if (throw_list == 1) {
            throw std::runtime_error("test provider list failure");
        }
        if (throw_list == 2) {
            throw 17;
        }
        return list_result;
    }

    themis::plugins::SagaAuditHttpResult getBatchDetail(
        const std::string&) override {
        return detail_result;
    }

    themis::plugins::SagaAuditHttpResult verifyBatch(
        const std::string&) override {
        return verify_result;
    }

    themis::plugins::SagaAuditHttpResult flushCurrentBatch() override {
        return flush_result;
    }
};

class SagaAuditHttpTest : public ::testing::Test {
protected:
    void SetUp() override {
        work_path_ = std::filesystem::temp_directory_path() /
            ("themis-saga-provider-http-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(work_path_);

        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = (work_path_ / "db").string();
        db_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*db_);
        tx_ = std::make_shared<themis::TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        tx_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            [[maybe_unused]] const auto closed = db_->close();
        }
        db_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(work_path_, ignored);
    }

    void startServer(
        const std::shared_ptr<themis::plugins::ISagaAuditProvider>& provider) {
        auto key_provider =
            std::make_shared<themis::security::PKIKeyProvider>(
                db_, "saga-http-test");
        auto field_encryption =
            std::make_shared<themis::FieldEncryption>(key_provider);
        auto signer =
            std::make_shared<themis::utils::VCCPKIClient>(
                themis::utils::PKIConfig{"saga-http-test"});
        std::filesystem::create_directories(work_path_ / "audit");
        themis::utils::AuditLoggerConfig audit_config;
        audit_config.log_path = (work_path_ / "audit" / "audit.jsonl").string();
        audit_config.enable_hash_chain = false;
        audit_config.encrypt_then_sign = false;
        audit_config.enable_fsync = false;
        auto audit_logger =
            std::make_shared<themis::utils::AuditLogger>(
                field_encryption, signer, audit_config);

        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 2;
        config.health_error_service_enabled = false;
        config.graceful_shutdown_timeout_ms = 250;
        config.audit_signer = signer;
        config.key_provider = key_provider;
        config.field_encryption = field_encryption;
        config.audit_logger = audit_logger;
        config.saga_audit_provider = provider;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, db_, secondary_, graph_, vector_, tx_);
        addToken("audit-reader", "admin", {"audit:read"});
        addToken("admin-token", "admin", {"admin"});
        server_->start();
        port_ = themis::server::ServerAuthorizationTestAccess::boundPort(
            *server_);
    }

    void addToken(
        const std::string& token,
        const std::string& principal,
        std::initializer_list<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig entry;
        entry.token = token;
        entry.user_id = principal;
        entry.scopes.insert(scopes.begin(), scopes.end());
        server_->getAuthMiddleware()->addToken(std::move(entry));
    }

    http::response<http::string_body> request(
        http::verb verb,
        const std::string& target,
        const std::string& token = {}) {
        asio::io_context io;
        beast::tcp_stream stream(io);
        tcp::resolver resolver(io);
        stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
        http::request<http::string_body> req{verb, target, 11};
        req.set(http::field::host, "127.0.0.1");
        if (!token.empty()) {
            req.set(http::field::authorization, "Bearer " + token);
        }
        if (verb == http::verb::post) {
            req.body() = "{}";
            req.prepare_payload();
        }
        http::write(stream, req);
        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        beast::error_code ignored;
        stream.socket().shutdown(tcp::socket::shutdown_both, ignored);
        return response;
    }

    std::filesystem::path work_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> tx_;
    std::unique_ptr<themis::server::HttpServer> server_;
    std::uint16_t port_ = 0;
};

TEST_F(SagaAuditHttpTest, MissingExternalProviderFailsClosed) {
    startServer(nullptr);

    const auto unavailable =
        request(http::verb::get, "/api/saga/batches", "audit-reader");
    EXPECT_EQ(unavailable.result(), http::status::service_unavailable);
    const auto body = nlohmann::json::parse(unavailable.body());
    EXPECT_TRUE(body.value("error", false));
    EXPECT_NE(
        body.value("message", "").find("provider plugin is not registered"),
        std::string::npos);
}

TEST_F(SagaAuditHttpTest, RegisteredProviderOutcomesArePublishedExactly) {
    auto provider = std::make_shared<TestSagaAuditProvider>();
    startServer(provider);

    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches").result(),
        http::status::unauthorized);
    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches", "admin-token").result(),
        http::status::forbidden);
    EXPECT_EQ(
        request(http::verb::post, "/api/saga/flush", "audit-reader").result(),
        http::status::forbidden);

    auto list = request(
        http::verb::get, "/api/saga/batches", "audit-reader");
    ASSERT_EQ(list.result(), http::status::ok);
    EXPECT_EQ(nlohmann::json::parse(list.body()).value("status", ""), "empty");

    provider->list_result = {
        503, {{"error", "saga_history_unavailable"}}};
    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches", "audit-reader").result(),
        http::status::service_unavailable);

    provider->detail_result = {
        404, {{"error", "saga_batch_not_found"}}};
    EXPECT_EQ(
        request(
            http::verb::get, "/api/saga/batches/missing", "audit-reader")
            .result(),
        http::status::not_found);

    provider->detail_result = {
        422, {{"error", "saga_metadata_invalid"}}};
    EXPECT_EQ(
        request(
            http::verb::get, "/api/saga/batches/batch-1", "audit-reader")
            .result(),
        http::status::unprocessable_entity);

    provider->verify_result = {
        409, {{"error", "saga_batch_tampered"}}};
    EXPECT_EQ(
        request(
            http::verb::post, "/api/saga/batches/batch-1/verify",
            "audit-reader")
            .result(),
        http::status::conflict);

    provider->verify_result = {
        200, {{"batch_id", "batch-1"}, {"verified", true}}};
    EXPECT_EQ(
        request(
            http::verb::post, "/api/saga/batches/batch-1/verify",
            "audit-reader")
            .result(),
        http::status::ok);

    provider->detail_result = {
        200, {{"batch_id", "batch-1"}, {"verified", true},
              {"steps", nlohmann::json::array()}}};
    EXPECT_EQ(
        request(
            http::verb::get, "/api/saga/batches/batch-1", "audit-reader")
            .result(),
        http::status::ok);

    provider->flush_result = {200, {{"status", "empty"}}};
    EXPECT_EQ(
        request(http::verb::post, "/api/saga/flush", "admin-token").result(),
        http::status::ok);
    provider->flush_result = {
        500, {{"error", "saga_flush_failed"}}};
    EXPECT_EQ(
        request(http::verb::post, "/api/saga/flush", "admin-token").result(),
        http::status::internal_server_error);
    provider->flush_result = {200, {{"status", "flushed"}}};
    EXPECT_EQ(
        request(http::verb::post, "/api/saga/flush", "admin-token").result(),
        http::status::ok);
}

TEST_F(SagaAuditHttpTest, ProviderCannotWrapErrorAsHttpSuccess) {
    auto provider = std::make_shared<TestSagaAuditProvider>();
    provider->list_result = {200, {{"error", "saga_provider_error"}}};
    startServer(provider);

    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches", "audit-reader").result(),
        http::status::bad_gateway);
}

TEST_F(SagaAuditHttpTest, ProviderRejectsFinalResponseContractViolations) {
    auto provider = std::make_shared<TestSagaAuditProvider>();
    startServer(provider);

    for (const auto status : {103u, 204u, 304u}) {
        provider->list_result = {
            status, {{"status", "invalid_provider_outcome"}}};
        EXPECT_EQ(
            request(
                http::verb::get, "/api/saga/batches", "audit-reader")
                .result(),
            http::status::bad_gateway)
            << "provider status " << status;
    }

    provider->list_result = {200, nlohmann::json{}};
    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches", "audit-reader").result(),
        http::status::bad_gateway);

    provider->list_result = {503, {{"message", "missing error"}}};
    EXPECT_EQ(
        request(http::verb::get, "/api/saga/batches", "audit-reader").result(),
        http::status::bad_gateway);
}

TEST_F(SagaAuditHttpTest, ProviderExceptionsMapDeterministicallyToBadGateway) {
    auto provider = std::make_shared<TestSagaAuditProvider>();
    provider->throw_list = 1;
    startServer(provider);

    for (const auto thrown : {1, 2}) {
        provider->throw_list = thrown;
        const auto response =
            request(http::verb::get, "/api/saga/batches", "audit-reader");
        ASSERT_EQ(response.result(), http::status::bad_gateway);
        EXPECT_NE(
            response.body().find(
                "SAGA audit provider failed while publishing the request"),
            std::string::npos);
    }
}

} // namespace
