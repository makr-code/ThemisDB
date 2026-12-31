#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/audit_api_handler.h"
#include "server/audit_startup.h"
#include "server/host_readiness.h"
#include "server/http_server.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/audit_logger.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;

class ScopedWorkingDirectory {
public:
    explicit ScopedWorkingDirectory(const fs::path& path)
        : previous_(fs::current_path()) {
        fs::current_path(path);
    }

    ~ScopedWorkingDirectory() {
        fs::current_path(previous_);
    }

private:
    fs::path previous_;
};

class ScopedPkiCallbacks {
public:
    explicit ScopedPkiCallbacks(bool signing_available = true) {
        themis::utils::VCCPKIClient::setSignHashFn(
            [signing_available](const std::vector<std::uint8_t>&) {
                themis::utils::SignatureResult result;
                result.ok = signing_available;
                if (signing_available) {
                    result.signature_id = "startup-test";
                    result.algorithm = "RSA-SHA256";
                    result.signature_b64 = "c2ln";
                    result.cert_serial = "01";
                }
                return result;
            });
        themis::utils::VCCPKIClient::setVerifyHashFn(
            [signing_available](
                const std::vector<std::uint8_t>&,
                const themis::utils::SignatureResult& signature) {
                return signing_available && signature.ok;
            });
    }

    ~ScopedPkiCallbacks() {
        themis::utils::VCCPKIClient::setSignHashFn({});
        themis::utils::VCCPKIClient::setVerifyHashFn({});
    }
};

struct ServerFixture {
    explicit ServerFixture(const fs::path& root)
        : working_directory([&root] {
            fs::remove_all(root);
            fs::create_directories(root / "data" / "logs");
            return root;
        }()) {
        this->root = root;
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = (root / "db").string();
        db_config.create_if_missing = true;
        storage = std::make_shared<themis::RocksDBWrapper>(db_config);
        EXPECT_TRUE(storage->open());
        secondary =
            std::make_shared<themis::SecondaryIndexManager>(*storage);
        graph = std::make_shared<themis::GraphIndexManager>(*storage);
        vector = std::make_shared<themis::VectorIndexManager>(*storage);
        transactions = std::make_shared<themis::TransactionManager>(
            *storage, *secondary, *graph, *vector);
        readiness = std::make_shared<themis::server::HostReadiness>();
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 1;
        config.health_error_service_enabled = false;
        config.graceful_shutdown_timeout_ms = 20;
        config.host_readiness = readiness;
    }

    ~ServerFixture() {
        transactions.reset();
        vector.reset();
        graph.reset();
        secondary.reset();
        if (storage) {
            (void)storage->close();
        }
    }

    std::unique_ptr<themis::server::HttpServer> makeServer() {
        return std::make_unique<themis::server::HttpServer>(
            config, storage, secondary, graph, vector, transactions);
    }

    fs::path root;
    ScopedWorkingDirectory working_directory;
    std::shared_ptr<themis::RocksDBWrapper> storage;
    std::shared_ptr<themis::SecondaryIndexManager> secondary;
    std::shared_ptr<themis::GraphIndexManager> graph;
    std::shared_ptr<themis::VectorIndexManager> vector;
    std::shared_ptr<themis::TransactionManager> transactions;
    std::shared_ptr<themis::server::HostReadiness> readiness;
    themis::server::HttpServer::Config config;
};

TEST(AuditStartupStability, UnavailableSignerFailsRequiredAuditReadiness) {
    ServerFixture fixture(
        fs::temp_directory_path() /
        "themis_audit_startup_unavailable_signer");
    ScopedPkiCallbacks callbacks(false);

    EXPECT_THROW(fixture.makeServer(), std::runtime_error);
    const auto snapshot = fixture.readiness->snapshot();
    EXPECT_FALSE(snapshot["ready"].get<bool>());
    EXPECT_EQ(
        "failed",
        snapshot["components"]["security.audit"]["state"].get<std::string>());
}

