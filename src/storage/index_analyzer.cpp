/**
 * @file index_analyzer.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.1.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 82/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "storage/index_analyzer.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/cron_parser.h"
#include "utils/logger.h"
#include "utils/thread_join_utils.h"

#include <yaml-cpp/yaml.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace themis {

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Heuristic constants
// ─────────────────────────────────────────────────────────────────────────────

constexpr double kFragPctPerL0File       = 2.0;

constexpr double kMaxFallbackFragPct     = 50.0;

constexpr uint64_t kBytesPerMB           = 1024 * 1024;

constexpr uint64_t kEstimatedOrphansPerMB = 1000;

static const std::string kStatsTimestampPrefix = "__ia_stats_ts__:";

constexpr uint32_t kFallbackStatsAgeHours = 72;

/**
 * @brief Tier From String.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements tierFromString without additional internal calls.
 */
storage::StorageTierLevel tierFromString(const std::string& s) {
    if (s == "warm") {
      return storage::StorageTierLevel::WARM;
    }
    if (s == "cold") {
      return storage::StorageTierLevel::COLD;
    }
    return storage::StorageTierLevel::HOT;
}

/**
 * @brief Tier To String.
 * @param[in] tier Input parameter.
 * @return Return value.
 * @details Implements tierToString without additional internal calls.
 */
std::string tierToString(storage::StorageTierLevel tier) {
    switch (tier) {
        case storage::StorageTierLevel::HOT:  return "hot";
        case storage::StorageTierLevel::WARM: return "warm";
        case storage::StorageTierLevel::COLD: return "cold";
    }
    return "hot";
}

/**
 * @brief Load Tier Thresholds.
 * @param[in] node Input parameter.
 * @param[in] defaults Input parameter.
 * @return Return value.
 * @details Calls: IsMap().
 */
