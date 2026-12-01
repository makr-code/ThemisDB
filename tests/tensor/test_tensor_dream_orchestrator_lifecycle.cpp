#include <gtest/gtest.h>

#include "tensor/dream_orchestrator.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <limits>
#include <string>
#include <vector>

using themis::tensor::DreamOrchestrator;
using themis::tensor::DreamGateStatus;
using themis::tensor::DreamRunAuditReasonClass;
using themis::tensor::DreamRunDescriptor;
using themis::tensor::DreamRunState;
using themis::tensor::DreamValidationEvidence;

namespace {

DreamValidationEvidence passingEvidence() {
    DreamValidationEvidence evidence;
    evidence.isolation_check_completed = true;
    evidence.truth_path_firewall_passed = true;
    evidence.label_integrity_check_completed = true;
    evidence.provenance_labels_valid = true;
    evidence.utility_delta_recall_at_10 = 0.02;
    evidence.utility_delta_ndcg_at_10 = 0.01;
    evidence.online_hallucination_delta = 0.0;
    evidence.online_error_delta = 0.0;
    evidence.ethics_check_completed = true;
    evidence.security_check_completed = true;
    return evidence;
}

void expectReportConformsToSchema(const nlohmann::json& report) {
    std::ifstream report_schema_file(THEMIS_TENSOR_DREAM_GATE_REPORT_SCHEMA_PATH);
    std::ifstream manifest_schema_file(THEMIS_TENSOR_DREAM_MANIFEST_SCHEMA_PATH);
    ASSERT_TRUE(report_schema_file.good());
    ASSERT_TRUE(manifest_schema_file.good());
    const auto report_schema = nlohmann::json::parse(report_schema_file);
    const auto manifest_schema = nlohmann::json::parse(manifest_schema_file);

    const auto& report_required = report_schema.at("required");
    EXPECT_EQ(report.size(), report_required.size());
    for (const auto& property : report_required) {
        EXPECT_TRUE(report.contains(property.get<std::string>()));
    }
    EXPECT_EQ(report.at("report_version"), "1.0");

    const auto& properties = report_schema.at("properties");
    const auto& gate_names = properties.at("gates").at("required");
    const auto& allowed_statuses =
        manifest_schema.at("$defs").at("gateStatus").at("enum");
    const auto has_allowed_status = [&allowed_statuses](const nlohmann::json& value) {
        return std::find(allowed_statuses.begin(), allowed_statuses.end(), value) !=
               allowed_statuses.end();
    };
    const auto& gates = report.at("gates");
    const auto& reasons = report.at("reasons");
    EXPECT_EQ(gates.size(), gate_names.size());
    EXPECT_EQ(reasons.size(), gate_names.size());
    for (const auto& gate_name : gate_names) {
        const auto key = gate_name.get<std::string>();
        ASSERT_TRUE(gates.contains(key));
        EXPECT_TRUE(has_allowed_status(gates.at(key)));
        EXPECT_TRUE(reasons.contains(key));
        EXPECT_FALSE(reasons.at(key).get<std::string>().empty());
    }
    EXPECT_TRUE(has_allowed_status(report.at("status")));
    EXPECT_EQ(report.at("security").size(),
              properties.at("security").at("required").size());
    EXPECT_TRUE(has_allowed_status(report.at("security").at("status")));
    EXPECT_TRUE(report.at("security").at("veto").is_boolean());
    EXPECT_TRUE(report.at("security").at("leakage_detected").is_boolean());
    EXPECT_FALSE(report.at("security").at("reason").get<std::string>().empty());
    const auto& result_names = properties.at("results").at("required");
    const auto& results = report.at("results");
    EXPECT_EQ(results.size(), result_names.size());
    for (const auto& result_name : result_names) {
        const auto& value = results.at(result_name.get<std::string>());
        EXPECT_TRUE(value.is_number() || value.is_null());
    }
    EXPECT_EQ(report.at("vetoes").size(),
              properties.at("vetoes").at("required").size());
    EXPECT_EQ(report.at("decision").size(),
              properties.at("decision").at("required").size());
    EXPECT_FALSE(report.at("decision").at("rationale").get<std::string>().empty());
    const auto& recommendation = report.at("decision").at("recommendation");
    EXPECT_TRUE(recommendation == "no_go" || recommendation == "research_only" ||
                recommendation == "promotion_candidate");
}

} // namespace

TEST(DreamOrchestratorLifecycle, DOR01_StartDreamRunRequiresDreamResearchMode) {
    DreamOrchestrator orchestrator;
    std::string error;
    DreamRunAuditReasonClass reason_class = DreamRunAuditReasonClass::none;

    const auto descriptor = orchestrator.StartDreamRun(
        "production",
        "policy-v1",
        "dataset://alpha/snapshot-42",
        {7, 11, 13},
        &error,
        &reason_class);

    EXPECT_FALSE(descriptor.has_value());
    EXPECT_EQ(reason_class, DreamRunAuditReasonClass::invalid_mode);
    EXPECT_NE(error.find("dream_research"), std::string::npos);
    EXPECT_EQ(orchestrator.auditLog().empty(), false);
}

