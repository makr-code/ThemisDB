// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file test_audit_wavec_integrity_export_focused.cpp
 * @brief Wave-C audit integrity and export tests against the production
 *        themis::utils::AuditLogger file-backed persistence path.
 *
 * Covers Wave C audit requirements with the real JSONL sink and chain-state
 * files:
 * - Tamper-evidence integrity validation under single-writer and concurrent load.
 * - High-volume persistence plus export-style enumeration with zero data loss.
 * - Recovery detection after persisted-log truncation/tampering.
 * - Backpressure enforcement through the production max_queued_events guard.
 * - Compliance and security trail validation using persisted production records.
 */

#include <gtest/gtest.h>

#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "utils/audit_logger.h"
#include "utils/pki_client.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace themis::utils;

namespace {

AuditLoggerConfig makeConfig(const fs::path& log_path,
                             const fs::path& chain_state_path,
                             bool enable_fsync = false) {
    AuditLoggerConfig cfg;
    cfg.enabled = true;
    cfg.encrypt_then_sign = false;
    cfg.log_path = log_path.string();
    cfg.enable_hash_chain = true;
    cfg.chain_state_file = chain_state_path.string();
    cfg.enable_siem = false;
    cfg.enable_fsync = enable_fsync;
    cfg.max_file_size_bytes = 0;
    cfg.max_rotated_files = 0;
    return cfg;
}

std::size_t countNonEmptyLines(const fs::path& path) {
    std::ifstream in(path);
    std::size_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty()) {
            ++count;
        }
    }
    return count;
}

std::vector<std::string> readLines(const fs::path& path) {
    std::ifstream in(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }
    return lines;
}

void writeLines(const fs::path& path, const std::vector<std::string>& lines) {
    std::ofstream out(path, std::ios::trunc);
    for (const auto& line : lines) {
        out << line << '\n';
    }
}

std::string decodeBase64(std::string_view input) {
    static constexpr signed char kDecTable[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };

    std::string output;
    output.reserve((input.size() * 3) / 4);
    int value = 0;
    int bits = -8;

    for (unsigned char c : input) {
        if (c == '=') {
            break;
        }
        const int decoded = kDecTable[c];
        if (decoded < 0) {
            continue;
        }
        value = (value << 6) + decoded;
        bits += 6;
        if (bits >= 0) {
            output.push_back(static_cast<char>((value >> bits) & 0xFF));
            bits -= 8;
        }
    }

    return output;
}

nlohmann::json decodePayload(const nlohmann::json& record) {
    const auto& payload = record.at("payload");
    if (payload.contains("data")) {
        return payload.at("data");
    }
    return nlohmann::json::parse(
        decodeBase64(payload.at("data_b64").get_ref<const std::string&>()));
}

nlohmann::json makeEvent(std::string event_type,
                         std::string actor,
                         std::string resource,
                         std::string action,
                         std::string compliance_tags = {},
                         std::string severity = {}) {
    nlohmann::json event = {
        {"event_type", std::move(event_type)},
        {"user_id", std::move(actor)},
        {"resource", std::move(resource)},
        {"action", std::move(action)}
    };

    if (!compliance_tags.empty()) {
        event["compliance_tags"] = std::move(compliance_tags);
    }
    if (!severity.empty()) {
        event["severity"] = std::move(severity);
    }

    return event;
}

template <typename Sink>
std::pair<std::size_t, std::size_t> exportPersistedEntries(const AuditLogger& logger,
                                                           Sink&& sink,
                                                           std::size_t max_retries_per_entry) {
    const auto entries = logger.enumerateEntries();
    std::size_t exported = 0;
    std::size_t retries = 0;

    for (const auto& entry : entries) {
        bool delivered = false;
        std::size_t attempts = 0;
        while (!delivered && attempts <= max_retries_per_entry) {
            delivered = sink(entry.record);
            if (!delivered) {
                ++retries;
                ++attempts;
            }
        }
        if (delivered) {
            ++exported;
        }
    }

    return {exported, retries};
}

class AuditWaveCProductionTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        tmp_dir_ = fs::temp_directory_path() / "themis_audit_wavec_production"
                 / info->test_suite_name() / info->name();
        fs::remove_all(tmp_dir_);
        fs::create_directories(tmp_dir_);
        log_path_ = tmp_dir_ / "audit.jsonl";
        chain_state_path_ = tmp_dir_ / "audit_chain.json";
    }

    void TearDown() override {
        fs::remove_all(tmp_dir_);
    }

    AuditLogger makeLogger(bool enable_fsync = false) const {
        return AuditLogger(std::shared_ptr<themis::FieldEncryption>{},
                           std::shared_ptr<VCCPKIClient>{},
                           makeConfig(log_path_, chain_state_path_, enable_fsync));
    }

    fs::path tmp_dir_;
    fs::path log_path_;
    fs::path chain_state_path_;
};

TEST_F(AuditWaveCProductionTest, VerifierRedactsNonFilePathsFromErrors) {
    const auto directory_path = tmp_dir_ / "not-a-log-file";
    fs::create_directory(directory_path);

    AuditLogVerifier verifier;
    const auto result = verifier.verify_chain(directory_path.string());

    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.error_message, "Cannot open audit log file");
    EXPECT_EQ(result.error_message.find(directory_path.string()), std::string::npos);
}

TEST_F(AuditWaveCProductionTest, ErrorContextRedactsFilesystemPaths) {
    const auto blocking_file = tmp_dir_ / "not-a-directory";
    {
        std::ofstream file(blocking_file);
        ASSERT_TRUE(file.good());
    }

    auto config = makeConfig(blocking_file / "audit.jsonl", tmp_dir_ / "chain.json");
    AuditLogger logger({}, {}, std::move(config));
    const auto original_stderr = std::cerr.rdbuf();
    std::ostringstream error_output;
    std::cerr.rdbuf(error_output.rdbuf());
    logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read"));
    std::cerr.rdbuf(original_stderr);

    EXPECT_NE(error_output.str().find("Unexpected error in logEvent while persisting audit data"),
              std::string::npos);
    EXPECT_EQ(error_output.str().find(blocking_file.string()), std::string::npos);
}

TEST_F(AuditWaveCProductionTest, EncryptedPkiDiagnosticRedactsExceptionPaths) {
    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    key_provider->createKey("audit", 1);
    auto encryption = std::make_shared<themis::FieldEncryption>(key_provider);

    themis::utils::PKIConfig pki_config;
    pki_config.service_id = "audit-redaction-test";
    auto pki = std::make_shared<VCCPKIClient>(pki_config);

    const auto private_path = (tmp_dir_ / "private" / "signing-key.pem").string();
    VCCPKIClient::setSignHashFn([private_path](const std::vector<uint8_t>&) -> SignatureResult {
        throw std::runtime_error("Unable to read signing key: " + private_path);
    });
    struct ResetSignHashCallback {
        ~ResetSignHashCallback() { VCCPKIClient::setSignHashFn({}); }
    } reset_callback;

    auto config = makeConfig(log_path_, chain_state_path_);
    config.encrypt_then_sign = true;
    config.key_id = "audit";
    AuditLogger logger(encryption, pki, std::move(config));
    logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read"));

    std::ifstream log_file(log_path_);
    ASSERT_TRUE(log_file.good());
    const std::string contents((std::istreambuf_iterator<char>(log_file)),
                               std::istreambuf_iterator<char>());
    EXPECT_NE(contents.find("DIAGNOSTIC_ERROR"), std::string::npos);
    EXPECT_EQ(contents.find(private_path), std::string::npos);
    EXPECT_NE(contents.find("PKI signing failed while preparing encrypted audit payload"),
              std::string::npos);
}

