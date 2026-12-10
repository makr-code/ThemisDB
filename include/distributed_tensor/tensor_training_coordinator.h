/**
 * @file tensor_training_coordinator.h
 * @brief Coordinator for distributed tensor training runs.
 *
 * Manages the lifecycle of a distributed training job: worker registration,
 * gradient aggregation, fault tolerance, and checkpoint synchronization.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace themis::distributed_tensor {

enum class TrainingJobState {
    QUEUED,
    RUNNING,
    SUCCESS,
    FAILED,
    RETRY,
    CANCELLED,
};

struct TensorShardWorkItem {
    std::string shard_id;
    std::vector<float> tensor_values;
};

struct TensorTrainingJobSpec {
    std::string job_id;
    std::string tenant_id;
    std::string domain;
    std::vector<TensorShardWorkItem> shard_work;
    std::size_t max_retries = 1;
    std::size_t max_iterations = 2;
    double convergence_epsilon = 1e-5;
};

struct TensorTrainingJobResult {
    std::string job_id;
    TrainingJobState state = TrainingJobState::QUEUED;
    std::size_t retries = 0;
    std::size_t iterations = 0;
    std::vector<float> aggregated_tensor;
    std::string error_message;
};

class ITensorTrainingWorker {
public:
    /// @brief Destroys the worker.
    virtual ~ITensorTrainingWorker() = default;

    /// @brief Processes one shard synchronously.
    /// @param job_id Stable identifier of the training job.
    /// @param node_id Identifier of the worker selected for this attempt.
    /// @param shard Shard input; the coordinator retains ownership.
    /// @param error_message Receives a diagnostic when the worker returns no output.
    /// @return Shard output, or `std::nullopt` when this attempt fails.
    /// @throws std::exception Standard exceptions are reported as failed attempts;
    ///         non-standard exceptions are also contained and reported generically.
    /// @note A callback already in progress is not preempted by job cancellation.
    ///       If one worker is shared across coordinator instances, it may receive
    ///       concurrent calls and must synchronize its own state.
    virtual std::optional<std::vector<float>> processShard(
        const std::string& job_id,
        const std::string& node_id,
        const TensorShardWorkItem& shard,
        std::string& error_message) = 0;
};

/**
 * @brief Coordinates synchronous tensor-training jobs over registered workers.
 *
 * Public methods are safe to call concurrently while the coordinator remains
 * alive. Only one `runNextJob()` call may execute callbacks at a time. Worker
 * callbacks run without the coordinator mutex; a job uses the worker
 * registrations captured when that run starts. Cancellation marks queued or
 * active jobs immediately, but cannot interrupt an in-flight callback; the
 * runner observes cancellation between callback attempts, shards, and
 * iterations. The caller must keep this object alive until all concurrent
 * method calls have returned. The coordinator is non-copyable and non-movable
 * because its synchronization state is instance-owned.
 */
class TensorTrainingCoordinator {
public:
    /// @brief Registers or replaces a worker for a node.
    /// @param node_id Non-empty worker identifier; empty identifiers are ignored.
    /// @param worker Non-null worker; null workers are ignored.
    /// @note Replacing a worker does not affect a job already using its captured
    ///       worker snapshot; the old worker remains alive until that job releases it.
    /// @throws std::bad_alloc if a new registration cannot be stored.
    void registerWorker(const std::string& node_id, std::shared_ptr<ITensorTrainingWorker> worker);

    /// @brief Queues a job for execution.
    /// @param spec Job specification with a unique non-empty ID and at least one shard.
    /// @return `true` when queued; `false` for an invalid or previously used job ID.
    /// @throws std::bad_alloc if the job cannot be stored.
    [[nodiscard]] bool submitJob(const TensorTrainingJobSpec& spec);

    /// @brief Requests cancellation of a queued or active job.
    /// @param job_id Job identifier.
    /// @return `true` if the job was queued or active and is now marked cancelled;
    ///         `false` if it is unknown or already terminal.
    /// @note Cancellation does not interrupt a worker callback already in progress.
    [[nodiscard]] bool cancelJob(const std::string& job_id);

    /// @brief Runs the next queued job synchronously.
    /// @return `false` if there is no runnable job, no worker, or another run is
    ///         active; otherwise `true` once a job has been consumed.
    /// @note Worker exceptions become failed attempts and follow the job retry limit.
    /// @throws std::bad_alloc if the queued job or worker snapshot cannot be copied
    ///         before execution starts. Execution-time exceptions become failed results.
    [[nodiscard]] bool runNextJob();

    /// @brief Returns a synchronized snapshot of a job result.
    /// @param job_id Job identifier.
    /// @return The latest result snapshot, or `std::nullopt` if the ID is unknown.
    /// @throws std::bad_alloc if the result snapshot cannot be copied.
    [[nodiscard]] std::optional<TensorTrainingJobResult> result(const std::string& job_id) const;

private:
    using WorkerSnapshot =
        std::vector<std::pair<std::string, std::shared_ptr<ITensorTrainingWorker>>>;

    std::optional<std::vector<float>> runShardWithRetry(const TensorTrainingJobSpec& spec,
                                                        const TensorShardWorkItem& shard,
                                                        const WorkerSnapshot& workers,
                                                        TensorTrainingJobResult& result);
    [[nodiscard]] bool isCancelled(const std::string& job_id) const;
    [[nodiscard]] bool publishProgress(const TensorTrainingJobResult& result);

    static std::vector<float> aggregateShardResults(const std::vector<std::vector<float>>& shard_results);
    static bool hasConverged(const std::vector<float>& prev,
                             const std::vector<float>& next,
                             double epsilon);

    mutable std::mutex mutex_;
    bool job_running_ = false;
    std::deque<std::string> job_queue_;
    std::unordered_map<std::string, std::shared_ptr<const TensorTrainingJobSpec>> jobs_;
    std::unordered_map<std::string, TensorTrainingJobResult> results_;
    std::unordered_map<std::string, std::shared_ptr<ITensorTrainingWorker>> workers_;
};

}  // namespace themis::distributed_tensor