TierThresholds loadTierThresholds(const YAML::Node& node,
                                   const TierThresholds& defaults) {
    TierThresholds t = defaults;
    if (!node || !node.IsMap()) {
      return t;
    }
    if (node["reorganize_pct"]) {
      t.reorganize_pct       = node["reorganize_pct"].as<double>(t.reorganize_pct);
    }
    if (node["partial_rebuild_pct"]) {
      t.partial_rebuild_pct  = node["partial_rebuild_pct"].as<double>(t.partial_rebuild_pct);
    }
    if (node["full_rebuild_pct"]) {
      t.full_rebuild_pct     = node["full_rebuild_pct"].as<double>(t.full_rebuild_pct);
    }
    if (node["stats_stale_hours"]) {
      t.stats_stale_hours    = node["stats_stale_hours"].as<uint32_t>(t.stats_stale_hours);
    }
    return t;
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// IndexAnalyzeConfig
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief From Yaml File.
 * @param[in] yaml_path Path to the yaml.
 * @return Return value.
 * @details Calls: YAML::LoadFile(), IsMap(), THEMIS_WARN(), loadTierThresholds(), TierThresholds::hot(), TierThresholds::warm(), TierThresholds::cold(), IsSequence().
 */
Result<IndexAnalyzeConfig> IndexAnalyzeConfig::fromYamlFile(const std::string& yaml_path) {
    IndexAnalyzeConfig cfg;
    try {
        YAML::Node root = YAML::LoadFile(yaml_path);

        // Support both "index_analyze: {...}" wrapper and bare top-level keys
        YAML::Node node = root["index_analyze"] ? root["index_analyze"] : root;
        if (!node || !node.IsMap()) {
            THEMIS_WARN("IndexAnalyzeConfig: '{}' contains no 'index_analyze' section; using defaults", yaml_path);
            return cfg;
        }

        if (node["enabled"]) {
          cfg.enabled         = node["enabled"].as<bool>(true);
        }
        if (node["cron_expression"]) {
          cfg.cron_expression = node["cron_expression"].as<std::string>("0 2 * * *");
        }

        if (node["thresholds"]) {
            const auto& thr = node["thresholds"];
            cfg.hot_thresholds  = loadTierThresholds(thr["hot"],  TierThresholds::hot());
            cfg.warm_thresholds = loadTierThresholds(thr["warm"], TierThresholds::warm());
            cfg.cold_thresholds = loadTierThresholds(thr["cold"], TierThresholds::cold());
        }

        if (node["ai_advisor"]) {
            const auto& ai = node["ai_advisor"];
            cfg.ai_advisor_enabled = ai["enabled"].as<bool>(false);
            cfg.ai_advisor_model   = ai["model"].as<std::string>("");
        }

        if (node["indices"] && node["indices"].IsSequence()) {
            for (const auto& entry : node["indices"]) {
                IndexEntry ie;
                ie.name    = entry["name"].as<std::string>("");
                if (ie.name.empty()) {
                  continue;
                }
                ie.tier    = tierFromString(entry["tier"].as<std::string>("hot"));
                ie.enabled = entry["enabled"].as<bool>(true);

                if (entry["thresholds"]) {
                    ie.overrides = loadTierThresholds(entry["thresholds"],
                                                       cfg.thresholdsFor(ie.tier));
                }
                cfg.indices.push_back(std::move(ie));
            }
        }

        THEMIS_INFO("IndexAnalyzeConfig: loaded from '{}' ({} indices, cron='{}')",
                    yaml_path,cfg.indices.size(), cfg.cron_expression);
        return cfg;

    } catch (const YAML::Exception& ex) {
        return Err<IndexAnalyzeConfig>(errors::ErrorCode::ERR_INDEX_MAINTENANCE_FAILED,
                                      std::string("YAML parse error in ") + yaml_path + ": " + ex.what());
    } catch (const std::exception& ex) {
        return Err<IndexAnalyzeConfig>(errors::ErrorCode::ERR_INDEX_MAINTENANCE_FAILED,
                                      std::string("Config load error: ") + ex.what());
    }
}

const TierThresholds& IndexAnalyzeConfig::thresholdsFor(storage::StorageTierLevel tier) const noexcept {
    switch (tier) {
        case storage::StorageTierLevel::HOT:  return hot_thresholds;
        case storage::StorageTierLevel::WARM: return warm_thresholds;
        case storage::StorageTierLevel::COLD: return cold_thresholds;
    }
    return hot_thresholds;
}

// ─────────────────────────────────────────────────────────────────────────────
// IndexAnalyzer – construction / destruction
// ─────────────────────────────────────────────────────────────────────────────

IndexAnalyzer::IndexAnalyzer(std::shared_ptr<RocksDBWrapper> db_wrapper,
                             IndexAnalyzeConfig config)
    : db_wrapper_(std::move(db_wrapper)),
      config_(std::move(config)) {
    // uncaught_exception scanner alert (line 170): the constructor throws
    // std::invalid_argument when a required dependency (db_wrapper) is null.
    // This is an intentional precondition guard; callers must supply a valid
    // db_wrapper — false positive.
    if (!db_wrapper_) {
        throw std::invalid_argument("IndexAnalyzer: db_wrapper must not be null");
    }
    THEMIS_INFO("IndexAnalyzer: initialised (cron='{}', {} indices registered)",
                config_.cron_expression,config_.indices.size());
}

IndexAnalyzer::~IndexAnalyzer() {
    stopScheduled();
}

// ─────────────────────────────────────────────────────────────────────────────
// Configuration
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Set Config.
 * @param[in] config Input parameter.
 * @details Calls: lock(), std::move(), notify_all(), THEMIS_INFO(), size().
 */
void IndexAnalyzer::setConfig(IndexAnalyzeConfig config) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = std::move(config);
    cv_.notify_all();  // Wake scheduler so it re-evaluates cron expression
    THEMIS_INFO("IndexAnalyzer: config updated ({} indices, cron='{}')",
                config_.indices.size(), config_.cron_expression);
}

const IndexAnalyzeConfig& IndexAnalyzer::config() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

// ─────────────────────────────────────────────────────────────────────────────
// AI/ML advisor
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Set Advisor.
 * @param[in] advisor Input parameter.
 * @details Calls: lock(), std::move(), THEMIS_INFO().
 */
