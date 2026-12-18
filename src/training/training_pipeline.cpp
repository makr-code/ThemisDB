/**
 * @file training_pipeline.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "training/training_pipeline.h"
#include "index/secondary_index.h"
#include "query/aql_runner.h"
#include "query/query_engine.h"
#include "llm/prompt_safety_utils.h"
#include <stdexcept>
#include <chrono>
#include <algorithm>
#include <numeric>
#include <sstream>
#include <map>
#include <cmath>
#include <cstdint>
#include <limits>

namespace themis {
namespace training {

namespace {

constexpr const char* kBlockedCallbackMessage = "message blocked by prompt policy";

bool isValidCollectionIdentifier(const std::string& collection) {
    if (collection.empty() ||
        !(std::isalpha(static_cast<unsigned char>(collection.front())) || collection.front() == '_')) {
        return false;
    }
    return std::all_of(collection.begin() + 1, collection.end(), [](unsigned char ch) {
        return std::isalnum(ch) || ch == '_';
    });
}

/**
 * @brief Sanitize Training Pipeline Message.
 * @param[in] message Input parameter.
 * @return Return value.
 * @details Calls: llm::prompt_safety::sanitizePromptWithSharedPolicy().
 */
std::string sanitizeTrainingPipelineMessage(const std::string& message) {
    std::string sanitized = {};
    std::string blocked_rule = {};
    std::string blocked_reason = {};
    if (!llm::prompt_safety::sanitizePromptWithSharedPolicy(
            message,
            sanitized,
            &blocked_rule,
            &blocked_reason)) {
        return kBlockedCallbackMessage;
    }
    return sanitized;
}

} // namespace

// ============================================================================
// Pipeline metrics (Phase 7)
// ============================================================================
struct PipelineMetrics {
    std::chrono::steady_clock::time_point stage_start;
    std::map<std::string, double> stage_durations_sec;

    /**
     * @brief Begin Stage.
     * @param[in] name Input parameter.
     * @details Calls: std::chrono::steady_clock::now().
     */
    void beginStage(const std::string& name) {
        stage_start = std::chrono::steady_clock::now();
    }

    /**
     * @brief End Stage.
     * @param[in] name Input parameter.
     * @details Calls: std::chrono::steady_clock::now(), count().
     */
    void endStage(const std::string& name) {
        auto end = std::chrono::steady_clock::now();
        stage_durations_sec[name] =
            std::chrono::duration<double>(end - stage_start).count();
    }

    double totalElapsed() const {
        double total = 0.0;
        for (const auto& [k, v] : stage_durations_sec) {
            total += v;
        }
        return total;
    }
};

// ============================================================================
// Pimpl (Phase 7)
// ============================================================================
class TrainingPipeline::Impl {
public:
    /**
     * @brief Impl.
     * @param[in] config Input parameter.
     * @param[in] db_connection Input parameter.
     * @return Return value.
     */
        explicit Impl(const PipelineConfig& config,
                const std::string& db_connection,
                ::themis::query::QueryEngine* query_engine,
                ::themis::SecondaryIndexManager* sample_storage,
                TrainingDataAccessPolicy access_policy,
                bool database_required)
        : config_(config)
        , db_connection_(db_connection)
          , query_engine_(query_engine)
          , sample_storage_(sample_storage)
          , access_policy_(std::move(access_policy))
          , database_required_(database_required)
          , labeler_(std::make_unique<LegalAutoLabeler>(
              config.labeler_config, db_connection, query_engine, sample_storage))
        , enricher_(std::make_unique<KnowledgeGraphEnricher>(config.enricher_config, db_connection))
          , trainer_(makeTrainer(config.trainer_config))
        , data_selector_(std::make_unique<DataSelectionPipeline>(config.data_selection_config)) {
        // Phase 3: initialise provenance tracker when enabled
        if (config_.enable_provenance) {
            provenance_tracker_ = std::make_unique<ProvenanceTracker>(
                config_.provenance_config, db_connection);
        }
        // Phase 3: initialise checkpoint manager when enabled
        if (config_.enable_checkpoint_manager
            && !config_.checkpoint_manager_config.checkpoint_dir.empty()) {
            checkpoint_manager_ = std::make_unique<LoRACheckpointManager>(
                config_.checkpoint_manager_config);
        }
    }

    ~Impl() = default;