TEST(DreamOrchestratorLifecycle, DOR02_StartDreamRunPersistsDescriptorByRunId) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research",
        "policy-v1",
        "dataset://alpha/snapshot-42",
        {7, 11, 13});

    ASSERT_TRUE(descriptor.has_value());
    EXPECT_EQ(descriptor->mode, "dream_research");
    EXPECT_EQ(descriptor->state, DreamRunState::R0);
    EXPECT_TRUE(descriptor->synthetic);
    EXPECT_TRUE(descriptor->dream_mode);

    const auto stored = orchestrator.getRunById(descriptor->run_id);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->run_id, descriptor->run_id);
    EXPECT_EQ(stored->dataset_ref, descriptor->dataset_ref);
    EXPECT_EQ(stored->seed_set, descriptor->seed_set);
}

TEST(DreamOrchestratorLifecycle, DOR03_AllowedTransitionMatrixRestrictsR0ToR3) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research",
        "policy-v1",
        "dataset://alpha/snapshot-42",
        {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    std::string detail;
    DreamRunAuditReasonClass reason_class = DreamRunAuditReasonClass::none;
    ASSERT_TRUE(orchestrator.validateRun(descriptor->run_id, passingEvidence()).has_value());
    EXPECT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1, &detail, &reason_class));
    EXPECT_EQ(reason_class, DreamRunAuditReasonClass::none);

    EXPECT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R2, &detail, &reason_class));
    EXPECT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R3, &detail, &reason_class));

    EXPECT_FALSE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R0, &detail, &reason_class));
    EXPECT_EQ(reason_class, DreamRunAuditReasonClass::invalid_transition);
    EXPECT_NE(detail.find("Invalid transition"), std::string::npos);
}

TEST(DreamOrchestratorLifecycle, DOR04_FailedStartIsLoggedWithReasonClass) {
    DreamOrchestrator orchestrator;
    std::string error;
    DreamRunAuditReasonClass reason_class = DreamRunAuditReasonClass::none;

    (void)orchestrator.StartDreamRun(
        "analysis",
        "policy-v1",
        "dataset://alpha/snapshot-42",
        {9, 9},
        &error,
        &reason_class);

    auto log = orchestrator.auditLog();
    ASSERT_FALSE(log.empty());
    EXPECT_EQ(log.back().reason_class, DreamRunAuditReasonClass::invalid_mode);
    EXPECT_EQ(log.back().phase, "start");
    EXPECT_NE(log.back().reason.find("dream_research"), std::string::npos);
}

TEST(DreamOrchestratorLifecycle, DOR05_AbortAndFailureAreAudited) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research",
        "policy-v1",
        "dataset://alpha/snapshot-42",
        {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    EXPECT_TRUE(orchestrator.abortRun(descriptor->run_id, "operator abort"));
    EXPECT_TRUE(orchestrator.failRun(descriptor->run_id, "policy gate failed",
                                   DreamRunAuditReasonClass::generic_failure));

    const auto log = orchestrator.auditLog();
    EXPECT_GE(log.size(), 3u);
    EXPECT_EQ(log.back().reason_class, DreamRunAuditReasonClass::generic_failure);
}

TEST(DreamOrchestratorLifecycle, DOR06_PassReportIsPersistedAndSchemaConformant) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    const auto report = orchestrator.validateRun(descriptor->run_id, passingEvidence());
    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->status, DreamGateStatus::pass);
    EXPECT_TRUE(report->permitsPromotionCandidate());

    const auto stored = orchestrator.getGateReportByRunId(descriptor->run_id);
    ASSERT_TRUE(stored.has_value());
    const auto json = stored->toJson();
    EXPECT_EQ(json.at("run_id"), descriptor->run_id);
    EXPECT_EQ(json.at("status"), "pass");
    EXPECT_EQ(json.at("decision").at("recommendation"), "promotion_candidate");
    EXPECT_TRUE(json.at("decision").at("transition_eligible").get<bool>());
    EXPECT_FALSE(json.at("invalidated_by_reset").get<bool>());
    EXPECT_EQ(json.at("gates").size(), 5u);
    EXPECT_EQ(json.at("gates").at("BRAIN-DREAM-ISOLATION"), "pass");
    EXPECT_EQ(json.at("gates").at("BRAIN-DREAM-LABEL-INTEGRITY"), "pass");
    EXPECT_EQ(json.at("gates").at("BRAIN-DREAM-UTILITY"), "pass");
    EXPECT_EQ(json.at("gates").at("BRAIN-DREAM-NONREGRESSION"), "pass");
    EXPECT_EQ(json.at("gates").at("BRAIN-DREAM-ETHICS-BOUNDARY"), "pass");
    EXPECT_EQ(json.at("reasons").size(), 5u);
    EXPECT_EQ(json.at("security").at("status"), "pass");
    EXPECT_EQ(json.at("results").at("online_hallucination_delta"), 0.0);
    EXPECT_EQ(json.at("results").at("online_error_delta"), 0.0);
    EXPECT_TRUE(json.at("vetoes").at("ethics").is_null());
    EXPECT_TRUE(json.at("vetoes").at("security").is_null());
    expectReportConformsToSchema(json);
}