TEST_F(AuditWaveCProductionTest, EncryptionFailureNeverFallsBackToPlaintext) {
    auto key_provider = std::make_shared<themis::MockKeyProvider>();
    auto encryption = std::make_shared<themis::FieldEncryption>(key_provider);

    auto config = makeConfig(log_path_, chain_state_path_);
    config.encrypt_then_sign = true;
    config.key_id = "missing-audit-key";
    AuditLogger logger(encryption, {}, std::move(config));

    std::ostringstream error_output;
    const auto original_stderr = std::cerr.rdbuf(error_output.rdbuf());
    EXPECT_NO_THROW(logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read")));
    std::cerr.rdbuf(original_stderr);
    EXPECT_FALSE(fs::exists(log_path_));
    EXPECT_NE(error_output.str().find("Encryption failed while preparing encrypted audit payload"),
              std::string::npos);
    EXPECT_EQ(error_output.str().find("tester"), std::string::npos);
}

TEST_F(AuditWaveCProductionTest, MissingEncryptionProviderNeverFallsBackToPlaintext) {
    auto config = makeConfig(log_path_, chain_state_path_);
    config.encrypt_then_sign = true;
    config.key_id = "audit";
    AuditLogger logger({}, {}, std::move(config));

    std::ostringstream error_output;
    const auto original_stderr = std::cerr.rdbuf(error_output.rdbuf());
    EXPECT_NO_THROW(logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read")));
    std::cerr.rdbuf(original_stderr);
    EXPECT_FALSE(fs::exists(log_path_));
    EXPECT_NE(error_output.str().find("no encryption provider is available"),
              std::string::npos);
    EXPECT_EQ(error_output.str().find("tester"), std::string::npos);
}

TEST_F(AuditWaveCProductionTest, EncryptionFailureLeavesExistingAuditChainUnchanged) {
    auto existing_logger = makeLogger();
    existing_logger.logEvent(makeEvent("AUDIT_TEST", "existing", "resource", "read"));
    ASSERT_TRUE(existing_logger.verifyChainIntegrity());
    const auto before = readLines(log_path_);
    ASSERT_EQ(before.size(), 1u);

    auto config = makeConfig(log_path_, chain_state_path_);
    config.encrypt_then_sign = true;
    AuditLogger logger({}, {}, std::move(config));
    logger.logEvent(makeEvent("AUDIT_TEST", "rejected", "resource", "read"));

    EXPECT_EQ(readLines(log_path_), before);
    EXPECT_TRUE(existing_logger.verifyChainIntegrity());
}

TEST_F(AuditWaveCProductionTest, TamperEvidenceChainRemainsIntactWithSingleWriter) {
    auto logger = makeLogger(true);

    for (int i = 0; i < 100; ++i) {
        logger.logEvent(makeEvent("POLICY_UPDATED",
                                  "admin",
                                  "/policy/rbac/" + std::to_string(i),
                                  "modify",
                                  "ISO27001,GDPR",
                                  "LOW"));
    }

    logger.flush();

    ASSERT_TRUE(fs::exists(log_path_));
    ASSERT_TRUE(fs::exists(chain_state_path_));
    EXPECT_EQ(countNonEmptyLines(log_path_), 100u);
    EXPECT_EQ(logger.enumerateEntries().size(), 100u);
    EXPECT_TRUE(logger.verifyChainIntegrity());

    const auto state = logger.getChainState();
    EXPECT_EQ(state.value("entry_count", 0u), 100u);
    EXPECT_TRUE(state.value("chain_enabled", false));
}

TEST_F(AuditWaveCProductionTest, TamperEvidenceChainRemainsIntactUnderConcurrentWrites) {
    auto logger = makeLogger();
    constexpr int kThreads = 8;
    constexpr int kEventsPerThread = 500;

    std::vector<std::thread> writers;
    writers.reserve(kThreads);

    for (int thread_index = 0; thread_index < kThreads; ++thread_index) {
        writers.emplace_back([&logger, thread_index]() {
            for (int event_index = 0; event_index < kEventsPerThread; ++event_index) {
                logger.logEvent(makeEvent("KEY_ROTATED",
                                          "key_manager_" + std::to_string(thread_index),
                                          "/hsm/key/" + std::to_string(event_index),
                                          "rotate",
                                          "ISO27001,BSIC5",
                                          "LOW"));
            }
        });
    }

    for (auto& writer : writers) {
        writer.join();
    }

    const auto expected_total = static_cast<std::size_t>(kThreads * kEventsPerThread);
    const auto entries = logger.enumerateEntries();

    EXPECT_EQ(entries.size(), expected_total);
    EXPECT_EQ(countNonEmptyLines(log_path_), expected_total);
    EXPECT_TRUE(logger.verifyChainIntegrity());

    const auto report = logger.generateComplianceReport(
        std::chrono::system_clock::now() - std::chrono::hours(1),
        std::chrono::system_clock::now() + std::chrono::hours(1));
    EXPECT_EQ(report.total_events, expected_total);
    EXPECT_EQ(report.key_management_events, expected_total);
    EXPECT_EQ(report.event_counts_by_type.value("KEY_ROTATED", 0), kThreads * kEventsPerThread);
}

TEST_F(AuditWaveCProductionTest, RecoveryAfterPartialLogTruncationDetectsTamper) {
    auto logger = makeLogger();

    for (int i = 0; i < 20; ++i) {
        logger.logEvent(makeEvent("SUSPICIOUS_ACTIVITY",
                                  "anomaly_detector",
                                  "/query/" + std::to_string(i),
                                  "flag",
                                  "ISO27001,NIS2",
                                  "HIGH"));
    }

    auto lines = readLines(log_path_);
    ASSERT_GE(lines.size(), 10u);
    lines.erase(lines.begin() + 5);
    writeLines(log_path_, lines);

    auto verifier = makeLogger();
    EXPECT_FALSE(verifier.verifyChainIntegrity());
}

TEST_F(AuditWaveCProductionTest, VerifiesExistingChainAndDetectsModifiedPayload) {
    nlohmann::json first = {
        {"chain_entry", 1},
        {"payload", {{"data", {{"action", "read"}}}, {"type", "plaintext"}}},
        {"prev_hash", std::string(64, '0')},
        {"ts", 1}
    };
    const nlohmann::json second = {
        {"chain_entry", 2},
        {"prev_hash", "43dad5f825821b99fc7b2f57c9f7253e54785217cd69d774955ca25ea03e0076"},
        {"ts", 2}
    };
    writeLines(log_path_, {first.dump(), second.dump()});
    auto logger = makeLogger();
    ASSERT_TRUE(logger.verifyChainIntegrity());

    first["payload"]["data"]["action"] = "write";
    writeLines(log_path_, {first.dump(), second.dump()});
    EXPECT_FALSE(logger.verifyChainIntegrity());

    const auto report = logger.generateComplianceReport(
        std::chrono::system_clock::time_point::min(),
        std::chrono::system_clock::time_point::max());
    EXPECT_FALSE(report.chain_intact);
    EXPECT_EQ(report.total_events, 2u);
}

TEST_F(AuditWaveCProductionTest, ComplianceExportReturnsMatchingReportAndEntries) {
    auto logger = makeLogger();
    constexpr int kEvents = 4;
    for (int i = 0; i < kEvents; ++i) {
        logger.logEvent(makeEvent("DATA_READ", "auditor", "/record/" + std::to_string(i),
                                  "read"));
    }

    const auto from = std::chrono::system_clock::time_point::min();
    const auto to = std::chrono::system_clock::time_point::max();
    const auto combined = logger.generateComplianceReportWithEntries(from, to);
    const auto report = logger.generateComplianceReport(from, to);
    AuditLogger::SearchQuery query;
    query.from = from;
    query.to = to;
    const auto entries = logger.searchEntries(query);

    EXPECT_TRUE(combined.report.chain_intact);
    EXPECT_EQ(combined.report.total_events, kEvents);
    EXPECT_EQ(combined.report.total_events, report.total_events);
    ASSERT_EQ(combined.entries.size(), entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        EXPECT_EQ(combined.entries[i].entry_number, entries[i].entry_number);
        EXPECT_EQ(combined.entries[i].timestamp, entries[i].timestamp);
        EXPECT_EQ(combined.entries[i].record, entries[i].record);
    }
}

TEST_F(AuditWaveCProductionTest, HighVolumeExportHandlesSustainedLoad) {
    auto logger = makeLogger();
    constexpr int kTotalEvents = 10000;
    constexpr int kWriterThreads = 4;
    constexpr int kEventsPerWriter = kTotalEvents / kWriterThreads;

    auto start_time = std::chrono::steady_clock::now();
    std::vector<std::thread> writers;
    writers.reserve(kWriterThreads);

    for (int thread_index = 0; thread_index < kWriterThreads; ++thread_index) {
        writers.emplace_back([&logger, thread_index]() {
            for (int event_index = 0; event_index < kEventsPerWriter; ++event_index) {
                logger.logEvent(makeEvent("DATA_WRITE",
                                          "user_" + std::to_string(thread_index),
                                          "/query/" + std::to_string(event_index),
                                          "execute",
                                          "ISO27001,GDPR",
                                          "MEDIUM"));
            }
        });
    }

    for (auto& writer : writers) {
        writer.join();
    }

    std::size_t exported_count = 0;
    const auto [exported, retries] = exportPersistedEntries(
        logger,
        [&exported_count](const nlohmann::json& record) {
            const bool ok = !record.is_null();
            if (ok) {
                ++exported_count;
            }
            return ok;
        },
        0);

    const auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_time).count();

    EXPECT_EQ(countNonEmptyLines(log_path_), static_cast<std::size_t>(kTotalEvents));
    EXPECT_EQ(exported, static_cast<std::size_t>(kTotalEvents));
    EXPECT_EQ(exported_count, static_cast<std::size_t>(kTotalEvents));
    EXPECT_EQ(retries, 0u);
    EXPECT_TRUE(logger.verifyChainIntegrity());
    EXPECT_GT(duration_ms, 0);
}

TEST_F(AuditWaveCProductionTest, ExportQueueBoundedGrowthUnderBackpressure) {
    AuditLoggerConfig cfg = makeConfig(log_path_, chain_state_path_);
    cfg.max_queued_events = 64;
    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       cfg);

    for (int i = 0; i < 64; ++i) {
        logger.logEvent(makeEvent("BULK_EXPORT",
                                  "load_generator",
                                  "/export/" + std::to_string(i),
                                  "export",
                                  "ISO27001,GDPR",
                                  "MEDIUM"));
    }

    const auto before = readLines(log_path_);
    ASSERT_EQ(before.size(), cfg.max_queued_events);
    const auto state_before = logger.getChainState();
    logger.logEvent(makeEvent("BULK_EXPORT", "load_generator",
                              "/export/overflow", "export"));

    EXPECT_EQ(readLines(log_path_), before);
    EXPECT_EQ(logger.getChainState(), state_before);
    EXPECT_TRUE(logger.verifyChainIntegrity());
}

