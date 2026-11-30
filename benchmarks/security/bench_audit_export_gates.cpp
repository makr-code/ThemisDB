/**
 * @file bench_audit_export_gates.cpp
 * @brief Benchmark and performance gate validation for audit export reliability.
 *
 * Measures and validates that audit export operations meet production requirements:
 *   - Export rate: ≥10,000 events/sec (p99)
 *   - Export latency: ≤500ms per 1000-event batch (p99)
 *   - Local file destination recovery after an export failure: ≤2s (p99)
 *
 * Gate manifests are written to a unique directory under benchmarks/wave9.
 */

#include <benchmark/benchmark.h>
#include "security/security_evidence_collector.h"
#include "security/mock_key_provider.h"
#include "security/rbac.h"
#include "utils/audit_logger.h"
#include "../benchmark_cleanup.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <vector>

using namespace themis;
using namespace themis::security;
namespace fs = std::filesystem;

// ============================================================================
// Benchmark Fixtures & Helpers
// ============================================================================

static std::shared_ptr<MockKeyProvider> make_provider() {
    auto p = std::make_shared<MockKeyProvider>();
    p->createKey("bench_key", 1);
    return p;
}

static std::unique_ptr<RBAC> make_rbac() {
    RBACConfig cfg;
    cfg.use_builtin_roles = false;

    auto rbac = std::make_unique<RBAC>(cfg);

    Role reader;
    reader.name = "reader";
    reader.permissions = {{"data", "read"}};
    rbac->addRole(reader);

    Role admin;
    admin.name = "admin";
    admin.permissions = {{"*", "*"}};
    rbac->addRole(admin);

    return rbac;
}

static constexpr size_t kAuditEvents = 1000;

static size_t nearestRankPercentileIndex(size_t sample_count, double percentile) {
    const auto rank = static_cast<size_t>(std::ceil(percentile * sample_count));
    return std::min(sample_count - 1, rank - 1);
}

struct AuditFixture {
    themis::bench::ScopedBenchmarkDirectory directory{fs::temp_directory_path(), "bench_audit"};
    std::shared_ptr<MockKeyProvider> provider = make_provider();
    std::unique_ptr<RBAC> rbac = make_rbac();
    utils::AuditLogger logger;
    SecurityEvidenceCollector collector;
    std::chrono::system_clock::time_point from;
    std::chrono::system_clock::time_point to;

    static utils::AuditLoggerConfig loggerConfig(const fs::path& path) {
        utils::AuditLoggerConfig cfg;
        cfg.log_path = (path / "audit.jsonl").string();
        cfg.chain_state_file = (path / "chain.json").string();
        cfg.encrypt_then_sign = false;
        return cfg;
    }

    AuditFixture()
        : logger(nullptr, nullptr, loggerConfig(directory.path())),
          collector(SecurityEvidenceCollector::Config{}, provider, rbac.get(), &logger),
          from(std::chrono::system_clock::now() - std::chrono::hours(1)) {
        for (size_t i = 0; i < kAuditEvents; ++i) {
            logger.logEvent({{"action", "DATA_READ"}, {"user", "benchmark"}, {"seq", i}});
        }
        logger.flush();
        to = std::chrono::system_clock::now() + std::chrono::seconds(1);
    }

    bool valid(const SecurityEvidenceBundle& bundle) const {
        return bundle.audit_log.total_events == kAuditEvents &&
               bundle.audit_log.entries.size() == kAuditEvents &&
               bundle.audit_log.chain_intact;
    }

    bool matchesFile(const std::string& path, const SecurityEvidenceBundle& bundle) const {
        std::ifstream in(path);
        if (!in) {
            return false;
        }
        const auto json = nlohmann::json::parse(in, nullptr, false);
        return json.is_object() && json.contains("audit_log") &&
               json["audit_log"] == bundle.audit_log.toJson();
    }
};

// Global gate manifest for results collection
struct GateManifest {
    struct Gate {
        std::string name = {};
        std::string metric = {};
        double target_value = 0.0;
        double actual_value = 0.0;
        bool measured = true;
        std::string unit = {};
        bool passed = false;

        nlohmann::json toJson() const {
            nlohmann::json j;
            j["name"] = name;
            j["metric"] = metric;
            j["target_value"] = target_value;
            j["actual_value"] = measured ? nlohmann::json(actual_value) : nlohmann::json(nullptr);
            j["unit"] = unit;
            j["passed"] = passed;
            return j;
        }
    };