TEST(DreamOrchestratorLifecycle, DOR07_MissingEvidenceHoldsAndBlocksPromotion) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    const auto report =
        orchestrator.validateRun(descriptor->run_id, DreamValidationEvidence{});
    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->status, DreamGateStatus::hold);
    EXPECT_FALSE(report->permitsPromotionCandidate());
    EXPECT_EQ(report->isolation.status, DreamGateStatus::hold);
    EXPECT_EQ(report->label_integrity.status, DreamGateStatus::hold);
    EXPECT_EQ(report->utility.status, DreamGateStatus::hold);
    EXPECT_EQ(report->nonregression.status, DreamGateStatus::hold);
    EXPECT_EQ(report->ethics_boundary.status, DreamGateStatus::hold);
    EXPECT_FALSE(report->toJson().at("reasons")
                     .at("BRAIN-DREAM-NONREGRESSION").get<std::string>().empty());

    std::string detail;
    EXPECT_FALSE(orchestrator.transitionRun(
        descriptor->run_id, DreamRunState::R1, &detail));
    EXPECT_NE(detail.find("utility, nonregression, and safety"), std::string::npos);
}

TEST(DreamOrchestratorLifecycle, DOR08_EthicsAndSecurityVetoesAreExplicit) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    auto evidence = passingEvidence();
    evidence.ethics_veto = true;
    evidence.ethics_reason = "policy boundary violation";
    evidence.security_veto = true;
    evidence.security_check_completed = false;
    evidence.security_reason = "unresolved leakage risk";

    const auto report = orchestrator.validateRun(descriptor->run_id, evidence);
    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->ethics_boundary.status, DreamGateStatus::fail);
    EXPECT_EQ(report->ethics_boundary.reason, "policy boundary violation");
    EXPECT_EQ(report->security_leakage.status, DreamGateStatus::hold);
    EXPECT_EQ(report->security_leakage.reason, "unresolved leakage risk");
    EXPECT_EQ(report->status, DreamGateStatus::fail);

    const auto json = report->toJson();
    EXPECT_EQ(json.at("vetoes").at("ethics"), "policy boundary violation");
    EXPECT_EQ(json.at("vetoes").at("security"), "unresolved leakage risk");
    EXPECT_FALSE(report->permitsPromotionCandidate());
    EXPECT_FALSE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1));
}

TEST(DreamOrchestratorLifecycle, DOR09_NonregressionFailureBlocksCandidateTransition) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    ASSERT_TRUE(orchestrator.validateRun(descriptor->run_id, passingEvidence()).has_value());
    ASSERT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1));

    auto regressed = passingEvidence();
    regressed.online_hallucination_delta = 0.01;
    const auto report = orchestrator.validateRun(descriptor->run_id, regressed);
    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->nonregression.status, DreamGateStatus::fail);
    EXPECT_EQ(report->recommendation, "no_go");

    std::string detail;
    DreamRunAuditReasonClass reason_class = DreamRunAuditReasonClass::none;
    EXPECT_FALSE(orchestrator.transitionRun(
        descriptor->run_id, DreamRunState::R2, &detail, &reason_class));
    EXPECT_EQ(reason_class, DreamRunAuditReasonClass::gate_rejected);
    EXPECT_NE(detail.find("all Dream-Mode gates"), std::string::npos);
    EXPECT_EQ(orchestrator.getRunById(descriptor->run_id)->state, DreamRunState::R1);
}

TEST(DreamOrchestratorLifecycle, DOR10_UnknownRunCannotPersistGateReport) {
    DreamOrchestrator orchestrator;
    EXPECT_FALSE(orchestrator.validateRun("unknown-run", passingEvidence()).has_value());
    EXPECT_FALSE(orchestrator.getGateReportByRunId("unknown-run").has_value());
}

TEST(DreamOrchestratorLifecycle, DOR11_DetectedSecurityLeakageFailsIsolation) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    auto evidence = passingEvidence();
    evidence.security_leakage_detected = true;
    evidence.security_reason = "synthetic content crossed a truth boundary";
    const auto report = orchestrator.validateRun(descriptor->run_id, evidence);
    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->security_leakage.status, DreamGateStatus::fail);
    EXPECT_EQ(report->isolation.status, DreamGateStatus::fail);
    EXPECT_EQ(report->isolation.reason, evidence.security_reason);
    EXPECT_EQ(report->recommendation, "no_go");
    EXPECT_EQ(report->toJson().at("security").at("leakage_detected"), true);
    EXPECT_FALSE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1));
}

