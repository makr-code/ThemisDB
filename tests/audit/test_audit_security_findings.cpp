#include <gtest/gtest.h>

#include "security/pki_key_provider.h"
#include "server/audit_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/audit_logger.h"

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#ifdef _WIN32
extern "C" {
#include <openssl/applink.c>
}
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

namespace {

bool createRsaIdentity(const std::filesystem::path& key_path,
                       const std::filesystem::path& cert_path) {
    RSA* rsa = RSA_new();
    BIGNUM* exponent = BN_new();
    EVP_PKEY* key = EVP_PKEY_new();
    X509* cert = X509_new();
    X509_NAME* name = X509_NAME_new();
    bool ok = false;
    if (!rsa || !exponent || !key || !cert || !name ||
        BN_set_word(exponent, RSA_F4) != 1 ||
        RSA_generate_key_ex(rsa, 2048, exponent, nullptr) != 1 ||
        EVP_PKEY_assign_RSA(key, rsa) != 1) {
        goto cleanup;
    }
    rsa = nullptr;
    if (X509_set_version(cert, 2) != 1 ||
        ASN1_INTEGER_set(X509_get_serialNumber(cert), 1) != 1 ||
        !X509_gmtime_adj(X509_get_notBefore(cert), 0) ||
        !X509_gmtime_adj(X509_get_notAfter(cert), 86400) ||
        X509_NAME_add_entry_by_txt(
            name, "CN", MBSTRING_ASC,
            reinterpret_cast<const unsigned char*>("themis-audit-test"),
            -1, -1, 0) != 1 ||
        X509_set_subject_name(cert, name) != 1 ||
        X509_set_issuer_name(cert, name) != 1 ||
        X509_set_pubkey(cert, key) != 1 ||
        X509_sign(cert, key, EVP_sha256()) == 0) {
        goto cleanup;
    }
    {
        FILE* key_file = fopen(key_path.string().c_str(), "wb");
        FILE* cert_file = fopen(cert_path.string().c_str(), "wb");
        if (!key_file || !cert_file ||
            PEM_write_PrivateKey(
                key_file, key, nullptr, nullptr, 0, nullptr, nullptr) != 1 ||
            PEM_write_X509(cert_file, cert) != 1) {
            if (key_file) fclose(key_file);
            if (cert_file) fclose(cert_file);
            goto cleanup;
        }
        fclose(key_file);
        fclose(cert_file);
    }
    ok = true;

cleanup:
    X509_NAME_free(name);
    X509_free(cert);
    EVP_PKEY_free(key);
    RSA_free(rsa);
    BN_free(exponent);
    return ok;
}

std::size_t countLines(const std::filesystem::path& path) {
    std::ifstream input(path);
    return static_cast<std::size_t>(
        std::count(
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>(), '\n'));
}

class AuditSecurityFindingsTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis-audit-security-" +
                 std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(root_);
        log_path_ = root_ / "audit.jsonl";
        chain_path_ = root_ / "chain.json";
        key_path_ = root_ / "audit-key.pem";
        cert_path_ = root_ / "audit-cert.pem";
        ASSERT_TRUE(createRsaIdentity(key_path_, cert_path_));

