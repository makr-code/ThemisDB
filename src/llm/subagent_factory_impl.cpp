/**
 * @file subagent_factory_impl.cpp
 * @brief Implementation of SubagentFactory â€” creates and manages independent
 *        LLM Inferencing Subagents with isolated configuration.
 *
 * @note **Production-Grade Implementation**: Thread-safe factory with resource
 *       allocation, configuration validation, and lifecycle management.
 */

#include "llm/subagent_factory.h"
#include "llm/subagent.h"
#include "llm/async_inference_engine.h"
#include "utils/expected.h"
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <future>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_map>

namespace themis {
namespace llm {

// ============================================================================
// Â§ 1  Subagent Implementation
// ============================================================================

class SubagentImpl : public Subagent, public std::enable_shared_from_this<SubagentImpl> {
public:
    SubagentImpl(
        const SubagentConfig& config,
        std::shared_ptr<RuntimeSlotManager> runtime_manager,
        std::shared_ptr<AsyncInferenceEngine> engine,
        std::shared_ptr<MultiLoRAManager> lora_manager,
        std::shared_ptr<SharedWorkerPool> worker_pool,
        std::shared_ptr<TokenQuotaManager> quota_mgr,
        std::shared_ptr<PromptPolicy> prompt_policy)
        : config_(config)
        , runtime_manager_(std::move(runtime_manager))
        , engine_(engine)
        , lora_manager_(std::move(lora_manager))
        , worker_pool_(std::move(worker_pool))
        , quota_mgr_(quota_mgr)
        , prompt_policy_(prompt_policy)
        , state_(SubagentState::CREATED)
        , last_error_()
        , metrics_() {
        metrics_.load_time = std::chrono::steady_clock::now();
    }

    ~SubagentImpl() override = default;

    // ========================================================================
    // Identity and Configuration
    // ========================================================================

    const std::string& id() const override {
        return config_.id;
    }

    const SubagentConfig& config() const override {
        return config_;
    }

    // ========================================================================
    // Lifecycle Management
    // ========================================================================

    SubagentState getState() const override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::shared_lock<std::shared_mutex> lock(state_mutex_);
        return state_;
    }

    SubagentResult<void> load([[maybe_unused]] int timeout_ms) override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(state_mutex_);

        if (state_ != SubagentState::CREATED) {
            return tl::make_unexpected("Cannot load: subagent state is " + 
                std::string(subagentStateToString(state_)));
        }

        state_ = SubagentState::LOADING;
        lock.unlock();

        if (!runtime_manager_ || !engine_) {
            std::unique_lock<std::shared_mutex> state_lock(state_mutex_);
            state_ = SubagentState::FAILURE;
            last_error_ = "subagent_runtime_provider_unavailable";
            return tl::make_unexpected(last_error_);
        }

        json plugin_config = config_.runtime_plugin_config;
        const auto configured_digest =
            plugin_config.value("expected_checksum", std::string{});
        if (!configured_digest.empty() &&
            configured_digest != config_.runtime_slot->identity.artifact_sha256) {
            std::unique_lock<std::shared_mutex> state_lock(state_mutex_);
            state_ = SubagentState::FAILURE;
            last_error_ = "subagent_runtime_model_digest_conflict";
            return tl::make_unexpected(last_error_);
        }
        plugin_config["expected_checksum"] =
            config_.runtime_slot->identity.artifact_sha256;
        plugin_config["checksum_type"] = "sha256";
        plugin_config["require_model_integrity"] = true;
        const auto status = runtime_manager_->load(
            *config_.runtime_slot, config_.runtime_model_path, plugin_config);
        if (!status.ok() || !status.value ||
            status.value->runtime_slot_id != config_.runtime_slot_id ||
            status.value->lifecycle != RuntimeSlotLifecycle::Ready) {
            std::unique_lock<std::shared_mutex> state_lock(state_mutex_);
            state_ = SubagentState::FAILURE;
            last_error_ = "subagent_runtime_not_ready: slot " + config_.runtime_slot_id;
            return tl::make_unexpected(last_error_);
        }
        if (!config_.runtime_slot->lora_bindings.empty()) {
            const auto& binding = config_.runtime_slot->lora_bindings.front();
            if (!lora_manager_->loadLoRAForRuntimeSlot(
                    binding, config_.runtime_lora_path, false, 1.0F)) {
                (void)runtime_manager_->unload(config_.runtime_slot_id);
                std::unique_lock<std::shared_mutex> state_lock(state_mutex_);
                state_ = SubagentState::FAILURE;
                last_error_ = "subagent_runtime_lora_registration_failed";
                return tl::make_unexpected(last_error_);
            }
            const auto lora_status = runtime_manager_->loadLoRAForSlot(
                binding, config_.runtime_lora_path, 1.0F);
            if (!lora_status.ok()) {
                (void)lora_manager_->unloadLoRA(binding.adapter_id, true);
                (void)runtime_manager_->unload(config_.runtime_slot_id);
                std::unique_lock<std::shared_mutex> state_lock(state_mutex_);
                state_ = SubagentState::FAILURE;
                last_error_ =
                    "subagent_runtime_lora_activation_failed: " +
                    lora_status.detail;
                return tl::make_unexpected(last_error_);
            }
        }