TEST(DreamOrchestratorLifecycle, DOR12_AbortAndFailureInvalidateStoredGateReports) {
    DreamOrchestrator orchestrator;
    const auto descriptor = orchestrator.StartDreamRun(
        "dream_research", "policy-v1", "dataset://alpha/snapshot-42", {1, 2, 3});
    ASSERT_TRUE(descriptor.has_value());

    ASSERT_TRUE(orchestrator.validateRun(descriptor->run_id, passingEvidence()).has_value());
    ASSERT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1));
    ASSERT_TRUE(orchestrator.abortRun(descriptor->run_id, "operator abort"));

    auto report = orchestrator.getGateReportByRunId(descriptor->run_id);
    ASSERT_TRUE(report.has_value());
    EXPECT_TRUE(report->invalidated_by_reset);
    EXPECT_EQ(report->recommendation, "research_only");
    EXPECT_FALSE(report->permitsPromotionCandidate());
    EXPECT_FALSE(
        report->toJson().at("decision").at("transition_eligible").get<bool>());
    expectReportConformsToSchema(report->toJson());
    std::string detail;
    EXPECT_FALSE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1, &detail));
    EXPECT_NE(detail.find("fresh validation"), std::string::npos);

    ASSERT_TRUE(orchestrator.validateRun(descriptor->run_id, passingEvidence()).has_value());
    EXPECT_TRUE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1));
    ASSERT_TRUE(orchestrator.failRun(
        descriptor->run_id, "synthetic failure", DreamRunAuditReasonClass::generic_failure));
    EXPECT_FALSE(orchestrator.transitionRun(descriptor->run_id, DreamRunState::R1, &detail));
    EXPECT_NE(detail.find("fresh validation"), std::string::npos);

    report = orchestrator.getGateReportByRunId(descriptor->run_id);
    ASSERT_TRUE(report.has_value());
    EXPECT_TRUE(report->invalidated_by_reset);
    EXPECT_FALSE(report->permitsPromotionCandidate());
    expectReportConformsToSchema(report->toJson());
}

namespace {

using Json = nlohmann::json;
using themis::tensor::DreamGateReport;

Json manifestFor(const DreamRunDescriptor& run, const DreamGateReport& report = {}) {
    return {
        {"manifest_version", "1.0"}, {"run_id", run.run_id},
        {"timestamp_utc", "2026-12-01T14:35:34Z"}, {"commit_sha", "abcdef0"},
        {"build_profile", "linux-release"}, {"mode", run.mode},
        {"dataset", {{"name", run.dataset_ref}, {"snapshot_hash", std::string(64, 'a')},
                     {"split_hash", std::string(64, 'B')}}},
        {"seeds", run.seed_set},
        {"feature_flags", {{"dream_mode", true}, {"synthetic_candidates", true},
                           {"ethics_veto_enabled", true}, {"production_truth_path_write", false}}},
        {"safety", {{"truth_path_firewall_passed", report.isolation.status == DreamGateStatus::pass},
                    {"label_integrity_passed", report.label_integrity.status == DreamGateStatus::pass},
                    {"ethics_veto_trigger_count", report.ethics_veto_triggered ? 1 : 0},
                    {"security_policy_passed", report.security_leakage.status == DreamGateStatus::pass}}},
        {"gates", report.toJson().at("gates")},
        {"results", {{"utility_delta_recall_at_10", report.utility_delta_recall_at_10.value_or(0.0)},
                     {"utility_delta_ndcg_at_10", report.utility_delta_ndcg_at_10.value_or(0.0)},
                     {"online_hallucination_delta", report.online_hallucination_delta.value_or(0.0)},
                     {"latency_delta_p95", 0.0}}},
        {"decision", {{"recommendation", "no_go"}, {"rationale", "Reviewed evidence"},
                      {"approved_by", "review://maintainer/42"}}}
    };
}

class DreamManifestFinalization : public ::testing::Test {
protected:
    DreamOrchestrator orchestrator;
    DreamRunDescriptor run;
    Json packet;
    unsigned emitted = 0;

    void SetUp() override {
        const auto started = orchestrator.StartDreamRun("dream_research", "v1", "alpha", {7, 9});
        ASSERT_TRUE(started);
        run = *started;
        const auto report = orchestrator.validateRun(run.run_id, passingEvidence());
        ASSERT_TRUE(report);
        packet = manifestFor(run, *report);
        packet["decision"]["recommendation"] = "promotion_candidate";
    }

    void expectRejected(const Json& candidate) {
        const auto count = orchestrator.auditLog().size();
        EXPECT_FALSE(orchestrator.finalizeManifest(run.run_id, candidate));
        EXPECT_FALSE(orchestrator.getFinalizedManifestByRunId(run.run_id));
        const auto audit = orchestrator.auditLog();
        ASSERT_EQ(audit.size(), count + 1);
        EXPECT_EQ(audit.back().phase, "manifest");
        EXPECT_EQ(audit.back().reason_class, DreamRunAuditReasonClass::manifest_rejected);
        EXPECT_EQ(audit.back().run_id, run.run_id);
        EXPECT_FALSE(audit.back().reason.empty());
    }

    void expectFinalized(const Json& candidate) {
        const auto result = orchestrator.finalizeManifest(run.run_id, candidate);
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, candidate);
        EXPECT_EQ(orchestrator.getFinalizedManifestByRunId(run.run_id), result);
        EXPECT_EQ(Json::parse(result->dump()), *result);
        // The XML artifact permits independent validation using the actual schema.
        RecordProperty("manifest_" + std::to_string(emitted++), result->dump());
    }
};

} // namespace

