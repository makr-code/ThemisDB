/**
 * @file test_access_coordinator_focused.cpp
 * @brief Focused unit tests for AccessCoordinator (Phase 2 BLOCK 1 implementation)
 *
 * Test cases:
 * - ACM-01: Tier registry management
 * - ACM-02: Event ingest and processing (onEviction, onHotAccess)
 * - ACM-03: Policy decision predicates
 * - ACM-04: Promotion async execution
 * - ACM-05: Demotion planning and execution
 * - ACM-06: Correlation ID tracking
 * - ACM-07: Metrics collection
 * - ACM-08: Concurrent operations (thread safety)
 *
 * Test labels: access_model, coordinator, focused, phase2
 */

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <vector>

#include "access_model/access_coordinator.h"
#include "access_model/access_tier_interface.h"
#include "access_model/age_based_policy.h"

namespace themis {
namespace access_model {

// ============================================================================
// § 1  Test doubles & fixtures
// ============================================================================

/** @brief Stateful test adapter that preserves values across tier operations. */
class TestAccessTier : public AccessTier {
 public:
    /**
     * @brief Create a test adapter for one tier.
     * @param[in] level Tier identity reported to the coordinator.
     * @param[in] name Human-readable tier name.
     */
    explicit TestAccessTier(TierLevel level, std::string name)
        : level_(level), name_(std::move(name)) {}

    TierGetResult get(std::string_view key, const TierAccessOptions&) override {
        std::lock_guard<std::mutex> lock(mutex_);
        TierGetResult result;
        const auto it = values_.find(std::string(key));
        result.success = it != values_.end();
        result.current_tier = level_;
        if (result.success) {
            result.value = it->second;
            result.size_bytes = result.value.size();
        } else {
            result.error_message = "key not found";
        }
        result.latency_us = std::chrono::microseconds(0);
        result.age_secs = std::chrono::seconds(0);
        return result;
    }

    TierPutResult put(std::string_view key, std::string_view value,
                      const TierAccessOptions&) override {
        std::lock_guard<std::mutex> lock(mutex_);
        values_[std::string(key)] = std::string(value);
        TierPutResult result;
        result.success = true;
        result.placed_in_tier = level_;
        result.size_bytes = value.size();
        result.latency_us = std::chrono::microseconds(0);
        return result;
    }

    bool invalidate(std::string_view key) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return values_.erase(std::string(key)) != 0;
    }
    TierLevel getTierLevel() const override { return level_; }
    std::string getTierName() const override { return name_; }
    bool hasKey(std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return values_.count(std::string(key)) != 0;
    }
    std::size_t getCurrentSizeBytes() const override { return 0; }
    std::size_t getMaxCapacityBytes() const override { return kMaxTierCapacity; }
    std::size_t getEntryCount() const override { return 0; }
    double getHitRate() const override { return 0.0; }
    std::chrono::microseconds getAverageGetLatency() const override {
        return std::chrono::microseconds(0);
    }
    std::chrono::microseconds getAveragePutLatency() const override {
        return std::chrono::microseconds(0);
    }
    uint64_t getAccessCount(std::string_view) const override { return 0; }
    std::chrono::seconds getKeyAge(std::string_view) const override {
        return std::chrono::seconds(0);
    }
    bool initialize() override { return true; }
    void shutdown() override {}
    bool isHealthy() const override { return true; }
    void seed(std::string key, std::string value) {
        std::lock_guard<std::mutex> lock(mutex_);
        values_[std::move(key)] = std::move(value);
    }

 private:
    TierLevel level_;
    std::string name_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::string> values_;
};

/** @brief Stateful adapter that injects returned failures or exceptions per operation. */
class FaultInjectingTestAccessTier : public TestAccessTier {
 public:
    enum class Fault {
        NONE,
        RETURN_FAILURE,
        THROW_STANDARD,
        THROW_UNKNOWN,
    };

    using TestAccessTier::TestAccessTier;

    TierGetResult get(std::string_view key,
                      const TierAccessOptions& options) override {
        switch (get_fault.load()) {
            case Fault::RETURN_FAILURE: {
                TierGetResult result{};
                result.current_tier = getTierLevel();
                result.error_message = "injected get failure";
                return result;
            }
            case Fault::THROW_STANDARD:
                throw std::runtime_error("injected get exception");
            case Fault::THROW_UNKNOWN:
                throw 1;
            case Fault::NONE:
                return TestAccessTier::get(key, options);
        }
        return {};
    }

