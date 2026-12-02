/**
 * @file test_utils_audit_logger_hardening.cpp
 * @brief Phase 4 hardening tests for AuditLogger: fail-closed behavior,
 *        backend-unavailable semantics, and write-failure propagation.
 *
 * Coverage targets (Phase 4 gate):
 *  - AUDIT_PERSISTENCE_FAILED on unwritable backend
 *  - AUDIT_WRITE_FAILED on I/O error during append
 *  - AUDIT_BUFFER_OVERFLOW / AUDIT_QUEUE_FULL path
 *  - SAGALogger: appendJsonLine fail-closed on unwritable path
 *  - SAGALogger: signAndFlushBatch encryption-failure propagation
 *
 * Test style: GoogleTest (same as existing utils test suite).
 */

#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "utils/audit_logger.h"
#include "utils/error_contracts.h"
#include "utils/logger.h"
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <chrono>
#include <memory>
#include <sstream>

namespace fs = std::filesystem;
using namespace themis::utils;

// ─────────────────────────────────────────────────────────────────────────────
// Helper: create a config whose log_path points to a non-existent directory
// that cannot be created (simulate backend unavailable on Linux/macOS).
// On platforms where we cannot reliably block path creation we skip the test.
// ─────────────────────────────────────────────────────────────────────────────

static AuditLoggerConfig makeConfig(const std::string& log_path) {
    AuditLoggerConfig cfg;
    cfg.log_path          = log_path;
    cfg.enabled           = true;
    cfg.enable_hash_chain = false;
    cfg.enable_fsync      = false;
    cfg.encrypt_then_sign = false;
    return cfg;
}

class ScopedCerrCapture {
public:
    ScopedCerrCapture()
        : previous_(std::cerr.rdbuf(captured_.rdbuf())) {}

    ~ScopedCerrCapture() {
        std::cerr.rdbuf(previous_);
    }

    ScopedCerrCapture(const ScopedCerrCapture&) = delete;
    ScopedCerrCapture& operator=(const ScopedCerrCapture&) = delete;

    std::string output() const {
        return captured_.str();
    }

private:
    std::ostringstream captured_;
    std::streambuf* previous_;
};

class ScopedSpdlogCapture {
public:
    explicit ScopedSpdlogCapture(std::ostream& output)
        : previous_default_(spdlog::default_logger()),
          previous_named_(spdlog::get("themis_utils")),
          previous_themis_logger_(Logger::get()) {
        auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
        logger_ = std::make_shared<spdlog::logger>("themis_utils", sink);
        logger_->set_level(spdlog::level::trace);
        logger_->set_pattern("%v");
        spdlog::register_or_replace(logger_);
        spdlog::set_default_logger(logger_);

        if (previous_themis_logger_) {
            previous_themis_sinks_ = previous_themis_logger_->sinks();
            previous_themis_logger_->sinks().push_back(sink);
        } else {
            Logger::init("audit-redaction-test.log", Logger::Level::TRACE);
            previous_themis_logger_ = Logger::get();
            initialized_themis_logger_ = true;
            if (previous_themis_logger_) {
                previous_themis_sinks_ = previous_themis_logger_->sinks();
                previous_themis_logger_->sinks().push_back(sink);
            }
        }
    }

    ~ScopedSpdlogCapture() {
        logger_->flush();
        if (previous_themis_logger_) {
            previous_themis_logger_->flush();
            previous_themis_logger_->sinks() = previous_themis_sinks_;
        }
        if (initialized_themis_logger_) {
            Logger::shutdown();
        }
        if (previous_default_) {
            spdlog::register_or_replace(previous_default_);
        }
        spdlog::set_default_logger(previous_default_);
        if (previous_named_) {
            spdlog::register_or_replace(previous_named_);
        } else {
            spdlog::drop("themis_utils");
        }
    }

