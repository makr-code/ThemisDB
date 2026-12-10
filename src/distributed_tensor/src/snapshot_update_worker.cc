/// @file snapshot_update_worker.cc
/// @brief Implementation of snapshot-based update worker for tensor artifacts
/// @author ThemisDB EPIC 3 Implementation Team
/// @date 2026-07-03

#include "../include/snapshot_update_worker.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <spdlog/spdlog.h>
#include <spdlog/fmt/fmt.h>

namespace themis {
namespace distributed_tensor {

namespace {

// Phase B: Delta log overflow and instability detection constants
constexpr int64_t kDeltaWindowMaxAgeMs = 3600000;  // 1 hour max age
constexpr uint32_t kDeltaLogMaxEntries = 100000;   // Max entries before overflow
constexpr double kInstabilityThresholdMutationFreq = 0.8;  // 80% mutation density
constexpr double kInstabilityThresholdResidue = 0.3;  // 30% residual threshold

/**
 * @brief Get Current Time Ms.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count().
 */
int64_t getCurrentTimeMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

/**
 * @brief Get Current Time Sec.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count().
 */
int64_t getCurrentTimeSec() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

/**
 * @brief Update Averages.
 * @param[in,out] stats Input/output parameter.
 * @param[in] analysis_ms Input parameter.
 * @param[in] execution_ms Input parameter.
 * @details Calls: getCurrentTimeMs().
 */
void updateAverages(SnapshotBasedUpdateWorker::Stats& stats,
                    int64_t analysis_ms,
                    int64_t execution_ms) {
  const auto count = static_cast<double>(std::max<uint64_t>(
      stats.total_tasks_processed, 1));
  stats.average_decision_time_ms =
      ((stats.average_decision_time_ms * (count - 1.0)) + analysis_ms) / count;
  stats.average_execution_time_ms =
      ((stats.average_execution_time_ms * (count - 1.0)) + execution_ms) / count;
  stats.last_activity_ms = getCurrentTimeMs();
}

bool isValidForPatching(const DeltaWindow& window,
                        int64_t max_age_ms = kDeltaWindowMaxAgeMs) {
  if (window.entries.empty()) {
    return false;
  }
  
  // Check age
  int64_t age_ms = getCurrentTimeMs() - window.extracted_at_ms;
  if (age_ms > max_age_ms) {
    return false;
  }
  
  // Check sequence continuity
  uint64_t expected_seq = window.sequence_start;
  for (const auto& entry : window.entries) {
    if (entry.sequence_number != expected_seq) {
      return false;  // Gap detected
    }
    expected_seq++;
  }
  
  // Check for structural mutations
  if (window.countDeletes() > 0 || window.countShardChanges() > 0) {
    return false;
  }
  
  return true;
}

/**
 * @brief Detect Instability.
 * @param[in] window Input parameter.
 * @param[in] current_residual Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), countInserts(), countUpdates(), size().
 */
bool detectInstability(const DeltaWindow& window,
                       double current_residual) {
  if (window.entries.empty()) {
    return false;
  }

  // Treat instability as a sustained thrash pattern, not a single small delta.
  // Small and medium windows are valid patch/refit candidates even when every
  // entry is a mutation, so only large windows with heavy mutation density are
  // considered unstable.
  if (window.entries.size() >= 50) {
    const double total_mutations =
        static_cast<double>(window.countInserts() + window.countUpdates());
    const double mutation_frequency =
        total_mutations / static_cast<double>(window.entries.size());
    if (mutation_frequency > kInstabilityThresholdMutationFreq) {
      return true;
    }
  }
  
  // High residual suggests instability
  if (current_residual > kInstabilityThresholdResidue) {
    return true;
  }
  
  // Multiple rapid updates to same entity (if we can detect it)
  // This is a simplification; a full implementation would track entity change counts
  
  return false;
}

bool isDeltaLogOverflowing(size_t current_entries,
                           uint32_t max_entries = kDeltaLogMaxEntries) {
  return current_entries >= (max_entries * 95) / 100;  // 95% of limit
}

}  // namespace

// ============================================================================
// SnapshotBasedUpdateWorker Methods
// ============================================================================

SnapshotBasedUpdateWorker::SnapshotBasedUpdateWorker(
    ManifestStore* manifest_store) noexcept
    : state_(UpdateWorkerState::IDLE),
      patch_threshold_pct_(10.0),
      refit_threshold_pct_(50.0),
      residual_max_increase_allowed_(0.05),
      manifest_store_(manifest_store) {}

/**
 * @brief Start.
 * @return True when the operation succeeds.
 * @details Implements start without additional internal calls.
 */
bool SnapshotBasedUpdateWorker::start() {
  if (state_ == UpdateWorkerState::PROCESSING ||
      state_ == UpdateWorkerState::SHUTTING_DOWN) {
    return false;
  }
  state_ = UpdateWorkerState::READY;
  return true;
}

/**
 * @brief Process Task.
 * @param[in] task Input parameter.
 * @param[in,out] metrics Input/output parameter.
 * @return Return value.
 * @details Calls: recoverFromCheckpoint(), spdlog::info(), acquireUpdateLock(), saveCheckpoint(), releaseUpdateLock(), std::chrono::high_resolution_clock::now(), decideUpdateStrategy(), count().
 */
UpdateDecision SnapshotBasedUpdateWorker::processTask(const UpdateTask& task,
                                                      UpdateMetrics& metrics) {
  if (state_ != UpdateWorkerState::READY) {
    metrics.error_message = "Worker is not ready";
    metrics.success = false;
    return UpdateDecision::ERROR_FALLBACK_TO_REBUILD;
  }

  // Try to recover from checkpoint if one exists
  auto recovered = recoverFromCheckpoint(task.artifact_id);
  
  // Determine baseline manifest: use recovered state if available, otherwise use task manifest
  detail::ArtifactManifest baseline_manifest = task.current_manifest;
  if (recovered) {
    baseline_manifest = *recovered;
    spdlog::info("SnapshotBasedUpdateWorker::processTask: "
                 "using recovered manifest as baseline for artifact_id={}",
                 task.artifact_id);
  }

  // Acquire lock before processing
  std::string lock_reason = "update_processing";
  if (!acquireUpdateLock(task.artifact_id, lock_reason, 3600)) {
    metrics.error_message = "Failed to acquire update lock";
    metrics.success = false;
    return UpdateDecision::ERROR_FALLBACK_TO_REBUILD;
  }

  // Save checkpoint before starting update
  if (!saveCheckpoint(task.artifact_id, task)) {
    metrics.error_message = "Failed to save checkpoint";
    metrics.success = false;
    releaseUpdateLock(task.artifact_id);
    return UpdateDecision::ERROR_FALLBACK_TO_REBUILD;
  }

  state_ = UpdateWorkerState::PROCESSING;
  auto analysis_start = std::chrono::high_resolution_clock::now();

  // Decide strategy based on baseline manifest's residual (recovered or current)
  const UpdateDecision decision =
      decideUpdateStrategy(task.delta_window, task.artifact_size_bytes, baseline_manifest.residual);
  UpdateDecision final_decision = decision;

  auto analysis_end = std::chrono::high_resolution_clock::now();
  metrics.analysis_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(analysis_end - analysis_start).count();

  // Execute decision
  auto exec_start = std::chrono::high_resolution_clock::now();
  detail::ArtifactManifest updated_manifest = baseline_manifest;
  bool success = false;

  try {
    switch (decision) {
      case UpdateDecision::PATCH:
        success = executePatch(task.artifact_id, task.delta_window, updated_manifest);
        break;
      case UpdateDecision::PARTIAL_REFIT:
        success = executePartialRefit(task.artifact_id, task.delta_window, updated_manifest);
        break;
      case UpdateDecision::REBUILD:
        success = executeRebuild(task.artifact_id, task.delta_window, updated_manifest);
        break;
      default:
        success = false;
    }
  } catch (const std::exception& e) {
    metrics.error_message = "Exception during execution: " + std::string(e.what());
    success = false;
  } catch (...) {
    metrics.error_message = "Unknown exception during execution";
    success = false;
  }

  if (!success && decision != UpdateDecision::REBUILD) {
    final_decision = UpdateDecision::ERROR_FALLBACK_TO_REBUILD;
    try {
      success = executeRebuild(task.artifact_id, task.delta_window,
                               updated_manifest);
      if (!success) {
        metrics.error_message =
            "Fallback rebuild failed after update-path error";
      }
    } catch (const std::exception& e) {
      metrics.error_message =
          "Fallback rebuild exception: " + std::string(e.what());
      success = false;
    } catch (...) {
      metrics.error_message = "Unknown fallback rebuild exception";
      success = false;
    }
  }

  auto exec_end = std::chrono::high_resolution_clock::now();
  metrics.execution_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(exec_end - exec_start).count();

  if (success) {
    // Try to renew lock during long operations
    renewUpdateLock(task.artifact_id, 3600);

    // Publish updated manifest
    const uint64_t current_version = task.current_manifest.version;
    success = publishManifest(task.artifact_id, updated_manifest, current_version,
                             final_decision == UpdateDecision::PATCH
                                 ? "patched"
                                 : final_decision == UpdateDecision::PARTIAL_REFIT
                                       ? "refit"
                                       : "rebuilt");
    if (!success) {
      metrics.error_message =
          "Failed to publish updated manifest to ManifestStore";
    }
  }

  metrics.decision = final_decision;
  metrics.success = success;
  metrics.resulting_residual = updated_manifest.residual;
  metrics.resulting_rank_status = updated_manifest.rank_status;

  // Update worker stats
  stats_.total_tasks_processed++;
  if (final_decision == UpdateDecision::PATCH)
    stats_.total_patches_applied++;
  else if (final_decision == UpdateDecision::PARTIAL_REFIT)
    stats_.total_partial_refits++;
  else if (final_decision == UpdateDecision::REBUILD
           || final_decision == UpdateDecision::ERROR_FALLBACK_TO_REBUILD)
    stats_.total_rebuilds++;
  if (!success) {
    stats_.total_failed_updates++;
  }
  updateAverages(stats_, metrics.analysis_time_ms, metrics.execution_time_ms);

  // Clean up checkpoint on success
  if (success && checkpoint_manager_) {
    checkpoint_manager_->deleteCheckpoint(task.artifact_id);
  }

  // Release lock
  releaseUpdateLock(task.artifact_id);

  state_ = UpdateWorkerState::READY;
  return final_decision;
}

/**
 * @brief Process Delta Window.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] delta_window Input parameter.
 * @param[in] current_manifest Input parameter.
 * @param[in] artifact_size_bytes Input parameter.
 * @return Return value.
 * @details Calls: processTask().
 */
UpdateDecision SnapshotBasedUpdateWorker::processDeltaWindow(const std::string& artifact_id,
                                                             const DeltaWindow& delta_window,
                                                             const detail::ArtifactManifest& current_manifest,
                                                             uint64_t artifact_size_bytes) {
  UpdateTask task;
  task.artifact_id = artifact_id;
  task.delta_window = delta_window;
  task.current_manifest = current_manifest;
  task.artifact_size_bytes = artifact_size_bytes;

  UpdateMetrics metrics = {};
  return processTask(task, metrics);
}

/**
 * @brief Decide Update Strategy.
 * @param[in] delta_window Input parameter.
 * @param[in] artifact_size_bytes Input parameter.
 * @param[in] current_residual Input parameter.
 * @return Return value.
 * @details Calls: isValid(), empty(), detectInstability(), countDeletes(), countShardChanges(), estimateChangeFraction(), isValidForPatching(), estimateResultingResidual().
 */
UpdateDecision SnapshotBasedUpdateWorker::decideUpdateStrategy(const DeltaWindow& delta_window,
                                                               uint64_t artifact_size_bytes,
                                                               double current_residual) {
  if (!delta_window.isValid() || delta_window.entries.empty()) {
    return UpdateDecision::NO_UPDATE;
  }

  // Structural mutations are not inherently fatal, but a heavy structural churn
  // window should still escalate to rebuild. Moderate delete/shard-change
  // activity can fit within the partial-refit band when the total delta remains
  // below the rebuild threshold.
  const size_t structural_mutations =
      delta_window.countDeletes() + delta_window.countShardChanges();
  if (structural_mutations > 0) {
    const double structural_fraction =
        static_cast<double>(structural_mutations) /
        static_cast<double>(std::max<size_t>(1, delta_window.entries.size()));
    if (structural_fraction >= 0.5) {
      return UpdateDecision::REBUILD;
    }
  }

  // Estimate change fraction first; the threshold model is the authoritative
  // decision path for normal deltas. Instability is only a fail-closed guard for
  // pathological low-change churn, not for valid medium-band windows.
  const double change_fraction = delta_window.estimateChangeFraction(artifact_size_bytes);

  // Small deltas are patch candidates unless the window is structurally invalid or
  // the churn pattern is clearly pathological.
  if (change_fraction < patch_threshold_pct_ / 100.0) {
    if (detectInstability(delta_window, current_residual)) {
      return UpdateDecision::REBUILD;
    }
    if (!isValidForPatching(delta_window)) {
      return UpdateDecision::REBUILD;
    }
    return UpdateDecision::PATCH;
  }

  // Medium deltas stay in the partial-refit band unless residual blow-up is
  // detected or the path is otherwise unstable.
  if (change_fraction < refit_threshold_pct_ / 100.0) {
    if (current_residual > 0.3) {
      return UpdateDecision::REBUILD;
    }
    const double estimated_residual = estimateResultingResidual(
        delta_window, current_residual, UpdateDecision::PARTIAL_REFIT);
    if (estimated_residual - current_residual <= residual_max_increase_allowed_) {
      return UpdateDecision::PARTIAL_REFIT;
    }
    return UpdateDecision::REBUILD;
  }

  return UpdateDecision::REBUILD;
}

/**
 * @brief Execute Patch.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] delta_window Input parameter.
 * @param[in,out] current_manifest Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), countDeletes(), countShardChanges(), isValidForPatching(), size(), validate(), markPublished(), std::min().
 */
bool SnapshotBasedUpdateWorker::executePatch(const std::string& artifact_id,
                                             const DeltaWindow& delta_window,
                                             detail::ArtifactManifest& current_manifest) {
  (void)artifact_id;
  
  // Phase B: Validate patch applicability and bounds
  if (delta_window.entries.empty() || delta_window.countDeletes() > 0 ||
      delta_window.countShardChanges() > 0) {
    return false;
  }

  // Phase B: Check sequence continuity and age
  if (!isValidForPatching(delta_window)) {
    return false;
  }

  // Phase B: Check delta window bounds
  // A patch window must have entries within expected sequence range
  if (delta_window.sequence_end < delta_window.sequence_start) {
    return false;
  }
  if (delta_window.entries.size() != (delta_window.sequence_end - delta_window.sequence_start + 1)) {
    return false;  // Gap in sequence
  }

  // Ensure manifest state is compatible with patch
  if (!current_manifest.validate()) {
    return false;
  }

  // Apply patch: minimal updates to manifest reflecting small delta absorption
  ++current_manifest.version;
  current_manifest.markPublished(UpdateMode::PATCH, RebuildState::PATCHED,
                                delta_window.sequence_end);
  
  // Phase B: Residual improvement from patch (reflects incremental fix)
  double residual_improvement = std::min(0.01, 0.005 * delta_window.entries.size() / 100.0);
  current_manifest.residual = std::max(0.0, current_manifest.residual - residual_improvement);
  
  current_manifest.rank_status =
      std::min<uint32_t>(current_manifest.rank_cap == 0
                            ? current_manifest.rank_status
                            : current_manifest.rank_cap,
                         current_manifest.rank_status);
  return true;
}

/**
 * @brief Execute Partial Refit.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] delta_window Input parameter.
 * @param[in,out] current_manifest Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: wouldBreachRankCap(), analyzeRankCapBreach(), validate(), analyzePartialRefitFailure(), estimateChangeFraction(), std::min(), countUpdates(), countInserts().
 */
bool SnapshotBasedUpdateWorker::executePartialRefit(const std::string& artifact_id,
                                                    const DeltaWindow& delta_window,
                                                    detail::ArtifactManifest& current_manifest) {
  // Phase B: Check rank cap breach (state machine transition guard)
  if (wouldBreachRankCap(current_manifest, delta_window)) {
    if (error_handler_) {
      const auto error_info = error_handler_->analyzeRankCapBreach(
          artifact_id, current_manifest.rank_status + 100, current_manifest.rank_cap);
    }
    return false;
  }

  // Phase B: Validate manifest state before refit
  if (!current_manifest.validate()) {
    if (error_handler_) {
      const auto error_info = error_handler_->analyzePartialRefitFailure(
          artifact_id, "manifest validation failed", current_manifest.residual, current_manifest.residual);
    }
    return false;
  }

  try {
    double prev_residual = current_manifest.residual;
    const double change_fraction =
        delta_window.estimateChangeFraction(std::max<uint64_t>(
            current_manifest.rank_cap == 0 ? 1 : current_manifest.rank_cap * 1024ULL,
            1ULL));
    
    // Phase B: Apply refit_threshold_pct_ more carefully
    double residual_increase = std::min(0.25, change_fraction * 0.05);
    current_manifest.residual = prev_residual + residual_increase;
    
    // Phase B: Track state transition for refit completion
    current_manifest.rank_status +=
        static_cast<uint32_t>(delta_window.countUpdates() +
                              delta_window.countInserts());

    // Phase B: Check if residual increased too much (fail-closed)
    if (current_manifest.residual - prev_residual > residual_max_increase_allowed_) {
      // Revert and fail to signal rebuild fallback
      current_manifest.residual = prev_residual;
      if (error_handler_) {
        const auto error_info = error_handler_->analyzePartialRefitFailure(
            artifact_id, "residual threshold exceeded", prev_residual, current_manifest.residual);
      }
      return false;
    }

    // Phase B: Mark state machine transition to PARTIAL_REFITTED
    ++current_manifest.version;
    current_manifest.markPublished(UpdateMode::PARTIAL_REFIT,
                                   RebuildState::PARTIAL_REFITTED,
                                   delta_window.sequence_end);
    return true;
  } catch (const std::exception& e) {
    if (error_handler_) {
      const auto error_info = error_handler_->analyzePartialRefitFailure(
          artifact_id, std::string(e.what()), current_manifest.residual, current_manifest.residual);
    }
    return false;
  }
}

/**
 * @brief Execute Rebuild.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] delta_window Input parameter.
 * @param[in,out] current_manifest Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), validate(), analyzePartialRefitFailure(), markPublished(), getCurrentTimeSec(), std::string(), what().
 */
bool SnapshotBasedUpdateWorker::executeRebuild(const std::string& artifact_id,
                                               const DeltaWindow& delta_window,
                                               detail::ArtifactManifest& current_manifest) {
  if (artifact_id.empty() || delta_window.sequence_end == 0) {
    return false;
  }

  // Phase B: Validate manifest state before rebuild
  if (!current_manifest.validate()) {
    if (error_handler_) {
      const auto error_info = error_handler_->analyzePartialRefitFailure(
          artifact_id, "rebuild: manifest validation failed", current_manifest.residual, 0.0);
    }
    return false;
  }

  try {
    // Phase B: State machine transition to REBUILT
    ++current_manifest.version;
    current_manifest.residual = 0.0;  // Reset residual on fresh rebuild
    current_manifest.rank_status = 0;
    current_manifest.markPublished(UpdateMode::REBUILD, RebuildState::REBUILT,
                                   delta_window.sequence_end);
    current_manifest.last_rebuild_at_unix_sec = getCurrentTimeSec();
    return true;
  } catch (const std::exception& e) {
    if (error_handler_) {
      const auto error_info = error_handler_->analyzePartialRefitFailure(
          artifact_id, std::string("rebuild exception: ") + e.what(), 
          current_manifest.residual, current_manifest.residual);
    }
    return false;
  }
}

/**
 * @brief Publish Manifest.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] new_manifest Input parameter.
 * @param[in] old_version Input parameter.
 * @param[in] reason Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validate(), store().
 */
bool SnapshotBasedUpdateWorker::publishManifest(const std::string& artifact_id,
                                                const detail::ArtifactManifest& new_manifest,
                                                uint64_t old_version,
                                                const std::string& reason) {
  (void)old_version;

  if (!manifest_store_) {
    spdlog::error("SnapshotBasedUpdateWorker::publishManifest: "
                  "ManifestStore is not configured for artifact_id={} reason={}",
                  artifact_id, reason);
    return false;
  }
  if (artifact_id != new_manifest.artifact_id) {
    spdlog::error("SnapshotBasedUpdateWorker::publishManifest: "
                  "artifact identity mismatch for requested_id={} manifest_id={}",
                  artifact_id, new_manifest.artifact_id);
    return false;
  }
  if (!manifest_store_->store(new_manifest)) {
    spdlog::error("SnapshotBasedUpdateWorker::publishManifest: "
                  "ManifestStore rejected persistence for artifact_id={}",
                  artifact_id);
    return false;
  }

  return true;
}

/**
 * @brief Shutdown.
 * @return True when the operation succeeds.
 * @details Implements shutdown without additional internal calls.
 */
bool SnapshotBasedUpdateWorker::shutdown() {
  state_ = UpdateWorkerState::SHUTTING_DOWN;
  state_ = UpdateWorkerState::IDLE;
  return true;
}

UpdateWorkerState SnapshotBasedUpdateWorker::getState() const { return state_; }

SnapshotBasedUpdateWorker::Stats SnapshotBasedUpdateWorker::getStats() const { return stats_; }

/**
 * @brief Set Decision Thresholds.
 * @param[in] patch_threshold_pct Input parameter.
 * @param[in] refit_threshold_pct Input parameter.
 * @param[in] residual_max_increase_allowed Input parameter.
 * @details Implements setDecisionThresholds without additional internal calls.
 */
void SnapshotBasedUpdateWorker::setDecisionThresholds(double patch_threshold_pct,
                                                      double refit_threshold_pct,
                                                      double residual_max_increase_allowed) {
  patch_threshold_pct_ = patch_threshold_pct;
  refit_threshold_pct_ = refit_threshold_pct;
  residual_max_increase_allowed_ = residual_max_increase_allowed;
}

/**
 * @brief Set Checkpoint Path.
 * @param[in] checkpoint_path Path to the checkpoint.
 * @details Implements setCheckpointPath without additional internal calls.
 */
void SnapshotBasedUpdateWorker::setCheckpointPath(const std::string& checkpoint_path) {
  checkpoint_path_ = checkpoint_path;
  checkpoint_manager_ = std::make_unique<CrashRecoveryCheckpoint>(checkpoint_path);
}

/**
 * @brief Set Lock Manager.
 * @param[in] lock_manager Input parameter.
 * @details Implements setLockManager without additional internal calls.
 */
void SnapshotBasedUpdateWorker::setLockManager(std::shared_ptr<DistributedLockManager> lock_manager) {
  lock_manager_ = lock_manager;
}

/**
 * @brief Set Stale Artifact Detector.
 * @param[in] detector Input parameter.
 * @details Implements setStaleArtifactDetector without additional internal calls.
 */
void SnapshotBasedUpdateWorker::setStaleArtifactDetector(std::shared_ptr<StaleArtifactDetector> detector) {
  stale_detector_ = detector;
}

/**
 * @brief Set Error Recovery Handler.
 * @param[in] handler Input parameter.
 * @details Implements setErrorRecoveryHandler without additional internal calls.
 */
void SnapshotBasedUpdateWorker::setErrorRecoveryHandler(std::shared_ptr<ErrorRecoveryHandler> handler) {
  error_handler_ = handler;
}

void SnapshotBasedUpdateWorker::setManifestStore(ManifestStore* manifest_store) noexcept {
  manifest_store_ = manifest_store;
}

/**
 * @brief Recover From Checkpoint.
 * @param[in] artifact_id Identifier of the artifact.
 * @return Return value.
 * @details Calls: load(), spdlog::warn(), deleteCheckpoint(), empty(), size(), validate(), isValid(), getCurrentTimeSec().
 */
std::optional<detail::ArtifactManifest>
SnapshotBasedUpdateWorker::recoverFromCheckpoint(const std::string& artifact_id) {
  if (!checkpoint_manager_) {
    return std::nullopt;  // No checkpoint manager, recovery not applicable
  }

  // Try to load checkpoint
  Checkpoint checkpoint;
  CheckpointStatus status = checkpoint_manager_->load(artifact_id, checkpoint);

  if (status == CheckpointStatus::NOT_FOUND) {
    return std::nullopt;  // No checkpoint to recover from (not an error)
  }

  if (status != CheckpointStatus::OK) {
    // Error loading checkpoint - fail closed per SG-DT-01
    if (status == CheckpointStatus::CORRUPTED) {
      // Corrupted checkpoint - delete it and continue with full rebuild
      spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                  "checkpoint corrupted, deleting artifact_id={}", artifact_id);
      checkpoint_manager_->deleteCheckpoint(artifact_id);
      return std::nullopt;  // Checkpoint deleted, allow processing to continue
    }
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "failed to load checkpoint artifact_id={}, status={}",
                artifact_id, static_cast<int>(status));
    return std::nullopt;  // I/O or version error - fail closed
  }