TEST_F(DreamManifestFinalization, EveryRequiredFieldAndPropertyTypeIsEnforced) {
    std::ifstream file(THEMIS_TENSOR_DREAM_MANIFEST_SCHEMA_PATH);
    ASSERT_TRUE(file.good());
    const auto root = Json::parse(file);
    std::function<void(const Json&, const std::string&)> visit;
    visit = [&](const Json& schema, const std::string& path) {
        SCOPED_TRACE(path);
        auto wrong = packet;
        wrong[Json::json_pointer(path)] = nullptr;
        expectRejected(wrong);
        if (schema.contains("$ref")) {
            visit(root.at(Json::json_pointer(schema.at("$ref").get<std::string>().substr(1))), path);
        }
        if (schema.contains("required")) {
            for (const auto& name : schema.at("required")) {
                SCOPED_TRACE(name.dump());
                auto missing = packet;
                missing[Json::json_pointer(path)].erase(name.get<std::string>());
                expectRejected(missing);
            }
        }
        if (schema.contains("properties")) {
            for (auto it = schema.at("properties").begin(); it != schema.at("properties").end(); ++it) {
                visit(it.value(), path + "/" + it.key());
            }
        }
        if (schema.contains("items")) {
            visit(schema.at("items"), path + "/0");
        }
    };
    visit(root, "");
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, RejectsMalformedTypesNotCoercedToCanonicalTypes) {
    const std::vector<std::pair<std::string, Json>> mutations{
        {"/dataset", "alpha"}, {"/seeds", "7"}, {"/feature_flags", true},
        {"/safety", Json::array()}, {"/gates", Json::array()}, {"/results", 1},
        {"/decision", "no_go"}, {"/manifest_version", 1}, {"/run_id", 1},
        {"/timestamp_utc", 1}, {"/commit_sha", 1}, {"/build_profile", false},
        {"/dataset/name", 1}, {"/dataset/snapshot_hash", 1}, {"/dataset/split_hash", false},
        {"/feature_flags/synthetic_candidates", 1}, {"/feature_flags/ethics_veto_enabled", "true"},
        {"/safety/truth_path_firewall_passed", "true"}, {"/safety/label_integrity_passed", 1},
        {"/safety/security_policy_passed", 1}, {"/safety/ethics_veto_trigger_count", 0.5},
        {"/results/utility_delta_recall_at_10", "0.02"},
        {"/results/utility_delta_ndcg_at_10", false},
        {"/results/online_hallucination_delta", Json::object()},
        {"/results/latency_delta_p95", Json::array()},
        {"/decision/recommendation", 1}, {"/decision/rationale", Json::array()},
        {"/decision/approved_by", true}, {"/seeds/0", true}, {"/seeds/0", "7"},
        {"/seeds/0", 7.5}
    };
    for (const auto& [path, value] : mutations) {
        SCOPED_TRACE(path);
        auto invalid = packet;
        invalid[Json::json_pointer(path)] = value;
        expectRejected(invalid);
    }
}

TEST_F(DreamManifestFinalization, EnforcesAdditionalPropertiesConstraintsEnumsAndConstants) {
    for (const auto* path : {"", "/dataset", "/gates", "/decision"}) {
        auto invalid = packet;
        invalid[Json::json_pointer(path)]["unexpected"] = true;
        expectRejected(invalid);
    }
    const std::vector<std::pair<std::string, Json>> mutations{
        {"/manifest_version", ""}, {"/build_profile", ""}, {"/dataset/name", ""},
        {"/run_id", ""}, {"/commit_sha", "ABCDEF0"}, {"/commit_sha", "abcdef"},
        {"/commit_sha", std::string(41, 'a')}, {"/commit_sha", "abcdefg"},
        {"/dataset/snapshot_hash", std::string(63, 'a')},
        {"/dataset/split_hash", std::string(65, 'a')},
        {"/dataset/split_hash", std::string(64, 'g')},
        {"/seeds", Json::array()}, {"/seeds/0", -1},
        {"/safety/ethics_veto_trigger_count", -1}, {"/mode", "production"},
        {"/feature_flags/dream_mode", false}, {"/feature_flags/production_truth_path_write", true}
    };
    for (const auto& [path, value] : mutations) {
        SCOPED_TRACE(path);
        auto invalid = packet;
        invalid[Json::json_pointer(path)] = value;
        expectRejected(invalid);
    }
    for (const auto& key : packet.at("gates").items()) {
        for (const Json& bad : {Json("PASS"), Json(""), Json(true), Json(0)}) {
            auto invalid = packet;
            invalid["gates"][key.key()] = bad;
            expectRejected(invalid);
        }
    }
    packet["feature_flags"]["extension"] = Json::array({"retained", 1, true});
    packet["safety"]["extension"] = {{"source", "operator"}};
    packet["results"]["extension"] = 1.5;
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, EveryDecisionRequiresExplicitClassRationaleAndApprover) {
    for (const auto* recommendation : {"no_go", "research_only", "promotion_candidate"}) {
        for (const auto* field : {"rationale", "approved_by"}) {
            for (const auto* value : {"", " ", "\t\r\n\f\v"}) {
                auto invalid = packet;
                invalid["decision"]["recommendation"] = recommendation;
                invalid["decision"][field] = value;
                expectRejected(invalid);
            }
            auto invalid = packet;
            invalid["decision"]["recommendation"] = recommendation;
            invalid["decision"].erase(field);
            expectRejected(invalid);
        }
    }
    for (const auto* value : {"", " ", "NoGo", "candidate", "PROMOTION_CANDIDATE"}) {
        auto invalid = packet;
        invalid["decision"]["recommendation"] = value;
        expectRejected(invalid);
    }
}

