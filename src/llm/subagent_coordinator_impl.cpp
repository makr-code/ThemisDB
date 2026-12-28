/**
 * @file subagent_coordinator_impl.cpp
 * @brief Implementation of SubagentCoordinator â€” orchestrates parallel inference
 *        across multiple subagents with merge strategies and failure handling.
 */

#include "llm/subagent_coordinator.h"
#include "llm/subagent_factory.h"
#include "llm/subagent.h"
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <mutex>
#include <numeric>
#include <thread>
#include <unordered_map>
#include <tbb/task_arena.h>
#include <tbb/task_group.h>

namespace themis {
namespace llm {

namespace {

std::string normalizeMergeToken(const std::string& raw) {
    if (raw.empty()) {
        return raw;
    }

    try {
        const auto parsed = json::parse(raw);
        if (parsed.is_string()) {
            return parsed.get<std::string>();
        }
        if (parsed.is_object()) {
            for (const auto& key : {"answer", "result", "output", "text", "value"}) {
                if (parsed.contains(key) && parsed[key].is_string()) {
                    return parsed[key].get<std::string>();
                }
            }
        }
    } catch (const std::exception&) {
        // Fall back to the raw string when the output is not valid JSON.
    }

    return raw;
}

std::string serializeAnswer(const std::string& answer) {
    return json{{"answer", answer}}.dump();
}

float scoreMergeCandidate(const std::string& output) {
    const auto normalized = normalizeMergeToken(output);
    return static_cast<float>(normalized.size());
}

} // namespace

class SubagentCoordinatorImpl : public SubagentCoordinator {
public:
    /**
     * @brief Subagent Coordinator Impl.
     * @param[in] factory Input parameter.
     * @return Return value.
     */
    explicit SubagentCoordinatorImpl(std::shared_ptr<SubagentFactory> factory)
        : factory_(factory)
        , stats_()
        , diagnostics_() {}