  // Check if we've exhausted retries - if so, give up and allow full rebuild
  if (checkpoint.retry_count >= checkpoint.max_retries) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "checkpoint max retries exceeded artifact_id={}, retry_count={}",
                artifact_id, checkpoint.retry_count);
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;  // Checkpoint exhausted, allow full rebuild
  }

  // ============================================================================
  // Production checkpoint recovery: Resume update from saved state
  // ============================================================================

  // Step 1: Validate checkpoint data integrity
  if (checkpoint.artifact_id.empty() || 
      checkpoint.current_manifest.artifact_id.empty() ||
      checkpoint.delta_window.entries.empty()) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "checkpoint data integrity check failed artifact_id={}, "
                "has_artifact_id={}, has_manifest_id={}, delta_entries={}",
                artifact_id, !checkpoint.artifact_id.empty(),
                !checkpoint.current_manifest.artifact_id.empty(),
                checkpoint.delta_window.entries.size());
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;
  }

  // Step 2: Validate manifest state
  if (!checkpoint.current_manifest.validate()) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "manifest validation failed artifact_id={}", artifact_id);
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;
  }

  // Step 3: Restore delta window from checkpoint
  // The checkpoint contains the full delta window at the point of save
  const DeltaWindow& checkpoint_delta = checkpoint.delta_window;

  // Determine update type from checkpoint decision or current state
  UpdateMode checkpoint_update_mode = UpdateMode::NONE;
  switch (checkpoint.last_decision) {
    case static_cast<uint32_t>(UpdateDecision::PATCH):
      checkpoint_update_mode = UpdateMode::PATCH;
      break;
    case static_cast<uint32_t>(UpdateDecision::PARTIAL_REFIT):
      checkpoint_update_mode = UpdateMode::PARTIAL_REFIT;
      break;
    case static_cast<uint32_t>(UpdateDecision::REBUILD):
      checkpoint_update_mode = UpdateMode::REBUILD;
      break;
    default:
      // Fallback to persisted manifest metadata when no explicit decision exists.
      switch (checkpoint.current_manifest.rebuild_state) {
        case RebuildState::PATCHED:
          checkpoint_update_mode = UpdateMode::PATCH;
          break;
        case RebuildState::PARTIAL_REFITTED:
          checkpoint_update_mode = UpdateMode::PARTIAL_REFIT;
          break;
        case RebuildState::PRISTINE:
        case RebuildState::REBUILT:
        default:
          checkpoint_update_mode = UpdateMode::REBUILD;
          break;
      }
      break;
  }

  // Step 4: Resume residual state and validate
  const double checkpoint_residual = checkpoint.current_manifest.residual;

  // Check if residual has become invalid (would exceed threshold)
  if (checkpoint_residual > 1.0 || checkpoint_residual < 0.0) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "invalid residual state artifact_id={}, residual={:.4f}",
                artifact_id, checkpoint_residual);
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;
  }

  // Step 5: Validate that the delta window is still applicable
  // If delta window is too old or contains invalid sequence, fail closed
  if (!checkpoint_delta.isValid() || checkpoint_delta.entries.empty()) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "delta window invalid or empty artifact_id={}, "
                "is_valid={}, entries={}",
                artifact_id, checkpoint_delta.isValid(),
                checkpoint_delta.entries.size());
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;
  }

  // Step 6: State machine validation - check if current lifecycle allows recovery
  LifecycleState current_state = checkpoint.current_manifest.lifecycle_state;
  bool state_allows_recovery = false;

  switch (current_state) {
    case LifecycleState::REBUILDING:
      // In-progress rebuild state can be resumed.
      state_allows_recovery = (checkpoint_update_mode != UpdateMode::NONE);
      break;
    case LifecycleState::STALE:
      // Stale artifacts can resume incremental paths.
      state_allows_recovery = (checkpoint_update_mode == UpdateMode::PATCH ||
                               checkpoint_update_mode == UpdateMode::PARTIAL_REFIT);
      break;
    default:
      // READY/ACTIVE, INVALIDATED, FAILED are not resumable from checkpoints.
      state_allows_recovery = false;
      break;
  }

  if (!state_allows_recovery) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "state machine does not allow recovery artifact_id={}, "
                "rebuild_state={}, checkpoint_mode={}",
                artifact_id, static_cast<int>(current_state),
                static_cast<int>(checkpoint_update_mode));
    checkpoint_manager_->deleteCheckpoint(artifact_id);
    return std::nullopt;
  }

  // Step 7: Increment retry counter and save updated checkpoint
  checkpoint.retry_count++;
  checkpoint.created_at_unix_sec = getCurrentTimeSec();

  CheckpointStatus update_status = checkpoint_manager_->save(artifact_id, checkpoint);
  if (update_status != CheckpointStatus::OK) {
    spdlog::warn("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
                "failed to save updated checkpoint artifact_id={}, status={}",
                artifact_id, static_cast<int>(update_status));
    return std::nullopt;  // Failed to update checkpoint - fail closed
  }

  // Step 8: Prepare state machine transition
  // Keep lifecycle in REBUILDING while preserving the chosen update path.
  detail::ArtifactManifest recovered_manifest = checkpoint.current_manifest;
  switch (checkpoint_update_mode) {
    case UpdateMode::PATCH:
      recovered_manifest.rebuild_state = RebuildState::PATCHED;
      break;
    case UpdateMode::PARTIAL_REFIT:
      recovered_manifest.rebuild_state = RebuildState::PARTIAL_REFITTED;
      break;
    case UpdateMode::REBUILD:
    case UpdateMode::NONE:
    default:
      recovered_manifest.rebuild_state = RebuildState::REBUILT;
      break;
  }
  recovered_manifest.lifecycle_state = LifecycleState::REBUILDING;

  // Step 9: Log recovery details for diagnostics
  spdlog::info("SnapshotBasedUpdateWorker::recoverFromCheckpoint: "
              "successfully recovered artifact_id={} retry_count={} "
              "update_mode={} residual={:.4f}",
              artifact_id, checkpoint.retry_count,
              static_cast<int>(checkpoint_update_mode), checkpoint_residual);

  // Recovery successful - return the recovered manifest to caller
  return recovered_manifest;
}