    TierPutResult put(std::string_view key, std::string_view value,
                      const TierAccessOptions& options) override {
        switch (put_fault.load()) {
            case Fault::RETURN_FAILURE: {
                TierPutResult result{};
                result.placed_in_tier = getTierLevel();
                result.error_message = "injected put failure";
                return result;
            }
            case Fault::THROW_STANDARD:
                throw std::runtime_error("injected put exception");
            case Fault::THROW_UNKNOWN:
                throw 1;
            case Fault::NONE:
                return TestAccessTier::put(key, value, options);
        }
        return {};
    }

    bool invalidate(std::string_view key) override {
        switch (invalidate_fault.load()) {
            case Fault::RETURN_FAILURE:
                return false;
            case Fault::THROW_STANDARD:
                throw std::runtime_error("injected invalidate exception");
            case Fault::THROW_UNKNOWN:
                throw 1;
            case Fault::NONE:
                return TestAccessTier::invalidate(key);
        }
        return false;
    }

    std::atomic<Fault> get_fault{Fault::NONE};
    std::atomic<Fault> put_fault{Fault::NONE};
    std::atomic<Fault> invalidate_fault{Fault::NONE};
};

/** @brief Test tier that pauses reads so queue admission and draining are deterministic. */
class BlockingTestAccessTier : public TestAccessTier {
 public:
    BlockingTestAccessTier()
        : TestAccessTier(TierLevel::STORAGE_COLD, "STORAGE_COLD") {}

    TierGetResult get(std::string_view key,
                      const TierAccessOptions& options) override {
        {
            std::unique_lock<std::mutex> lock(gate_mutex_);
            get_started_ = true;
            gate_condition_.notify_all();
            gate_condition_.wait(lock, [this] { return release_get_; });
        }
        return TestAccessTier::get(key, options);
    }

    bool waitForGetStarted(std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(gate_mutex_);
        return gate_condition_.wait_for(lock, timeout,
                                        [this] { return get_started_; });
    }

    void releaseGet() {
        {
            std::lock_guard<std::mutex> lock(gate_mutex_);
            release_get_ = true;
        }
        gate_condition_.notify_all();
    }

 private:
    std::mutex gate_mutex_;
    std::condition_variable gate_condition_;
    bool get_started_ = false;
    bool release_get_ = false;
};

/** @brief Fixture for isolated coordinator behavior and edge-case tests. */
class AccessCoordinatorFocusedTest : public ::testing::Test {
 protected:
    void SetUp() override {
        coordinator_ = createAccessCoordinator(4);
        
        // Create deterministic test tiers
        l1_ = std::make_shared<TestAccessTier>(TierLevel::L1_WORKING, "L1_WORKING");
        l2_ = std::make_shared<TestAccessTier>(TierLevel::L2_EPISODIC, "L2_EPISODIC");
        l3_ = std::make_shared<TestAccessTier>(TierLevel::L3_SEMANTIC, "L3_SEMANTIC");
        warm_storage_ = std::make_shared<TestAccessTier>(TierLevel::STORAGE_WARM, "STORAGE_WARM");
        cold_storage_ = std::make_shared<TestAccessTier>(TierLevel::STORAGE_COLD, "STORAGE_COLD");
        
        tiers_map_[TierLevel::L1_WORKING] = l1_;
        tiers_map_[TierLevel::L2_EPISODIC] = l2_;
        tiers_map_[TierLevel::L3_SEMANTIC] = l3_;
        tiers_map_[TierLevel::STORAGE_WARM] = warm_storage_;
        tiers_map_[TierLevel::STORAGE_COLD] = cold_storage_;
        
        coordinator_->initialize(tiers_map_);
    }

    void TearDown() override {
        if (coordinator_ && coordinator_->isRunning()) {
            coordinator_->shutdown();
        }
    }

    std::shared_ptr<AccessCoordinator> coordinator_;
    std::shared_ptr<TestAccessTier> l1_;
    std::shared_ptr<TestAccessTier> l2_;
    std::shared_ptr<TestAccessTier> l3_;
    std::shared_ptr<TestAccessTier> warm_storage_;
    std::shared_ptr<TestAccessTier> cold_storage_;
    std::map<TierLevel, std::shared_ptr<AccessTier>> tiers_map_;
};

// ============================================================================
// § 2  ACM-01: Tier Registry Management
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM01_TierRegistryInitialization) {
    // Test that tiers are properly registered and accessible
    EXPECT_TRUE(coordinator_->isRunning() == false);  // Not started yet
    
    coordinator_->start();
    EXPECT_TRUE(coordinator_->isRunning());
    
    coordinator_->shutdown();
    EXPECT_FALSE(coordinator_->isRunning());
}