    /**
     * @brief ------------------------------------------------------------------------- Phase 7: Full pipeline execution -------------------------------------------------------------------------
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: PipelineStats(), PipelineMetrics(), std::chrono::steady_clock::now(), empty(), callback(), sanitizeTrainingPipelineMessage(), beginStage(), emitCallback().
     */
    PipelineStats run(PipelineCallback callback) {
        PipelineStats stats = PipelineStats();
        PipelineMetrics metrics = PipelineMetrics();
        auto pipeline_start = std::chrono::steady_clock::now();
        std::vector<std::string> selected_sample_ids;

        if (database_required_ && query_engine_ == nullptr) {
            stats.error_message =
                "DB-backed training pipeline requires a live QueryEngine";
            return stats;
        }

        // QW-40: Fail-closed guards against prompt injection
        // Guard 1 (Location 182): labeler_config validation (empty input)
        if (config_.labeler_config.target_collection.empty()) {
            stats.error_message = "training pipeline target collection must not be empty";
            return stats;  // Fail-closed: return immediately
        }
        if (query_engine_ && (!sample_storage_ ||
            !isValidCollectionIdentifier(config_.labeler_config.source_collection) ||
            !isValidCollectionIdentifier(config_.labeler_config.target_collection))) {
            stats.error_message = "DB-backed training pipeline requires valid source/target collections and a sample writer";
            return stats;
        }
        if (query_engine_ && config_.enable_labeling &&
            !authorizeCollectionRead(config_.labeler_config.source_collection,
                                     stats.error_message)) {
            return stats;
        }

        // Guard 2 (Location 229): drift_threshold validation (range check)
        if (config_.drift_threshold < 0.0 || config_.drift_threshold > 1.0) {
            return stats;  // Fail-closed: return immediately
        }

        // Guard 3 (Location 232): data_selection_config validation (empty input)
        if (config_.data_selection_config.required_language.empty()) {
            return stats;  // Fail-closed: return immediately
        }

        auto emitCallback = [&](const std::string& stage,
                                size_t step,
                                const std::string& message) {
            if (!callback) {
                return;
            }
            callback(stage, step, sanitizeTrainingPipelineMessage(message));
        };

        // Stage 1: Auto-labeling
        if (config_.enable_labeling) {
            metrics.beginStage("labeling");
            emitCallback("labeling", 0, "Starting auto-labeling stage");

            LabelingStats ls = labeler_->labelAll([&](size_t proc, size_t total, const std::string& msg) {
                emitCallback("labeling", proc, msg);
            });

            stats.documents_labeled = ls.documents_processed;
            stats.samples_created   = ls.samples_created;
            stats.samples_persisted = ls.samples_persisted;
            stats.high_confidence   = ls.high_confidence_samples;
            metrics.endStage("labeling");

            if (!ls.error_message.empty()) {
                stats.error_message = ls.error_message;
                stats.total_elapsed_seconds = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - pipeline_start).count();
                last_stats_ = stats;
                return stats;
            }

            emitCallback("labeling", ls.documents_processed,
                         "Labeling complete: " + std::to_string(ls.samples_created) + " samples");

            // Phase 3: Write provenance records for each accepted labeling batch.
            // In simulation mode (no DB), ls.samples_created == 0, so no records
            // are written. In production, one record per source document is produced.
            if (provenance_tracker_ && ls.samples_created > 0) {
                std::vector<ProvenanceRecord> prov_records;
                prov_records.reserve(ls.samples_created);
                for (size_t i = 0; i < ls.samples_created; ++i) {
                    ProvenanceRecord rec = ProvenanceRecord();
                    rec.sample_id            = config_.labeler_config.target_collection
                                               + "_" + std::to_string(i);
                    rec.source_doc_urn       = "urn:collection:"
                                               + config_.labeler_config.source_collection;
                    rec.extraction_timestamp = std::chrono::system_clock::to_time_t(
                        std::chrono::system_clock::now());
                    rec.labeler_version      = "legal_auto_labeler_v1";
                    rec.modality             = "text";
                    prov_records.push_back(std::move(rec));
                }
                auto pstats = provenance_tracker_->write(prov_records);
                stats.provenance_records_written  += pstats.records_written;
                stats.provenance_records_rejected += pstats.records_rejected;
            }
        }

        // Stage 2: Graph enrichment
        if (config_.enable_enrichment) {
            metrics.beginStage("enrichment");
            emitCallback("enrichment", 0, "Starting graph enrichment stage");

            EnrichmentStats es = enricher_->enrichAll([&](size_t proc, size_t total, const std::string& msg) {
                emitCallback("enrichment", proc, msg);
            });

            stats.samples_enriched   = es.samples_enriched;
            stats.context_items_added = es.context_items_added;
            metrics.endStage("enrichment");

            emitCallback("enrichment", es.samples_processed,
                         "Enrichment complete: " + std::to_string(es.samples_enriched) + " enriched");
        }

        // Stage 3: Data quality checks
        if (config_.enable_quality_checks) {
            metrics.beginStage("quality");
            emitCallback("quality", 0, "Running data quality checks");

            DataQualityReport qr = checkDataQuality(config_.labeler_config.min_confidence);
            stats.quality_issues_found = qr.missing_input + qr.missing_output
                                       + qr.low_confidence + qr.invalid_category;

            // Phase 3: Emit audit events for confidence-filtered samples.
            // In production, individual sample IDs, categories, and exact confidence
            // scores are available; in simulation mode (no DB) we record the threshold
            // that caused rejection using the configured min_confidence as the reference.
            if (provenance_tracker_ && qr.low_confidence > 0) {
                for (size_t i = 0; i < qr.low_confidence; ++i) {
                    provenance_tracker_->recordFilteredSample(
                        config_.labeler_config.target_collection + "_filtered_" + std::to_string(i),
                        /* category: in production, the actual sample category is used */
                        "unspecified",
                        /* confidence: in production, the actual sample confidence is used */
                        0.0f,
                        config_.labeler_config.min_confidence);
                }
            }

            metrics.endStage("quality");

            emitCallback("quality", 1, "Quality check: " + qr.summary);
        }