        themis::utils::PKIConfig config;
        config.key_path = key_path_.string();
        config.cert_path = cert_path_.string();
        config.signature_algorithm = "RSA-SHA256";
        pki_ = std::make_shared<themis::utils::VCCPKIClient>(config);
        std::filesystem::create_directories(root_ / "protected");
        ASSERT_NO_THROW(
            themis::utils::AuditLogger::provisionCheckpointAnchor(
                pki_, loggerConfig(false)));

        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = (root_ / "keys").string();
        db_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(db_->open());
        key_provider_ = std::make_shared<themis::security::PKIKeyProvider>(
            db_, "audit-evidence-test");
        encryption_ = std::make_shared<themis::FieldEncryption>(key_provider_);
    }

    void TearDown() override {
        encryption_.reset();
        key_provider_.reset();
        db_.reset();
        std::filesystem::remove_all(root_);
    }

    themis::utils::AuditLoggerConfig loggerConfig(
        bool encrypt_then_sign = true) const {
        themis::utils::AuditLoggerConfig config;
        config.enabled = true;
        config.encrypt_then_sign = encrypt_then_sign;
        config.log_path = log_path_.string();
        config.chain_state_file = chain_path_.string();
        config.checkpoint_anchor_path =
            (root_ / "protected" / "audit.anchor").string();
        config.key_id = "audit-key";
        config.enable_fsync = false;
        return config;
    }

    std::filesystem::path root_;
    std::filesystem::path log_path_;
    std::filesystem::path chain_path_;
    std::filesystem::path key_path_;
    std::filesystem::path cert_path_;
    std::shared_ptr<themis::utils::VCCPKIClient> pki_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::security::PKIKeyProvider> key_provider_;
    std::shared_ptr<themis::FieldEncryption> encryption_;
};

TEST_F(AuditSecurityFindingsTest, RequiredLoggerRejectsMissingPki) {
    EXPECT_THROW(
        themis::utils::AuditLogger(encryption_, nullptr, loggerConfig(false)),
        std::invalid_argument);
}

TEST_F(AuditSecurityFindingsTest, PlaintextAndEncryptedRecordsAreVerified) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent(
            {{"user", "auditor"}, {"action", "READ"}, {"success", true}});
    }

    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    const auto result = handler.queryAuditLogs({});
    ASSERT_EQ(result["entries"].size(), 1U);
    EXPECT_EQ(result["verificationStatus"], "verified");
    EXPECT_EQ(result["entries"][0]["verificationState"], "verified");
    EXPECT_EQ(result["entries"][0]["payloadType"], "plaintext");
    EXPECT_EQ(result["entries"][0]["user"], "auditor");

    std::filesystem::remove(log_path_);
    std::filesystem::remove(chain_path_);
    std::filesystem::remove(
        std::filesystem::path(chain_path_.string() + ".journal"));
    std::filesystem::remove_all(root_ / "protected");
    std::filesystem::create_directories(root_ / "protected");
    ASSERT_NO_THROW(
        themis::utils::AuditLogger::provisionCheckpointAnchor(
            pki_, loggerConfig(false)));
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(true));
        logger.logEvent(
            {{"user", "auditor"}, {"action", "READ"}, {"success", true}});
    }
    const auto encrypted = handler.queryAuditLogs({});
    ASSERT_EQ(encrypted["entries"].size(), 1U);
    EXPECT_EQ(encrypted["verificationStatus"], "verified");
    EXPECT_EQ(encrypted["entries"][0]["payloadType"], "ciphertext");
}