TEST_F(AccessCoordinatorFocusedTest, ACM01_MultipleTiersRegistration) {
    // Test multiple tier registration
    EXPECT_NO_THROW(coordinator_->initialize(tiers_map_));
    EXPECT_NO_THROW(coordinator_->start());
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.cache_evictions_observed, 0);
    
    coordinator_->shutdown();
}

// ============================================================================
// § 3  ACM-02: Event Ingest & Processing (onEviction, onHotAccess)
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM02_CacheEvictionEventProcessing) {
    coordinator_->start();
    
    // Record a cache eviction event
    EvictionEvent event{
        .key = "test_key_1",
        .tier = TierLevel::L1_WORKING,
        .access_count = 5,
        .last_access_age_secs = std::chrono::seconds(10),
    };
    
    coordinator_->onEviction(event);
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.cache_evictions_observed, 1);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM02_HotAccessEventProcessing) {
    coordinator_->start();
    
    // Set age policy first
    AgeBasedPolicy policy;
    policy.storage_promotion_threshold = 10;
    coordinator_->setAgePolicy(policy);
    
    // Record a hot access event
    AccessEvent event{
        .key = "test_key_2",
        .current_tier = TierLevel::STORAGE_COLD,
        .access_count = 15,  // Exceeds threshold
        .access_window = std::chrono::seconds(60),
    };
    
    coordinator_->onHotAccess(event);
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.storage_hot_accesses_observed, 1);
    EXPECT_GT(metrics.counters.promotions_initiated, 0);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM02_MultipleEventsProcessing) {
    coordinator_->start();
    
    // Process multiple events
    for (int i = 0; i < 10; ++i) {
        EvictionEvent event{
            .key = "key_" + std::to_string(i),
            .tier = TierLevel::L1_WORKING,
            .access_count = static_cast<uint64_t>(i),
            .last_access_age_secs = std::chrono::seconds(i * 10),
        };
        coordinator_->onEviction(event);
    }
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.cache_evictions_observed, 10);
    
    coordinator_->shutdown();
}

// ============================================================================
// § 4  ACM-03: Policy Decision Predicates
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM03_L1ToL2Promotion) {
    AgeBasedPolicy policy;
    policy.l1_promotion_threshold = 100;
    policy.l2_promotion_threshold = 50;
    policy.l1_zero_access_days = 1;
    
    // Hot data (high access count)
    EXPECT_FALSE(policy.shouldPromoteL1ToL2(
        100,  // High access count
        std::chrono::seconds(3600)));  // Recently accessed
    
    // Warm data (low access count + old)
    EXPECT_TRUE(policy.shouldPromoteL1ToL2(
        25,  // Below L2 threshold
        std::chrono::seconds(86400 * 2)));  // Very old
}

TEST_F(AccessCoordinatorFocusedTest, ACM03_HotnessClassification) {
    AgeBasedPolicy policy;
    policy.l1_promotion_threshold = 100;
    policy.hot_zero_access_days = 1;
    policy.warm_zero_access_days = 7;
    policy.l3_to_storage_days = 30;
    
    // HOT: High frequency + recent
    auto hotness = policy.classifyHotness(150, std::chrono::seconds(3600));
    EXPECT_EQ(hotness, DataHotnessLevel::HOT);
    
    // WARM: Moderate frequency + moderate age
    hotness = policy.classifyHotness(50, std::chrono::seconds(86400 * 3));
    EXPECT_EQ(hotness, DataHotnessLevel::WARM);
    
    // COLD: No access + very old
    hotness = policy.classifyHotness(0, std::chrono::seconds(86400 * 60));
    EXPECT_EQ(hotness, DataHotnessLevel::COLD);
}

TEST_F(AccessCoordinatorFocusedTest, ACM03_TierRecommendation) {
    AgeBasedPolicy policy;
    policy.l1_promotion_threshold = 100;
    policy.l1_zero_access_days = 1;
    
    // HOT data → L1
    auto tier = policy.recommendTierForData(150, std::chrono::seconds(3600));
    EXPECT_EQ(tier, TierLevel::L1_WORKING);
    
    // COLD data → STORAGE_COLD
    tier = policy.recommendTierForData(0, std::chrono::seconds(86400 * 60));
    EXPECT_EQ(tier, TierLevel::STORAGE_COLD);
}