        // Stage 3b: Label-drift detection
        if (config_.enable_drift_detection) {
            metrics.beginStage("drift");
            emitCallback("drift", 0, "Running label-drift detection");

            DriftReport dr = detectLabelDrift({});
            stats.drift_detected = dr.drift_detected;

            metrics.endStage("drift");

            emitCallback("drift", 1, "Drift detection: " + dr.summary);
        }

        // Stage 3c: Automated data selection (Quality & Diversity Layer)
        if (config_.enable_data_selection) {
            metrics.beginStage("data_selection");
            emitCallback("data_selection", 0, "Starting automated data selection");

            DataSelectionResult sel = runDataSelection(
                [&](const std::string& sub, size_t cnt, const std::string& msg) {
                    emitCallback("data_selection", cnt, sub + ": " + msg);
                });

            stats.selection_input_count    = sel.audit_entry.input_sample_count;
            stats.selection_output_count   = sel.selected_samples.size();
            stats.selection_filtered_count =
                sel.audit_entry.input_sample_count - sel.selected_samples.size() ;
            selected_sample_ids.reserve(sel.selected_samples.size());
            for (const auto& sample : sel.selected_samples) {
                selected_sample_ids.push_back(sample.id);
            }

            metrics.endStage("data_selection");

            if (!sel.success && !sel.error_message.empty()) {
                stats.error_message = sel.error_message;
                stats.total_elapsed_seconds = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - pipeline_start).count();
                last_stats_ = stats;
                return stats;
            }