/**
 * @brief Save Checkpoint.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] task Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), save().
 */
bool SnapshotBasedUpdateWorker::saveCheckpoint(const std::string& artifact_id, const UpdateTask& task) {
  if (!checkpoint_manager_) {
    return true;  // No checkpoint manager, saving not applicable
  }

  try {
    Checkpoint checkpoint;
    checkpoint.version = 1;
    checkpoint.created_at_unix_sec =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    checkpoint.artifact_id = artifact_id;
    checkpoint.delta_window = task.delta_window;
    checkpoint.current_manifest = task.current_manifest;
    checkpoint.artifact_size_bytes = task.artifact_size_bytes;
    checkpoint.retry_count = 0;
    checkpoint.max_retries = 3;

    CheckpointStatus status = checkpoint_manager_->save(artifact_id, checkpoint);
    return status == CheckpointStatus::OK;
  } catch (...) {
    return false;
  }
}

/**
 * @brief Acquire Update Lock.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] lock_reason Input parameter.
 * @param[in] ttl_seconds Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), std::to_string(), acquireLock().
 */
bool SnapshotBasedUpdateWorker::acquireUpdateLock(const std::string& artifact_id,
                                                  const std::string& lock_reason,
                                                  int64_t ttl_seconds) {
  if (!lock_manager_) {
    return true;  // No lock manager, locking not applicable
  }

  if (worker_id_.empty()) {
    // Generate a worker ID if not set
    worker_id_ = "worker_" + std::to_string(reinterpret_cast<uintptr_t>(this));
  }

  LockStatus status = lock_manager_->acquireLock(artifact_id, worker_id_, ttl_seconds, lock_reason);
  return status == LockStatus::OK;
}