void IndexAnalyzer::setAdvisor(std::shared_ptr<IIndexAnalysisAdvisor> advisor) {
    std::lock_guard<std::mutex> lock(mutex_);
    advisor_ = std::move(advisor);
    THEMIS_INFO("IndexAnalyzer: AI/ML advisor {}", advisor_ ? "registered" : "removed");
}

// ─────────────────────────────────────────────────────────────────────────────
// Manual analysis
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Analyze.
 * @param[in] index_name Name of the index.
 * @param[in] tier Input parameter.
 * @param[in] overrides Input parameter.
 * @return Return value.
 * @details Calls: empty(), lock(), value_or(), thresholdsFor(), computeReport(), applyAdvisor(), std::move(), std::string().
 */
Result<IndexAnalysisReport> IndexAnalyzer::analyze(const std::string& index_name,
                                                    storage::StorageTierLevel tier,
                                                    std::optional<TierThresholds> overrides) {
    if (index_name.empty()) {
        return Err<IndexAnalysisReport>(errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
                                       "index_name must not be empty");
    }

    TierThresholds thresholds;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        thresholds = overrides.value_or(config_.thresholdsFor(tier));
    }

    try {
        auto report = computeReport(index_name, tier, thresholds);
        applyAdvisor(report);
        return Ok<IndexAnalysisReport>(std::move(report));
    } catch (const std::exception& ex) {
        return Err<IndexAnalysisReport>(errors::ErrorCode::ERR_INDEX_MAINTENANCE_FAILED,
                                       std::string("analyze failed: ") + ex.what());
    }
}

/**
 * @brief Analyze All.
 * @return Return value.
 * @details Calls: lock(), reserve(), size(), value_or(), thresholdsFor(), computeReport(), applyAdvisor(), push_back().
 */
std::vector<IndexAnalysisReport> IndexAnalyzer::analyzeAll() {
    std::vector<IndexEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot = config_.indices;
    }

    std::vector<IndexAnalysisReport> reports = {};

    reports.reserve(snapshot.size());

    for (const auto& entry : snapshot) {
        if (!entry.enabled) {
          continue;
        }

        // lock_in_loop scanner alert (line 251): the index-entry snapshot is
        // captured before the loop; thresholds are intentionally re-read per
        // entry so that a concurrent config update is visible for each analysis
        // round without holding the lock across the potentially-long
        // computeReport() call — this is the correct minimal-lock-duration
        // pattern, not a performance defect — false positive.
        TierThresholds thresholds;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            thresholds = entry.overrides.value_or(config_.thresholdsFor(entry.tier));
        }

        try {
            auto report = computeReport(entry.name, entry.tier, thresholds);
            applyAdvisor(report);
            reports.push_back(std::move(report));
        } catch (const std::exception& ex) {
            THEMIS_ERROR("IndexAnalyzer: analyzeAll failed for index '{}': {}", entry.name, ex.what());
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_reports_   = reports;
        last_run_time_  = std::chrono::system_clock::now();
    }

    THEMIS_INFO("IndexAnalyzer: analyzeAll completed ({} reports)",reports.size());
    return reports;
}

// ─────────────────────────────────────────────────────────────────────────────
// Cron scheduling
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Start Scheduled.
 * @return Return value.
 * @details Calls: exchange(), ErrVoid(), lock(), empty(), CronExpression::parse(), std::thread(), THEMIS_INFO(), OkVoid().
 */
Result<void> IndexAnalyzer::startScheduled() {
    if (running_.exchange(true)) {
        return ErrVoid(errors::ErrorCode::ERR_INDEX_MAINTENANCE_IN_PROGRESS,
                      "IndexAnalyzer: scheduler already running");
    }

    // Validate cron expression before launching the thread
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!config_.cron_expression.empty()) {
            auto parsed = CronExpression::parse(config_.cron_expression);
            if (!parsed) {
                running_ = false;
                return ErrVoid(errors::ErrorCode::ERR_INDEX_MAINTENANCE_FAILED,
                              "Invalid cron expression: '" + config_.cron_expression + "'");
            }
        }
    }

    scheduler_thread_ = std::thread(&IndexAnalyzer::schedulerLoop, this);
    THEMIS_INFO("IndexAnalyzer: cron scheduler started");
    return OkVoid();
}