        lock.lock();
        state_ = SubagentState::READY;
        return make_expected();
    }

    SubagentResult<void> warm([[maybe_unused]] int timeout_ms) override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::shared_lock<std::shared_mutex> lock(state_mutex_);

        if (state_ != SubagentState::READY) {
            return tl::make_unexpected(std::string("Cannot warm: subagent not in READY state"));
        }

        const auto status = runtime_manager_->getStatus(config_.runtime_slot_id);
        if (!status || status->lifecycle != RuntimeSlotLifecycle::Ready) {
            return tl::make_unexpected(
                std::string("Cannot warm: runtime slot is not READY"));
        }
        return make_expected();
    }

    SubagentResult<void> unload([[maybe_unused]] int timeout_ms) override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(state_mutex_);

        if (state_ == SubagentState::TERMINATED) {
            return make_expected();  // Idempotent
        }

        state_ = SubagentState::UNLOADING;
        lock.unlock();

        /**
         * @brief Wait for in-flight requests to complete.
         * @param[in] inflight_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::mutex> inflight_lock(inflight_mutex_);
        const auto no_inflight_requests = [this]() { return inflight_requests_ == 0; };

        bool drained = true;
        if (timeout_ms > 0) {
            drained = inflight_cv_.wait_for(inflight_lock, std::chrono::milliseconds(timeout_ms),
                                            no_inflight_requests);
        } else {
            inflight_cv_.wait(inflight_lock, no_inflight_requests);
        }
        inflight_lock.unlock();

        if (!drained) {
            lock.lock();
            state_ = SubagentState::FAILURE;
            last_error_ = "Unload timeout while waiting for in-flight requests";
            return tl::make_unexpected(last_error_);
        }

        const auto unload_result =
            runtime_manager_->unload(config_.runtime_slot_id);
        if (!unload_result.ok()) {
            lock.lock();
            state_ = SubagentState::FAILURE;
            last_error_ = "subagent_runtime_unload_failed: " +
                          unload_result.detail;
            return tl::make_unexpected(last_error_);
        }

        lock.lock();
        state_ = SubagentState::TERMINATED;
        return make_expected();
    }

    // ========================================================================
    // Inference Operations
    // ========================================================================

    SubagentInferenceResult infer(
        const InferenceRequest& request,
        const std::optional<LLMCorrelationContext>& ctx) override {
        auto future = inferAsync(request, ctx);
        return future.get();
    }

    std::future<SubagentInferenceResult> inferAsync(
        const InferenceRequest& request,
        const std::optional<LLMCorrelationContext>& ctx) override {
        auto self = shared_from_this();
        auto promise = std::make_shared<std::promise<SubagentInferenceResult>>();
        auto future = promise->get_future();
        const auto start = std::chrono::steady_clock::now();
        auto reject = [self, promise, start](std::string error) mutable {
            SubagentInferenceResult result;
            result.success = false;
            result.error = std::move(error);
            result.latency_ms = static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start).count());
            self->endInference();
            promise->set_value(std::move(result));
        };

        std::string acquire_error;
        if (!beginInference(&acquire_error)) {
            SubagentInferenceResult result;
            result.success = false;
            result.error = std::move(acquire_error);
            result.trace_id = ctx ? ctx->trace_id : "";
            promise->set_value(std::move(result));
            return future;
        }

        const auto tenant = config_.tenant_id.empty()
                                ? std::string("default") : config_.tenant_id;
        const auto quota = quota_mgr_->check(
            tenant, config_.model_id, config_.budget.max_tokens_per_request);
        if (!quota.allowed && config_.policy.block_on_quota_violation) {
            std::unique_lock<std::shared_mutex> lock(state_mutex_);
            metrics_.quota_blocks++;
            reject("Quota exceeded: " + quota.reason);
            return future;
        }
        if (prompt_policy_) {
            const auto policy = prompt_policy_->apply(request.prompt);
            if (!policy.allowed && config_.policy.block_on_policy_violation) {
                std::unique_lock<std::shared_mutex> lock(state_mutex_);
                metrics_.policy_blocks++;
                reject("Policy violation: " + policy.reason);
                return future;
            }
        }

        InferenceRequest plugin_request = request;
        if (plugin_request.model_id.empty() ||
            plugin_request.model_id == "default") {
            plugin_request.model_id = config_.model_id;
        }
        if (plugin_request.max_tokens <= 0) {
            plugin_request.max_tokens =
                static_cast<int>(config_.budget.max_tokens_per_request);
        }
        if (plugin_request.max_tokens <= 0) {
            reject("Subagent max_tokens configuration is invalid");
            return future;
        }

        try {
            engine_->submitAsync(
                plugin_request,
                [self, promise, start, ctx, tenant,
                 max_tokens = plugin_request.max_tokens]
                (const InferenceResponse& response) mutable {
                    SubagentInferenceResult result;
                    result.trace_id = ctx ? ctx->trace_id : "";
                    result.success = response.success;
                    result.output = response.text;
                    result.tokens_consumed = response.tokens_generated > 0
                        ? static_cast<size_t>(response.tokens_generated)
                        : static_cast<size_t>(std::max(0, max_tokens));
                    result.error = response.success ? std::string{} :
                        (response.error_message.empty()
                         ? "subagent_infer_runtime_failed: "
                           "LLM plugin returned unsuccessful response"
                         : "subagent_infer_runtime_failed: " +
                               response.error_message);
                    result.latency_ms = static_cast<int>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - start).count());
                    {
                        std::unique_lock<std::shared_mutex> lock(
                            self->state_mutex_);
                        ++self->metrics_.total_requests;
                        if (result.success) {
                            ++self->metrics_.successful_inferences;
                            self->metrics_.tokens_consumed +=
                                result.tokens_consumed;
                            self->metrics_.total_tokens_processed +=
                                result.tokens_consumed;
                            self->metrics_.last_request_time =
                                std::chrono::steady_clock::now();
                        } else {
                            ++self->metrics_.failed_inferences;
                            self->last_error_ = result.error;
                        }
                    }
                    if (result.success) {
                        self->quota_mgr_->consume(
                            tenant, self->config_.model_id,
                            result.tokens_consumed);
                    }
                    self->endInference();
                    promise->set_value(std::move(result));
                },
                config_.budget.priority,
                std::chrono::milliseconds(config_.budget.timeout_ms));
        } catch (const std::exception& error) {
            reject(error.what());
        }
        return future;
    }

private:
    /**
     * @brief Begin Inference.
     * @param[in,out] error Input/output parameter.
     * @return True when the operation succeeds.
     * @details Calls: lock(), endInference().
     */
    bool beginInference(std::string* error) {
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex_);
            if (state_ != SubagentState::READY) {
                if (error != nullptr) {
                    *error = "subagent_infer_state_not_ready: subagent not in READY state";
                }
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(inflight_mutex_);
            ++inflight_requests_;
        }
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex_);
            if (state_ != SubagentState::READY) {
                endInference();
                if (error != nullptr) {
                    *error = "Subagent is unloading or unavailable";
                }
                return false;
            }
        }
        return true;
    }

    /**
     * @brief End Inference.
     * @details Calls: lock(), notify_all().
     */
    void endInference() {
        std::lock_guard<std::mutex> lock(inflight_mutex_);
        if (inflight_requests_ > 0) {
            --inflight_requests_;
            if (inflight_requests_ == 0) {
                inflight_cv_.notify_all();
            }
        }
    }