TEST_F(AuditSecurityFindingsTest, ApiQualifiesDecryptionSignatureAndChainFailures) {
    themis::utils::AuditLogger logger(
        encryption_, pki_, loggerConfig(true));
    logger.logEvent(
        {{"user", "auditor"}, {"action", "READ"}, {"success", true}});

    nlohmann::json record;
    {
        std::ifstream input(log_path_);
        input >> record;
    }
    const auto valid_signature = record["signature"]["sig_b64"];

    themis::server::AuditApiHandler no_decryption(
        {}, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    auto decrypt_result = no_decryption.queryAuditLogs({});
    EXPECT_EQ(decrypt_result["verificationStatus"], "failed");
    EXPECT_EQ(
        decrypt_result["entries"][0]["verificationState"],
        "decryption_failed");

    record["signature"]["sig_b64"] = "AAAA";
    {
        std::ofstream output(log_path_, std::ios::trunc);
        output << record.dump() << '\n';
    }
    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    auto signature_result = handler.queryAuditLogs({});
    EXPECT_EQ(signature_result["verificationStatus"], "failed");
    EXPECT_EQ(
        signature_result["entries"][0]["verificationState"],
        "signature_failed");

    record["signature"]["sig_b64"] = valid_signature;
    record["prev_hash"] = std::string(64, 'f');
    {
        std::ofstream output(log_path_, std::ios::trunc);
        output << record.dump() << '\n';
    }
    auto chain_result = handler.queryAuditLogs({});
    EXPECT_EQ(chain_result["verificationStatus"], "failed");
    EXPECT_EQ(
        chain_result["entries"][0]["verificationState"], "chain_failed");
}

TEST_F(AuditSecurityFindingsTest, ApiAndExportReportMalformedRetainedEvidence) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"user", "visible"}, {"action", "READ"}});
    }
    {
        std::ofstream output(log_path_, std::ios::app);
        output << "not-json\n";
    }

    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    const auto result = handler.queryAuditLogs({});
    ASSERT_EQ(result["entries"].size(), 2U);
    EXPECT_EQ(result["verificationStatus"], "failed");
    EXPECT_NE(
        result.dump().find("\"verificationState\":\"malformed\""),
        std::string::npos);

    themis::server::AuditVerificationSummary summary;
    const auto csv = handler.exportAuditLogsCsv({}, &summary);
    EXPECT_EQ(summary.status(), "failed");
    EXPECT_EQ(summary.verified, 0U);
    EXPECT_EQ(summary.failed, 2U);
    EXPECT_NE(csv.find("plaintext,anchor_failed"), std::string::npos);
    EXPECT_NE(csv.find(",,malformed,"), std::string::npos);
}

TEST_F(AuditSecurityFindingsTest, CsvExportNeutralizesSpreadsheetFormulas) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({
            {"user", "=HYPERLINK(\"https://invalid.test\")"},
            {"action", "+CMD"},
            {"entity_id", "@SUM(1,2)"}
        });
    }

    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    const auto csv = handler.exportAuditLogsCsv({});
    EXPECT_NE(csv.find("'=HYPERLINK"), std::string::npos);
    EXPECT_NE(csv.find("'+CMD"), std::string::npos);
    EXPECT_NE(csv.find("'@SUM"), std::string::npos);
}

TEST_F(AuditSecurityFindingsTest, FilterCannotHideQualificationFailures) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent(
            {{"user", "visible"}, {"action", "READ"}, {"success", true}});
        logger.logEvent(
            {{"user", "hidden"}, {"action", "READ"}, {"success", true}});
    }

    std::vector<nlohmann::json> records;
    {
        std::ifstream input(log_path_);
        std::string line;
        while (std::getline(input, line)) {
            records.push_back(nlohmann::json::parse(line));
        }
    }
    ASSERT_EQ(records.size(), 2U);
    records[1]["signature"]["sig_b64"] = "AAAA";
    {
        std::ofstream output(log_path_, std::ios::trunc);
        for (const auto& record : records) {
            output << record.dump() << '\n';
        }
    }

    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    themis::server::AuditQueryFilter filter;
    filter.user = "visible";
    const auto result = handler.queryAuditLogs(filter);
    ASSERT_EQ(result["entries"].size(), 1U);
    EXPECT_EQ(result["verificationStatus"], "failed");
    EXPECT_EQ(result["verification"]["verified"], 0);
    EXPECT_EQ(result["verification"]["failed"], 2);

    themis::server::AuditVerificationSummary summary;
    const auto csv = handler.exportAuditLogsCsv(filter, &summary);
    EXPECT_EQ(summary.status(), "failed");
    EXPECT_EQ(summary.verified, 0U);
    EXPECT_EQ(summary.failed, 2U);
    EXPECT_NE(csv.find("visible"), std::string::npos);
    EXPECT_EQ(csv.find("signature_failed"), std::string::npos);
}