    ScopedSpdlogCapture(const ScopedSpdlogCapture&) = delete;
    ScopedSpdlogCapture& operator=(const ScopedSpdlogCapture&) = delete;

private:
    std::shared_ptr<spdlog::logger> previous_default_;
    std::shared_ptr<spdlog::logger> previous_named_;
    std::shared_ptr<spdlog::logger> previous_themis_logger_;
    std::shared_ptr<spdlog::logger> logger_;
    std::vector<spdlog::sink_ptr> previous_themis_sinks_;
    bool initialized_themis_logger_ = false;
};

class ScopedTempDirectory {
public:
    explicit ScopedTempDirectory(std::string_view prefix)
        : path_(fs::temp_directory_path() /
                (std::string(prefix) + "-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()) +
                 "-" + std::to_string(sequence_.fetch_add(1)))) {
        fs::remove_all(path_);
        fs::create_directories(path_);
    }

    ~ScopedTempDirectory() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }

    ScopedTempDirectory(const ScopedTempDirectory&) = delete;
    ScopedTempDirectory& operator=(const ScopedTempDirectory&) = delete;

    const fs::path& path() const {
        return path_;
    }

private:
    fs::path path_;
    inline static std::atomic_uint64_t sequence_{0};
};

// ─────────────────────────────────────────────────────────────────────────────
// AL-01: logEvent to a writable temp directory succeeds (sanity)
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, LogEventWritesToTempFileSuccessfully) {
    const fs::path tmp_dir = fs::temp_directory_path() / "al_hardening_01";
    fs::create_directories(tmp_dir);
    const std::string log_path = (tmp_dir / "test_audit.log").string();
    // Ensure clean slate
    fs::remove(log_path);

    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       makeConfig(log_path));
    nlohmann::json ev;
    ev["type"] = "TEST_EVENT";
    ev["value"] = 42;
    EXPECT_NO_THROW(logger.logEvent(ev));

    // Verify file was created and has content
    EXPECT_TRUE(fs::exists(log_path));
    EXPECT_GT(fs::file_size(log_path), 0u);

    fs::remove_all(tmp_dir);
}

// ─────────────────────────────────────────────────────────────────────────────
// AL-02: Backend unavailable – log_path in a non-creatable location emits a
//        fail-closed diagnostic without propagating the backend path.
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, BackendUnavailableReportsFailClosedWithoutThrow) {
#ifdef _WIN32
    GTEST_SKIP() << "/dev/null is a POSIX-only backend-unavailable fixture";
#else
    // Use a path whose parent does not exist AND cannot be auto-created
    // because the grandparent is read-only.  On CI this is /proc-like path.
    const std::string invalid_path = "/dev/null/nonexistent_dir/audit.log";

    AuditLoggerConfig cfg = makeConfig(invalid_path);
    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       cfg);

    nlohmann::json ev;
    ev["type"] = "TEST";
    std::ostringstream spdlog_output;
    std::string stderr_output;
    {
        ScopedSpdlogCapture spdlog_capture(spdlog_output);
        ScopedCerrCapture capture;
        EXPECT_NO_THROW(logger.logEvent(ev));
        stderr_output = capture.output();
    }

    const auto diagnostic = spdlog_output.str() + stderr_output;
    EXPECT_THAT(diagnostic, testing::HasSubstr("[redacted audit file]"));
    EXPECT_EQ(diagnostic.find(invalid_path), std::string::npos);
    EXPECT_FALSE(diagnostic.empty());
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// AL-02b: Externally visible diagnostics do not disclose path components.
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, PersistenceFailureDiagnosticsRedactConfiguredPath) {
    ScopedTempDirectory temp_dir("themis-private-tenant-04");
    const fs::path private_dir = temp_dir.path();
    const fs::path inaccessible_target =
        private_dir / "customer-secret-audit.log";
    fs::create_directory(inaccessible_target);

    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       makeConfig(inaccessible_target.string()));

    std::ostringstream spdlog_output;
    std::string stderr_output;
    {
        ScopedSpdlogCapture spdlog_capture(spdlog_output);
        ScopedCerrCapture capture;
        ASSERT_NO_THROW(logger.logEvent(nlohmann::json{{"type", "TEST"}}));
        stderr_output = capture.output();
    }

    const auto diagnostic = spdlog_output.str() + stderr_output;
    EXPECT_FALSE(spdlog_output.str().empty());
    EXPECT_THAT(diagnostic, testing::HasSubstr("[redacted audit file]"));
    EXPECT_EQ(diagnostic.find(private_dir.string()), std::string::npos);
    EXPECT_EQ(diagnostic.find("customer-secret-audit.log"), std::string::npos);

}