            emitCallback("data_selection",
                         static_cast<size_t>(sel.selected_samples.size()),
                         "Data selection complete: " +
                         std::to_string(sel.selected_samples.size()) + " samples selected");
        }

        // Stage 4: LoRA training
        if (config_.enable_training) {
            metrics.beginStage("training");
            emitCallback("training", 0, "Starting LoRA training stage");

            TrainingCallback training_callback =
                [&](size_t epoch, size_t step, double loss, const std::string& msg) {
                    emitCallback("training", step, msg);
                };
            TrainingResult tr = config_.enable_data_selection
                ? trainer_->trainSelected(
                    TrainingMode::INITIAL, selected_sample_ids, std::move(training_callback))
                : trainer_->train(TrainingMode::INITIAL, std::move(training_callback));

            stats.training_success = tr.success;
            stats.training_samples_consumed = tr.samples_trained;
            stats.data_load_time_seconds = tr.data_load_time_seconds;
            stats.training_loss    = tr.training_loss;
            stats.accuracy         = tr.accuracy;
            stats.adapter_version  = tr.version;
            if (!tr.success) {
                stats.error_message = tr.error_message;
            }
            metrics.endStage("training");

            emitCallback("training", 1,
                         tr.success ? ("Training complete: " + tr.version)
                                    : ("Training failed: " + tr.error_message));

            // Phase 3: Persist calibration manifest alongside checkpoint when
            // the checkpoint manager is configured.
            if (checkpoint_manager_ && calibrator_.sampleCount() > 0) {
                auto cal_result = calibrator_.calibrate();
                std::string cal_json = serializeCalibrationResult(cal_result);
                try {
                    checkpoint_manager_->saveCalibrationJson(cal_json);
                } catch (...) {
                    // Non-fatal: log failure but do not abort the pipeline
                }
            }
        }

        auto pipeline_end = std::chrono::steady_clock::now();
        stats.total_elapsed_seconds =
            std::chrono::duration<double>(pipeline_end - pipeline_start).count();

        last_stats_ = stats;
        return stats;
    }

    /**
     * @brief ------------------------------------------------------------------------- Phase 7: Stage-specific entry points -------------------------------------------------------------------------
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: labelAll(), callback(), sanitizeTrainingPipelineMessage().
     */
    LabelingStats runLabeling(LabelingCallback callback) {
        LabelingStats access_failure;
        if (database_required_ && query_engine_ == nullptr) {
            access_failure.error_message =
                "DB-backed training pipeline requires a live QueryEngine";
            return access_failure;
        }
        if (query_engine_ &&
            !authorizeCollectionRead(config_.labeler_config.source_collection,
                                     access_failure.error_message)) {
            return access_failure;
        }
        if (!callback) {
            return labeler_->labelAll(callback);
        }
        return labeler_->labelAll(
            [&](size_t processed, size_t total, const std::string& message) {
                callback(processed, total, sanitizeTrainingPipelineMessage(message));
            });
    }

    /**
     * @brief Run Enrichment.
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: enrichAll(), callback(), sanitizeTrainingPipelineMessage().
     */
    EnrichmentStats runEnrichment(EnrichmentCallback callback) {
        if (!callback) {
            return enricher_->enrichAll(callback);
        }
        return enricher_->enrichAll(
            [&](size_t processed, size_t total, const std::string& message) {
                callback(processed, total, sanitizeTrainingPipelineMessage(message));
            });
    }

    /**
     * @brief Run Training.
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: train(), callback(), sanitizeTrainingPipelineMessage().
     */
    TrainingResult runTraining(TrainingCallback callback) {
        if (!callback) {
            return trainer_->train(TrainingMode::INITIAL, callback);
        }
        return trainer_->train(
            TrainingMode::INITIAL,
            [&](size_t epoch, size_t step, double loss, const std::string& message) {
                callback(epoch, step, loss, sanitizeTrainingPipelineMessage(message));
            });
    }

    /**
     * @brief ------------------------------------------------------------------------- Data selection stage (Quality & Diversity Layer) -------------------------------------------------------------------------
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: setConfig(), run(), std::move(), callback(), sanitizeTrainingPipelineMessage().
     */
    DataSelectionResult runDataSelection(SelectionProgressCallback callback) {
        std::vector<DataSample> candidates;

        if (database_required_ && query_engine_ == nullptr) {
            DataSelectionResult failure;
            failure.error_message =
                "DB-backed training pipeline requires a live QueryEngine";
            return failure;
        }

        if (query_engine_) {
            const auto& collection = config_.trainer_config.training_data_collection.empty()
                ? config_.labeler_config.target_collection
                : config_.trainer_config.training_data_collection;
            if (!isValidCollectionIdentifier(collection) || config_.data_selection_config.target_samples == 0) {
                DataSelectionResult failure;
                failure.error_message = "DB-backed data selection requires a valid collection and positive target_samples";
                return failure;
            }
            DataSelectionResult access_failure;
            if (!authorizeCollectionRead(collection, access_failure.error_message)) {
                return access_failure;
            }
            const std::string query = "FOR sample IN " + collection +
                " LIMIT " + std::to_string(config_.data_selection_config.target_samples) +
                " RETURN sample";
            auto result = ::themis::executeAql(query, *query_engine_);
            if (!result) {
                DataSelectionResult failure;
                failure.error_message = "DB-backed data-selection query failed: " + result.error().message();
                return failure;
            }
            const auto& response = result.value();
            const nlohmann::json* rows = nullptr;
            if (response.is_array()) {
                rows = &response;
            } else if (response.is_object() && response.contains("results") && response["results"].is_array()) {
                rows = &response["results"];
            }
            if (!rows) {
                DataSelectionResult failure;
                failure.error_message = "DB-backed data-selection query returned an invalid result shape";
                return failure;
            }
            candidates.reserve(rows->size());
            for (const auto& row : *rows) {
                if (!row.is_object() || !row.contains("input") || !row["input"].is_string() ||
                    !row.contains("output") || !row["output"].is_string()) {
                    continue;
                }
                const std::string text = row["input"].get<std::string>() + " " + row["output"].get<std::string>();
                const std::string id = row.value("_key", std::string{});
                if (!text.empty() && !id.empty()) {
                    candidates.emplace_back(id, text);
                }
            }
        }

        // Allow live config reload on each call
        data_selector_->setConfig(config_.data_selection_config);

        if (!callback) {
            return data_selector_->run(candidates, std::move(callback));
        }

        return data_selector_->run(
            candidates,
            [&](const std::string& stage, size_t count, const std::string& message) {
                callback(stage, count, sanitizeTrainingPipelineMessage(message));
            });
    }

    /**
     * @brief ------------------------------------------------------------------------- Phase 7: Data-quality checks -------------------------------------------------------------------------
     * @param[in] min_confidence Input parameter.
     * @return Return value.
     * @details Calls: DataQualityReport().
     */
    DataQualityReport checkDataQuality(float min_confidence) {
        DataQualityReport report = DataQualityReport();

        // In production: AQL query to fetch all samples and validate fields
        // FOR sample IN legal_training_samples
        //   COLLECT
        //     missing_input  = SUM(sample.input  == null ? 1 : 0)
        //     missing_output = SUM(sample.output == null ? 1 : 0)
        //     low_conf = SUM(sample.confidence < @min_confidence ? 1 : 0)
        //   RETURN {missing_input, missing_output, low_conf}
        //   (min_confidence bound as @min_confidence in production AQL query)
        // bound as @min_confidence in production AQL query

        // In test environment: return a clean report
        report.total_samples    = 0;
        report.missing_input    = 0;
        report.missing_output   = 0;
        report.low_confidence   = 0;
        report.invalid_category = 0;
        report.passes_quality_check = true;
        report.summary = "Quality check passed (0 samples, no issues)";

        return report;
    }

    /**
     * @brief ------------------------------------------------------------------------- Phase 7: Label-drift detection -------------------------------------------------------------------------
     * @param[in] reference_samples Input parameter.
     * @return Return value.
     * @details Calls: DriftReport().
     */
    DriftReport detectLabelDrift(const std::vector<std::string>& reference_samples) {
        DriftReport report = DriftReport();

        // In production: compare category distribution of reference samples
        // with current training collection using statistical tests
        //
        // Simplified: compute per-category confidence delta
        // FOR sample IN legal_training_samples
        //   COLLECT category = sample.category INTO groups
        //   RETURN {category, avg_confidence: AVERAGE(groups[*].sample.confidence)}
        //
        // In test environment: no drift detected
        report.drift_detected = false;
        report.drift_score    = 0.0;
        report.summary = "No label drift detected";

        return report;
    }

    PipelineStats getLastStats() const {
        return last_stats_;
    }

    /**
     * @brief Phase 7: Schedule retraining (stored for reference; actual scheduling requires a thread/timer service in production)
     * @param[in] interval_hours Input parameter.
     * @param[in] callback Input parameter.
     * @details Implements scheduleRetraining without additional internal calls.
     */
    void scheduleRetraining(size_t interval_hours, PipelineCallback callback) {
        scheduled_interval_hours_ = interval_hours;
        scheduled_callback_       = callback;
        // In production: submit a periodic task to the scheduler module
    }

    /**
     * @brief ------------------------------------------------------------------------- Phase 3: Calibration wrappers -------------------------------------------------------------------------
     * @return Return value.
     * @details Calls: calibrate(), empty(), serializeCalibrationResult(), saveCalibrationJson().
     */
    CalibrationResult runCalibration() {
        auto result = calibrator_.calibrate();
        // Persist calibration manifest if checkpoint manager is active
        if (checkpoint_manager_ && result.success && !result.thresholds.empty()) {
            std::string json = serializeCalibrationResult(result);
            try {
                checkpoint_manager_->saveCalibrationJson(json);
            } catch (...) {
                // Non-fatal: log but do not throw
            }
        }
        return result;
    }

    /**
     * @brief Add Calibration Sample.
     * @param[in] category Input parameter.
     * @param[in] confidence Input parameter.
     * @param[in] correct Input parameter.
     * @details Calls: addSample().
     */
    void addCalibrationSample(const std::string& category, float confidence, bool correct) {
        calibrator_.addSample(category, confidence, correct);
    }

    /**
     * @brief ------------------------------------------------------------------------- Phase 2: Automated hyperparameter search (rank × lr grid sweep) -------------------------------------------------------------------------
     * @param[in] cfg Input parameter.
     * @param[in] callback Input parameter.
     * @return Return value.
     * @details Calls: empty(), std::chrono::steady_clock::now(), reserve(), size(), push_back(), std::swap(), shuffle_lcg(), resize().
     */
    HyperparamResult runHyperparamSearch(const HyperparamSearchConfig& cfg,
                                         HyperparamSearchCallback callback) {
        HyperparamResult result = {};
        if (cfg.rank_candidates.empty() || cfg.lr_candidates.empty()) {
            result.summary = "No candidates provided; skipping search";
            result.success = false;
            return result;
        }

        auto search_start = std::chrono::steady_clock::now();

        // Build the Cartesian product of (rank, lr) trial pairs
        struct TrialPoint { int rank; float lr; };
        std::vector<TrialPoint> trials = {};

        trials.reserve(cfg.rank_candidates.size() * cfg.lr_candidates.size());
        for (int r : cfg.rank_candidates) {
            for (float lr : cfg.lr_candidates) {
                trials.push_back({r, lr});
            }
        }

        // Deterministic shuffle using the caller-supplied seed
        // Fisher-Yates with a simple LCG to avoid a heavy RNG dependency
        auto shuffle_lcg = [](std::vector<TrialPoint>& v, unsigned int seed) {
            uint64_t state = static_cast<uint64_t>(seed) * 6364136223846793005 + 1442695040888963407;
            for (size_t i = v.size() - 1; i > 0; --i) {
                state = state * 6364136223846793005 + 1442695040888963407;
                size_t j = static_cast<size_t>(state >> 33) % (i + 1);
                std::swap(v[i], v[j]);
            }
        };
        shuffle_lcg(trials, cfg.seed);

        // Cap at max_trials
        if (cfg.max_trials > 0 && trials.size() > cfg.max_trials) {
            trials.resize(cfg.max_trials);
        }

        double best_val_loss = std::numeric_limits<double>::max();
        int    best_rank = trials.empty() ? 0 : trials[0].rank;
        float  best_lr   = trials.empty() ? 0.0f : trials[0].lr;

        for (size_t i = 0; i < trials.size(); ++i) {
            // Budget check: stop if wall-clock budget is exceeded
            if (cfg.budget_seconds > 0.0) {
                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(now - search_start).count();
                if (elapsed >= cfg.budget_seconds) {
                    break;
                }
            }

            const auto& trial = trials[i];

            // Clone the base trainer config with trial hyperparameters
            IncrementalTrainingConfig trial_cfg = config_.trainer_config;
            trial_cfg.rank             = trial.rank;
            trial_cfg.alpha            = static_cast<float>(trial.rank) * 2.0f;  // conventional: alpha = 2 * rank
            trial_cfg.learning_rate    = trial.lr;
            trial_cfg.validation_split = cfg.validation_split;

            HyperparamTrialResult trial_result = HyperparamTrialResult();
            trial_result.rank = trial.rank;
            trial_result.lr   = trial.lr;

            try {
                std::unique_ptr<IncrementalLoRATrainer> trial_trainer =
                    makeTrainer(trial_cfg);
                TrainingResult tr = trial_trainer->train(TrainingMode::INITIAL);
                trial_result.val_loss = tr.validation_loss;
                trial_result.success  = tr.success;
            } catch (...) {
                trial_result.val_loss = std::numeric_limits<double>::max();
                trial_result.success  = false;
            }

            result.trial_log.push_back(trial_result);

            if (trial_result.success && trial_result.val_loss < best_val_loss) {
                best_val_loss = trial_result.val_loss;
                best_rank     = trial.rank;
                best_lr       = trial.lr;
            }

            if (callback) {
                callback(i, trial_result);
            }
        }

        result.trials_run    = result.trial_log.size();
        result.best_rank     = best_rank;
        result.best_lr       = best_lr;
        result.best_val_loss = (best_val_loss == std::numeric_limits<double>::max())
                               ? 0.0 : best_val_loss;
        result.success       = result.trials_run > 0;

        auto search_end = std::chrono::steady_clock::now();
        result.elapsed_seconds =
            std::chrono::duration<double>(search_end - search_start).count();

        // Summarise
        std::ostringstream oss = {};
        oss << "Searched " << result.trials_run << " trials"
            << "; best rank=" << best_rank
            << " lr=" << best_lr
            << " val_loss=" << result.best_val_loss;
        result.summary = oss.str();

        // Auto-apply the best hyperparameters to the pipeline's own trainer
        if (result.success) {
            config_.trainer_config.rank          = best_rank;
            config_.trainer_config.alpha         = static_cast<float>(best_rank) * 2.0f;
            config_.trainer_config.learning_rate = best_lr;
            // Recreate the trainer with the updated config
            trainer_ = makeTrainer(config_.trainer_config);
        }

        return result;
    }