    std::vector<Gate> gates;
    mutable std::mutex mu;
    bool case_failed = false;

    void addGate(const Gate& gate) {
        std::lock_guard<std::mutex> lock(mu);
        gates.push_back(gate);
    }

    void markFailure() {
        std::lock_guard<std::mutex> lock(mu);
        case_failed = true;
    }

    nlohmann::json toJson() const {
        std::lock_guard<std::mutex> lock(mu);
        nlohmann::json j = nlohmann::json::array();
        for (const auto& g : gates) {
            j.push_back(g.toJson());
        }
        return j;
    }

    void writeToFile(const fs::path& path) const {
        std::ofstream out;
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.open(path);
        out << toJson().dump(2);
        out.close();
    }
};

static GateManifest g_gate_manifest;

static void failCase(benchmark::State& state, const char* message) {
    g_gate_manifest.markFailure();
    state.SkipWithError(message);
}

// ============================================================================
// Benchmark: Basic Export Latency
// ============================================================================

void BenchmarkExportLatency(benchmark::State& state) {
    AuditFixture fixture;

    std::vector<uint64_t> latencies;

    size_t file_count = 0;
    for (auto _ : state) {
        const auto path = (fixture.directory.path() /
                           ("latency_" + std::to_string(file_count++) + ".json")).string();
        auto start = std::chrono::steady_clock::now();
        auto bundle = fixture.collector.collect(fixture.from, fixture.to);
        const bool exported = fixture.collector.exportToFile(bundle, path);
        auto end = std::chrono::steady_clock::now();
        if (!exported || !fixture.valid(bundle)) {
            failCase(state, "Audit export failed or did not contain 1000 intact events");
            return;
        }
        if (file_count == 1) {
            state.PauseTiming();
            const bool matches = fixture.matchesFile(path, bundle);
            state.ResumeTiming();
            if (!matches) {
                failCase(state, "Audit export file did not match the collected events");
                return;
            }
        }

        uint64_t latency = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
        latencies.push_back(latency);
    }

    // Compute statistics
    if (!latencies.empty()) {
        std::sort(latencies.begin(), latencies.end());

        const auto p50_idx = latencies.size() / 2;
        const auto p95_idx = nearestRankPercentileIndex(latencies.size(), 0.95);
        const auto p99_idx = nearestRankPercentileIndex(latencies.size(), 0.99);

        uint64_t p50 = latencies[p50_idx];
        uint64_t p95 = latencies[p95_idx];
        uint64_t p99 = latencies[p99_idx];

        // Target: ≤500ms per export (p99)
        // Note: p99 is in microseconds; convert to ms for comparison
        double p99_ms = static_cast<double>(p99) / 1000.0;

        // Log results
        state.counters["p50_us"] = p50;
        state.counters["p95_us"] = p95;
        state.counters["p99_us"] = p99;
        state.counters["p99_ms"] = p99_ms;

        GateManifest::Gate gate;
        gate.name = "audit_export_latency_p99";
        gate.metric = "export_latency_p99_ms";
        gate.target_value = 500.0;
        gate.actual_value = p99_ms;
        gate.unit = "ms";
        gate.passed = (p99_ms <= 500.0);

        g_gate_manifest.addGate(gate);
    }
}

BENCHMARK(BenchmarkExportLatency)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(100)
    ->Name("AuditExportLatency");

// ============================================================================
// Benchmark: Export Rate (events per second)
// ============================================================================