/**
 * @brief Stop Scheduled.
 * @details Calls: exchange(), notify_all(), joinable(), utils::joinThreadWithin(), THEMIS_WARN(), THEMIS_INFO().
 */
void IndexAnalyzer::stopScheduled() {
    if (!running_.exchange(false)) return;  // already stopped
    cv_.notify_all();
    if (scheduler_thread_.joinable() &&
        !utils::joinThreadWithin(scheduler_thread_)) {
        THEMIS_WARN("IndexAnalyzer: scheduler thread exceeded shutdown timeout");
    }
    THEMIS_INFO("IndexAnalyzer: cron scheduler stopped");
}

bool IndexAnalyzer::isScheduled() const noexcept {
    return running_.load(std::memory_order_relaxed);
}

// ─────────────────────────────────────────────────────────────────────────────
// Result access
// ─────────────────────────────────────────────────────────────────────────────

std::vector<IndexAnalysisReport> IndexAnalyzer::lastReports() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return last_reports_;
}

std::optional<std::chrono::system_clock::time_point> IndexAnalyzer::lastRunTime() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return last_run_time_;
}

// ─────────────────────────────────────────────────────────────────────────────
// Private – scheduler loop
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Scheduler Loop.
 * @details Calls: THEMIS_INFO(), load(), lock(), empty(), wait_for(), std::chrono::minutes(), CronExpression::parse(), THEMIS_ERROR().
 */
void IndexAnalyzer::schedulerLoop() {
    THEMIS_INFO("IndexAnalyzer: scheduler loop started");

    while (running_.load(std::memory_order_relaxed)) {
        // Snapshot current cron expression
        std::string cron_expr = {};
        bool enabled = {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cron_expr = config_.cron_expression;
            enabled   = config_.enabled;
        }

        if (!enabled || cron_expr.empty()) {
            // lock_in_loop scanner alert (line 355): cv_.wait_for() requires holding
            // the unique_lock for the duration of the wait — the lock is acquired once
            // per (infrequent) non-scheduled iteration, not inside a tight inner loop.
            // lock_contention scanner alert: the scheduler wakes at most every minute;
            // lock hold-time is negligible — false positives.
            // range_temporary scanner alert: std::chrono::minutes(1) is a value
            // argument to wait_for, not a range-for container temporary — false positive.
            // Nothing to schedule; sleep and re-check periodically
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait_for(lock, std::chrono::minutes(1),
                         [this] { return !running_.load(std::memory_order_relaxed); });
            continue;
        }

        // Parse cron expression
        auto maybe_cron = CronExpression::parse(cron_expr);
        if (!maybe_cron) {
            THEMIS_ERROR("IndexAnalyzer: cannot parse cron expression '{}'; retrying in 60s", cron_expr);
            // range_temporary scanner alert: std::chrono::seconds(60) is a value
            // argument, not a range-for container temporary — false positive.
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait_for(lock, std::chrono::seconds(60),
                         [this] { return !running_.load(std::memory_order_relaxed); });
            continue;
        }

        // Compute next fire time
        auto now  = std::chrono::system_clock::now();
        auto next = maybe_cron->getNextExecution(now);
        if (!next) {
            // No future execution (e.g. year-constrained expression already expired)
            THEMIS_WARN("IndexAnalyzer: cron expression '{}' has no future execution; scheduler exiting", cron_expr);
            running_ = false;
            break;
        }

        THEMIS_INFO("IndexAnalyzer: next scheduled analysis at {}",
                    static_cast<long long>(
                        std::chrono::duration_cast<std::chrono::seconds>(
                            next->time_since_epoch()).count()));

        // Sleep until next fire time or until stopped / config changed
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait_until(lock, *next,
                           [this] { return !running_.load(std::memory_order_relaxed); });
        }

        if (!running_.load(std::memory_order_relaxed)) {
          break;
        }

        // Check that it is actually time to run (cv_ may have been spuriously notified
        // due to a config change; re-validate)
        if (std::chrono::system_clock::now() < *next) {
            continue;  // config changed – re-compute next
        }

        // Run analysis outside the lock
        THEMIS_INFO("IndexAnalyzer: scheduled analysis triggered by cron '{}'", cron_expr);
        try {
            analyzeAll();  // stores results + updates last_run_time_
        } catch (const std::exception& ex) {
            THEMIS_ERROR("IndexAnalyzer: scheduled analyzeAll() threw: {}", ex.what());
        }
    }

    THEMIS_INFO("IndexAnalyzer: scheduler loop exited");
}