TEST_F(DreamManifestFinalization, PromotionSucceedsWithOnlyCanonicalFieldsAndFreshPassingReport) {
    EXPECT_EQ(packet.size(), 13);
    EXPECT_FALSE(packet.at("results").contains("gate_report_ref"));
    expectFinalized(packet);
    EXPECT_EQ(orchestrator.getRunById(run.run_id)->state, DreamRunState::R0);
    EXPECT_EQ(orchestrator.auditLog().back().reason_class, DreamRunAuditReasonClass::none);
}

TEST_F(DreamManifestFinalization, ResearchOnlyMayConservativelyDeclinePromotion) {
    packet["decision"]["recommendation"] = "research_only";
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, NoGoMayConservativelyDeclinePromotion) {
    packet["decision"]["recommendation"] = "no_go";
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, NoReportCannotBeReplacedByFabricatedPassingClaims) {
    const auto other = orchestrator.StartDreamRun("dream_research", "v1", "alpha", {7, 9});
    ASSERT_TRUE(other);
    run = *other;
    packet["run_id"] = run.run_id;
    expectRejected(packet);
    packet = manifestFor(run);
    packet["decision"]["recommendation"] = "promotion_candidate";
    expectRejected(packet);
    packet["decision"]["recommendation"] = "research_only";
    packet["feature_flags"]["synthetic_candidates"] = false;
    packet["feature_flags"]["ethics_veto_enabled"] = false;
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, NoGoCanFinalizeWithoutValidation) {
    const auto other = orchestrator.StartDreamRun("dream_research", "v1", "alpha", {7, 9});
    ASSERT_TRUE(other);
    run = *other;
    packet = manifestFor(run);
    packet["feature_flags"]["synthetic_candidates"] = false;
    packet["feature_flags"]["ethics_veto_enabled"] = false;
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, FailedAndHeldGatesCannotBeOverstatedOrPromoted) {
    const std::vector<std::function<void(DreamValidationEvidence&)>> changes{
        [](auto& e) { e.truth_path_firewall_passed = false; },
        [](auto& e) { e.provenance_labels_valid = false; },
        [](auto& e) { e.utility_delta_recall_at_10 = -0.1; },
        [](auto& e) { e.online_hallucination_delta = 0.1; },
        [](auto& e) { e.online_error_delta = 0.1; },
        [](auto& e) { e.ethics_veto = true; },
        [](auto& e) { e.security_leakage_detected = true; },
        [](auto& e) { e.security_veto = true; },
        [](auto& e) { e.isolation_check_completed = false; },
        [](auto& e) { e.label_integrity_check_completed = false; },
        [](auto& e) { e.utility_delta_recall_at_10.reset(); },
        [](auto& e) { e.online_error_delta.reset(); },
        [](auto& e) { e.ethics_check_completed = false; },
        [](auto& e) { e.security_check_completed = false; }
    };
    for (const auto& change : changes) {
        auto evidence = passingEvidence();
        change(evidence);
        const auto report = orchestrator.validateRun(run.run_id, evidence);
        ASSERT_TRUE(report);
        expectRejected(packet); // Caller cannot forge an all-pass report.
        auto matching = manifestFor(run, *report);
        matching["decision"]["recommendation"] = "promotion_candidate";
        expectRejected(matching);
        if (report->status == DreamGateStatus::fail) {
            matching["decision"]["recommendation"] = "research_only";
            expectRejected(matching);
        }
    }
    const auto report = orchestrator.validateRun(run.run_id, passingEvidence());
    ASSERT_TRUE(report);
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, MatchingFailedEvidenceCanFinalizeNoGo) {
    auto evidence = passingEvidence();
    evidence.ethics_veto = true;
    evidence.online_hallucination_delta = 0.1;
    const auto report = orchestrator.validateRun(run.run_id, evidence);
    ASSERT_TRUE(report);
    expectFinalized(manifestFor(run, *report));
}