// ============================================================================
// § 5  ACM-04: Promotion Async Execution
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM04_AsyncPromotionExecution) {
    coordinator_->start();
    cold_storage_->seed("test_key", "promoted-value");
    
    auto future = coordinator_->promoteAsync(
        "test_key",
        TierLevel::STORAGE_COLD,
        TierLevel::L3_SEMANTIC,
        1024);  // 1KB
    
    // Wait for promotion to complete
    auto result = future.get();
    
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.from_tier, TierLevel::STORAGE_COLD);
    EXPECT_EQ(result.to_tier, TierLevel::L3_SEMANTIC);
    EXPECT_EQ(result.size_bytes, std::string("promoted-value").size());
    EXPECT_TRUE(cold_storage_->hasKey("test_key"));
    EXPECT_TRUE(l3_->hasKey("test_key"));
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.promotions_initiated, 1);
    EXPECT_EQ(metrics.counters.promotions_succeeded, 1);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM04_MissingSourceKeyFailsWithoutFalseSuccess) {
    coordinator_->start();
    const auto result = coordinator_->promoteAsync(
        "missing_key", TierLevel::STORAGE_COLD, TierLevel::L3_SEMANTIC, 128).get();

    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.error_message.empty());
    EXPECT_FALSE(l3_->hasKey("missing_key"));
    const auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.promotions_succeeded, 0);
    EXPECT_EQ(metrics.counters.promotions_failed, 1);
    EXPECT_EQ(metrics.tier_promotion_latency_us_.count(), 1);
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM04_MultipleAsyncPromotions) {
    coordinator_->start();
    
    std::vector<std::future<PromotionResult>> futures;
    
    for (int i = 0; i < 5; ++i) {
        warm_storage_->seed("key_" + std::to_string(i), "value");
        futures.emplace_back(coordinator_->promoteAsync(
            "key_" + std::to_string(i),
            TierLevel::STORAGE_WARM,
            TierLevel::L2_EPISODIC,
            1024));
    }
    
    // Wait for all promotions
    for (auto& future : futures) {
        auto result = future.get();
        EXPECT_TRUE(result.success);
    }
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.promotions_initiated, 5);
    EXPECT_EQ(metrics.counters.promotions_succeeded, 5);
    
    coordinator_->shutdown();
}

