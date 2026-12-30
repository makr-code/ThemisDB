/**
 * @file automl_training_executor.h
 * @brief Trusted executor for materialized AutoML training snapshots.
 */
#pragma once

#include "analytics/automl.h"
#include "analytics/model_artifact_store.h"

#include <string>
#include <string_view>
#include <functional>
#include <optional>
#include <vector>

namespace themisdb::analytics {

/**
 * @brief Configuration consumed by the trusted server-side AutoML executor.
 */
struct AutoMLTrainingExecutionConfig {
    std::string target;
    AutoMLTask task = AutoMLTask::CLASSIFICATION;
    ModelAlgorithm algorithm = ModelAlgorithm::LOGISTIC_REGRESSION;
    AutoMLMetric metric = AutoMLMetric::F1;
    int max_trials = 50;
    int cross_validation_folds = 3;
    int random_seed = 42;
};

/** @brief Error categories from bounded snapshot decoding or AutoML training. */
enum class AutoMLTrainingExecutionStatus {
    Succeeded,
    InvalidInput,
    CorruptSnapshot,
    TrainingFailed
};

/** @brief Serialized trained model and stable execution evidence. */
struct AutoMLTrainingExecutionResult {
    AutoMLTrainingExecutionStatus status =
        AutoMLTrainingExecutionStatus::TrainingFailed;
    std::string error;
    std::string serialized_model;
    std::vector<std::string> feature_names;
    std::size_t record_count = 0;
};

/**
 * @brief Executes AutoML from exact snapshot rows without filesystem or network IO.
 * @param snapshot Restart-durable snapshot returned by
 *        `ModelArtifactStore::getTrainingSnapshot()`.
 * @param config Bounded task and algorithm selection.
 * @return A serialized inference-ready model on success, otherwise an explicit
 *         validation/corruption/training error.
 * @note Every row must decode to one JSON object containing the same non-target
 *       numeric feature set. Regression targets must be numeric; classification
 *       targets must be strings or numbers. The executor is synchronous and
 *       intended for a trusted worker boundary, not request admission code.
 */
[[nodiscard]] AutoMLTrainingExecutionResult executeAutoMLTraining(
    const ModelArtifactStore::DatasetSnapshot& snapshot,
    const AutoMLTrainingExecutionConfig& config) noexcept;

/** @brief Durable one-run claim and output-publication contract. */
struct AutoMLTrainingRunRequest {
    TrainingRunIdentity identity;
    AutoMLTrainingExecutionConfig config;
    ModelArtifactIdentity output_identity;
};

enum class AutoMLTrainingRunStatus {
    Succeeded,
    AlreadyFinished,
    InvalidInput,
    SnapshotUnavailable,
    CorruptSnapshot,
    TrainingFailed,
    StorageError,
    ArtifactConflict,
    ArtifactIncompatible
};

struct AutoMLTrainingRunResult {
    AutoMLTrainingRunStatus status = AutoMLTrainingRunStatus::StorageError;
    std::string error;
    std::size_t record_count = 0;
    std::string artifact_sha256;
};

struct AutoMLTrainingDispatchItem {
    TrainingRunIdentity identity;
    AutoMLTrainingRunStatus status =
        AutoMLTrainingRunStatus::StorageError;
    std::string error;
};

struct AutoMLTrainingDispatchResult {
    std::size_t scanned = 0;
    std::size_t attempted = 0;
    std::size_t completed = 0;
    std::size_t failed = 0;
    std::vector<AutoMLTrainingDispatchItem> items;
};

using AutoMLTrainingRequestFactory =
    std::function<std::optional<AutoMLTrainingRunRequest>(
        const TrainingRunRecord&)>;

/**
 * @brief Claims, executes and durably finalizes one restart-safe training run.
 * @param store Shared lifecycle store; must remain valid for the call.
 * @param request Tenant/run identity, training config and exact output artifact identity.
 * @return Succeeded after artifact+run finalization, AlreadyFinished for an
 *         idempotent terminal retry, or an explicit lifecycle failure including
 *         incompatible serialized output.
 * @note A `QUEUED` run is CAS-claimed; `RUNNING` is resumed after restart. Failure
 *       is persisted when the snapshot is present and run state is writable.
 *       This trusted synchronous function is intended for a worker boundary and
 *       performs no network admission or request authentication itself.
 */
[[nodiscard]] AutoMLTrainingRunResult executeAutoMLTrainingRun(
    ModelArtifactStore& store,
    const AutoMLTrainingRunRequest& request) noexcept;

/**
 * @brief Processes one bounded page of queued/running tenant runs.
 * @param store Lifecycle store used for listing, claiming and finalization.
 * @param tenant_id Authorized tenant namespace selected by the worker.
 * @param max_runs Positive maximum number of records to inspect and execute.
 * @param request_factory Trusted configuration/output policy for each run.
 * @return Bounded per-run outcomes without partial storage-page publication.
 * @note Terminal runs are skipped. Returning no request for a queued/running run
 *       records a per-item configuration failure but does not mutate that run.
 *       Scheduling, quotas and cross-process ownership remain worker policy.
 */
[[nodiscard]] AutoMLTrainingDispatchResult dispatchAutoMLTrainingRuns(
    ModelArtifactStore& store,
    std::string_view tenant_id,
    std::size_t max_runs,
    const AutoMLTrainingRequestFactory& request_factory) noexcept;

} // namespace themisdb::analytics