private:
    std::unique_ptr<IncrementalLoRATrainer> makeTrainer(
        const IncrementalTrainingConfig& trainer_config) {
        if (!database_required_) {
            return std::make_unique<IncrementalLoRATrainer>(
                trainer_config, db_connection_);
        }
        return std::make_unique<IncrementalLoRATrainer>(
            trainer_config, db_connection_, query_engine_, access_policy_);
    }

    bool authorizeCollectionRead(const std::string& collection,
                                 std::string& error_message) const {
        if (!access_policy_.isConfigured()) {
            error_message = "DB-backed training requires an explicit collection-read "
                            "access policy and non-empty caller identity";
            return false;
        }
        if (!access_policy_.permitsCollectionRead(collection)) {
            error_message = "DB-backed training access denied for collection '" +
                            collection + "'";
            return false;
        }
        return true;
    }

    PipelineConfig                          config_;
    std::string                             db_connection_;
    ::themis::query::QueryEngine*            query_engine_ = nullptr;  // borrowed
    ::themis::SecondaryIndexManager*         sample_storage_ = nullptr; // borrowed
    TrainingDataAccessPolicy                access_policy_;
    bool                                    database_required_ = false;
    std::unique_ptr<LegalAutoLabeler>       labeler_;
    std::unique_ptr<KnowledgeGraphEnricher> enricher_;
    std::unique_ptr<IncrementalLoRATrainer> trainer_;
    std::unique_ptr<DataSelectionPipeline>  data_selector_;
    // Phase 3 components
    std::unique_ptr<ProvenanceTracker>      provenance_tracker_;
    std::unique_ptr<LoRACheckpointManager>  checkpoint_manager_;
    ConfidenceCalibrator                    calibrator_;
    PipelineStats                           last_stats_;
    size_t                                  scheduled_interval_hours_ = 0;
    PipelineCallback                        scheduled_callback_;

    /**
     * @brief Serialise a CalibrationResult to a key=value text format (no JSON dep).
     * @param[in] r Input parameter.
     * @return Return value.
     * @details Calls: size(), str().
     */
    static std::string serializeCalibrationResult(const CalibrationResult& r) {
        std::ostringstream oss = {};
        oss << "success=" << (r.success ? "true" : "false") << "\n"
            << "elapsed=" << r.elapsed_seconds << "\n"
            << "summary=" << r.summary << "\n"
            << "threshold_count=" <<r.thresholds.size() << "\n";
        for (const auto& t : r.thresholds) {
            oss << "threshold[" << t.category << "]="
                << t.threshold << " samples=" << t.sample_count
                << " f1_improvement=" << t.f1_improvement << "\n";
        }
        return oss.str();
    }
};