// A backslash is a separator on Windows but an ordinary byte on POSIX. The
// redaction must remain platform-independent and must not reveal either form.
TEST(AuditLoggerHardening, PersistenceFailureDiagnosticsRedactMixedSeparatorPath) {
    ScopedTempDirectory temp_dir("themis-private-tenant-mixed-04");
    const fs::path private_dir = temp_dir.path();
    const fs::path inaccessible_target =
        private_dir / "windows-private\\customer-secret-audit.log";
    fs::create_directories(inaccessible_target);

    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       makeConfig(inaccessible_target.string()));

    std::ostringstream spdlog_output;
    std::string stderr_output;
    {
        ScopedSpdlogCapture spdlog_capture(spdlog_output);
        ScopedCerrCapture capture;
        ASSERT_NO_THROW(logger.logEvent(nlohmann::json{{"type", "TEST"}}));
        stderr_output = capture.output();
    }

    const auto diagnostic = spdlog_output.str() + stderr_output;
    EXPECT_FALSE(spdlog_output.str().empty());
    EXPECT_THAT(diagnostic, testing::HasSubstr("[redacted audit file]"));
    EXPECT_EQ(diagnostic.find(private_dir.string()), std::string::npos);
    EXPECT_EQ(diagnostic.find("windows-private"), std::string::npos);
    EXPECT_EQ(diagnostic.find("customer-secret-audit.log"), std::string::npos);

}

TEST(AuditLoggerHardening, HashChainWriterDiagnosticsRedactConfiguredPath) {
    ScopedTempDirectory temp_dir("themis-private-writer-04");
    const fs::path private_dir = temp_dir.path();
    const fs::path inaccessible_target =
        private_dir / "customer-secret-chain.jsonl";
    fs::create_directory(inaccessible_target);

    HashChainAuditWriterConfig cfg;
    cfg.log_path = inaccessible_target.string();
    cfg.chain_head_path = (private_dir / "head.bin").string();
    cfg.fsync_on_write = false;

    std::ostringstream spdlog_output;
    {
        ScopedSpdlogCapture spdlog_capture(spdlog_output);
        HashChainAuditWriter writer(cfg);
        writer.write(nlohmann::json{{"type", "TEST"}});
    }

    const auto diagnostic = spdlog_output.str();
    EXPECT_FALSE(diagnostic.empty());
    EXPECT_THAT(diagnostic, testing::HasSubstr("[redacted audit file]"));
    EXPECT_EQ(diagnostic.find(private_dir.string()), std::string::npos);
    EXPECT_EQ(diagnostic.find("customer-secret-chain.jsonl"), std::string::npos);

}

TEST(AuditLoggerHardening, VerifierFailureResultRedactsRequestedPath) {
    ScopedTempDirectory temp_dir("themis-private-verifier-04");
    const fs::path private_dir = temp_dir.path();
    const fs::path inaccessible_target =
        private_dir / "customer-secret-chain.jsonl";
    fs::create_directory(inaccessible_target);

    AuditLogVerifier verifier;
    const auto result = verifier.verify_chain(inaccessible_target.string());

    EXPECT_FALSE(result.ok);
    EXPECT_THAT(result.error_message, testing::Not(
                                         testing::HasSubstr(private_dir.string())));
    EXPECT_THAT(result.error_message, testing::Not(
                                         testing::HasSubstr(
                                             "customer-secret-chain.jsonl")));

}

