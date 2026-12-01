#include "tensor/dream_promotion_controller.h"

#include <utility>

namespace themis {
namespace tensor {

namespace {

bool nonBlank(const std::string& value) {
    return !value.empty() &&
           value.find_first_not_of(" \t\r\n") != std::string::npos;
}

bool deny(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

} // namespace

nlohmann::json DreamRollbackEvidence::toJson() const {
    return {
        {"run_id", run_id},
        {"checkpoint_ref", checkpoint_ref},
        {"quarantine_ref", quarantine_ref},
        {"manifest_ref", manifest_ref},
        {"reason", reason},
        {"restored", restored},
        {"quarantined", quarantined},
        {"manifest_updated", manifest_updated},
    };
}

DreamPromotionController::DreamPromotionController(IDreamPromotionTarget& target)
    : target_(target) {}

bool DreamPromotionController::activatePilot(
    const DreamPromotionRequest& request,
    const DreamGateReport& report,
    std::string* error) {
    if (!nonBlank(request.run_id) || report.run_id != request.run_id) {
        return deny(error, "run_id is missing or does not match the gate report");
    }
    if (!nonBlank(request.manifest_ref) || !nonBlank(request.approval_ref)) {
        return deny(error, "manifest and approval references are required");
    }
    if (request.candidate_ids.empty()) {
        return deny(error, "at least one candidate is required");
    }
    if (!report.permitsPromotionCandidate() ||
        report.status != DreamGateStatus::pass) {
        return deny(error, "all Dream-Mode gates must pass before transfer");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (active_pilots_.find(request.run_id) != active_pilots_.end()) {
        return deny(error, "pilot is already active for this run");
    }
    if (rollback_evidence_.find(request.run_id) != rollback_evidence_.end()) {
        return deny(error, "run has already been rolled back");
    }

    std::string checkpoint_ref;
    if (!target_.createRollbackCheckpoint(
            request.run_id, request.manifest_ref, &checkpoint_ref, error) ||
        !nonBlank(checkpoint_ref)) {
        if (error != nullptr && error->empty()) {
            *error = "rollback checkpoint creation failed";
        }
        return false;
    }
    if (!target_.transferToPilot(request.run_id,
                                 request.candidate_ids,
                                 request.manifest_ref,
                                 checkpoint_ref,
                                 error)) {
        return false;
    }
    if (!target_.activatePilot(request.run_id, checkpoint_ref, error)) {
        DreamRollbackEvidence ignored_evidence;
        std::string rollback_error;
        (void)target_.rollbackPilot(request.run_id,
                                     checkpoint_ref,
                                     "pilot activation failed",
                                     &ignored_evidence,
                                     &rollback_error);
        return false;
    }

    active_pilots_.emplace(request.run_id, ActivePilot{std::move(checkpoint_ref)});
    return true;
}

std::optional<DreamRollbackEvidence> DreamPromotionController::rollback(
    const std::string& run_id,
    const std::string& reason,
    std::string* error) {
    if (!nonBlank(run_id) || !nonBlank(reason)) {
        if (error != nullptr) {
            *error = "run_id and rollback reason are required";
        }
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto completed = rollback_evidence_.find(run_id);
    if (completed != rollback_evidence_.end()) {
        return completed->second;
    }
    const auto active = active_pilots_.find(run_id);
    if (active == active_pilots_.end()) {
        if (error != nullptr) {
            *error = "no active pilot exists for run";
        }
        return std::nullopt;
    }

    DreamRollbackEvidence evidence;
    if (!target_.rollbackPilot(run_id,
                               active->second.checkpoint_ref,
                               reason,
                               &evidence,
                               error)) {
        return std::nullopt;
    }
    if (evidence.run_id != run_id || !evidence.restored ||
        !evidence.quarantined || !evidence.manifest_updated) {
        if (error != nullptr) {
            *error = "rollback evidence is incomplete";
        }
        return std::nullopt;
    }

    rollback_evidence_.emplace(run_id, evidence);
    active_pilots_.erase(active);
    return evidence;
}

std::optional<DreamRollbackEvidence> DreamPromotionController::deactivate(
    const std::string& run_id,
    const std::string& reason,
    std::string* error) {
    return rollback(run_id, reason, error);
}

} // namespace tensor
} // namespace themis