void BenchmarkExportRate(benchmark::State& state) {
    AuditFixture fixture;
    std::vector<double> latencies_s;
    std::vector<double> collect_ms;
    std::vector<double> file_ms;

    size_t file_count = 0;
    for (auto _ : state) {
        const auto path = (fixture.directory.path() /
                           ("rate_" + std::to_string(file_count++) + ".json")).string();
        auto start = std::chrono::steady_clock::now();
        auto bundle = fixture.collector.collect(fixture.from, fixture.to);
        auto collected = std::chrono::steady_clock::now();
        const bool exported = fixture.collector.exportToFile(bundle, path);
        auto end = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(end - start).count();
        if (!exported || !fixture.valid(bundle) || seconds <= 0.0) {
            failCase(state, "Audit export failed, was incomplete, or had invalid duration");
            return;
        }
        if (file_count == 1) {
            state.PauseTiming();
            const bool matches = fixture.matchesFile(path, bundle);
            state.ResumeTiming();
            if (!matches) {
                failCase(state, "Audit export file did not match the collected events");
                return;
            }
        }
        latencies_s.push_back(seconds);
        collect_ms.push_back(std::chrono::duration<double, std::milli>(collected - start).count());
        file_ms.push_back(std::chrono::duration<double, std::milli>(end - collected).count());
    }

    if (!latencies_s.empty()) {
        std::sort(latencies_s.begin(), latencies_s.end());
        const auto p99_idx = nearestRankPercentileIndex(latencies_s.size(), 0.99);
        const double events_per_sec = static_cast<double>(kAuditEvents) / latencies_s[p99_idx];
        std::sort(collect_ms.begin(), collect_ms.end());
        std::sort(file_ms.begin(), file_ms.end());

        state.counters["events_per_sec"] = events_per_sec;
        state.counters["collect_p99_ms"] = collect_ms[p99_idx];
        state.counters["file_p99_ms"] = file_ms[p99_idx];

        utils::AuditLogger::SearchQuery query;
        query.from = fixture.from;
        query.to = fixture.to;
        const auto profile_bundle = fixture.collector.collect(fixture.from, fixture.to);
        if (!fixture.valid(profile_bundle)) {
            failCase(state, "Audit profiling bundle did not contain 1000 intact events");
            return;
        }
        constexpr int profile_samples = 5;
        double verify_ms = 0;
        double report_ms = 0;
        double search_ms = 0;
        double copy_ms = 0;
        double config_ms = 0;
        double json_ms = 0;
        for (int i = 0; i < profile_samples; ++i) {
            auto start = std::chrono::steady_clock::now();
            const bool intact = fixture.logger.verifyChainIntegrity();
            auto end = std::chrono::steady_clock::now();
            if (!intact) {
                failCase(state, "Audit profiling detected a broken chain");
                return;
            }
            verify_ms += std::chrono::duration<double, std::milli>(end - start).count();
            start = std::chrono::steady_clock::now();
            const auto report = fixture.logger.generateComplianceReport(fixture.from, fixture.to);
            end = std::chrono::steady_clock::now();
            if (!report.chain_intact || report.total_events != kAuditEvents) {
                failCase(state, "Audit profiling report was incomplete");
                return;
            }
            report_ms += std::chrono::duration<double, std::milli>(end - start).count();
            start = std::chrono::steady_clock::now();
            const auto entries = fixture.logger.searchEntries(query);
            end = std::chrono::steady_clock::now();
            if (entries.size() != kAuditEvents) {
                failCase(state, "Audit profiling search was incomplete");
                return;
            }
            search_ms += std::chrono::duration<double, std::milli>(end - start).count();
            start = std::chrono::steady_clock::now();
            std::vector<nlohmann::json> copied;
            copied.reserve(entries.size());
            for (const auto& entry : entries) {
                copied.push_back(entry.record);
            }
            benchmark::DoNotOptimize(copied);
            end = std::chrono::steady_clock::now();
            copy_ms += std::chrono::duration<double, std::milli>(end - start).count();
            query.action = "config_change";
            start = std::chrono::steady_clock::now();
            const auto config_entries = fixture.logger.searchEntries(query);
            end = std::chrono::steady_clock::now();
            if (!config_entries.empty()) {
                failCase(state, "Audit profiling found unexpected configuration events");
                return;
            }
            config_ms += std::chrono::duration<double, std::milli>(end - start).count();
            query.action.clear();
            start = std::chrono::steady_clock::now();
            benchmark::DoNotOptimize(profile_bundle.toJson().dump(2));
            end = std::chrono::steady_clock::now();
            json_ms += std::chrono::duration<double, std::milli>(end - start).count();
        }
        state.counters["profile_verify_mean_ms"] = verify_ms / profile_samples;
        state.counters["profile_report_mean_ms"] = report_ms / profile_samples;
        state.counters["profile_search_mean_ms"] = search_ms / profile_samples;
        state.counters["profile_copy_mean_ms"] = copy_ms / profile_samples;
        state.counters["profile_config_mean_ms"] = config_ms / profile_samples;
        state.counters["profile_json_mean_ms"] = json_ms / profile_samples;

        GateManifest::Gate gate;
        gate.name = "audit_export_rate_p99";
        gate.metric = "export_rate_events_per_sec_p99";
        gate.target_value = 10000.0;
        gate.actual_value = events_per_sec;
        gate.unit = "events/sec";
        gate.passed = (events_per_sec >= 10000.0);

        g_gate_manifest.addGate(gate);
    }
}