    SubagentCoordinatorAggregateResult inferMultiple(
        const std::vector<std::string>& subagent_ids,
        const InferenceRequest& request,
        const SubagentCoordinatorConfig& config) override {
        
        auto start_time = std::chrono::steady_clock::now();
        SubagentCoordinatorAggregateResult result;
        result.strategy = config.strategy;
        CoordinationDiagnostics local_diagnostics;
        uint64_t local_subagent_requests = 0;
        uint64_t local_subagent_successes = 0;
        uint64_t local_subagent_failures = 0;
        bool coordination_success = false;

        // Validate subagent IDs
        std::vector<std::shared_ptr<Subagent>> subagents;
        for (const auto& id : subagent_ids) {
            auto subagent = factory_->getSubagent(id);
            if (!subagent) {
                result.success = false;
                result.summary = "Subagent not found: " + id;
                local_diagnostics.summary = result.summary;
                {
                    /**
                     * @brief Lock.
                     * @param[in] stats_mutex_ Input parameter.
                     * @return Return value.
                     */
                    std::lock_guard<std::mutex> lock(stats_mutex_);
                    stats_.failed_coordinations++;
                    stats_.total_coordinations++;
                    diagnostics_ = local_diagnostics;
                }
                return result;
            }
            subagents.push_back(subagent);
        }

        // Fan-out: Submit requests to all subagents asynchronously
        auto fanout_start = std::chrono::steady_clock::now();
        std::vector<std::future<SubagentInferenceResult>> futures;
        std::vector<std::string> submitted_ids;

        for (size_t i = 0; i < subagents.size(); ++i) {
            futures.push_back(subagents[i]->inferAsync(request, config.correlation_context));
            submitted_ids.push_back(subagent_ids[i]);
            local_subagent_requests++;
        }

        auto fanout_end = std::chrono::steady_clock::now();
        local_diagnostics.fan_out_latency = 
            std::chrono::duration_cast<std::chrono::milliseconds>(fanout_end - fanout_start);

        // Fan-in: Collect results from all subagents
        auto fanin_start = std::chrono::steady_clock::now();
        
        // Determine timeout
        int actual_timeout_ms = config.timeout_ms > 0 ? config.timeout_ms : 30000;
        if (config.max_total_latency_ms > 0) {
            actual_timeout_ms = config.max_total_latency_ms;
        }

        auto deadline = std::chrono::steady_clock::now() +
                       std::chrono::milliseconds(actual_timeout_ms);

        for (size_t i = 0; i < futures.size(); ++i) {
            auto remaining = deadline - std::chrono::steady_clock::now();
            if (remaining.count() <= 0) {
                SubagentCoordinatorResult coord_result;
                coord_result.subagent_id = submitted_ids[i];
                coord_result.success = false;
                coord_result.error = "Timeout waiting for result";
                result.per_subagent_results.push_back(coord_result);
                result.num_failed++;
                local_subagent_failures++;
                continue;
            }

            try {
                auto status = futures[i].wait_for(
                    std::chrono::duration_cast<std::chrono::milliseconds>(remaining));
                
                SubagentInferenceResult inference_result = {};
                if (status == std::future_status::ready) {
                    inference_result = futures[i].get();
                } else {
                    inference_result.success = false;
                    inference_result.error = "Timeout waiting for result";
                }

                SubagentCoordinatorResult coord_result;
                coord_result.subagent_id = submitted_ids[i];
                coord_result.success = inference_result.success;
                coord_result.output = inference_result.output;
                coord_result.error = inference_result.error;
                coord_result.tokens_consumed = inference_result.tokens_consumed;
                coord_result.latency_ms = inference_result.latency_ms;
                coord_result.trace_id = inference_result.trace_id;
                coord_result.quality_score = scoreMergeCandidate(inference_result.output);

                result.per_subagent_results.push_back(coord_result);

                if (inference_result.success) {
                    result.num_successful++;
                    local_subagent_successes++;
                } else {
                    result.num_failed++;
                    local_subagent_failures++;
                }
                result.total_tokens_consumed += inference_result.tokens_consumed;

            } catch (const std::exception& ex) {
                SubagentCoordinatorResult coord_result;
                coord_result.subagent_id = submitted_ids[i];
                coord_result.success = false;
                coord_result.error = ex.what();
                result.per_subagent_results.push_back(coord_result);
                result.num_failed++;
                local_subagent_failures++;
            }
        }

        auto fanin_end = std::chrono::steady_clock::now();
        local_diagnostics.fan_in_latency = 
            std::chrono::duration_cast<std::chrono::milliseconds>(fanin_end - fanin_start);

        // Merge results
        auto merge_start = std::chrono::steady_clock::now();
        
        // Check if coordination succeeded based on merge strategy
        bool merge_success = false;
        std::string merge_name = "unknown";
        switch (config.strategy) {
            case SubagentMergeStrategy::FIRST_WIN:
                merge_name = "first_win";
                for (const auto& coord_result : result.per_subagent_results) {
                    if (coord_result.success) {
                        result.merged_output = coord_result.output;
                        merge_success = true;
                        break;
                    }
                }
                break;

            case SubagentMergeStrategy::ALL_SUCCEED:
                merge_name = "all_succeed";
                merge_success = (result.num_failed == 0 && result.num_successful > 0);
                if (merge_success) {
                    for (const auto& coord_result : result.per_subagent_results) {
                        if (!result.merged_output.empty()) {
                            result.merged_output += "\n---\n";
                        }
                        result.merged_output += coord_result.output;
                    }
                }
                break;

            case SubagentMergeStrategy::BEST_SCORE:
                merge_name = "best_score";
                {
                    float best_score = -1.0f;
                    for (const auto& coord_result : result.per_subagent_results) {
                        if (coord_result.success && coord_result.quality_score > best_score) {
                            best_score = coord_result.quality_score;
                            result.merged_output = coord_result.output;
                            merge_success = true;
                        }
                    }
                }
                break;

            case SubagentMergeStrategy::ENSEMBLE:
                merge_name = "ensemble";
                for (const auto& coord_result : result.per_subagent_results) {
                    if (coord_result.success) {
                        if (!result.merged_output.empty()) {
                            result.merged_output += " ";
                        }
                        result.merged_output += coord_result.output;
                        merge_success = true;
                    }
                }
                break;

            case SubagentMergeStrategy::MAJORITY_VOTE:
                merge_name = "majority_vote";
                {
                    std::unordered_map<std::string, size_t> tally = {};
                    std::string best_output;
                    size_t best_count = 0;

                    for (const auto& coord_result : result.per_subagent_results) {
                        if (coord_result.success) {
                            const std::string normalized = normalizeMergeToken(coord_result.output);
                            tally[normalized]++;
                            if (tally[normalized] > best_count) {
                                best_count = tally[normalized];
                                best_output = normalized;
                                merge_success = true;
                            }
                        }
                    }

                    if (!best_output.empty()) {
                        result.merged_output = serializeAnswer(best_output);
                    }
                }
                break;

            case SubagentMergeStrategy::CUSTOM:
                merge_name = "custom";
                if (config.custom_merge_fn) {
                    auto merge_result = config.custom_merge_fn(result.per_subagent_results);
                    if (merge_result) {
                        result.merged_output = merge_result.value();
                        merge_success = true;
                    } else {
                        local_diagnostics.merge_failed = true;
                        local_diagnostics.merge_error = "Custom merge function failed";
                    }
                }
                break;
        }

        auto merge_end = std::chrono::steady_clock::now();
        local_diagnostics.merge_latency = 
            std::chrono::duration_cast<std::chrono::milliseconds>(merge_end - merge_start);

        // Determine overall success
        if (config.fail_on_any_error) {
            result.success = merge_success && result.num_failed == 0;
        } else {
            result.success = merge_success;
        }

        auto end_time = std::chrono::steady_clock::now();
        result.total_latency_ms = 
            std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();

        // Build summary (also stored in diagnostics for getLastDiagnostics())
        result.summary = "Coordination completed: " +
                        std::to_string(result.num_successful) + " successes, " +
                        std::to_string(result.num_failed) + " failures, " +
                        std::to_string(result.total_latency_ms) + "ms, merge=" + merge_name;
        local_diagnostics.summary = result.summary;

        coordination_success = result.success;

        {
            /**
             * @brief Lock.
             * @param[in] stats_mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.total_subagent_requests += local_subagent_requests;
            stats_.total_subagent_successes += local_subagent_successes;
            stats_.total_subagent_failures += local_subagent_failures;
            if (coordination_success) {
                stats_.successful_coordinations++;
            } else {
                stats_.failed_coordinations++;
            }
            stats_.total_coordinations++;
            diagnostics_ = local_diagnostics;
        }

        return result;
    }

    std::vector<SubagentCoordinatorAggregateResult> inferMultipleBatch(
        const std::vector<std::string>& subagent_ids,
        const std::vector<InferenceRequest>& requests,
        const SubagentCoordinatorConfig& config) override {
        
        std::vector<SubagentCoordinatorAggregateResult> results(requests.size());
        const int concurrency = static_cast<int>(
            std::max<size_t>(1, std::min<size_t>(
                requests.size(), std::thread::hardware_concurrency())));
        oneapi::tbb::task_arena arena(concurrency);
        arena.execute([&] {
            oneapi::tbb::task_group tasks;
            for (size_t index = 0; index < requests.size(); ++index) {
                tasks.run([&, index] {
                    results[index] =
                        inferMultiple(subagent_ids, requests[index], config);
                });
            }
            tasks.wait();
        });
        return results;
    }

    CoordinationDiagnostics getLastDiagnostics() override {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(stats_mutex_);
        return diagnostics_;
    }

    CoordinatorStats getStats() override {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(stats_mutex_);
        return stats_;
    }

    void resetStats() override {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_ = CoordinatorStats{};
    }

private:
    std::shared_ptr<SubagentFactory> factory_;
    mutable std::mutex stats_mutex_;
    CoordinatorStats stats_;
    CoordinationDiagnostics diagnostics_;
};

/**
 * @brief Create.
 * @param[in] factory Input parameter.
 * @return Return value.
 * @details Calls: tl::make_unexpected(), std::string().
 */
SubagentResult<std::unique_ptr<SubagentCoordinator>> SubagentCoordinator::create(
    std::shared_ptr<SubagentFactory> factory) {
    if (!factory) {
        return tl::make_unexpected(std::string("Factory is null"));
    }
    return make_expected<std::unique_ptr<SubagentCoordinator>>(
        std::make_unique<SubagentCoordinatorImpl>(factory)
    );
}

} // namespace llm
} // namespace themis
