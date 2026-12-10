#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#include "distributed_tensor/tensor_training_coordinator.h"

namespace themis { namespace distributed_tensor { namespace test { 

class DeterministicWorker final : public ITensorTrainingWorker {
public:
    explicit DeterministicWorker(std::string failing_shard = {})
        : failing_shard_(std::move(failing_shard)) {}

    std::optional<std::vector<float>> processShard(const std::string&,
                                                   const std::string& node_id,
                                                   const TensorShardWorkItem& shard,
                                                   std::string& error_message) override {
        if (!failing_shard_.empty() && shard.shard_id == failing_shard_ && !failed_once_) {
            failed_once_ = true;
            error_message = "transient failure on " + node_id;
            return std::nullopt;
        }
        return shard.tensor_values;
    }

private:
    std::string failing_shard_;
    bool failed_once_ = false;
};

struct WorkerCallbackGate {
    std::mutex mutex;
    std::condition_variable condition;
    bool entered = false;
    bool released = false;
    std::atomic<std::size_t> calls{0};
    std::atomic<bool> timed_out{false};

    bool waitUntilEntered() {
        std::unique_lock lock(mutex);
        return condition.wait_for(lock, std::chrono::seconds(2), [this] { return entered; });
    }

    void release() {
        {
            std::lock_guard lock(mutex);
            released = true;
        }
        condition.notify_all();
    }
};

class GatedWorker final : public ITensorTrainingWorker {
public:
    explicit GatedWorker(std::shared_ptr<WorkerCallbackGate> gate)
        : gate_(std::move(gate)) {}

