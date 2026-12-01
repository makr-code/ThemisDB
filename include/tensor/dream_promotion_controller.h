#pragma once

#include "tensor/dream_orchestrator.h"

#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis {
namespace tensor {

/**
 * @brief Request to move validated Dream-Mode candidates into a controlled pilot.
 */
struct DreamPromotionRequest {
    std::string run_id;
    std::string manifest_ref;
    std::string approval_ref;
    std::vector<std::string> candidate_ids;
};

/**
 * @brief Evidence emitted by an atomic pilot rollback.
 */
struct DreamRollbackEvidence {
    std::string run_id;
    std::string checkpoint_ref;
    std::string quarantine_ref;
    std::string manifest_ref;
    std::string reason;
    bool restored = false;
    bool quarantined = false;
    bool manifest_updated = false;

    [[nodiscard]] nlohmann::json toJson() const;
};

/**
 * @brief Controlled pilot boundary owned by the production storage/activation layer.
 *
 * Implementations must make `rollbackPilot()` atomic for the pilot state,
 * quarantine record, and rollback-manifest update. The controller never writes
 * directly to a production truth store and fails closed on any backend error.
 */
class IDreamPromotionTarget {
public:
    virtual ~IDreamPromotionTarget() = default;

    /**
     * @brief Persists the pre-activation state and returns its durable reference.
     */
    [[nodiscard]] virtual bool createRollbackCheckpoint(
        const std::string& run_id,
        const std::string& manifest_ref,
        std::string* checkpoint_ref,
        std::string* error) = 0;

    /**
     * @brief Atomically transfers candidates into the controlled pilot staging boundary.
     */
    [[nodiscard]] virtual bool transferToPilot(
        const std::string& run_id,
        const std::vector<std::string>& candidate_ids,
        const std::string& manifest_ref,
        const std::string& checkpoint_ref,
        std::string* error) = 0;

    /**
     * @brief Activates the already checkpointed pilot state.
     */
    [[nodiscard]] virtual bool activatePilot(const std::string& run_id,
                                             const std::string& checkpoint_ref,
                                             std::string* error) = 0;

    /**
     * @brief Restores the checkpoint and emits quarantine and manifest evidence atomically.
     *
     * Implementations must leave the pilot restored, or leave it unchanged if
     * any part of the operation cannot be committed.
     */
    [[nodiscard]] virtual bool rollbackPilot(
        const std::string& run_id,
        const std::string& checkpoint_ref,
        const std::string& reason,
        DreamRollbackEvidence* evidence,
        std::string* error) = 0;
};

/**
 * @brief Fail-closed firewall and rollback coordinator for Dream-Mode pilots.
 */
class DreamPromotionController {
public:
    explicit DreamPromotionController(IDreamPromotionTarget& target);

    /**
     * @brief Transfers and activates a candidate only after all safety prerequisites pass.
     *
     * @param request Candidate, manifest, and human approval references.
     * @param report Validated report for the same run.
     * @param error Optional denial or backend failure reason.
     * @return True only when the pilot was activated.
     */
    [[nodiscard]] bool activatePilot(const DreamPromotionRequest& request,
                                     const DreamGateReport& report,
                                     std::string* error = nullptr);

    /**
     * @brief Restores the active pilot and emits quarantine/rollback evidence.
     *
     * Repeating a completed rollback returns the original evidence without
     * invoking the target again.
     */
    [[nodiscard]] std::optional<DreamRollbackEvidence> rollback(
        const std::string& run_id,
        const std::string& reason,
        std::string* error = nullptr);

    /**
     * @brief Deactivates a pilot through the same idempotent rollback path.
     */
    [[nodiscard]] std::optional<DreamRollbackEvidence> deactivate(
        const std::string& run_id,
        const std::string& reason,
        std::string* error = nullptr);

private:
    struct ActivePilot {
        std::string checkpoint_ref;
    };

    IDreamPromotionTarget& target_;
    std::unordered_map<std::string, ActivePilot> active_pilots_;
    std::unordered_map<std::string, DreamRollbackEvidence> rollback_evidence_;
    mutable std::mutex mutex_;
};

} // namespace tensor
} // namespace themis