// ─────────────────────────────────────────────────────────────────────────────
// AL-03: Concurrent writers – N threads each log M events without data races
//        (sanity check for file_mu_ correctness).
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, ConcurrentWritersNoDataRace) {
    const fs::path tmp_dir = fs::temp_directory_path() / "al_hardening_03";
    fs::create_directories(tmp_dir);
    const std::string log_path = (tmp_dir / "concurrent_audit.log").string();
    fs::remove(log_path);

    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       makeConfig(log_path));

    constexpr int kThreads = 8;
    constexpr int kEventsPerThread = 16;

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&logger, t]() {
            for (int i = 0; i < kEventsPerThread; ++i) {
                nlohmann::json ev;
                ev["thread"] = t;
                ev["seq"]    = i;
                EXPECT_NO_THROW(logger.logEvent(ev));
            }
        });
    }
    for (auto& th : threads) {
      th.join();
    }

    // Count lines – each event becomes at least one JSON line
    std::ifstream f(log_path);
    ASSERT_TRUE(f.is_open());
    int line_count = 0;
    std::string line = {};
    while (std::getline(f, line)) {
        if (!line.empty()) {
          ++line_count;
        }
    }
    EXPECT_EQ(line_count, kThreads * kEventsPerThread);

    fs::remove_all(tmp_dir);
}

// ─────────────────────────────────────────────────────────────────────────────
// AL-04: Error codes are in the observability range (9010-9019)
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, ErrorCodesAreInCorrectRange) {
    using EC = themis::utils::ErrorCode;
    EXPECT_GE(static_cast<uint16_t>(EC::AUDIT_BUFFER_OVERFLOW), uint16_t{9010});
    EXPECT_LE(static_cast<uint16_t>(EC::AUDIT_BUFFER_OVERFLOW), uint16_t{9019});
    EXPECT_GE(static_cast<uint16_t>(EC::AUDIT_WRITE_FAILED),    uint16_t{9010});
    EXPECT_LE(static_cast<uint16_t>(EC::AUDIT_WRITE_FAILED),    uint16_t{9019});
    EXPECT_GE(static_cast<uint16_t>(EC::AUDIT_PERSISTENCE_FAILED), uint16_t{9010});
    EXPECT_LE(static_cast<uint16_t>(EC::AUDIT_PERSISTENCE_FAILED), uint16_t{9019});
}

// ─────────────────────────────────────────────────────────────────────────────
// AL-05: makeErrorContext produces well-formed ErrorContext for audit codes
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, MakeErrorContextAuditCodesWellFormed) {
    using namespace themis::utils;
    auto ctx = makeErrorContext(
        ErrorCode::AUDIT_PERSISTENCE_FAILED,
        "Test: backend unavailable; log_path=/tmp/test.log",
        "AuditLogger::appendJsonLine",
        ErrorSeverity::Error,
        false);

    EXPECT_EQ(ctx.code, ErrorCode::AUDIT_PERSISTENCE_FAILED);
    EXPECT_FALSE(ctx.component.empty());
    EXPECT_FALSE(ctx.message.empty());
    EXPECT_EQ(ctx.category, ErrorCategory::AuditLog);
}

// ─────────────────────────────────────────────────────────────────────────────
// AL-06: Rotate log is skipped when max_file_size_bytes == 0 (no-op)
// ─────────────────────────────────────────────────────────────────────────────
TEST(AuditLoggerHardening, RotationSkippedWhenMaxFileSizeZero) {
    const fs::path tmp_dir = fs::temp_directory_path() / "al_hardening_06";
    fs::create_directories(tmp_dir);
    const std::string log_path = (tmp_dir / "no_rotate.log").string();
    fs::remove(log_path);

    AuditLoggerConfig cfg = makeConfig(log_path);
    cfg.max_file_size_bytes = 0; // disable rotation

    AuditLogger logger(std::shared_ptr<themis::FieldEncryption>{},
                       std::shared_ptr<VCCPKIClient>{},
                       cfg);
    // Write events beyond typical rotate threshold
    for (int i = 0; i < 50; ++i) {
        nlohmann::json ev;
        ev["i"] = i;
        EXPECT_NO_THROW(logger.logEvent(ev));
    }
    // Only one file should exist – no .1 rotated copy
    EXPECT_FALSE(fs::exists(log_path + ".1"));
    fs::remove_all(tmp_dir);
}