BENCHMARK(BenchmarkExportRate)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(100)
    ->Name("AuditExportRate");

// ============================================================================
// Benchmark: File Export Throughput
// ============================================================================

void BenchmarkFileExportThroughput(benchmark::State& state) {
    AuditFixture fixture;

    // Use a temporary directory for file operations
    themis::bench::ScopedBenchmarkDirectory tmp_dir(
        fs::temp_directory_path(), "bench_export_throughput");

    std::vector<uint64_t> latencies;

    int file_count = 0;
    for (auto _ : state) {
        auto bundle = fixture.collector.collect(fixture.from, fixture.to);
        if (!fixture.valid(bundle)) {
            failCase(state, "Audit export did not contain 1000 intact events");
            return;
        }
        std::string path = (tmp_dir.path() / ("export_" + std::to_string(file_count++) + ".json")).string();

        auto start = std::chrono::high_resolution_clock::now();
        if (!fixture.collector.exportToFile(bundle, path)) {
            failCase(state, "Audit benchmark file export failed");
            return;
        }
        auto end = std::chrono::high_resolution_clock::now();
        if (file_count == 1) {
            state.PauseTiming();
            const bool matches = fixture.matchesFile(path, bundle);
            state.ResumeTiming();
            if (!matches) {
                failCase(state, "Audit export file did not match the collected events");
                return;
            }
        }

        uint64_t latency = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
        latencies.push_back(latency);
    }

    if (!latencies.empty()) {
        std::sort(latencies.begin(), latencies.end());

        const auto p99_idx = nearestRankPercentileIndex(latencies.size(), 0.99);
        uint64_t p99 = latencies[p99_idx];
        double p99_ms = static_cast<double>(p99) / 1000.0;

        state.counters["p99_ms"] = p99_ms;

        GateManifest::Gate gate;
        gate.name = "audit_export_file_throughput_p99";
        gate.metric = "export_file_latency_p99_ms";
        gate.target_value = 500.0;
        gate.actual_value = p99_ms;
        gate.unit = "ms";
        gate.passed = (p99_ms <= 500.0);

        g_gate_manifest.addGate(gate);
    }

}

BENCHMARK(BenchmarkFileExportThroughput)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(50)
    ->Name("AuditExportFileThroughput");

// ============================================================================
// Benchmark: Recovery After Local File-Destination Failure
// ============================================================================

void BenchmarkRecoveryTime(benchmark::State& state) {
    AuditFixture fixture;
    const auto bundle = fixture.collector.collect(fixture.from, fixture.to);
    if (!fixture.valid(bundle)) {
        failCase(state, "Audit recovery fixture did not contain 1000 intact events");
        return;
    }

    themis::bench::ScopedBenchmarkDirectory recovery_dir(
        fs::temp_directory_path(), "bench_export_recovery");
    std::vector<uint64_t> latencies_us;
    latencies_us.reserve(50);

    for (auto _ : state) {
        const auto blocked_parent =
            recovery_dir.path() / ("destination_" + std::to_string(state.iterations()));
        const auto evidence_path = (blocked_parent / "evidence.json").string();

        state.PauseTiming();
        {
            std::ofstream blocker(blocked_parent);
            if (!blocker) {
                state.ResumeTiming();
                failCase(state, "Could not create audit export recovery fault");
                return;
            }
            blocker << "not a directory";
        }
        state.ResumeTiming();

        const auto start = std::chrono::steady_clock::now();
        const bool failed_during_outage = !fixture.collector.exportToFile(bundle, evidence_path);

        std::error_code error;
        const bool removed_blocker = fs::remove(blocked_parent, error);
        if (!removed_blocker || error) {
            failCase(state, "Could not restore audit export destination after fault");
            return;
        }
        const bool created_destination = fs::create_directory(blocked_parent, error);
        if (!created_destination || error) {
            failCase(state, "Could not recreate audit export destination after fault");
            return;
        }

        const bool recovered = fixture.collector.exportToFile(bundle, evidence_path);
        const auto end = std::chrono::steady_clock::now();
        if (!failed_during_outage || !recovered) {
            failCase(state, "Audit file export did not fail and recover as expected");
            return;
        }
        latencies_us.push_back(static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(end - start).count()));

        state.PauseTiming();
        const bool matches = fixture.matchesFile(evidence_path, bundle);
        error.clear();
        fs::remove_all(blocked_parent, error);
        state.ResumeTiming();
        if (!matches || error) {
            failCase(state, "Recovered audit export was invalid or could not be cleaned up");
            return;
        }
    }

    if (latencies_us.empty()) {
        failCase(state, "Audit file export recovery produced no measurements");
        return;
    }

    std::sort(latencies_us.begin(), latencies_us.end());
    const auto p99_us =
        latencies_us[nearestRankPercentileIndex(latencies_us.size(), 0.99)];
    const double p99_ms = static_cast<double>(p99_us) / 1000.0;
    state.counters["recovery_p99_ms"] = p99_ms;
    state.SetLabel("local file destination failure and recovery");

    GateManifest::Gate gate;
    gate.name = "audit_export_local_recovery_time_p99";
    gate.metric = "local_file_recovery_time_p99_ms";
    gate.target_value = 2000.0;
    gate.actual_value = p99_ms;
    gate.unit = "ms";
    gate.passed = (p99_ms <= gate.target_value);
    g_gate_manifest.addGate(gate);
}

