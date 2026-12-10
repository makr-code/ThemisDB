#include "distributed_tensor/tensor_training_coordinator.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <mutex>

namespace themis::distributed_tensor {

namespace {

/**
 * @brief Has Consistent Shard Dimensions.
 * @param[in] shard_outputs Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), front(), size().
 */
bool hasConsistentShardDimensions(const std::vector<std::vector<float>>& shard_outputs) {
    if (shard_outputs.empty()) {
        return true;
    }
    const std::size_t dim = shard_outputs.front().size();
    for (const auto& shard : shard_outputs) {
        if (shard.size() != dim) {
            return false;
        }
    }
    return true;
}

}  // namespace

void TensorTrainingCoordinator::registerWorker(const std::string& node_id,
                                               std::shared_ptr<ITensorTrainingWorker> worker) {
    if (node_id.empty() || !worker) {
        return;
    }

    std::shared_ptr<ITensorTrainingWorker> replaced_worker;
    {
        std::lock_guard lock(mutex_);
        const auto it = workers_.find(node_id);
        if (it == workers_.end()) {
            workers_.emplace(node_id, worker);
        } else {
            replaced_worker = std::move(it->second);
            it->second = std::move(worker);
        }
    }
    replaced_worker.reset();
}

bool TensorTrainingCoordinator::submitJob(const TensorTrainingJobSpec& spec) {
    if (spec.job_id.empty() || spec.shard_work.empty()) {
        return false;
    }

    {
        std::lock_guard lock(mutex_);
        if (jobs_.contains(spec.job_id)) {
            return false;
        }
    }

    auto job_spec = std::make_shared<const TensorTrainingJobSpec>(spec);
    TensorTrainingJobResult initial_result;
    initial_result.job_id = spec.job_id;

    std::lock_guard lock(mutex_);
    if (jobs_.contains(spec.job_id)) {
        return false;
    }

    const auto [job_it, job_inserted] = jobs_.emplace(spec.job_id, std::move(job_spec));
    if (!job_inserted) {
        return false;
    }

    decltype(results_)::iterator result_it;
    try {
        const auto inserted = results_.emplace(spec.job_id, std::move(initial_result));
        if (!inserted.second) {
            jobs_.erase(job_it);
            return false;
        }
        result_it = inserted.first;
    } catch (...) {
        jobs_.erase(job_it);
        throw;
    }

    try {
        job_queue_.push_back(spec.job_id);
    } catch (...) {
        results_.erase(result_it);
        jobs_.erase(job_it);
        throw;
    }

    return true;
}

bool TensorTrainingCoordinator::cancelJob(const std::string& job_id) {
    std::lock_guard lock(mutex_);
    auto it = results_.find(job_id);
    if (it == results_.end()) {
        return false;
    }

    switch (it->second.state) {
        case TrainingJobState::QUEUED:
        case TrainingJobState::RUNNING:
        case TrainingJobState::RETRY:
            it->second.state = TrainingJobState::CANCELLED;
            return true;
        case TrainingJobState::SUCCESS:
        case TrainingJobState::FAILED:
        case TrainingJobState::CANCELLED:
            return false;
    }

    return false;
}

bool TensorTrainingCoordinator::runNextJob() {
    std::string job_id;
    std::shared_ptr<const TensorTrainingJobSpec> job_spec;
    WorkerSnapshot workers;
    TensorTrainingJobResult execution_result;
    {
        std::lock_guard lock(mutex_);
        if (job_running_ || job_queue_.empty()) {
            return false;
        }

        job_id = job_queue_.front();
        const auto result_it = results_.find(job_id);
        const auto job_it = jobs_.find(job_id);
        if (result_it == results_.end() || job_it == jobs_.end()) {
            job_queue_.pop_front();
            return false;
        }
        if (result_it->second.state == TrainingJobState::CANCELLED) {
            job_queue_.pop_front();
            return true;
        }
        if (workers_.empty()) {
            return false;
        }

        job_spec = job_it->second;
        workers.reserve(workers_.size());
        for (const auto& [node_id, worker] : workers_) {
            workers.emplace_back(node_id, worker);
        }
        execution_result.job_id = job_id;
        execution_result.state = TrainingJobState::RUNNING;

        job_queue_.pop_front();
        result_it->second.state = TrainingJobState::RUNNING;
        job_running_ = true;
    }

    const TensorTrainingJobSpec& spec = *job_spec;
    auto execute = [&]() {
        std::vector<float> previous_aggregate;

        for (std::size_t iter = 0; iter < spec.max_iterations; ++iter) {
            if (isCancelled(job_id)) {
                return;
            }

            std::vector<std::vector<float>> shard_outputs;
            shard_outputs.reserve(spec.shard_work.size());

            for (const auto& shard : spec.shard_work) {
                if (isCancelled(job_id)) {
                    return;
                }

                auto shard_result = runShardWithRetry(spec, shard, workers, execution_result);
                if (!shard_result) {
                    if (isCancelled(job_id)) {
                        return;
                    }
                    execution_result.state = TrainingJobState::FAILED;
                    if (execution_result.error_message.empty()) {
                        execution_result.error_message = "worker execution failed";
                    }
                    return;
                }
                shard_outputs.push_back(std::move(*shard_result));
                execution_result.state = TrainingJobState::RUNNING;
                if (!publishProgress(execution_result)) {
                    return;
                }
            }

            if (!hasConsistentShardDimensions(shard_outputs)) {
                execution_result.state = TrainingJobState::FAILED;
                execution_result.error_message = "shard output dimension mismatch";
                return;
            }

            auto aggregated = aggregateShardResults(shard_outputs);
            execution_result.iterations = iter + 1;
            if (!previous_aggregate.empty() &&
                hasConverged(previous_aggregate, aggregated, spec.convergence_epsilon)) {
                execution_result.aggregated_tensor = std::move(aggregated);
                execution_result.state = TrainingJobState::SUCCESS;
                return;
            }

            previous_aggregate = std::move(aggregated);
            if (!publishProgress(execution_result)) {
                return;
            }
        }

        execution_result.aggregated_tensor = std::move(previous_aggregate);
        execution_result.state = TrainingJobState::SUCCESS;
    };

    try {
        execute();
    } catch (const std::exception& error) {
        execution_result.state = TrainingJobState::FAILED;
        execution_result.error_message = std::string("coordinator execution failed: ") + error.what();
    } catch (...) {
        execution_result.state = TrainingJobState::FAILED;
        execution_result.error_message = "coordinator execution failed with a non-standard exception";
    }

    {
        std::lock_guard lock(mutex_);
        const auto result_it = results_.find(job_id);
        if (result_it != results_.end() && result_it->second.state != TrainingJobState::CANCELLED) {
            result_it->second = std::move(execution_result);
        }
        job_running_ = false;
    }
    return true;
}

std::optional<TensorTrainingJobResult>
TensorTrainingCoordinator::result(const std::string& job_id) const {
    std::lock_guard lock(mutex_);
    auto it = results_.find(job_id);
    if (it == results_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::vector<float>>
TensorTrainingCoordinator::runShardWithRetry(const TensorTrainingJobSpec& spec,
                                             const TensorShardWorkItem& shard,
                                             const WorkerSnapshot& workers,
                                             TensorTrainingJobResult& result) {
    if (workers.empty()) {
        result.error_message = "no workers registered";
        return std::nullopt;
    }

    for (std::size_t attempt = 0;; ++attempt) {
        if (isCancelled(spec.job_id)) {
            return std::nullopt;
        }

        const auto& [node_id, worker] = workers[attempt % workers.size()];
        std::string err = {};
        std::optional<std::vector<float>> output;
        try {
            output = worker->processShard(spec.job_id, node_id, shard, err);
        } catch (const std::exception& error) {
            err = error.what();
        } catch (...) {
            err = "worker threw a non-standard exception";
        }

        if (isCancelled(spec.job_id)) {
            return std::nullopt;
        }
        if (output) {
            result.state = TrainingJobState::RUNNING;
            result.error_message.clear();
            if (!publishProgress(result)) {
                return std::nullopt;
            }
            return output;
        }

        result.state = TrainingJobState::RETRY;
        result.retries++;
        result.error_message = err.empty() ? "worker execution failed" : std::move(err);
        if (!publishProgress(result) || attempt == spec.max_retries) {
            break;
        }
    }

    return std::nullopt;
}

bool TensorTrainingCoordinator::isCancelled(const std::string& job_id) const {
    std::lock_guard lock(mutex_);
    const auto it = results_.find(job_id);
    return it == results_.end() || it->second.state == TrainingJobState::CANCELLED;
}

bool TensorTrainingCoordinator::publishProgress(const TensorTrainingJobResult& result) {
    std::lock_guard lock(mutex_);
    const auto it = results_.find(result.job_id);
    if (it == results_.end() || it->second.state == TrainingJobState::CANCELLED) {
        return false;
    }

    it->second.state = result.state;
    it->second.retries = result.retries;
    it->second.iterations = result.iterations;
    it->second.error_message = result.error_message;
    return true;
}

/**
 * @brief Aggregate Shard Results.
 * @param[in] shard_results Input parameter.
 * @return Return value.
 * @details Calls: empty(), front(), size(), aggregate().
 */
std::vector<float> TensorTrainingCoordinator::aggregateShardResults(
    const std::vector<std::vector<float>>& shard_results) {
    if (shard_results.empty()) {
        return {};
    }

    const std::size_t dim = shard_results.front().size();
    std::vector<float> aggregate(dim, 0.0f);

    for (const auto& shard : shard_results) {
        if (shard.size() != dim) {
            return {};
        }
        for (std::size_t i = 0; i < dim; ++i) {
            aggregate[i] += shard[i];
        }
    }

    for (float& v : aggregate) {
        v /= static_cast<float>(shard_results.size());
    }

    return aggregate;
}

/**
 * @brief Has Converged.
 * @param[in] prev Input parameter.
 * @param[in] next Input parameter.
 * @param[in] epsilon Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), std::max(), std::fabs().
 */
bool TensorTrainingCoordinator::hasConverged(const std::vector<float>& prev,
                                             const std::vector<float>& next,
                                             double epsilon) {
    if (prev.size() != next.size()) {
        return false;
    }

    double max_delta = 0.0;
    for (std::size_t i = 0; i < prev.size(); ++i) {
        max_delta = std::max(max_delta, std::fabs(static_cast<double>(prev[i]) - static_cast<double>(next[i])));
    }
    return max_delta <= epsilon;
}

}  // namespace themis::distributed_tensor
