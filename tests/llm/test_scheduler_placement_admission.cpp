#include <gtest/gtest.h>

#include "llm/continuous_batch_scheduler.h"

namespace {

themis::llm::ModelHostInventory inventory() {
    themis::llm::ModelHostInventory value;
    value.generation = 1;
    value.available_ram_bytes = 1000;
    return value;
}

themis::llm::ContinuousBatchScheduler::SchedulerConfig config(
    std::shared_ptr<themis::llm::ModelLeaseRegistry> registry) {
    themis::llm::ContinuousBatchScheduler::SchedulerConfig value;
    value.exact_tokenizer = [](const std::string& prompt) {
        return prompt == "one two three" ? 3 : 1;
    };
    value.lease_registry = std::move(registry);
    value.host_inventory_generation = 1;
    value.kv_bytes_per_token = 10;
    return value;
}

themis::llm::InferencePlacementPlan placementPlan() {
    themis::llm::InferencePlacementPlan value;
    value.model_id = "model";
    value.artifact_sha256 = std::string(64, '1');
    value.quantization = "Q4_K_M";
    value.quantization_digest = std::string(64, 'a');
    value.placement_profile = "exact";
    value.host_inventory_generation = 1;
    value.maximum_kv_tokens = 100;
    value.maximum_kv_bytes = 1000;
    value.attention = "full";
    value.draft_strategy = "none";
    return value;
}

TEST(SchedulerPlacementAdmission, AcquiresExactLeaseBeforeQueueInsertion) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest request;
    request.model_id = "model";
    request.placement_plan = placementPlan();
    request.prompt = "one two three";
    request.max_tokens = 2;
    const auto id = scheduler.submitRequest(request);
    ASSERT_FALSE(id.empty());
    EXPECT_EQ(registry->snapshot().kv_bytes, 50);
}

TEST(SchedulerPlacementAdmission, RejectsWhenExactLeaseCannotFit) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest first;
    first.model_id = "model";
    first.placement_plan = placementPlan();
    first.prompt = "one two three";
    first.max_tokens = 97;
    ASSERT_FALSE(scheduler.submitRequest(first).empty());
    EXPECT_EQ(registry->snapshot().kv_bytes, 1000);
    EXPECT_TRUE(scheduler.submitRequest(first).empty());
    EXPECT_FALSE(scheduler.cancelRequest("not-used"));
}

TEST(SchedulerPlacementAdmission, TerminalCancellationReleasesLease) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest request;
    request.model_id = "model";
    request.placement_plan = placementPlan();
    request.prompt = "one two three";
    request.max_tokens = 2;
    const auto id = scheduler.submitRequest(request);
    ASSERT_FALSE(id.empty());
    ASSERT_TRUE(scheduler.cancelRequest(id));
    EXPECT_EQ(registry->snapshot().kv_bytes, 0);
    EXPECT_EQ(registry->snapshot().active_leases, 0);
}

TEST(SchedulerPlacementAdmission, CountsSystemPromptWithExactTokenizer) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    auto scheduler_config = config(registry);
    scheduler_config.exact_tokenizer = [](const std::string& text) {
        return text == "one two three" ? 3 : (text == "system pair" ? 2 : 1);
    };
    ContinuousBatchScheduler scheduler(scheduler_config, nullptr);
    InferenceRequest request;
    request.model_id = "model";
    request.placement_plan = placementPlan();
    request.prompt = "one two three";
    request.system_prompt = "system pair";
    request.max_tokens = 1;
    ASSERT_FALSE(scheduler.submitRequest(request).empty());
    EXPECT_EQ(registry->snapshot().kv_bytes, 60);
}

TEST(SchedulerPlacementAdmission, NeverCoBatchesIncompatiblePlacements) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);

    InferencePlacementPlan first_plan = placementPlan();
    first_plan.decision_digest = "digest-a";

    auto second_plan = first_plan;
    second_plan.quantization = "Q8_0";
    second_plan.quantization_digest = std::string(64, 'b');
    second_plan.decision_digest = "digest-b";

    InferenceRequest first;
    first.model_id = "model";
    first.prompt = "one two three";
    first.max_tokens = 1;
    first.placement_plan = first_plan;
    InferenceRequest second = first;
    second.placement_plan = second_plan;
    ASSERT_FALSE(scheduler.submitRequest(first).empty());
    ASSERT_FALSE(scheduler.submitRequest(second).empty());

    EXPECT_EQ(scheduler.scheduleNextBatch().size(), 1U);
}

TEST(SchedulerPlacementAdmission, RejectsRequestPlanModelMismatch) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest request;
    request.model_id = "other-model";
    request.placement_plan = placementPlan();
    request.prompt = "one two three";
    request.max_tokens = 1;
    EXPECT_TRUE(scheduler.submitRequest(request).empty());
    EXPECT_EQ(registry->snapshot().active_leases, 0);
}

TEST(SchedulerPlacementAdmission, RejectsMissingPlanBeforeQueueInsertion) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    auto scheduler_config = config(registry);
    scheduler_config.placement_plan = placementPlan();
    ContinuousBatchScheduler scheduler(scheduler_config, nullptr);
    InferenceRequest request;
    request.prompt = "one two three";
    request.max_tokens = 1;
    EXPECT_TRUE(scheduler.submitRequest(request).empty());
    EXPECT_EQ(registry->snapshot().active_leases, 0);
    EXPECT_EQ(scheduler.getStats().current_queue_depth, 0);
}

TEST(SchedulerPlacementAdmission, RejectsPlanTokenOverflowBeforeQueueInsertion) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest request;
    request.prompt = "one two three";
    request.max_tokens = 98;
    request.placement_plan = placementPlan();
    EXPECT_TRUE(scheduler.submitRequest(request).empty());
    EXPECT_EQ(registry->snapshot().active_leases, 0);
}

} // namespace