BENCHMARK(BenchmarkRecoveryTime)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(50)
    ->Name("AuditExportRecoveryTime");

// ============================================================================
// Benchmark: Atomicity & Idempotency Checks (validation, not latency)
// ============================================================================

void BenchmarkAtomicityCheck(benchmark::State& state) {
    auto provider = make_provider();
    auto rbac = make_rbac();

    SecurityEvidenceCollector::Config cfg;
    cfg.retention_period = std::chrono::hours(365 * 24);

    SecurityEvidenceCollector collector(cfg, provider, rbac.get(), nullptr);

    for (auto _ : state) {
        benchmark::DoNotOptimize(collector.export_atomicity_guarantee());
    }
}

BENCHMARK(BenchmarkAtomicityCheck)
    ->Name("AuditExportAtomicityCheck");

void BenchmarkIdempotencyCheck(benchmark::State& state) {
    auto provider = make_provider();
    auto rbac = make_rbac();

    SecurityEvidenceCollector::Config cfg;
    cfg.retention_period = std::chrono::hours(365 * 24);

    SecurityEvidenceCollector collector(cfg, provider, rbac.get(), nullptr);

    for (auto _ : state) {
        benchmark::DoNotOptimize(collector.export_idempotency_check());
    }
}

BENCHMARK(BenchmarkIdempotencyCheck)
    ->Name("AuditExportIdempotencyCheck");

// ============================================================================
// Gate Manifest Output
// ============================================================================

// Custom main to write gate manifest after benchmarks complete
int main(int argc, char* argv[]) {
    benchmark::Initialize(&argc, argv);

    if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
        return 1;
    }

    benchmark::RunSpecifiedBenchmarks();

    fs::path manifest_path;
    try {
        themis::bench::ScopedBenchmarkDirectory output_dir(
            fs::absolute(fs::path("benchmarks") / "wave9"), "audit_export");
        manifest_path = output_dir.path() / "audit_export_gate_manifest.json";
        g_gate_manifest.writeToFile(manifest_path);
        const auto retained = output_dir.release();
        (void)retained;
    } catch (const std::exception& error) {
        std::cerr << "Failed to write audit gate manifest: " << error.what() << std::endl;
        return 1;
    }

    // Print summary
    std::cerr << "\n=== Audit Export Performance Gates ===" << std::endl;
    std::cerr << "Gate Manifest: " << manifest_path << std::endl;

    // Print all gates
    for (const auto& gate : g_gate_manifest.gates) {
        std::string status = gate.passed ? "PASS" : "FAIL";
        std::cerr << "[" << status << "] " << gate.name << ": ";
        if (gate.measured) {
            std::cerr << gate.actual_value << " " << gate.unit;
        } else {
            std::cerr << "not measured";
        }
        std::cerr << " (target: " << gate.target_value << " " << gate.unit << ")" << std::endl;
    }

    // Check overall pass/fail
    bool all_pass = !g_gate_manifest.case_failed;
    for (const auto& gate : g_gate_manifest.gates) {
        if (!gate.passed) {
            all_pass = false;
            break;
        }
    }

    std::cerr << "\nOverall result: " << (all_pass ? "PASS" : "FAIL") << std::endl;

    return all_pass ? 0 : 1;
}
