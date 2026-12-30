/**
 * @file automl_training_executor.cpp
 * @brief Bounded synchronous AutoML execution over durable snapshot rows.
 */
#include "analytics/automl_training_executor.h"

#include "storage/base_entity.h"
#include "training/training_interfaces.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace themisdb::analytics {
namespace {

constexpr std::size_t kMaxFeatureCount = 4096;

bool snapshotDigestMatches(
    const std::vector<std::uint8_t>& bytes,
    std::string_view expected) {
    static constexpr unsigned char empty_input = 0;
    const auto* input = bytes.empty()
        ? &empty_input
        : bytes.data();
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(input, bytes.size(), digest.data(), &digest_size,
                   EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        return false;
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string actual;
    actual.reserve(64);
    for (unsigned int index = 0; index < digest_size; ++index) {
        actual.push_back(hex[digest[index] >> 4]);
        actual.push_back(hex[digest[index] & 0x0f]);
    }
    return actual == expected;
}

std::optional<std::uint64_t> readLength(
    std::string_view bytes, std::size_t& offset) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < 8) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (int index = 0; index < 8; ++index) {
        value = (value << 8) |
                static_cast<unsigned char>(bytes[offset++]);
    }
    return value;
}

bool supportedAlgorithm(AutoMLTask task, ModelAlgorithm algorithm) noexcept {
    if (task == AutoMLTask::CLASSIFICATION) {
        return algorithm == ModelAlgorithm::LOGISTIC_REGRESSION ||
               algorithm == ModelAlgorithm::DECISION_TREE ||
               algorithm == ModelAlgorithm::RANDOM_FOREST ||
               algorithm == ModelAlgorithm::GRADIENT_BOOSTING ||
               algorithm == ModelAlgorithm::KNN ||
               algorithm == ModelAlgorithm::ENSEMBLE;
    }
    return algorithm == ModelAlgorithm::LINEAR_REGRESSION ||
           algorithm == ModelAlgorithm::DECISION_TREE ||
           algorithm == ModelAlgorithm::RANDOM_FOREST ||
           algorithm == ModelAlgorithm::GRADIENT_BOOSTING ||
           algorithm == ModelAlgorithm::KNN ||
           algorithm == ModelAlgorithm::ENSEMBLE;
}

AutoMLTrainingExecutionResult failure(
    AutoMLTrainingExecutionStatus status, std::string message) {
    return {status, std::move(message), {}, {}, 0};
}

} // namespace