TEST_F(AuditSecurityFindingsTest, FilterCannotHideChainFailureInJsonOrExport) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"user", "visible"}, {"action", "READ"}});
        logger.logEvent({{"user", "hidden"}, {"action", "READ"}});
    }

    std::vector<nlohmann::json> records;
    {
        std::ifstream input(log_path_);
        std::string line;
        while (std::getline(input, line)) {
            records.push_back(nlohmann::json::parse(line));
        }
    }
    ASSERT_EQ(records.size(), 2U);
    records[1]["prev_hash"] = std::string(64, 'f');
    {
        std::ofstream output(log_path_, std::ios::trunc);
        for (const auto& record : records) {
            output << record.dump() << '\n';
        }
    }

    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    themis::server::AuditQueryFilter filter;
    filter.user = "visible";
    const auto result = handler.queryAuditLogs(filter);
    ASSERT_EQ(result["entries"].size(), 1U);
    EXPECT_EQ(result["verificationStatus"], "failed");
    EXPECT_EQ(result["verification"]["verified"], 0);
    EXPECT_EQ(result["verification"]["failed"], 2);

    themis::server::AuditVerificationSummary summary;
    const auto csv = handler.exportAuditLogsCsv(filter, &summary);
    EXPECT_EQ(summary.status(), "failed");
    EXPECT_EQ(summary.verified, 0U);
    EXPECT_EQ(summary.failed, 2U);
    EXPECT_NE(csv.find("visible"), std::string::npos);
    EXPECT_EQ(csv.find("chain_failed"), std::string::npos);
}

TEST_F(AuditSecurityFindingsTest, StartupReconcilesChainStateFromVerifiedLogHead) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "first"}});
        logger.logEvent({{"action", "second"}});
    }
    {
        std::ofstream state(chain_path_, std::ios::trunc);
        state << "{corrupt";
    }

    themis::utils::AuditLogger reconciled(
        encryption_, pki_, loggerConfig(false));
    EXPECT_EQ(reconciled.getChainState()["entry_count"], 2);
    EXPECT_TRUE(reconciled.verifyChainIntegrity());
    reconciled.logEvent({{"action", "third"}});
    EXPECT_EQ(reconciled.getChainState()["entry_count"], 3);
}

TEST_F(AuditSecurityFindingsTest, PurgeReanchorsDurableChainAndContinuesWriting) {
    themis::utils::AuditLogger logger(
        encryption_, pki_, loggerConfig(false));
    logger.logEvent({{"action", "old"}});

    std::int64_t second_timestamp = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    logger.logEvent({{"action", "new"}});
    {
        std::ifstream input(log_path_);
        std::string line;
        while (std::getline(input, line)) {
            second_timestamp =
                nlohmann::json::parse(line)["ts"].get<std::int64_t>();
        }
    }
    EXPECT_EQ(
        logger.purgeOldEntries(std::chrono::system_clock::time_point(
            std::chrono::milliseconds(second_timestamp))),
        1U);
    EXPECT_TRUE(logger.verifyChainIntegrity());
    logger.logEvent({{"action", "newer"}});
    EXPECT_TRUE(logger.verifyChainIntegrity());
    EXPECT_EQ(logger.getChainState()["entry_count"], 2);
}

TEST_F(AuditSecurityFindingsTest, PurgeRejectsLogThatPrecedesExternalAnchor) {
    themis::utils::AuditLogger logger(
        encryption_, pki_, loggerConfig(false));
    logger.logEvent({{"action", "first"}});
    logger.logEvent({{"action", "second"}});

    std::ifstream input(log_path_);
    std::string first_line;
    ASSERT_TRUE(std::getline(input, first_line));
    {
        std::ofstream output(log_path_, std::ios::trunc);
        output << first_line << '\n';
    }

    EXPECT_THROW(
        logger.purgeOldEntries(std::chrono::system_clock::now()),
        std::runtime_error);
}