// ─────────────────────────────────────────────────────────────────────────────
// Private – core analysis
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Compute Report.
 * @param[in] index_name Name of the index.
 * @param[in] tier Input parameter.
 * @param[in] thresholds Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), getRawDB(), THEMIS_WARN(), GetProperty(), std::stoull(), GetIntProperty(), std::min(), get().
 */
IndexAnalysisReport IndexAnalyzer::computeReport(const std::string& index_name,
                                                  storage::StorageTierLevel tier,
                                                  const TierThresholds& thresholds) {
    IndexAnalysisReport report;
    report.index_name   = index_name;
    report.tier         = tier;
    report.analyzed_at  = std::chrono::system_clock::now();

    auto* raw_db = db_wrapper_->getRawDB();
    if (!raw_db) {
        THEMIS_WARN("IndexAnalyzer: RocksDB not open; returning default report for '{}'", index_name);
        report.recommendation = IndexRecommendation::NONE;
        report.reason         = "RocksDB unavailable – deferred";
        return report;
    }

    // ── Fragmentation: L0 file count as proxy ─────────────────────────────
    // Hot-tier L0 files indicate write-stall risk; warm/cold are compacted
    // less aggressively so we tolerate more overlap.
    std::string l0_str = {};
    uint64_t l0_files = 0;
    if (raw_db->GetProperty("rocksdb.num-files-at-level0", &l0_str)) {
        try {
            l0_files = std::stoull(l0_str);
        } catch (...) {}
    }

    // Estimate fragmentation percentage from L0 file count and
    // total-sst-files-size vs live-sst-files-size ratio.
    uint64_t total_sst = 0, live_sst = 0;
    raw_db->GetIntProperty("rocksdb.total-sst-files-size", &total_sst);
    raw_db->GetIntProperty("rocksdb.live-sst-files-size",  &live_sst);

    double frag_pct = 0.0;
    if (total_sst > 0) {
        // Wasted space ratio: (total - live) / total * 100
        double wasted = static_cast<double>(total_sst > live_sst ? total_sst - live_sst : 0);
        frag_pct = (wasted / static_cast<double>(total_sst)) * 100.0;

        // L0 pressure adds additional fragmentation signal
        frag_pct = std::min(100.0, frag_pct + static_cast<double>(l0_files) * kFragPctPerL0File);
    } else {
        // Fallback: use L0 count as proxy
        frag_pct = std::min(kMaxFallbackFragPct,
                            static_cast<double>(l0_files) * kFragPctPerL0File);
    }

    report.fragmentation_pct = frag_pct;
    report.size_bytes        = total_sst;

    // ── Approximate entry counts ──────────────────────────────────────────
    uint64_t live_keys = 0;
    raw_db->GetIntProperty("rocksdb.estimate-num-keys", &live_keys);
    report.total_entries = live_keys;

    // Estimate orphan / dead entries from pending compaction bytes
    uint64_t pending_compact_bytes = 0;
    raw_db->GetIntProperty("rocksdb.estimate-pending-compaction-bytes", &pending_compact_bytes);
    // Rough approximation: kEstimatedOrphansPerMB orphan entries per MB of pending compaction.
    // Accurate tracking requires a dedicated metadata column family.
    report.orphan_entries = (pending_compact_bytes / kBytesPerMB) * kEstimatedOrphansPerMB;

    // ── Statistics staleness ──────────────────────────────────────────────
    // Read the per-index stats-update timestamp from RocksDB to compute the
    // real age.  If the key is missing (first run) or the DB is unavailable,
    // fall back to kFallbackStatsAgeHours so that stale detection fires and
    // triggers an initial statistics update.
    {
        const std::string ts_key = kStatsTimestampPrefix + index_name;
        uint32_t age_hours = kFallbackStatsAgeHours;
        const auto timestamp_read = db_wrapper_->getString(ts_key);
        if (!timestamp_read) {
            throw std::runtime_error(
                "IndexAnalyzer: failed to read statistics timestamp: " +
                timestamp_read.error().message());
        }
        if (timestamp_read.value() && !timestamp_read.value()->empty()) {
            try {
                const int64_t stored_epoch = std::stoll(*timestamp_read.value());
                const auto now_epoch = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                const int64_t age_secs = now_epoch - stored_epoch;
                age_hours = (age_secs > 0)
                    ? static_cast<uint32_t>(age_secs / 3600)
                    : 0;
            } catch (...) {
                THEMIS_WARN("index_analyzer: unhandled exception caught");
                age_hours = kFallbackStatsAgeHours;
            }
        }
        report.stats_age_hours = age_hours;

        // Persist current timestamp so the next analysis sees the real age.
        const auto now_epoch = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        db_wrapper_->put(ts_key, std::to_string(now_epoch));
    }
    report.stats_stale = (report.stats_age_hours >= thresholds.stats_stale_hours);

    // ── Rule-based recommendation ─────────────────────────────────────────
    report.recommendation = classify(frag_pct, report.stats_stale, thresholds);

    // Build human-readable reason
    {
        std::ostringstream reason = {};
        reason << "tier=" << tierToString(tier)
               << " frag=" << std::round(frag_pct * 10.0) / 10.0 << "%"
               << " L0_files=" << l0_files
               << " stats_age=" << report.stats_age_hours << "h"
               << " (stale=" << (report.stats_stale ? "yes" : "no") << ")";
        report.reason = reason.str();
    }

    THEMIS_DEBUG("IndexAnalyzer: '{}' [{}] frag={:.1f}% l0={} → {}",
                 index_name, tierToString(tier), frag_pct, l0_files,
                 static_cast<int>(report.recommendation));

    return report;
}