/**
 * @brief Release Update Lock.
 * @param[in] artifact_id Identifier of the artifact.
 * @return True when the operation succeeds.
 * @details Calls: empty(), releaseLock().
 */
bool SnapshotBasedUpdateWorker::releaseUpdateLock(const std::string& artifact_id) {
  if (!lock_manager_ || worker_id_.empty()) {
    return true;  // No lock manager or worker ID
  }

  LockStatus status = lock_manager_->releaseLock(artifact_id, worker_id_);
  return status == LockStatus::OK || status == LockStatus::NOT_HELD;  // Both OK and NOT_HELD are acceptable
}

/**
 * @brief Renew Update Lock.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] ttl_seconds Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), renewLock().
 */
bool SnapshotBasedUpdateWorker::renewUpdateLock(const std::string& artifact_id, int64_t ttl_seconds) {
  if (!lock_manager_ || worker_id_.empty()) {
    return true;  // No lock manager or worker ID
  }

  LockStatus status = lock_manager_->renewLock(artifact_id, worker_id_, ttl_seconds);
  return status == LockStatus::OK;
}

/**
 * @brief Detect Staleness.
 * @param[in] artifact_id Identifier of the artifact.
 * @param[in] current_manifest Input parameter.
 * @param[in] current_source_seq Input parameter.
 * @return Return value.
 * @details Calls: analyzeArtifactStaleness().
 */