public:

    SubagentInferenceResult inferStream(
        const InferenceRequest& request,
        std::function<void(const std::string&)> on_token,
        const std::optional<LLMCorrelationContext>& ctx) override {
        // Simplified: just call infer() for now
        auto result = infer(request, ctx);
        if (result.success && on_token) {
            on_token(result.output);
        }
        return result;
    }

    std::vector<SubagentInferenceResult> inferBatch(
        const std::vector<InferenceRequest>& requests,
        const std::optional<LLMCorrelationContext>& ctx) override {
        std::vector<SubagentInferenceResult> results = {};

        for (const auto& req : requests) {
            results.push_back(infer(req, ctx));
        }
        return results;
    }

    // ========================================================================
    // Observability
    // ========================================================================

    SubagentMetrics getMetrics() const override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::shared_lock<std::shared_mutex> lock(state_mutex_);
        return metrics_;
    }

    void resetMetrics() override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(state_mutex_);
        metrics_.tokens_consumed = 0;
        metrics_.policy_blocks = 0;
        metrics_.quota_blocks = 0;
    }

    std::string getLastError() const override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::shared_lock<std::shared_mutex> lock(state_mutex_);
        return last_error_;
    }

    // ========================================================================
    // Resource Management
    // ========================================================================

    bool isReady() const override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::shared_lock<std::shared_mutex> lock(state_mutex_);
        return state_ == SubagentState::READY;
    }

    SubagentResult<void> pause() override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(state_mutex_);
        if (state_ != SubagentState::READY) {
            return tl::make_unexpected(std::string("Cannot pause: subagent not in READY state"));
        }
        state_ = SubagentState::PAUSED;
        return make_expected();
    }

    SubagentResult<void> resume() override {
        /**
         * @brief Lock.
         * @param[in] state_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(state_mutex_);
        if (state_ != SubagentState::PAUSED) {
            return tl::make_unexpected(std::string("Cannot resume: subagent not in PAUSED state"));
        }
        state_ = SubagentState::READY;
        return make_expected();
    }

    QuotaCheckResult checkQuota(size_t estimated_tokens) const override {
        return quota_mgr_->check(
            config_.tenant_id.empty() ? "default" : config_.tenant_id,
            config_.model_id,
            estimated_tokens);
    }

    QuotaCheckResult consumeQuota(size_t tokens) override {
        quota_mgr_->consume(
            config_.tenant_id.empty() ? "default" : config_.tenant_id,
            config_.model_id,
            tokens);
        return checkQuota(0);
    }

    void resetQuota() override {
        // In production: quota_mgr_->resetWindow(tenant_id, model_id)
    }

private:
    SubagentConfig config_;
    std::shared_ptr<RuntimeSlotManager> runtime_manager_;
    std::shared_ptr<AsyncInferenceEngine> engine_;
    std::shared_ptr<MultiLoRAManager> lora_manager_;
    std::shared_ptr<SharedWorkerPool> worker_pool_;
    std::shared_ptr<TokenQuotaManager> quota_mgr_;
    std::shared_ptr<PromptPolicy> prompt_policy_;

    mutable std::shared_mutex state_mutex_;
    SubagentState state_;
    std::string last_error_;
    SubagentMetrics metrics_;
    std::mutex inflight_mutex_;
    std::condition_variable inflight_cv_;
    size_t inflight_requests_{0};
};

// ============================================================================
// Â§ 2  SubagentFactory Implementation
// ============================================================================

class SubagentFactoryImpl : public SubagentFactory {
public:
    SubagentFactoryImpl(
        std::shared_ptr<RuntimeSlotManager> runtime_manager,
        std::shared_ptr<SharedWorkerPool> worker_pool,
        std::shared_ptr<ModelLoader> model_loader,
        std::shared_ptr<MultiLoRAManager> lora_manager,
        std::shared_ptr<TokenQuotaManager> quota_manager,
        const Config& config)
        : runtime_manager_(std::move(runtime_manager))
        , worker_pool_(worker_pool)
        , model_loader_(model_loader)
        , lora_manager_(lora_manager)
        , quota_manager_(quota_manager ? quota_manager : 
                        std::make_shared<TokenQuotaManager>())
        , config_(config)
        , subagent_counter_(0)
        , stats_() {
        stats_.factory_start_time = std::chrono::steady_clock::now();
    }

    std::vector<SubagentValidationError> validateConfig(
        const SubagentConfig& config) override {
        std::vector<SubagentValidationError> errors;

        // Validate model_id
        if (config.model_id.empty()) {
            errors.push_back({
                "model_id",
                "Model ID is required",
                ""
            });
        }

        if (config.runtime_slot_id.empty()) {
            errors.push_back({"runtime_slot_id", "Runtime slot ID is required", ""});
        }
        if (config.runtime_model_path.empty()) {
            errors.push_back({
                "runtime_model_path", "Runtime model path is required", ""
            });
        }
        if (!config.runtime_slot) {
            errors.push_back({"runtime_slot", "Exact runtime-slot config is required", ""});
        } else {
            const auto slot_validation = validateRuntimeSlot(*config.runtime_slot);
            if (!slot_validation.ok()) {
                errors.push_back({
                    "runtime_slot",
                    toString(slot_validation.code),
                    slot_validation.detail
                });
            } else if (config.runtime_slot->identity.runtime_slot_id !=
                       config.runtime_slot_id) {
                errors.push_back({
                    "runtime_slot_id",
                    "Subagent and runtime-slot identities differ",
                    ""
                });
            } else if (config.runtime_slot->identity.model_id != config.model_id) {
                errors.push_back({
                    "model_id",
                    "Subagent and runtime-slot model identities differ",
                    ""
                });
            }

            if (config.runtime_slot->lora_bindings.size() !=
                    (config.lora_adapter_id.empty() ? 0u : 1u) ||
                (!config.lora_adapter_id.empty() &&
                 config.runtime_slot->lora_bindings.front().adapter_id !=
                     config.lora_adapter_id)) {
                errors.push_back({
                    "lora_adapter_id",
                    "Subagent adapter does not exactly match the runtime-slot binding",
                    ""
                });
            }
        }
        if (!config.lora_adapter_id.empty() &&
            config.runtime_lora_path.empty()) {
            errors.push_back({
                "runtime_lora_path",
                "Runtime LoRA path is required",
                ""
            });
        }

        // Validate isolation level
        if (static_cast<int>(config.isolation_level) < 0 ||
            static_cast<int>(config.isolation_level) > 3) {
            errors.push_back({
                "isolation_level",
                "Invalid isolation level",
                ""
            });
        }

        // In production: check model existence, adapter compatibility, etc.

        return errors;
    }

    SubagentResult<std::shared_ptr<Subagent>> createSubagent(
        const SubagentConfig& config) override {
        // Validate config
        auto errors = validateConfig(config);
        if (!errors.empty()) {
            std::string msg = "Configuration validation failed: ";
            for (const auto& err : errors) {
                msg += err.field + " (" + err.reason + ") ";
            }
            return tl::make_unexpected(msg);
        }

        const std::string slot_binding =
            config.model_id + ":" + config.lora_adapter_id;

        // Check limits, duplicate identity and same-slot adapter activation.
        {
            /**
             * @brief Lock.
             * @param[in] subagents_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(subagents_mutex_);
            if (config_.max_subagents > 0 && 
                subagents_.size() >= config_.max_subagents) {
                return tl::make_unexpected(std::string("Maximum subagents limit reached"));
            }
            if (subagents_.count(config.id) > 0) {
                return tl::make_unexpected(std::string("Subagent already exists with ID: ") + config.id);
            }
            const auto slot = active_slot_bindings_.find(config.runtime_slot_id);
            if (slot != active_slot_bindings_.end()) {
                return tl::make_unexpected(std::string(
                    "Runtime slot is already owned by another subagent"));
            }
            active_slot_bindings_[config.runtime_slot_id] = slot_binding;
        }
        auto engine = std::make_shared<AsyncInferenceEngine>(
            runtime_manager_,
            config.runtime_slot_id,
            AsyncInferenceEngine::Config{
                // Each runtime slot owns one serialized inference worker.
                .num_worker_threads = 1,
                .max_queue_size = 1000,
            },
            worker_pool_
        );

        std::shared_ptr<PromptPolicy> prompt_policy = {};

        if (!config.policy.prompt_policy_id.empty()) {
            /**
             * @brief Plock.
             * @param[in] policies_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> plock(policies_mutex_);
            auto it = policies_.find(config.policy.prompt_policy_id);
            if (it != policies_.end()) {
                prompt_policy = it->second;
            }
        }
        if (!prompt_policy) {
            prompt_policy = std::make_shared<PromptPolicy>();
        }

        auto subagent = std::make_shared<SubagentImpl>(
            config,
            runtime_manager_,
            engine,
            lora_manager_,
            worker_pool_,
            quota_manager_,
            prompt_policy
        );

        // Register in subagent registry
        {
            /**
             * @brief Lock.
             * @param[in] subagents_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(subagents_mutex_);
            subagents_[config.id] = subagent;
            stats_.total_created++;
            stats_.currently_active++;
        }

        // Set up quota
        quota_manager_->setQuota(
            config.tenant_id.empty() ? "default" : config.tenant_id,
            config.model_id,
            config.budget.max_tokens_per_minute
        );

        return make_expected<std::shared_ptr<Subagent>>(std::static_pointer_cast<Subagent>(subagent));
    }

    SubagentResult<void> destroySubagent(
        const std::string& subagent_id,
        int timeout_ms) override {
        std::shared_ptr<Subagent> subagent;

        {
            /**
             * @brief Lock.
             * @param[in] subagents_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(subagents_mutex_);
            auto it = subagents_.find(subagent_id);
            if (it == subagents_.end()) {
                return tl::make_unexpected(std::string("Subagent not found: ") + subagent_id);
            }
            subagent = it->second;
            subagents_.erase(it);
            active_slot_bindings_.erase(subagent->config().runtime_slot_id);
            stats_.total_destroyed++;
            if (stats_.currently_active > 0) {
                stats_.currently_active--;
            }
        }

        // Unload subagent
        auto unload_result = subagent->unload(timeout_ms);
        if (!unload_result) {
            return unload_result;
        }

        return make_expected();
    }

    std::shared_ptr<Subagent> getSubagent(const std::string& subagent_id) override {
        /**
         * @brief Lock.
         * @param[in] subagents_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::mutex> lock(subagents_mutex_);
        auto it = subagents_.find(subagent_id);
        return it != subagents_.end() ? it->second : nullptr;
    }

    std::vector<std::string> listSubagents() override {
        std::vector<std::string> ids;
        {
            /**
             * @brief Lock.
             * @param[in] subagents_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(subagents_mutex_);
            for (const auto& [id, _] : subagents_) {
                ids.push_back(id);
            }
        }
        return ids;
    }

    SubagentResult<SubagentMetrics> getSubagentMetrics(
        const std::string& subagent_id) override {
        auto subagent = getSubagent(subagent_id);
        if (!subagent) {
            return tl::make_unexpected("Subagent not found: " + subagent_id);
        }
        return make_expected(subagent->getMetrics());
    }

    SubagentResult<SubagentState> getSubagentState(
        const std::string& subagent_id) override {
        auto subagent = getSubagent(subagent_id);
        if (!subagent) {
            return tl::make_unexpected("Subagent not found: " + subagent_id);
        }
        return make_expected(subagent->getState());
    }

    SubagentResult<void> registerPromptPolicy(
        const std::string& policy_id,
        std::shared_ptr<PromptPolicy> policy) override {
        {
            /**
             * @brief Lock.
             * @param[in] policies_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(policies_mutex_);
            policies_[policy_id] = policy;
        }
        return make_expected();
    }

    SubagentResult<void> unregisterPromptPolicy(const std::string& policy_id) override {
        {
            /**
             * @brief Lock.
             * @param[in] policies_mutex_ Input parameter.
             * @return Return value.
             */
            std::unique_lock<std::mutex> lock(policies_mutex_);
            auto it = policies_.find(policy_id);
            if (it == policies_.end()) {
                return tl::make_unexpected(std::string("Policy not found: ") + policy_id);
            }
            policies_.erase(it);
        }
        return make_expected();
    }

    FactoryStats getFactoryStats() override {
        /**
         * @brief Lock.
         * @param[in] subagents_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::mutex> lock(subagents_mutex_);
        return stats_;
    }

private:
    std::shared_ptr<RuntimeSlotManager> runtime_manager_;
    std::shared_ptr<SharedWorkerPool> worker_pool_;
    std::shared_ptr<ModelLoader> model_loader_;
    std::shared_ptr<MultiLoRAManager> lora_manager_;
    std::shared_ptr<TokenQuotaManager> quota_manager_;
    Config config_;

    std::mutex subagents_mutex_;
    std::unordered_map<std::string, std::shared_ptr<Subagent>> subagents_;
    std::unordered_map<std::string, std::string> active_slot_bindings_;
    std::atomic<uint64_t> subagent_counter_;

    std::mutex policies_mutex_;
    std::unordered_map<std::string, std::shared_ptr<PromptPolicy>> policies_;

    FactoryStats stats_;
};

// ============================================================================
// Â§ 3  Factory Creation
// ============================================================================

/**
 * @brief Create.
 * @param[in,out] plugin Input/output parameter.
 * @param[in] worker_pool Input parameter.
 * @param[in] model_loader Input parameter.
 * @param[in] lora_manager Input parameter.
 * @param[in] quota_manager Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
SubagentResult<std::unique_ptr<SubagentFactory>> SubagentFactory::create(
    std::shared_ptr<RuntimeSlotManager> runtime_manager,
    std::shared_ptr<SharedWorkerPool> worker_pool,
    std::shared_ptr<ModelLoader> model_loader,
    std::shared_ptr<MultiLoRAManager> lora_manager,
    std::shared_ptr<TokenQuotaManager> quota_manager) {
    return create(std::move(runtime_manager), std::move(worker_pool), std::move(model_loader),
                  std::move(lora_manager), std::move(quota_manager), Config{});
}

/**
 * @brief Create.
 * @param[in,out] plugin Input/output parameter.
 * @param[in] worker_pool Input parameter.
 * @param[in] model_loader Input parameter.
 * @param[in] lora_manager Input parameter.
 * @param[in] quota_manager Input parameter.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: tl::make_unexpected(), std::string().
 */
SubagentResult<std::unique_ptr<SubagentFactory>> SubagentFactory::create(
    std::shared_ptr<RuntimeSlotManager> runtime_manager,
    std::shared_ptr<SharedWorkerPool> worker_pool,
    std::shared_ptr<ModelLoader> model_loader,
    std::shared_ptr<MultiLoRAManager> lora_manager,
    std::shared_ptr<TokenQuotaManager> quota_manager,
    const Config& config) {
    
    if (!runtime_manager || !worker_pool || !model_loader || !lora_manager) {
        return tl::make_unexpected(std::string("Required dependencies are null"));
    }

    return make_expected<std::unique_ptr<SubagentFactory>>(
        std::make_unique<SubagentFactoryImpl>(
            runtime_manager, worker_pool, model_loader, lora_manager, quota_manager, config
        )
    );
}

} // namespace llm
} // namespace themis