// ============================================================================
// § 6  ACM-05: Demotion Planning & Execution
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM05_DemotionPlanCreation) {
    coordinator_->start();
    
    auto plan = coordinator_->planDemotion(
        "test_key",
        TierLevel::L1_WORKING,
        TierLevel::L2_EPISODIC,
        2048);  // 2KB
    
    EXPECT_TRUE(plan.has_value());
    EXPECT_EQ(plan->key, "test_key");
    EXPECT_EQ(plan->from_tier, TierLevel::L1_WORKING);
    EXPECT_EQ(plan->to_tier, TierLevel::L2_EPISODIC);
    EXPECT_EQ(plan->data_size_bytes, 2048);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM05_DemotionPlanExecution) {
    coordinator_->start();
    l2_->seed("test_key", "demoted-value");
    
    auto plan = coordinator_->planDemotion(
        "test_key",
        TierLevel::L2_EPISODIC,
        TierLevel::STORAGE_WARM,
        2048);
    
    EXPECT_TRUE(plan.has_value());
    std::string plan_id = plan->plan_id;
    
    auto result = coordinator_->executeDemotion(plan_id);
    
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->success);
    EXPECT_FALSE(l2_->hasKey("test_key"));
    EXPECT_TRUE(warm_storage_->hasKey("test_key"));
    EXPECT_EQ(result->from_tier, TierLevel::L2_EPISODIC);
    EXPECT_EQ(result->to_tier, TierLevel::STORAGE_WARM);
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.demotions_succeeded, 1);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest,
       ACM12_DestinationAndSourceInvalidationFailuresRemainVisible) {
    auto source =
        std::make_shared<FaultInjectingTestAccessTier>(TierLevel::L3_SEMANTIC,
                                                       "L3_SEMANTIC");
    auto destination =
        std::make_shared<FaultInjectingTestAccessTier>(TierLevel::STORAGE_WARM,
                                                       "STORAGE_WARM");
    auto coordinator = createAccessCoordinator(1);
    const std::map<TierLevel, std::shared_ptr<AccessTier>> tiers{
        {TierLevel::L3_SEMANTIC, source},
        {TierLevel::STORAGE_WARM, destination},
    };
    ASSERT_TRUE(coordinator->initialize(tiers));
    coordinator->start();

    source->seed("put-failure", "source-value");
    destination->put_fault = FaultInjectingTestAccessTier::Fault::RETURN_FAILURE;
    const auto failed_put_plan = coordinator->planDemotion(
        "put-failure", TierLevel::L3_SEMANTIC, TierLevel::STORAGE_WARM, 12);
    ASSERT_TRUE(failed_put_plan.has_value());
    const auto failed_put =
        coordinator->executeDemotion(failed_put_plan->plan_id);

    ASSERT_TRUE(failed_put.has_value());
    EXPECT_FALSE(failed_put->success);
    EXPECT_EQ(failed_put->error_message, "injected put failure");
    EXPECT_TRUE(source->hasKey("put-failure"));
    EXPECT_FALSE(destination->hasKey("put-failure"));

    destination->put_fault = FaultInjectingTestAccessTier::Fault::NONE;
    source->seed("invalidate-failure", "source-value");
    source->invalidate_fault =
        FaultInjectingTestAccessTier::Fault::RETURN_FAILURE;
    const auto failed_invalidate_plan = coordinator->planDemotion(
        "invalidate-failure", TierLevel::L3_SEMANTIC,
        TierLevel::STORAGE_WARM, 12);
    ASSERT_TRUE(failed_invalidate_plan.has_value());
    const auto failed_invalidate =
        coordinator->executeDemotion(failed_invalidate_plan->plan_id);

    ASSERT_TRUE(failed_invalidate.has_value());
    EXPECT_FALSE(failed_invalidate->success);
    EXPECT_NE(failed_invalidate->error_message.find("both copies may remain"),
              std::string::npos);
    EXPECT_TRUE(source->hasKey("invalidate-failure"));
    EXPECT_TRUE(destination->hasKey("invalidate-failure"));

    const auto metrics = coordinator->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.demotions_succeeded, 0);
    EXPECT_EQ(metrics.counters.demotions_failed, 2);
    const auto transitions = coordinator->getRecentTransitions(2);
    ASSERT_EQ(transitions.size(), 2);
    EXPECT_FALSE(transitions[0].success);
    EXPECT_FALSE(transitions[1].success);
    coordinator->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest,
       ACM12_AdapterExceptionsNeverReportSuccessfulTransfers) {
    auto storage =
        std::make_shared<FaultInjectingTestAccessTier>(TierLevel::STORAGE_WARM,
                                                       "STORAGE_WARM");
    auto cache =
        std::make_shared<FaultInjectingTestAccessTier>(TierLevel::L3_SEMANTIC,
                                                       "L3_SEMANTIC");
    auto coordinator = createAccessCoordinator(1);
    const std::map<TierLevel, std::shared_ptr<AccessTier>> tiers{
        {TierLevel::L3_SEMANTIC, cache},
        {TierLevel::STORAGE_WARM, storage},
    };
    ASSERT_TRUE(coordinator->initialize(tiers));
    coordinator->start();

    storage->seed("get-exception", "value");
    storage->get_fault =
        FaultInjectingTestAccessTier::Fault::THROW_STANDARD;
    const auto get_result = coordinator->promoteAsync(
        "get-exception", TierLevel::STORAGE_WARM, TierLevel::L3_SEMANTIC, 5).get();
    EXPECT_FALSE(get_result.success);
    EXPECT_NE(get_result.error_message.find("injected get exception"),
              std::string::npos);
    EXPECT_FALSE(cache->hasKey("get-exception"));

    storage->get_fault = FaultInjectingTestAccessTier::Fault::NONE;
    cache->put_fault =
        FaultInjectingTestAccessTier::Fault::THROW_UNKNOWN;
    storage->seed("put-exception", "value");
    const auto put_result = coordinator->promoteAsync(
        "put-exception", TierLevel::STORAGE_WARM, TierLevel::L3_SEMANTIC, 5).get();
    EXPECT_FALSE(put_result.success);
    EXPECT_NE(put_result.error_message.find("unknown exception"),
              std::string::npos);
    EXPECT_TRUE(storage->hasKey("put-exception"));
    EXPECT_FALSE(cache->hasKey("put-exception"));

    cache->put_fault = FaultInjectingTestAccessTier::Fault::NONE;
    cache->seed("invalidate-exception", "value");
    cache->invalidate_fault =
        FaultInjectingTestAccessTier::Fault::THROW_STANDARD;
    const auto plan = coordinator->planDemotion(
        "invalidate-exception", TierLevel::L3_SEMANTIC,
        TierLevel::STORAGE_WARM, 5);
    ASSERT_TRUE(plan.has_value());
    const auto invalidate_result = coordinator->executeDemotion(plan->plan_id);
    ASSERT_TRUE(invalidate_result.has_value());
    EXPECT_FALSE(invalidate_result->success);
    EXPECT_NE(invalidate_result->error_message.find("injected invalidate exception"),
              std::string::npos);
    EXPECT_TRUE(cache->hasKey("invalidate-exception"));
    EXPECT_TRUE(storage->hasKey("invalidate-exception"));

    const auto metrics = coordinator->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.promotions_succeeded, 0);
    EXPECT_EQ(metrics.counters.promotions_failed, 2);
    EXPECT_EQ(metrics.counters.demotions_succeeded, 0);
    EXPECT_EQ(metrics.counters.demotions_failed, 1);
    const auto transitions = coordinator->getRecentTransitions(3);
    ASSERT_EQ(transitions.size(), 3);
    for (const auto& transition : transitions) {
        EXPECT_FALSE(transition.success);
        EXPECT_FALSE(transition.error_message.empty());
    }
    coordinator->shutdown();
}