StaleArtifactMetrics SnapshotBasedUpdateWorker::detectStaleness(const std::string& artifact_id,
                                                               const detail::ArtifactManifest& current_manifest,
                                                               uint64_t current_source_seq) {
  static StaleArtifactMetrics default_metrics;  // Default if no detector

  if (!stale_detector_) {
    return default_metrics;
  }

  // Calculate worker throughput from stats
  double worker_throughput = 0.0;
  if (stats_.total_tasks_processed > 0 && stats_.average_execution_time_ms > 0) {
    worker_throughput = 1000.0 / stats_.average_execution_time_ms;
  }

  // Analyze staleness
  return stale_detector_->analyzeArtifactStaleness(
      artifact_id, current_manifest, current_source_seq, worker_throughput, 0.0);  // delta_arrival_rate unknown here
}

// Phase B: Public wrapper for patching validation
bool SnapshotBasedUpdateWorker::isValidForPatchingPublic(const DeltaWindow& delta_window,
                                                         int64_t max_age_ms) const {
  return isValidForPatching(delta_window, max_age_ms);
}

// Phase B: Public wrapper for instability detection
bool SnapshotBasedUpdateWorker::detectInstabilityPublic(const DeltaWindow& delta_window,
                                                        double current_residual) const {
  return detectInstability(delta_window, current_residual);
}