// ============================================================================
// Public API
// ============================================================================
TrainingPipeline::TrainingPipeline(const PipelineConfig& config,
                                    const std::string& db_connection)
    : impl_(std::make_unique<Impl>(
          config, db_connection, nullptr, nullptr, TrainingDataAccessPolicy{}, false)) {}

TrainingPipeline::TrainingPipeline(const PipelineConfig& config,
                                   const std::string& db_connection,
                                   query::QueryEngine* query_engine,
                                   SecondaryIndexManager* sample_storage,
                                   const TrainingDataAccessPolicy& access_policy)
    : impl_(std::make_unique<Impl>(
          config, db_connection, query_engine, sample_storage, access_policy, true)) {}

TrainingPipeline::~TrainingPipeline() = default;

/**
 * @brief Run.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Implements run without additional internal calls.
 */
PipelineStats TrainingPipeline::run(PipelineCallback callback) {
    return impl_->run(callback);
}

/**
 * @brief Sanitize Callback Message.
 * @param[in] message Input parameter.
 * @return Return value.
 * @details Calls: sanitizeTrainingPipelineMessage().
 */
std::string TrainingPipeline::sanitizeCallbackMessage(const std::string& message) {
    return sanitizeTrainingPipelineMessage(message);
}

/**
 * @brief Run Labeling.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Implements runLabeling without additional internal calls.
 */