// ============================================================================
// § 7  ACM-06: Correlation ID Tracking
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM06_CorrelationIDGeneration) {
    coordinator_->start();
    coordinator_->setAgePolicy(AgeBasedPolicy{});
    
    EvictionEvent event1{
        .key = "key_1",
        .tier = TierLevel::L1_WORKING,
        .access_count = 1,
        .last_access_age_secs = std::chrono::seconds(60),
    };
    
    EvictionEvent event2{
        .key = "key_2",
        .tier = TierLevel::L1_WORKING,
        .access_count = 2,
        .last_access_age_secs = std::chrono::seconds(120),
    };
    
    coordinator_->onEviction(event1);
    coordinator_->onEviction(event2);
    
    auto transitions = coordinator_->getRecentTransitions(10);
    
    EXPECT_GE(transitions.size(), 2);
    
    // Each transition should have a correlation ID
    for (const auto& t : transitions) {
        EXPECT_FALSE(t.correlation_id.empty());
    }
    
    // Correlation IDs should be unique
    std::set<std::string> ids = {};

    for (const auto& t : transitions) {
        ids.insert(t.correlation_id);
    }
    EXPECT_EQ(ids.size(), transitions.size());
    
    coordinator_->shutdown();
}

// ============================================================================
// § 8  ACM-07: Metrics Collection
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM07_MetricsCollection) {
    coordinator_->start();
    
    // Trigger some events
    for (int i = 0; i < 5; ++i) {
        EvictionEvent event{
            .key = "key_" + std::to_string(i),
            .tier = TierLevel::L1_WORKING,
            .access_count = static_cast<uint64_t>(i),
            .last_access_age_secs = std::chrono::seconds(60),
        };
        coordinator_->onEviction(event);
    }
    
    auto metrics = coordinator_->getAccessModelMetrics();
    
    EXPECT_EQ(metrics.counters.cache_evictions_observed, 5);
    EXPECT_GT(metrics.event_processing_latency_us_.count(), 0);
    EXPECT_EQ(coordinator_->getKeyMetrics("key_4").evictions, 1);
    EXPECT_EQ(coordinator_->getTierMetrics(TierLevel::L1_WORKING).evictions, 5);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest,
       ACM09_ShutdownDrainsResponsiveAdapterAndCompletesAcceptedFuture) {
    auto source =
        std::make_shared<TestAccessTier>(TierLevel::STORAGE_COLD,
                                         "STORAGE_COLD");
    auto destination =
        std::make_shared<TestAccessTier>(TierLevel::L3_SEMANTIC,
                                         "L3_SEMANTIC");
    source->seed("shutdown-drain", "value");
    auto bounded = createAccessCoordinator(1, 1);
    const std::map<TierLevel, std::shared_ptr<AccessTier>> tiers{
        {TierLevel::STORAGE_COLD, source},
        {TierLevel::L3_SEMANTIC, destination},
    };
    ASSERT_TRUE(bounded->initialize(tiers));
    bounded->start();

    auto accepted = bounded->promoteAsync(
        "shutdown-drain", TierLevel::STORAGE_COLD,
        TierLevel::L3_SEMANTIC, 5);
    auto shutdown = std::async(std::launch::async, [&bounded] {
        bounded->shutdown();
    });

    const auto shutdown_completed =
        shutdown.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    shutdown.get();
    EXPECT_TRUE(shutdown_completed);
    ASSERT_EQ(accepted.wait_for(std::chrono::seconds(1)),
              std::future_status::ready);
    EXPECT_TRUE(accepted.get().success);
    EXPECT_EQ(bounded->getAccessModelMetrics().counters.pending_queue_depth, 0);
}