TEST(AuditStartupStability, UnavailableLoggerBackendFailsRequiredAuditReadiness) {
    const auto root =
        fs::temp_directory_path() /
        "themis_audit_startup_unavailable_logger";
    fs::remove_all(root);
    fs::create_directories(root / "data");
    std::ofstream(root / "data" / "logs") << "not a directory";
    ScopedPkiCallbacks callbacks;
    ScopedWorkingDirectory working_directory(root);
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root / "db").string();
    auto storage = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(storage->open());
    auto secondary =
        std::make_shared<themis::SecondaryIndexManager>(*storage);
    auto graph = std::make_shared<themis::GraphIndexManager>(*storage);
    auto vector = std::make_shared<themis::VectorIndexManager>(*storage);
    auto transactions = std::make_shared<themis::TransactionManager>(
        *storage, *secondary, *graph, *vector);
    auto readiness = std::make_shared<themis::server::HostReadiness>();
    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    config.host_readiness = readiness;

    EXPECT_THROW(
        (themis::server::HttpServer(
            config, storage, secondary, graph, vector, transactions)),
        std::runtime_error);
    EXPECT_EQ(
        "failed",
        readiness->snapshot()["components"]["security.audit"]
            ["state"].get<std::string>());
}

TEST(AuditStartupStability, RetentionRejectsUnavailableOrDifferentAuditIdentity) {
    ServerFixture fixture(
        fs::temp_directory_path() /
        "themis_audit_startup_retention_identity");
    ScopedPkiCallbacks callbacks;
    auto server = fixture.makeServer();
    const auto host_logger = server->getAuditLogger();

    auto readiness = std::make_shared<themis::server::HostReadiness>();
    readiness->declare("worker.retention", true);

    EXPECT_THROW(
        themis::server::detail::requireRetentionAuditIdentity(
            nullptr, nullptr, *readiness),
        std::runtime_error);
    EXPECT_FALSE(readiness->isReady());
    EXPECT_EQ(
        "failed",
        readiness->snapshot()["components"]["worker.retention"]
            ["state"].get<std::string>());

    themis::utils::AuditLoggerConfig other_config;
    other_config.enabled = true;
    other_config.encrypt_then_sign = false;
    other_config.enable_hash_chain = false;
    other_config.log_path = "data/logs/other.jsonl";
    auto signer =
        std::make_shared<themis::utils::VCCPKIClient>(
            themis::utils::PKIConfig{});
    auto different_logger =
        std::make_shared<themis::utils::AuditLogger>(
            nullptr, signer, std::move(other_config));
    auto identity_readiness =
        std::make_shared<themis::server::HostReadiness>();
    identity_readiness->declare("worker.retention", true);

    EXPECT_THROW(
        themis::server::detail::requireRetentionAuditIdentity(
            host_logger, different_logger, *identity_readiness),
        std::runtime_error);
    EXPECT_FALSE(identity_readiness->isReady());
    EXPECT_EQ(
        "failed",
        identity_readiness->snapshot()["components"]["worker.retention"]
            ["state"].get<std::string>());
}