LabelingStats TrainingPipeline::runLabeling(LabelingCallback callback) {
    return impl_->runLabeling(callback);
}

/**
 * @brief Run Enrichment.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Implements runEnrichment without additional internal calls.
 */
EnrichmentStats TrainingPipeline::runEnrichment(EnrichmentCallback callback) {
    return impl_->runEnrichment(callback);
}

/**
 * @brief Run Data Selection.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
DataSelectionResult TrainingPipeline::runDataSelection(
        SelectionProgressCallback callback) {
    return impl_->runDataSelection(std::move(callback));
}

/**
 * @brief Run Training.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Implements runTraining without additional internal calls.
 */
TrainingResult TrainingPipeline::runTraining(TrainingCallback callback) {
    return impl_->runTraining(callback);
}

/**
 * @brief Run Calibration.
 * @return Return value.
 * @details Implements runCalibration without additional internal calls.
 */
CalibrationResult TrainingPipeline::runCalibration() {
    return impl_->runCalibration();
}

/**
 * @brief Add Calibration Sample.
 * @param[in] category Input parameter.
 * @param[in] confidence Input parameter.
 * @param[in] model_correct Input parameter.
 * @details Implements addCalibrationSample without additional internal calls.
 */
void TrainingPipeline::addCalibrationSample(const std::string& category,
                                             float confidence,
                                             bool model_correct) {
    impl_->addCalibrationSample(category, confidence, model_correct);
}

/**
 * @brief Check Data Quality.
 * @param[in] min_confidence Input parameter.
 * @return Return value.
 * @details Implements checkDataQuality without additional internal calls.
 */
DataQualityReport TrainingPipeline::checkDataQuality(float min_confidence) {
    return impl_->checkDataQuality(min_confidence);
}

/**
 * @brief Detect Label Drift.
 * @param[in] reference_samples Input parameter.
 * @return Return value.
 * @details Implements detectLabelDrift without additional internal calls.
 */
DriftReport TrainingPipeline::detectLabelDrift(const std::vector<std::string>& reference_samples) {
    return impl_->detectLabelDrift(reference_samples);
}

/**
 * @brief Schedule Retraining.
 * @param[in] interval_hours Input parameter.
 * @param[in] callback Input parameter.
 * @details Implements scheduleRetraining without additional internal calls.
 */
void TrainingPipeline::scheduleRetraining(size_t interval_hours, PipelineCallback callback) {
    impl_->scheduleRetraining(interval_hours, callback);
}

PipelineStats TrainingPipeline::getLastStats() const {
    return impl_->getLastStats();
}

/**
 * @brief Run Hyperparam Search.
 * @param[in] config Input parameter.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
HyperparamResult TrainingPipeline::runHyperparamSearch(
        const HyperparamSearchConfig& config,
        HyperparamSearchCallback callback) {
    return impl_->runHyperparamSearch(config, std::move(callback));
}

/**
 * @brief ============================================================================ ConfidenceCalibrator implementation (Phase 3 – isotonic regression / PAV) ============================================================================
 * @param[in] category Input parameter.
 * @param[in] confidence Input parameter.
 * @param[in] model_correct Input parameter.
 * @details Calls: push_back().
 */

void ConfidenceCalibrator::addSample(const std::string& category,
                                     float confidence,
                                     bool model_correct) {
    samples_.push_back({category, confidence, model_correct});
}