TEST_F(AccessCoordinatorFocusedTest, ACM09_BoundedQueueCompletesAndDrainsFutures) {
    auto source = std::make_shared<BlockingTestAccessTier>();
    auto destination =
        std::make_shared<TestAccessTier>(TierLevel::L3_SEMANTIC, "L3_SEMANTIC");
    source->seed("key", "value");

    auto bounded = createAccessCoordinator(1, 1);
    const std::map<TierLevel, std::shared_ptr<AccessTier>> tiers{
        {TierLevel::STORAGE_COLD, source},
        {TierLevel::L3_SEMANTIC, destination},
    };
    ASSERT_TRUE(bounded->initialize(tiers));
    bounded->start();

    auto first = bounded->promoteAsync(
        "key", TierLevel::STORAGE_COLD, TierLevel::L3_SEMANTIC, 5);
    if (!source->waitForGetStarted(std::chrono::seconds(1))) {
        source->releaseGet();
        bounded->shutdown();
        FAIL() << "Worker did not enter the blocking adapter";
        return;
    }
    auto queued = bounded->promoteAsync(
        "key", TierLevel::STORAGE_COLD, TierLevel::L3_SEMANTIC, 5);
    auto rejected = bounded->promoteAsync(
        "key", TierLevel::STORAGE_COLD, TierLevel::L3_SEMANTIC, 5);
    const auto rejection = rejected.get();
    EXPECT_FALSE(rejection.success);
    EXPECT_NE(rejection.error_message.find("queue is full"), std::string::npos);
    EXPECT_EQ(bounded->getAccessModelMetrics().counters.pending_queue_depth, 1);

    auto shutdown = std::async(std::launch::async, [&bounded] {
        bounded->shutdown();
    });
    const auto shutdown_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (bounded->isRunning() &&
           std::chrono::steady_clock::now() < shutdown_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool shutdown_requested = !bounded->isRunning();
    const auto blocked_shutdown =
        shutdown.wait_for(std::chrono::milliseconds(50));
    source->releaseGet();
    const auto shutdown_completed =
        shutdown.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    shutdown.get();

    EXPECT_TRUE(shutdown_requested);
    EXPECT_EQ(blocked_shutdown, std::future_status::timeout);
    EXPECT_TRUE(shutdown_completed);
    EXPECT_TRUE(first.get().success);
    EXPECT_TRUE(queued.get().success);
    const auto metrics = bounded->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.pending_queue_depth, 0);
    EXPECT_EQ(metrics.counters.max_queue_depth, 1);
    EXPECT_EQ(metrics.counters.promotions_succeeded, 2);
    EXPECT_EQ(metrics.counters.promotions_failed, 1);
    const auto after_shutdown = bounded->promoteAsync(
        "key", TierLevel::STORAGE_COLD, TierLevel::L3_SEMANTIC, 5).get();
    EXPECT_FALSE(after_shutdown.success);
    EXPECT_EQ(after_shutdown.error_message, "Coordinator not running");
}

TEST_F(AccessCoordinatorFocusedTest, ACM09_RejectsZeroQueueCapacity) {
    EXPECT_THROW(createAccessCoordinator(1, 0), std::invalid_argument);
}

TEST_F(AccessCoordinatorFocusedTest, ACM10_RejectsInvalidPolicyAndBoundsNewestFirstHistory) {
    AgeBasedPolicy invalid_policy;
    invalid_policy.l1_promotion_threshold = 1;
    EXPECT_THROW(coordinator_->setAgePolicy(invalid_policy), std::invalid_argument);

    invalid_policy = AgeBasedPolicy{};
    invalid_policy.storage_promotion_window = std::chrono::seconds::zero();
    EXPECT_THROW(coordinator_->setAgePolicy(invalid_policy), std::invalid_argument);

    coordinator_->setAgePolicy(AgeBasedPolicy{});
    for (int i = 0; i < 1002; ++i) {
        EvictionEvent event{
            .key = "history_" + std::to_string(i),
            .tier = TierLevel::L1_WORKING,
            .access_count = 0,
            .last_access_age_secs = std::chrono::seconds(0),
        };
        coordinator_->onEviction(event);
    }

    const auto recent = coordinator_->getRecentTransitions(2);
    ASSERT_EQ(recent.size(), 2);
    EXPECT_EQ(recent[0].key, "history_1001");
    EXPECT_EQ(recent[1].key, "history_1000");
    EXPECT_EQ(coordinator_->getRecentTransitions(2000).size(), 1000);
}