    std::optional<std::vector<float>> processShard(const std::string&,
                                                   const std::string&,
                                                   const TensorShardWorkItem& shard,
                                                   std::string&) override {
        ++gate_->calls;
        std::unique_lock lock(gate_->mutex);
        gate_->entered = true;
        gate_->condition.notify_all();
        if (!gate_->condition.wait_for(lock, std::chrono::seconds(5), [this] { return gate_->released; })) {
            gate_->timed_out = true;
        }
        return shard.tensor_values;
    }

private:
    std::shared_ptr<WorkerCallbackGate> gate_;
};

class ThrowingWorker final : public ITensorTrainingWorker {
public:
    std::optional<std::vector<float>> processShard(const std::string&,
                                                   const std::string&,
                                                   const TensorShardWorkItem&,
                                                   std::string&) override {
        throw std::runtime_error("worker callback failed");
    }
};

TEST(TensorTrainingCoordinatorTest, LifecycleRetryAndAggregation) {
    TensorTrainingCoordinator coordinator;
    coordinator.registerWorker("node-a", std::make_shared<DeterministicWorker>("s1"));

    TensorTrainingJobSpec spec;
    spec.job_id = "job-1";
    spec.tenant_id = "tenant";
    spec.domain = "domain";
    spec.max_retries = 2;
    spec.max_iterations = 2;
    spec.convergence_epsilon = 1e-6;
    spec.shard_work = {
        {"s1", {1.0f, 3.0f}},
        {"s2", {3.0f, 5.0f}},
    };

    ASSERT_TRUE(coordinator.submitJob(spec));
    ASSERT_TRUE(coordinator.runNextJob());

    const auto result = coordinator.result("job-1");
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->state, TrainingJobState::SUCCESS);
    EXPECT_GE(result->retries, 1u);
    EXPECT_TRUE(result->error_message.empty());
    ASSERT_EQ(result->aggregated_tensor.size(), 2u);
    EXPECT_NEAR(result->aggregated_tensor[0], 2.0f, 1e-6f);
    EXPECT_NEAR(result->aggregated_tensor[1], 4.0f, 1e-6f);
}

TEST(TensorTrainingCoordinatorTest, EndToEndMultiNodeSimulation) {
    TensorTrainingCoordinator coordinator;
    coordinator.registerWorker("node-0", std::make_shared<DeterministicWorker>());
    coordinator.registerWorker("node-1", std::make_shared<DeterministicWorker>());
    coordinator.registerWorker("node-2", std::make_shared<DeterministicWorker>());

    TensorTrainingJobSpec spec;
    spec.job_id = "job-e2e";
    spec.tenant_id = "tenant-x";
    spec.domain = "routing";
    spec.max_retries = 1;
    spec.max_iterations = 3;
    spec.convergence_epsilon = 0.0;
    spec.shard_work = {
        {"a", {2.0f, 2.0f, 2.0f}},
        {"b", {4.0f, 4.0f, 4.0f}},
        {"c", {6.0f, 6.0f, 6.0f}},
    };

    ASSERT_TRUE(coordinator.submitJob(spec));
    ASSERT_TRUE(coordinator.runNextJob());

    const auto result = coordinator.result("job-e2e");
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->state, TrainingJobState::SUCCESS);
    ASSERT_EQ(result->aggregated_tensor.size(), 3u);
    EXPECT_NEAR(result->aggregated_tensor[0], 4.0f, 1e-6f);
    EXPECT_NEAR(result->aggregated_tensor[1], 4.0f, 1e-6f);
    EXPECT_NEAR(result->aggregated_tensor[2], 4.0f, 1e-6f);
}

TEST(TensorTrainingCoordinatorTest, FailsOnMismatchedShardDimensions) {
    TensorTrainingCoordinator coordinator;
    coordinator.registerWorker("node-0", std::make_shared<DeterministicWorker>());

    TensorTrainingJobSpec spec;
    spec.job_id = "job-dim-mismatch";
    spec.tenant_id = "tenant";
    spec.domain = "domain";
    spec.max_retries = 0;
    spec.max_iterations = 1;
    spec.shard_work = {
        {"a", {1.0f, 2.0f}},
        {"b", {3.0f}},
    };

    ASSERT_TRUE(coordinator.submitJob(spec));
    ASSERT_TRUE(coordinator.runNextJob());
    const auto result = coordinator.result(spec.job_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->state, TrainingJobState::FAILED);
    EXPECT_EQ(result->error_message, "shard output dimension mismatch");
}

TEST(TensorTrainingCoordinatorTest, ConcurrentSubmitRunAndCancelAreSerialized) {
    TensorTrainingCoordinator coordinator;
    auto gate = std::make_shared<WorkerCallbackGate>();
    coordinator.registerWorker("node-a", std::make_shared<GatedWorker>(gate));

    TensorTrainingJobSpec active_spec;
    active_spec.job_id = "job-active";
    active_spec.max_iterations = 1;
    active_spec.shard_work = {{"first", {1.0f}}, {"second", {2.0f}}};
    ASSERT_TRUE(coordinator.submitJob(active_spec));

    bool run_succeeded = false;
    std::thread runner([&] { run_succeeded = coordinator.runNextJob(); });
    if (!gate->waitUntilEntered()) {
        gate->release();
        runner.join();
        FAIL() << "worker callback did not start";
        return;
    }

    TensorTrainingJobSpec queued_spec;
    queued_spec.job_id = "job-queued";
    queued_spec.max_iterations = 1;
    queued_spec.shard_work = {{"queued", {3.0f}}};
    EXPECT_TRUE(coordinator.submitJob(queued_spec));
    EXPECT_FALSE(coordinator.runNextJob());
    EXPECT_TRUE(coordinator.cancelJob(active_spec.job_id));
    const auto cancelled_during_callback = coordinator.result(active_spec.job_id);
    EXPECT_TRUE(cancelled_during_callback.has_value());
    if (cancelled_during_callback.has_value()) {
        EXPECT_EQ(cancelled_during_callback->state, TrainingJobState::CANCELLED);
    }

    gate->release();
    runner.join();

    EXPECT_TRUE(run_succeeded);
    EXPECT_EQ(gate->calls.load(), 1u);
    EXPECT_FALSE(gate->timed_out.load());
    const auto active_result = coordinator.result(active_spec.job_id);
    ASSERT_TRUE(active_result.has_value());
    EXPECT_EQ(active_result->state, TrainingJobState::CANCELLED);

    EXPECT_TRUE(coordinator.runNextJob());
    const auto queued_result = coordinator.result(queued_spec.job_id);
    ASSERT_TRUE(queued_result.has_value());
    EXPECT_EQ(queued_result->state, TrainingJobState::SUCCESS);
    EXPECT_EQ(gate->calls.load(), 2u);
}

TEST(TensorTrainingCoordinatorTest, ReplacingWorkerKeepsInFlightWorkerAlive) {
    TensorTrainingCoordinator coordinator;
    auto gate = std::make_shared<WorkerCallbackGate>();
    auto original_worker = std::make_shared<GatedWorker>(gate);
    std::weak_ptr<ITensorTrainingWorker> original_weak = original_worker;
    coordinator.registerWorker("node-a", original_worker);
    original_worker.reset();

    TensorTrainingJobSpec spec;
    spec.job_id = "job-worker-snapshot";
    spec.max_iterations = 1;
    spec.shard_work = {{"shard", {4.0f}}};
    ASSERT_TRUE(coordinator.submitJob(spec));

    bool run_succeeded = false;
    std::thread runner([&] { run_succeeded = coordinator.runNextJob(); });
    if (!gate->waitUntilEntered()) {
        gate->release();
        runner.join();
        FAIL() << "worker callback did not start";
        return;
    }

    coordinator.registerWorker("node-a", std::make_shared<DeterministicWorker>());
    EXPECT_FALSE(original_weak.expired());
    gate->release();
    runner.join();
    EXPECT_TRUE(run_succeeded);
    EXPECT_FALSE(gate->timed_out.load());
    EXPECT_TRUE(original_weak.expired());
}

TEST(TensorTrainingCoordinatorTest, WorkerExceptionIsReportedAsFailedAttempt) {
    TensorTrainingCoordinator coordinator;
    coordinator.registerWorker("node-a", std::make_shared<ThrowingWorker>());

    TensorTrainingJobSpec spec;
    spec.job_id = "job-throwing-worker";
    spec.max_retries = 0;
    spec.max_iterations = 1;
    spec.shard_work = {{"shard", {1.0f}}};
    ASSERT_TRUE(coordinator.submitJob(spec));
    ASSERT_TRUE(coordinator.runNextJob());

    const auto result = coordinator.result(spec.job_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->state, TrainingJobState::FAILED);
    EXPECT_EQ(result->retries, 1u);
    EXPECT_EQ(result->error_message, "worker callback failed");
}
} } } // namespace themis::distributed_tensor::test