TEST_F(AuditWaveCProductionTest, FailedAppendDoesNotAdvanceChain) {
    const auto blocking_file = tmp_dir_ / "blocked";
    {
        std::ofstream file(blocking_file);
        ASSERT_TRUE(file.good());
    }

    auto config = makeConfig(blocking_file / "audit.jsonl", chain_state_path_);
    AuditLogger logger({}, {}, std::move(config));
    const auto before = logger.getChainState();
    logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read"));
    EXPECT_EQ(logger.getChainState(), before);
    EXPECT_FALSE(fs::exists(chain_state_path_));

    ASSERT_TRUE(fs::remove(blocking_file));
    logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read"));
    EXPECT_EQ(logger.getChainState().value("entry_count", 0u), 1u);
    EXPECT_TRUE(logger.verifyChainIntegrity());
}

TEST_F(AuditWaveCProductionTest, ConcurrentWritersPreserveChainOrder) {
    auto logger = makeLogger();
    std::vector<std::thread> writers;
    for (int thread = 0; thread < 4; ++thread) {
        writers.emplace_back([&logger, thread]() {
            for (int event = 0; event < 8; ++event) {
                logger.logEvent(makeEvent("AUDIT_TEST", "writer",
                                          std::to_string(thread * 8 + event), "write"));
            }
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }

    EXPECT_EQ(countNonEmptyLines(log_path_), 32u);
    EXPECT_EQ(logger.getChainState().value("entry_count", 0u), 32u);
    EXPECT_TRUE(logger.verifyChainIntegrity());
}

TEST_F(AuditWaveCProductionTest, InvalidMirrorPathDoesNotAppendPrimaryRecord) {
    const auto blocking_file = tmp_dir_ / "blocked-mirror";
    {
        std::ofstream file(blocking_file);
        ASSERT_TRUE(file.good());
    }

    auto config = makeConfig(log_path_, chain_state_path_);
    config.secondary_log_path = (blocking_file / "mirror.jsonl").string();
    AuditLogger logger({}, {}, std::move(config));
    const auto before = logger.getChainState();
    logger.logEvent(makeEvent("AUDIT_TEST", "tester", "resource", "read"));

    EXPECT_FALSE(fs::exists(log_path_));
    EXPECT_EQ(logger.getChainState(), before);
}

TEST_F(AuditWaveCProductionTest, ExportRetryLogicHandlesTransientFailures) {
    auto logger = makeLogger();
    constexpr int kTestEvents = 1000;
    std::atomic<int> transient_failures{0};

    for (int i = 0; i < kTestEvents; ++i) {
        logger.logEvent(makeEvent("DATA_WRITE",
                                  "retry_tester",
                                  "/retry/" + std::to_string(i),
                                  "export",
                                  "ISO27001,GDPR",
                                  "MEDIUM"));
    }

    std::atomic<int> call_count{0};
    const auto [exported, retries] = exportPersistedEntries(
        logger,
        [&call_count, &transient_failures](const nlohmann::json&) {
            const int current = ++call_count;
            if (current % 10 == 0) {
                ++transient_failures;
                return false;
            }
            return true;
        },
        2);

    EXPECT_GT(transient_failures.load(), 0);
    EXPECT_GT(retries, 0u);
    EXPECT_EQ(exported, static_cast<std::size_t>(kTestEvents));
}

TEST_F(AuditWaveCProductionTest, AuditEventsTaggedWithComplianceFrameworks) {
    auto logger = makeLogger();

    logger.logEvent(makeEvent("KEY_ROTATED",
                              "compliance_officer",
                              "/access/policy",
                              "modify",
                              "ISO27001,ISO27018",
                              "LOW"));
    logger.logEvent(makeEvent("PII_ACCESSED",
                              "data_subject",
                              "/pii/user123",
                              "delete",
                              "GDPR,CCPA",
                              "HIGH"));
    logger.logEvent(makeEvent("UNAUTHORIZED_ACCESS",
                              "security_team",
                              "/incident/IR-2026-001",
                              "investigate",
                              "BSIC5,NIS2",
                              "HIGH"));

    const auto entries = logger.enumerateEntries();
    ASSERT_EQ(entries.size(), 3u);

    const auto first_payload = decodePayload(entries[0].record);
    const auto second_payload = decodePayload(entries[1].record);
    const auto third_payload = decodePayload(entries[2].record);

    EXPECT_NE(first_payload.value("compliance_tags", std::string{}).find("ISO27001"), std::string::npos);
    EXPECT_NE(second_payload.value("compliance_tags", std::string{}).find("GDPR"), std::string::npos);
    EXPECT_NE(third_payload.value("compliance_tags", std::string{}).find("BSIC5"), std::string::npos);
}

TEST_F(AuditWaveCProductionTest, SecurityEventTrailsAreAuditableAndTraceable) {
    auto logger = makeLogger();

    logger.logSecurityEvent(SecurityEventType::KEY_ROTATED,
                            "key_manager",
                            "/hsm/key/prod_master");
    logger.logSecurityEvent(SecurityEventType::POLICY_UPDATED,
                            "security_admin",
                            "/policy/access_control");
    logger.logSecurityEvent(SecurityEventType::UNAUTHORIZED_ACCESS,
                            "anomaly_detector",
                            "/query/suspicious");

    const auto report = logger.generateComplianceReport(
        std::chrono::system_clock::now() - std::chrono::hours(1),
        std::chrono::system_clock::now() + std::chrono::hours(1));
    const auto unauthorized = logger.searchEntries(AuditLogger::SearchQuery{
        .from = std::nullopt,
        .to = std::nullopt,
        .user_id = "anomaly_detector",
        .action = "UNAUTHORIZED_ACCESS",
        .resource_prefix = "/query",
        .max_results = 0
    });

    EXPECT_TRUE(logger.verifyChainIntegrity());
    EXPECT_EQ(report.total_events, 3u);
    EXPECT_EQ(report.key_management_events, 1u);
    EXPECT_EQ(report.security_events, 3u);
    ASSERT_EQ(unauthorized.size(), 1u);
    EXPECT_EQ(decodePayload(unauthorized.front().record).value("event_type", std::string{}),
              "UNAUTHORIZED_ACCESS");
}

} // namespace