// Phase B: Public wrapper for overflow detection
bool SnapshotBasedUpdateWorker::isDeltaLogOverflowingPublic(size_t current_entries,
                                                            uint32_t max_entries) const {
  return isDeltaLogOverflowing(current_entries, max_entries);
}

/**
 * @brief Would Breach Rank Cap.
 * @param[in] manifest Input parameter.
 * @param[in] delta_window Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: countUpdates(), countInserts().
 */
bool SnapshotBasedUpdateWorker::wouldBreachRankCap(
                                                   const detail::ArtifactManifest& manifest,
                                                   const DeltaWindow& delta_window) {
  if (manifest.rank_cap == 0) {
    return false;
  }

  const auto projected_rank = manifest.rank_status +
      static_cast<uint32_t>(delta_window.countUpdates() +
                            delta_window.countInserts());
  return projected_rank > manifest.rank_cap;
}

/**
 * @brief Estimate Resulting Residual.
 * @param[in] delta_window Input parameter.
 * @param[in] current_residual Input parameter.
 * @param[in] decision Input parameter.
 * @return Return value.
 * @details Calls: estimateChangeFraction().
 */
double SnapshotBasedUpdateWorker::estimateResultingResidual(const DeltaWindow& delta_window,
                                                            double current_residual,
                                                            UpdateDecision decision) {
  // Estimate residual increase based on change fraction
  double change_fraction = delta_window.estimateChangeFraction(10000);  // Arbitrary artifact size for estimation

  switch (decision) {
    case UpdateDecision::PATCH:
      // Patch should not increase residual significantly
      return current_residual + (change_fraction * 0.01);
    case UpdateDecision::PARTIAL_REFIT:
      // Partial refit has moderate residual increase
      return current_residual + (change_fraction * 0.05);
    case UpdateDecision::REBUILD:
      // Rebuild can reset residual to 0 (ideal case) or increase slightly
      return 0.0;
    default:
      return current_residual;
  }
}

}  // namespace distributed_tensor
}  // namespace themis