AutoMLTrainingExecutionResult executeAutoMLTraining(
    const ModelArtifactStore::DatasetSnapshot& snapshot,
    const AutoMLTrainingExecutionConfig& config) noexcept {
    try {
        if (config.target.empty() || config.target.size() > 1024 ||
            config.max_trials <= 0 || config.max_trials > 10000 ||
            config.cross_validation_folds < 2 ||
            config.cross_validation_folds > 20 ||
            !supportedAlgorithm(config.task, config.algorithm)) {
            return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                           "Invalid AutoML execution configuration");
        }
        if (snapshot.encoded_records.empty() ||
            snapshot.record_count == 0 ||
            snapshot.encoded_bytes != snapshot.encoded_records.size()) {
            return failure(AutoMLTrainingExecutionStatus::CorruptSnapshot,
                           "Snapshot payload is empty or inconsistent");
        }
        if (!snapshotDigestMatches(snapshot.encoded_records, snapshot.sha256)) {
            return failure(AutoMLTrainingExecutionStatus::CorruptSnapshot,
                           "Snapshot SHA-256 does not match its materialized rows");
        }

        const std::string_view bytes(
            reinterpret_cast<const char*>(snapshot.encoded_records.data()),
            snapshot.encoded_records.size());
        std::size_t offset = 0;
        std::vector<DataPoint> rows;
        rows.reserve(static_cast<std::size_t>(
            std::min<std::uint64_t>(
                snapshot.record_count,
                std::numeric_limits<std::size_t>::max())));
        std::vector<std::string> feature_names;

        for (std::size_t row_index = 0;
             row_index < snapshot.record_count; ++row_index) {
            const auto key_length = readLength(bytes, offset);
            if (!key_length || *key_length > bytes.size() - offset) {
                return failure(AutoMLTrainingExecutionStatus::CorruptSnapshot,
                               "Snapshot key length is invalid");
            }
            const auto key = bytes.substr(
                offset, static_cast<std::size_t>(*key_length));
            offset += static_cast<std::size_t>(*key_length);

            const auto value_length = readLength(bytes, offset);
            if (!value_length || *value_length > bytes.size() - offset) {
                return failure(AutoMLTrainingExecutionStatus::CorruptSnapshot,
                               "Snapshot value length is invalid");
            }
            const auto value = bytes.substr(
                offset, static_cast<std::size_t>(*value_length));
            offset += static_cast<std::size_t>(*value_length);

            auto entity = themis::BaseEntity::deserialize(
                std::string(key), std::vector<uint8_t>(
                    value.begin(), value.end()));
            const auto document =
                nlohmann::json::parse(entity.toJson());
            if (!document.is_object() || !document.contains(config.target)) {
                return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                               "Training row is missing the configured target");
            }

            DataPoint row;
            row.id = std::string(key);
            std::vector<std::string> current_features;
            for (auto it = document.begin(); it != document.end(); ++it) {
                if (it.key() == config.target) {
                    continue;
                }
                if (!it->is_number()) {
                    return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                                   "All non-target training fields must be numeric");
                }
                const double number = it->get<double>();
                if (!std::isfinite(number)) {
                    return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                                   "Training features must be finite");
                }
                row.set(it.key(), number);
                current_features.push_back(it.key());
            }
            if (row_index == 0) {
                feature_names = std::move(current_features);
                if (feature_names.empty() ||
                    feature_names.size() > kMaxFeatureCount) {
                    return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                                   "Training feature count is invalid");
                }
            } else if (current_features != feature_names) {
                return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                               "Training rows do not share one feature schema");
            }

            const auto& target = document.at(config.target);
            if (config.task == AutoMLTask::REGRESSION) {
                if (!target.is_number()) {
                    return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                                   "Regression target must be numeric");
                }
                row.set(config.target, target.get<double>());
            } else if (target.is_string()) {
                row.set(config.target, target.get<std::string>());
            } else if (target.is_number_integer()) {
                row.set(config.target, target.get<int64_t>());
            } else if (target.is_number()) {
                row.set(config.target, target.get<double>());
            } else {
                return failure(AutoMLTrainingExecutionStatus::InvalidInput,
                               "Classification target type is unsupported");
            }
            rows.push_back(std::move(row));
        }
        if (offset != bytes.size()) {
            return failure(AutoMLTrainingExecutionStatus::CorruptSnapshot,
                           "Snapshot contains trailing bytes");
        }

        AutoMLConfig automl_config;
        automl_config.target = config.target;
        automl_config.task = config.task;
        automl_config.metric = config.metric;
        automl_config.max_trials = config.max_trials;
        automl_config.cv_folds = config.cross_validation_folds;
        automl_config.random_seed = config.random_seed;
        automl_config.feature_engineering = false;
        automl_config.ensemble = false;
        automl_config.algorithms = {config.algorithm};

        AutoML automl;
        auto model = config.task == AutoMLTask::CLASSIFICATION
            ? automl.trainClassifier(rows, automl_config)
            : automl.trainRegressor(rows, automl_config);
        AutoMLTrainingExecutionResult result;
        result.status = AutoMLTrainingExecutionStatus::Succeeded;
        result.serialized_model = model.serialize();
        result.feature_names = std::move(feature_names);
        result.record_count = rows.size();
        return result;
    } catch (const std::invalid_argument& error) {
        return failure(AutoMLTrainingExecutionStatus::InvalidInput, error.what());
    } catch (const std::exception& error) {
        return failure(AutoMLTrainingExecutionStatus::TrainingFailed, error.what());
    } catch (...) {
        return failure(AutoMLTrainingExecutionStatus::TrainingFailed,
                       "Unknown AutoML training failure");
    }
}