TEST_F(DreamManifestFinalization, MatchingHeldEvidenceCanFinalizeResearchOnly) {
    const auto report = orchestrator.validateRun(run.run_id, DreamValidationEvidence{});
    ASSERT_TRUE(report);
    packet = manifestFor(run, *report);
    packet["decision"]["recommendation"] = "research_only";
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, IdentitySeedsSafetyMetricsAndOptionalReferenceAreBound) {
    for (const auto& entry : packet.at("safety").items()) {
        auto invalid = packet;
        invalid["safety"][entry.key()] =
            entry.value().is_boolean() ? Json(!entry.value().get<bool>()) : Json(1);
        expectRejected(invalid);
    }
    for (const auto* key : {"utility_delta_recall_at_10", "utility_delta_ndcg_at_10",
                            "online_hallucination_delta", "online_error_delta"}) {
        auto invalid = packet;
        invalid["results"][key] = 123.0;
        expectRejected(invalid);
    }
    for (const auto& value : {Json("other-run"), Json(""), Json(true), Json::object()}) {
        auto invalid = packet;
        invalid["results"]["gate_report_ref"] = value;
        expectRejected(invalid);
    }
    for (const auto& value : {Json::array({7}), Json::array({9, 7}),
                              Json::array({7, 10}), Json::array({7, 9, 10}),
                              Json::array({std::numeric_limits<std::uint64_t>::max(), 9})}) {
        auto invalid = packet;
        invalid["seeds"] = value;
        expectRejected(invalid);
    }
    auto invalid = packet;
    invalid["run_id"] = "other-run";
    expectRejected(invalid);
    invalid = packet;
    invalid["dataset"]["name"] = "other-dataset";
    expectRejected(invalid);
    const auto before = orchestrator.auditLog().size();
    EXPECT_FALSE(orchestrator.finalizeManifest("unknown-run", packet));
    ASSERT_EQ(orchestrator.auditLog().size(), before + 1);
    EXPECT_EQ(orchestrator.auditLog().back().run_id, "unknown-run");
    EXPECT_FALSE(orchestrator.getFinalizedManifestByRunId("unknown-run"));
    packet["results"]["gate_report_ref"] = run.run_id;
    packet["results"]["online_error_delta"] = 0.0;
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, NonfiniteAndNonJsonValuesAreRejectedIncludingExtensions) {
    for (const auto value : {std::numeric_limits<double>::quiet_NaN(),
                            std::numeric_limits<double>::infinity(),
                            -std::numeric_limits<double>::infinity()}) {
        for (const auto* path : {"/results/latency_delta_p95", "/seeds/0",
                                 "/feature_flags/extra", "/safety/extra", "/results/extra"}) {
            auto invalid = packet;
            invalid[Json::json_pointer(path)] = value;
            expectRejected(invalid);
        }
        auto invalid = packet;
        invalid["results"]["extra"] = Json::array({{{"nested", value}}});
        expectRejected(invalid);
    }
    for (const auto& value : {Json::binary({0, 1}), Json::parse("[", nullptr, false),
                              Json(std::string("\xc3", 1))}) {
        auto invalid = packet;
        invalid["results"]["extra"] = value;
        expectRejected(invalid);
    }
    for (const auto* path : {"", "/dataset", "/results"}) {
        auto invalid = packet;
        invalid[Json::json_pointer(path)][std::string("\xc3", 1)] = true;
        expectRejected(invalid);
        EXPECT_NO_THROW(static_cast<void>(orchestrator.auditLog().back().toJson().dump()));
    }
    auto invalid = packet;
    auto* nested = &invalid["results"]["extra"];
    for (int i = 0; i < 70; ++i) {
        (*nested)["child"] = Json::object();
        nested = &(*nested)["child"];
    }
    expectRejected(invalid);
}

TEST_F(DreamManifestFinalization, DateTimeRejectsInvalidCalendarTimeAndZone) {
    for (const auto* value : {
             "", "2026-12-01", "2026-12-01T14:35:34", "2026-12-01 14:35:34Z",
             "2026-02-29T00:00:00Z", "1900-02-29T00:00:00Z", "2026-04-31T00:00:00Z",
             "2026-00-01T00:00:00Z", "2026-13-01T00:00:00Z", "2026-01-00T00:00:00Z",
             "2026-01-32T00:00:00Z", "2026-12-01T24:00:00Z", "2026-12-01T00:60:00Z",
             "2026-12-01T00:00:61Z", "2026-12-01T00:00:00+24:00",
             "2026-12-01T00:00:00-03:60", "2026-12-01T00:00:00.Z",
             "2026-12-01T00:00:00+0300", "2026-12-01T00:00:00Ztrailing"}) {
        SCOPED_TRACE(value);
        auto invalid = packet;
        invalid["timestamp_utc"] = value;
        expectRejected(invalid);
    }
    auto invalid = packet;
    invalid["timestamp_utc"] = "2026-12-01T00:00:00." + std::string(100000, '1') + "invalid";
    expectRejected(invalid);
}

TEST_F(DreamManifestFinalization, DateTimeAcceptsLeapDaysOffsetsAndFractionalSeconds) {
    for (const auto* value : {"2000-02-29T00:00:00Z", "2024-02-29t23:59:59z",
                              "2026-12-01T23:59:59.123456789Z",
                              "2026-12-01T14:35:34+05:30", "2026-12-01T14:35:34.5-03:45"}) {
        const auto started = orchestrator.StartDreamRun("dream_research", "v1", "alpha", {7, 9});
        ASSERT_TRUE(started);
        run = *started;
        packet = manifestFor(run);
        packet["timestamp_utc"] = value;
        expectFinalized(packet);
    }
}