TEST(AuditStartupStability, ReadinessIsNotPublishedBeforeHttpStart) {
    ServerFixture fixture(
        fs::temp_directory_path() /
        "themis_audit_startup_not_ready_before_http");
    ScopedPkiCallbacks callbacks;
    auto server = fixture.makeServer();

    const auto snapshot = fixture.readiness->snapshot();
    EXPECT_FALSE(snapshot["ready"].get<bool>());
    EXPECT_EQ(
        "pending",
        snapshot["components"]["transport.http"]["state"].get<std::string>());
    EXPECT_EQ(
        "ready",
        snapshot["components"]["security.audit"]["state"].get<std::string>());
    server->stop(themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
}

TEST(AuditStartupStability, ShutdownWithdrawsHttpReadiness) {
    ServerFixture fixture(
        fs::temp_directory_path() /
        "themis_audit_startup_shutdown");
    ScopedPkiCallbacks callbacks;
    auto server = fixture.makeServer();
    server->start();
    ASSERT_TRUE(fixture.readiness->isReady());

    server->stop(themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);

    EXPECT_FALSE(fixture.readiness->isReady());
    EXPECT_EQ(
        "failed",
        fixture.readiness->snapshot()["components"]["transport.http"]
            ["state"].get<std::string>());
}

TEST(AuditStartupStability, HttpServerRejectsInvalidRequiredAuditState) {
    const auto root = fs::temp_directory_path() /
        "themis_audit_startup_fail_closed";
    fs::remove_all(root);
    fs::create_directories(root / "data" / "logs");
    {
        std::ofstream chain(root / "data" / "logs" / "audit_chain.json");
        chain << "{invalid-json";
        std::ofstream audit(root / "data" / "logs" / "audit.jsonl");
        audit << "{invalid-json";
    }

    ScopedWorkingDirectory working_directory(root);
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root / "db").string();
    db_config.create_if_missing = true;
    auto storage = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(storage->open());
    auto secondary =
        std::make_shared<themis::SecondaryIndexManager>(*storage);
    auto graph = std::make_shared<themis::GraphIndexManager>(*storage);
    auto vector = std::make_shared<themis::VectorIndexManager>(*storage);
    auto transactions = std::make_shared<themis::TransactionManager>(
        *storage, *secondary, *graph, *vector);

    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    EXPECT_THROW(
        (themis::server::HttpServer(
            config, storage, secondary, graph, vector, transactions)),
        std::runtime_error);
}

TEST(AuditStartupStability, AuditApiReadsProductionPlaintextRecordFormat) {
    const auto root = fs::temp_directory_path() /
        "themis_audit_api_plaintext_record";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto log_path = root / "audit.jsonl";
    const auto chain_path = root / "audit_chain.json";

    themis::utils::AuditLoggerConfig config;
    config.enabled = true;
    config.encrypt_then_sign = false;
    config.enable_hash_chain = true;
    config.enable_fsync = true;
    config.log_path = log_path.string();
    config.chain_state_file = chain_path.string();
    config.checkpoint_anchor_path =
        (root / "protected" / "audit.anchor").string();
    themis::utils::VCCPKIClient::setSignHashFn(
        [](const std::vector<std::uint8_t>&) {
            themis::utils::SignatureResult result;
            result.ok = true;
            result.signature_id = "startup-test";
            result.algorithm = "TEST";
            result.signature_b64 = "c2ln";
            result.cert_serial = "01";
            return result;
        });
    themis::utils::VCCPKIClient::setVerifyHashFn(
        [](const std::vector<std::uint8_t>&,
           const themis::utils::SignatureResult& signature) {
            return signature.ok;
        });
    struct ResetPkiCallbacks {
        ~ResetPkiCallbacks() {
            themis::utils::VCCPKIClient::setSignHashFn({});
            themis::utils::VCCPKIClient::setVerifyHashFn({});
        }
    } reset_callbacks;
    themis::utils::PKIConfig pki_config;
    auto pki = std::make_shared<themis::utils::VCCPKIClient>(pki_config);
    fs::create_directories(root / "protected");
    themis::utils::AuditLogger::provisionCheckpointAnchor(pki, config);
    themis::utils::AuditLogger logger(nullptr, pki, config);
    logger.logSecurityEvent(
        themis::utils::SecurityEventType::DATA_READ,
        "auditor",
        "/collection:restricted",
        {{"action", "read"}});

    themis::server::AuditApiHandler handler(
        nullptr, pki, log_path.string(), config.checkpoint_anchor_path);
    const auto result = handler.queryAuditLogs({});
    ASSERT_EQ(result["totalCount"].get<std::size_t>(), 1u);
    ASSERT_EQ(result["entries"].size(), 1u);
    EXPECT_EQ(result["entries"][0]["user"], "auditor");
    EXPECT_EQ(result["entries"][0]["action"], "DATA_READ");
    EXPECT_EQ(result["verificationStatus"], "verified");
}

} // namespace