AutoMLTrainingRunResult executeAutoMLTrainingRun(
    ModelArtifactStore& store,
    const AutoMLTrainingRunRequest& request) noexcept {
    const auto fail = [](AutoMLTrainingRunStatus status, std::string error) {
        return AutoMLTrainingRunResult{status, std::move(error), 0, {}};
    };
    try {
        if (request.identity.tenant_id.empty() ||
            request.identity.tenant_id != request.output_identity.tenant_id ||
            request.config.target.empty()) {
            return fail(AutoMLTrainingRunStatus::InvalidInput,
                        "Invalid training run execution request");
        }

        auto current = store.getTrainingRun(request.identity);
        if (current.status == ModelArtifactStore::TrainingRunReadStatus::NotFound) {
            return fail(AutoMLTrainingRunStatus::SnapshotUnavailable,
                        "Training run not found");
        }
        if (current.status != ModelArtifactStore::TrainingRunReadStatus::Found ||
            !current.run) {
            return fail(AutoMLTrainingRunStatus::StorageError,
                        "Unable to read training run");
        }
        if (current.run->status == themis::training::JobStatus::Completed) {
            return {AutoMLTrainingRunStatus::AlreadyFinished, {}, 0,
                    current.run->output_artifact_sha256};
        }
        if (current.run->status == themis::training::JobStatus::Failed ||
            current.run->status == themis::training::JobStatus::Cancelled) {
            return fail(AutoMLTrainingRunStatus::AlreadyFinished,
                        current.run->execution_error);
        }
        if (current.run->status == themis::training::JobStatus::Queued) {
            const auto claim = store.transitionTrainingRun(
                request.identity,
                themis::training::JobStatus::Queued,
                themis::training::JobStatus::Running);
            if (claim == ModelArtifactStore::TrainingRunTransitionStatus::Conflict) {
                return fail(AutoMLTrainingRunStatus::StorageError,
                            "Training run was claimed concurrently");
            }
            if (claim != ModelArtifactStore::TrainingRunTransitionStatus::Updated) {
                return fail(AutoMLTrainingRunStatus::StorageError,
                            "Unable to claim training run");
            }
        } else if (current.run->status != themis::training::JobStatus::Running) {
            return fail(AutoMLTrainingRunStatus::InvalidInput,
                        "Training run cannot execute from its current state");
        }

        auto snapshot = store.getTrainingSnapshot(request.identity);
        if (snapshot.status !=
                ModelArtifactStore::TrainingSnapshotReadStatus::Found ||
            !snapshot.snapshot) {
            const std::string error =
                snapshot.status ==
                    ModelArtifactStore::TrainingSnapshotReadStatus::Corrupt
                    ? "Training snapshot is corrupt"
                    : "Training snapshot is unavailable";
            const auto persisted =
                store.failTrainingRun(request.identity, error);
            (void)persisted;
            return fail(snapshot.status ==
                            ModelArtifactStore::TrainingSnapshotReadStatus::Corrupt
                            ? AutoMLTrainingRunStatus::CorruptSnapshot
                            : AutoMLTrainingRunStatus::SnapshotUnavailable,
                        error);
        }

        const auto execution =
            executeAutoMLTraining(*snapshot.snapshot, request.config);
        if (execution.status != AutoMLTrainingExecutionStatus::Succeeded) {
            const auto failure_status =
                store.failTrainingRun(request.identity, execution.error);
            if (failure_status !=
                ModelArtifactStore::TrainingRunFinalizeStatus::Updated) {
                return fail(AutoMLTrainingRunStatus::StorageError,
                            "Training failed and its failure could not be persisted");
            }
            return fail(AutoMLTrainingRunStatus::TrainingFailed,
                        execution.error);
        }

        const auto finalized = store.completeTrainingRun(
            request.identity, request.output_identity,
            execution.serialized_model);
        if (finalized != ModelArtifactStore::TrainingRunFinalizeStatus::Updated) {
            if (finalized == ModelArtifactStore::TrainingRunFinalizeStatus::Conflict) {
                return fail(AutoMLTrainingRunStatus::ArtifactConflict,
                            "Output artifact or completed run conflicts");
            }
            if (finalized ==
                ModelArtifactStore::TrainingRunFinalizeStatus::ArtifactIncompatible) {
                const auto persisted = store.failTrainingRun(
                    request.identity, "Output artifact is not inference-ready");
                (void)persisted;
                return fail(AutoMLTrainingRunStatus::ArtifactIncompatible,
                            "Output artifact is not inference-ready");
            }
            return fail(AutoMLTrainingRunStatus::StorageError,
                        "Unable to publish training result");
        }
        auto refreshed = store.getTrainingRun(request.identity);
        return {
            AutoMLTrainingRunStatus::Succeeded,
            {},
            execution.record_count,
            refreshed.status ==
                        ModelArtifactStore::TrainingRunReadStatus::Found &&
                    refreshed.run
                ? refreshed.run->output_artifact_sha256
                : std::string{}
        };
    } catch (const std::exception& error) {
        const auto persisted =
            store.failTrainingRun(request.identity, error.what());
        (void)persisted;
        return fail(AutoMLTrainingRunStatus::TrainingFailed, error.what());
    } catch (...) {
        const auto persisted = store.failTrainingRun(
            request.identity, "Unknown training executor failure");
        (void)persisted;
        return fail(AutoMLTrainingRunStatus::TrainingFailed,
                    "Unknown training executor failure");
    }
}

AutoMLTrainingDispatchResult dispatchAutoMLTrainingRuns(
    ModelArtifactStore& store,
    std::string_view tenant_id,
    std::size_t max_runs,
    const AutoMLTrainingRequestFactory& request_factory) noexcept {
    AutoMLTrainingDispatchResult result;
    if (tenant_id.empty() || tenant_id.size() > 1024 ||
        max_runs == 0 || !request_factory) {
        return result;
    }
    try {
        auto page = store.listTrainingRuns(tenant_id, max_runs);
        if (page.status !=
            ModelArtifactStore::TrainingRunListStatus::Ok) {
            return result;
        }
        result.scanned = page.runs.size();
        result.items.reserve(page.runs.size());
        for (const auto& run : page.runs) {
            if (run.status != themis::training::JobStatus::Queued &&
                run.status != themis::training::JobStatus::Running) {
                continue;
            }
            auto request = request_factory(run);
            if (!request ||
                request->identity.tenant_id != run.identity.tenant_id ||
                request->identity.run_id != run.identity.run_id) {
                ++result.failed;
                result.items.push_back({
                    run.identity,
                    AutoMLTrainingRunStatus::InvalidInput,
                    "Worker request policy rejected or mismatched the run"});
                continue;
            }
            ++result.attempted;
            const auto executed =
                executeAutoMLTrainingRun(store, *request);
            if (executed.status == AutoMLTrainingRunStatus::Succeeded ||
                executed.status == AutoMLTrainingRunStatus::AlreadyFinished) {
                ++result.completed;
            } else {
                ++result.failed;
            }
            result.items.push_back({
                run.identity, executed.status, executed.error});
        }
        return result;
    } catch (...) {
        return result;
    }
}

} // namespace themisdb::analytics