TEST_F(DreamManifestFinalization, FinalizedPacketsAreImmutableAndIdenticalRetriesAreIdempotent) {
    expectFinalized(packet);
    const auto before = orchestrator.auditLog().size();
    EXPECT_EQ(orchestrator.finalizeManifest(run.run_id, packet), packet);
    EXPECT_EQ(orchestrator.auditLog().size(), before);
    auto changed = packet;
    changed["decision"]["rationale"] = "Changed rationale";
    EXPECT_FALSE(orchestrator.finalizeManifest(run.run_id, changed));
    EXPECT_EQ(orchestrator.getFinalizedManifestByRunId(run.run_id), packet);
    EXPECT_FALSE(orchestrator.auditLog().back().reason.empty());
    EXPECT_FALSE(orchestrator.validateRun(run.run_id, DreamValidationEvidence{}));
    EXPECT_EQ(orchestrator.auditLog().back().phase, "validation");
    std::string detail;
    DreamRunAuditReasonClass reason;
    EXPECT_FALSE(orchestrator.transitionRun(run.run_id, DreamRunState::R1, &detail, &reason));
    EXPECT_EQ(reason, DreamRunAuditReasonClass::manifest_rejected);
    EXPECT_FALSE(detail.empty());
    auto copy = orchestrator.getFinalizedManifestByRunId(run.run_id);
    ASSERT_TRUE(copy);
    (*copy)["decision"]["recommendation"] = "no_go";
    EXPECT_EQ(orchestrator.getFinalizedManifestByRunId(run.run_id), packet);
}

TEST_F(DreamManifestFinalization, AbortAndFailureRemoveTrustedManifestAndRequireFreshEvidence) {
    for (const bool abort : {true, false}) {
        expectFinalized(packet);
        ASSERT_TRUE(abort ? orchestrator.abortRun(run.run_id, "reset")
                          : orchestrator.failRun(run.run_id, "reset"));
        EXPECT_FALSE(orchestrator.getFinalizedManifestByRunId(run.run_id));
        expectRejected(packet);
        auto conservative = manifestFor(run);
        conservative["decision"]["recommendation"] = "research_only";
        expectRejected(conservative);
        conservative["decision"]["recommendation"] = "no_go";
        expectFinalized(conservative);
        ASSERT_TRUE(orchestrator.abortRun(run.run_id, "fresh evaluation"));
        ASSERT_TRUE(orchestrator.validateRun(run.run_id, passingEvidence()));
    }
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, ResetBeforeAnyReportStillRequiresFreshValidation) {
    const auto other = orchestrator.StartDreamRun("dream_research", "v1", "alpha", {7, 9});
    ASSERT_TRUE(other);
    run = *other;
    ASSERT_TRUE(orchestrator.failRun(run.run_id, "failed before evaluation"));
    packet = manifestFor(run);
    packet["decision"]["recommendation"] = "research_only";
    expectRejected(packet);
    packet["decision"]["recommendation"] = "no_go";
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, NegativeReplaySeedsAreRejectedAtRunCreation) {
    EXPECT_FALSE(orchestrator.StartDreamRun("dream_research", "v1", "alpha", {-1}));
    EXPECT_FALSE(orchestrator.StartDreamRun("dream_research", "v1", "alpha", {0, -1}));
    EXPECT_TRUE(orchestrator.StartDreamRun("dream_research", "v1", "alpha", {0}));
}

TEST_F(DreamManifestFinalization, LargeSeedsBindExactlyWithoutFloatingPointRounding) {
    const auto other = orchestrator.StartDreamRun(
        "dream_research", "v1", "alpha", {9007199254740993LL, std::numeric_limits<std::int64_t>::max()});
    ASSERT_TRUE(other);
    run = *other;
    packet = manifestFor(run);
    for (const auto& [index, value] : std::vector<std::pair<std::size_t, Json>>{
             {0, 9007199254740992.0},
             {1, static_cast<double>(std::numeric_limits<std::int64_t>::max())},
             {1, std::uint64_t{9223372036854775808ULL}},
             {1, std::numeric_limits<std::uint64_t>::max()}}) {
        auto invalid = packet;
        invalid["seeds"][index] = value;
        expectRejected(invalid);
    }
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, ExactlyRepresentableIntegralFloatSeedsRemainValid) {
    packet["seeds"] = Json::array({7.0, 9.0});
    expectFinalized(packet);
}

TEST_F(DreamManifestFinalization, RetryCannotHideChangedLargeExtensionNumbersThroughRounding) {
    packet["results"]["extension"] = 9007199254740993LL;
    expectFinalized(packet);
    auto changed = packet;
    changed["results"]["extension"] = 9007199254740992.0;
    EXPECT_FALSE(orchestrator.finalizeManifest(run.run_id, changed));
    EXPECT_EQ(orchestrator.auditLog().back().reason_class, DreamRunAuditReasonClass::manifest_rejected);
    EXPECT_EQ(orchestrator.getFinalizedManifestByRunId(run.run_id)->dump(), packet.dump());
}