/**
 * @brief ───────────────────────────────────────────────────────────────────────────── Private – AI/ML advisor dispatch ─────────────────────────────────────────────────────────────────────────────
 * @param[in,out] report Input/output parameter.
 * @details Calls: lock(), advise(), THEMIS_INFO(), value(), THEMIS_WARN(), what().
 */

void IndexAnalyzer::applyAdvisor(IndexAnalysisReport& report) {
    std::shared_ptr<IIndexAnalysisAdvisor> advisor;
    bool ai_enabled = {};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        advisor    = advisor_;
        ai_enabled = config_.ai_advisor_enabled;
    }

    if (!ai_enabled || !advisor) {
      return;
    }

    try {
        auto override_result = advisor->advise(report);
        if (override_result) {
            report.ai_recommendation = override_result->first;
            report.ai_reason         = override_result->second;
            THEMIS_INFO("IndexAnalyzer: AI advisor overrode recommendation for '{}': {} → {} ({})",
                        report.index_name,
                        static_cast<int>(report.recommendation),
                        static_cast<int>(report.ai_recommendation.value()),
                        report.ai_reason);
        }
    } catch (const std::exception& ex) {
        THEMIS_WARN("IndexAnalyzer: AI advisor threw for '{}': {}", report.index_name, ex.what());
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Private – classification
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Classify the semantic intent of a query.
 * @param[in] frag_pct Input parameter.
 * @param[in] stats_stale Input parameter.
 * @param[in] t Input parameter.
 * @return Return value.
 * @details Implements classify without additional internal calls.
 */
IndexRecommendation IndexAnalyzer::classify(double frag_pct,
                                             bool stats_stale,
                                             const TierThresholds& t) {
    if (frag_pct >= t.full_rebuild_pct) {
      return IndexRecommendation::FULL_REBUILD;
    }
    if (frag_pct >= t.partial_rebuild_pct) {
      return IndexRecommendation::PARTIAL_REBUILD;
    }
    if (frag_pct >= t.reorganize_pct) {
      return IndexRecommendation::REORGANIZE;
    }
    if (stats_stale) {
      return IndexRecommendation::UPDATE_STATS;
    }
    return IndexRecommendation::NONE;
}

} // namespace themis