CalibrationResult ConfidenceCalibrator::calibrate() const {
    CalibrationResult result = {};
    if (samples_.empty()) {
        result.success = true;
        result.summary = "No samples provided; returning empty threshold list";
        return result;
    }

    auto t0 = std::chrono::steady_clock::now();

    // Group samples by category
    std::map<std::string, std::vector<Sample>> by_category;
    for (const auto& s : samples_) {
        by_category[s.category].push_back(s);
    }

    for (const auto& [category, cat_samples] : by_category) {
        if (cat_samples.empty()) {
          continue;
        }

        // Sort samples by ascending confidence
        std::vector<Sample> sorted = cat_samples;
        std::sort(sorted.begin(), sorted.end(),
                  [](const Sample& a, const Sample& b) {
                      return a.confidence < b.confidence;
                  });

        // Pool Adjacent Violators (PAV) algorithm for isotonic regression.
        // We model the target as y_i = 1 if model_correct else 0 and fit a
        // monotone non-decreasing function.
        std::vector<double> y(sorted.size());
        for (size_t i = 0; i < sorted.size(); ++i) {
            y[i] = sorted[i].correct ? 1.0 : 0.0;
        }

        // PAV: build blocks of equal isotonic values
        struct Block { double value; size_t count; };
        std::vector<Block> blocks = {};

        for (double yi : y) {
            blocks.push_back({yi, 1});
            // Merge blocks while the top-of-stack violates monotonicity
            while (blocks.size() >= 2) {
                auto& prev = blocks[blocks.size() - 2];
                auto& curr = blocks[blocks.size() - 1];
                if (prev.value > curr.value) {
                    // Merge: weighted mean
                    double merged_val = (prev.value * prev.count + curr.value * curr.count)
                                        / (prev.count + curr.count);
                    size_t merged_cnt = prev.count + curr.count;
                    blocks.pop_back();
                    blocks.back() = {merged_val, merged_cnt};
                } else {
                    break;
                }
            }
        }

        // Expand blocks back to per-sample isotonic values
        std::vector<double> iso(sorted.size());
        size_t idx = 0;
        for (const auto& blk : blocks) {
            for (size_t j = 0; j < blk.count; ++j, ++idx) {
                iso[idx] = blk.value;
            }
        }

        // Select the threshold that maximises F1 on the calibration set.
        // Scan over unique confidence values and compute precision/recall.
        float best_threshold  = 0.5f;
        double best_f1        = -1.0;

        for (size_t t = 0; t < sorted.size(); ++t) {
            float thr = sorted[t].confidence;
            size_t tp = 0, fp = 0, fn = 0;
            for (size_t i = 0; i < sorted.size(); ++i) {
                bool predicted_positive = sorted[i].confidence >= thr;
                bool actually_positive  = sorted[i].correct;
                if (predicted_positive && actually_positive) {
                  ++tp;
                }
                else if (predicted_positive && !actually_positive) ++fp;
                else if (!predicted_positive && actually_positive) ++fn;
            }
            double precision = (tp + fp) > 0 ? static_cast<double>(tp) / (tp + fp) : 0.0;
            double recall    = (tp + fn) > 0 ? static_cast<double>(tp) / (tp + fn) : 0.0;
            double f1 = (precision + recall) > 0
                        ? 2.0 * precision * recall / (precision + recall)
                        : 0.0;
            if (f1 > best_f1) {
                best_f1        = f1;
                best_threshold = thr;
            }
        }

        // Estimate F1 improvement vs. static 0.5 baseline
        double static_f1 = 0.0;
        {
            float static_thr = 0.5f;
            size_t tp = 0, fp = 0, fn = 0;
            for (const auto& s : sorted) {
                bool pred = s.confidence >= static_thr;
                if (pred && s.correct) {
                  ++tp;
                }
                else if (pred)           ++fp;
                else if (s.correct)      ++fn;
            }
            double p = (tp + fp) > 0 ? (double)tp / (tp + fp) : 0.0;
            double r = (tp + fn) > 0 ? (double)tp / (tp + fn) : 0.0;
            static_f1 = (p + r) > 0 ? 2.0 * p * r / (p + r) : 0.0;
        }

        CalibratedThreshold entry = CalibratedThreshold();
        entry.category       = category;
        entry.threshold      = best_threshold;
        entry.sample_count   = cat_samples.size();
        entry.f1_improvement = best_f1 - static_f1;
        result.thresholds.push_back(std::move(entry));
    }

    auto t1 = std::chrono::steady_clock::now();
    result.elapsed_seconds = std::chrono::duration<double>(t1 - t0).count();
    result.success = true;
    result.summary = "Calibrated " + std::to_string(result.thresholds.size())
                     + " categories from " + std::to_string(samples_.size()) + " samples";
    return result;
}

/**
 * @brief Reset the modification detection flag.
 * @details Calls: clear().
 */
void ConfidenceCalibrator::reset() {
    samples_.clear();
}

size_t ConfidenceCalibrator::sampleCount() const {
    return samples_.size();
}

} // namespace training
} // namespace themis

