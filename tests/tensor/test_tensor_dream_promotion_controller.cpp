#include <gtest/gtest.h>

#include "tensor/dream_promotion_controller.h"

#include <string>

using themis::tensor::DreamGateReport;
using themis::tensor::DreamGateStatus;
using themis::tensor::DreamPromotionController;
using themis::tensor::DreamPromotionRequest;
using themis::tensor::DreamRollbackEvidence;
using themis::tensor::IDreamPromotionTarget;

namespace {

class FakePromotionTarget final : public IDreamPromotionTarget {
public:
    bool checkpoint_called = false;
    bool transfer_called = false;
    bool activation_called = false;
    bool rollback_called = false;
    bool fail_checkpoint = false;
    bool fail_activation = false;
    std::string checkpoint_ref = "checkpoint-1";

    bool createRollbackCheckpoint(const std::string&,
                                  const std::string&,
                                  std::string* checkpoint,
                                  std::string*) override {
        checkpoint_called = true;
        if (fail_checkpoint) {
            return false;
        }
        *checkpoint = checkpoint_ref;
        return true;
    }

    bool transferToPilot(const std::string&,
                         const std::vector<std::string>&,
                         const std::string&,
                         const std::string&,
                         std::string*) override {
        transfer_called = true;
        return true;
    }

    bool activatePilot(const std::string&,
                       const std::string&,
                       std::string*) override {
        activation_called = true;
        return !fail_activation;
    }

    bool rollbackPilot(const std::string& run_id,
                       const std::string& checkpoint,
                       const std::string& reason,
                       DreamRollbackEvidence* evidence,
                       std::string*) override {
        rollback_called = true;
        evidence->run_id = run_id;
        evidence->checkpoint_ref = checkpoint;
        evidence->quarantine_ref = "quarantine-1";
        evidence->manifest_ref = "manifest-rollback-1";
        evidence->reason = reason;
        evidence->restored = true;
        evidence->quarantined = true;
        evidence->manifest_updated = true;
        return true;
    }
};

DreamGateReport passingReport() {
    DreamGateReport report;
    report.run_id = "run-1";
    report.status = DreamGateStatus::pass;
    report.isolation.status = DreamGateStatus::pass;
    report.label_integrity.status = DreamGateStatus::pass;
    report.utility.status = DreamGateStatus::pass;
    report.nonregression.status = DreamGateStatus::pass;
    report.ethics_boundary.status = DreamGateStatus::pass;
    report.security_leakage.status = DreamGateStatus::pass;
    report.recommendation = "promotion_candidate";
    return report;
}

DreamPromotionRequest validRequest() {
    return {"run-1", "manifest-1", "approval-1", {"candidate-1"}};
}

} // namespace

TEST(DreamPromotionController, DeniesIncompleteTransferPrerequisites) {
    FakePromotionTarget target;
    DreamPromotionController controller(target);
    auto request = validRequest();
    request.approval_ref.clear();
    std::string error;

    EXPECT_FALSE(controller.activatePilot(request, passingReport(), &error));
    EXPECT_NE(error.find("approval"), std::string::npos);
    EXPECT_FALSE(target.checkpoint_called);
}

TEST(DreamPromotionController, CheckpointsBeforeTransferAndActivation) {
    FakePromotionTarget target;
    DreamPromotionController controller(target);
    std::string error;

    ASSERT_TRUE(controller.activatePilot(validRequest(), passingReport(), &error));
    EXPECT_TRUE(target.checkpoint_called);
    EXPECT_TRUE(target.transfer_called);
    EXPECT_TRUE(target.activation_called);
}

TEST(DreamPromotionController, ActivationFailureRestoresCheckpoint) {
    FakePromotionTarget target;
    target.fail_activation = true;
    DreamPromotionController controller(target);
    std::string error;

    EXPECT_FALSE(controller.activatePilot(validRequest(), passingReport(), &error));
    EXPECT_TRUE(target.checkpoint_called);
    EXPECT_TRUE(target.transfer_called);
    EXPECT_TRUE(target.rollback_called);
}

TEST(DreamPromotionController, RollbackEmitsQuarantineEvidenceAndIsIdempotent) {
    FakePromotionTarget target;
    DreamPromotionController controller(target);
    std::string error;

    ASSERT_TRUE(controller.activatePilot(validRequest(), passingReport(), &error));
    const auto first = controller.deactivate("run-1", "regression", &error);
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(first->restored);
    EXPECT_TRUE(first->quarantined);
    EXPECT_TRUE(first->manifest_updated);
    EXPECT_EQ(target.rollback_called, true);

    const auto second = controller.rollback("run-1", "repeated request", &error);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->toJson(), first->toJson());
}