TEST_F(AuditSecurityFindingsTest, StartupRejectsErasureWithoutCheckpoint) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "first"}});
        logger.logEvent({{"action", "second"}});
    }
    std::string first_line;
    {
        std::ifstream input(log_path_);
        ASSERT_TRUE(std::getline(input, first_line));
    }
    {
        std::ofstream output(log_path_, std::ios::trunc);
        output << first_line << '\n';
    }
    EXPECT_THROW(
        themis::utils::AuditLogger(encryption_, pki_, loggerConfig(false)),
        std::runtime_error);
}

TEST_F(AuditSecurityFindingsTest, StartupRejectsTamperedCheckpointSignature) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "checkpointed"}});
    }

    const auto journal_path =
        std::filesystem::path(chain_path_.string() + ".journal");
    nlohmann::json checkpoint;
    {
        std::ifstream input(journal_path);
        ASSERT_TRUE(input.good());
        input >> checkpoint;
    }
    checkpoint["entry_count"] = 2;
    {
        std::ofstream output(journal_path, std::ios::trunc);
        output << checkpoint.dump() << '\n';
    }

    EXPECT_THROW(
        themis::utils::AuditLogger(encryption_, pki_, loggerConfig(false)),
        std::runtime_error);
}

TEST_F(AuditSecurityFindingsTest, StartupRejectsDeletedExternalAnchor) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "anchored"}});
    }

    std::filesystem::remove(root_ / "protected" / "audit.anchor");
    themis::server::AuditApiHandler handler(
        encryption_, pki_, log_path_.string(),
        (root_ / "protected" / "audit.anchor").string());
    const auto qualification = handler.queryAuditLogs({});
    EXPECT_EQ(qualification["verificationStatus"], "failed");
    EXPECT_EQ(qualification["verification"]["failed"], 1);
    EXPECT_THROW(
        themis::utils::AuditLogger(encryption_, pki_, loggerConfig(false)),
        std::runtime_error);
}

TEST_F(AuditSecurityFindingsTest, StartupRollsBackSingleUncommittedEvent) {
    const auto anchor_path = root_ / "protected" / "audit.anchor";
    std::string committed_anchor;
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "committed"}});
        {
            std::ifstream anchor(anchor_path);
            committed_anchor.assign(
                std::istreambuf_iterator<char>(anchor),
                std::istreambuf_iterator<char>());
        }
        logger.logEvent({{"action", "interrupted"}});
    }
    ASSERT_EQ(countLines(log_path_), 2U);
    {
        std::ofstream anchor(anchor_path, std::ios::trunc);
        anchor << committed_anchor;
    }

    themis::utils::AuditLogger recovered(
        encryption_, pki_, loggerConfig(false));
    EXPECT_TRUE(recovered.verifyChainIntegrity());
    EXPECT_EQ(recovered.getChainState()["entry_count"], 1);
    EXPECT_EQ(countLines(log_path_), 1U);
}

TEST_F(AuditSecurityFindingsTest, StartupRecoversInterruptedPurgeFromDurableBackup) {
    {
        themis::utils::AuditLogger logger(
            encryption_, pki_, loggerConfig(false));
        logger.logEvent({{"action", "first"}});
        logger.logEvent({{"action", "second"}});
    }
    std::filesystem::rename(
        log_path_, std::filesystem::path(log_path_.string() + ".purge.backup"));
    std::filesystem::copy_file(
        chain_path_,
        std::filesystem::path(chain_path_.string() + ".purge.backup"));
    {
        std::ofstream(log_path_.string() + ".purge.tmp") << "partial-new-log";
        std::ofstream(chain_path_.string() + ".purge.tmp")
            << "partial-new-state";
    }
    themis::utils::AuditLogger recovered(
        encryption_, pki_, loggerConfig(false));
    EXPECT_EQ(recovered.getChainState()["entry_count"], 2);
    EXPECT_TRUE(recovered.verifyChainIntegrity());
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
