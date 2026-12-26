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

TEST(SchedulerPlacementAdmission, AcquiresExactLeaseBeforeQueueInsertion) {
    using namespace themis::llm;
    auto registry = std::make_shared<ModelLeaseRegistry>(inventory());
    ContinuousBatchScheduler scheduler(config(registry), nullptr);
    InferenceRequest request;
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
    request.prompt = "one two three";
    request.max_tokens = 2;
    const auto id = scheduler.submitRequest(request);
    ASSERT_FALSE(id.empty());
    ASSERT_TRUE(scheduler.cancelRequest(id));
    EXPECT_EQ(registry->snapshot().kv_bytes, 0);
    EXPECT_EQ(registry->snapshot().active_leases, 0);
}

} // namespace