TEST_F(AccessCoordinatorFocusedTest, ACM11_LargeAgeThresholdDoesNotQueueDemotion) {
    AgeBasedPolicy policy;
    policy.hot_zero_access_days = std::numeric_limits<uint32_t>::max();
    coordinator_->setAgePolicy(policy);

    EvictionEvent event{
        .key = "large-age-threshold",
        .tier = TierLevel::L1_WORKING,
        .access_count = 0,
        .last_access_age_secs = std::chrono::seconds(50000ULL * 86400ULL),
    };
    coordinator_->onEviction(event);

    const auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.demotions_initiated, 0);
    EXPECT_EQ(metrics.counters.demotions_failed, 0);
}

TEST_F(AccessCoordinatorFocusedTest, ACM07_LatencyHistogramTracking) {
    coordinator_->start();
    
    AgeBasedPolicy policy;
    coordinator_->setAgePolicy(policy);
    
    // Generate multiple promotions
    for (int i = 0; i < 10; ++i) {
        coordinator_->promoteAsync(
            "key_" + std::to_string(i),
            TierLevel::STORAGE_COLD,
            TierLevel::L3_SEMANTIC,
            1024);
    }
    
    // Give time for async processing
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    auto metrics = coordinator_->getAccessModelMetrics();
    
    // Verify histogram has data
    EXPECT_GT(metrics.event_processing_latency_us_.count(), 0);
    
    // Verify percentile calculation works
    uint64_t p50 = metrics.event_processing_latency_us_.percentile(50);
    uint64_t p95 = metrics.event_processing_latency_us_.percentile(95);
    uint64_t p99 = metrics.event_processing_latency_us_.percentile(99);
    
    EXPECT_LE(p50, p95);
    EXPECT_LE(p95, p99);
    
    coordinator_->shutdown();
}

// ============================================================================
// § 9  ACM-08: Concurrent Operations (Thread Safety)
// ============================================================================

TEST_F(AccessCoordinatorFocusedTest, ACM08_ConcurrentEvictionAndPromotion) {
    coordinator_->start();
    
    AgeBasedPolicy policy;
    policy.storage_promotion_threshold = 50;
    coordinator_->setAgePolicy(policy);
    
    std::atomic<int> completed{0};
    
    // Thread 1: Fire evictions
    auto eviction_thread = std::thread([this, &completed] {
        for (int i = 0; i < 20; ++i) {
            EvictionEvent event{
                .key = "evict_" + std::to_string(i),
                .tier = TierLevel::L1_WORKING,
                .access_count = static_cast<uint64_t>(i),
                .last_access_age_secs = std::chrono::seconds(60 * i),
            };
            coordinator_->onEviction(event);
        }
        completed++;
    });
    
    // Thread 2: Fire hot accesses
    auto access_thread = std::thread([this, &completed] {
        for (int i = 0; i < 20; ++i) {
            AccessEvent event{
                .key = "hot_" + std::to_string(i),
                .current_tier = TierLevel::STORAGE_WARM,
                .access_count = static_cast<uint64_t>(50 + i * 10),
                .access_window = std::chrono::seconds(60),
            };
            coordinator_->onHotAccess(event);
        }
        completed++;
    });
    
    // Wait for threads
    eviction_thread.join();
    access_thread.join();
    
    EXPECT_EQ(completed, 2);
    
    auto metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(metrics.counters.cache_evictions_observed, 20);
    EXPECT_EQ(metrics.counters.storage_hot_accesses_observed, 20);
    
    coordinator_->shutdown();
}

TEST_F(AccessCoordinatorFocusedTest, ACM08_ConcurrentPromotionAndMetricsRead) {
    coordinator_->start();
    
    std::atomic<bool> keep_promoting{true};
    
    // Thread 1: Continuously promote
    auto promote_thread = std::thread([this, &keep_promoting] {
        for (int i = 0; i < 50; ++i) {
            coordinator_->promoteAsync(
                "key_" + std::to_string(i),
                TierLevel::STORAGE_COLD,
                TierLevel::L3_SEMANTIC,
                1024);
        }
        keep_promoting = false;
    });
    
    // Thread 2: Read metrics concurrently
    std::vector<AccessModelMetrics> metrics_snapshots;
    auto read_thread = std::thread([this, &keep_promoting, &metrics_snapshots] {
        while (keep_promoting || metrics_snapshots.size() < 20) {
            metrics_snapshots.push_back(coordinator_->getAccessModelMetrics());
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    
    promote_thread.join();
    read_thread.join();
    
    // Verify metrics were collected without crashes
    EXPECT_GT(metrics_snapshots.size(), 0);
    
    auto final_metrics = coordinator_->getAccessModelMetrics();
    EXPECT_EQ(final_metrics.counters.promotions_initiated, 50);
    
    coordinator_->shutdown();
}

}  // namespace access_model
}  // namespace themis

// ============================================================================
// Google Test Main
// ============================================================================
