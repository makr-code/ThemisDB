/**
 * @file continuous_batch_scheduler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/continuous_batch_scheduler.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <shared_mutex>
#include <chrono>
#include <limits>

namespace themis {
namespace llm {

/**
 * @brief Ensure Minimum Prefill Chunk Size.
 * @param[in] configured_size Input parameter.
 * @return Return value.
 * @details Implements ensureMinimumPrefillChunkSize without additional internal calls.
 */
static size_t ensureMinimumPrefillChunkSize(size_t configured_size) {
    // Enforce a lower bound of 1 so that chunked prefill never stalls completely.
    return std::max<size_t>(1, configured_size);
}

static bool plansBatchCompatible(
    const std::optional<InferencePlacementPlan>& left,
    const std::optional<InferencePlacementPlan>& right) {
    if (!left || !right) return false;
    return left->schema_version == right->schema_version &&
           left->model_id == right->model_id &&
           left->artifact_sha256 == right->artifact_sha256 &&
           left->quantization == right->quantization &&
           left->quantization_digest == right->quantization_digest &&
           left->attention == right->attention &&
           left->placement_profile == right->placement_profile &&
           left->draft_strategy == right->draft_strategy &&
           left->host_inventory_generation == right->host_inventory_generation &&
           left->request_fingerprint == right->request_fingerprint &&
           left->effective_backend == right->effective_backend &&
           left->effective_devices == right->effective_devices &&
           left->gpu_layers_per_device == right->gpu_layers_per_device &&
           left->cpu_resident_bytes == right->cpu_resident_bytes &&
           left->mmap_resident_bytes == right->mmap_resident_bytes &&
           left->mlock_resident_bytes == right->mlock_resident_bytes &&
           left->kv_cache_precision == right->kv_cache_precision &&
           left->maximum_kv_tokens == right->maximum_kv_tokens &&
           left->maximum_kv_bytes == right->maximum_kv_bytes &&
           left->runtime_compute_buffer_bytes ==
               right->runtime_compute_buffer_bytes &&
           left->compute_bytes_host == right->compute_bytes_host &&
           left->safety_reserve_bytes == right->safety_reserve_bytes &&
           left->artifact_file_bytes == right->artifact_file_bytes &&
           left->gguf_tensor_bytes == right->gguf_tensor_bytes &&
           left->model_resident_ram_bytes == right->model_resident_ram_bytes &&
           left->model_bytes_per_device == right->model_bytes_per_device &&
           left->kv_residency == right->kv_residency &&
           left->offload_kqv == right->offload_kqv &&
           left->kv_placement_reason == right->kv_placement_reason &&
           left->kv_host_fallback_used == right->kv_host_fallback_used &&
           left->kv_bytes_host == right->kv_bytes_host &&
           left->kv_bytes_per_device == right->kv_bytes_per_device &&
           left->compute_bytes_per_device == right->compute_bytes_per_device &&
           left->draft_resident_bytes == right->draft_resident_bytes &&
           left->lookup_table_bytes == right->lookup_table_bytes &&
           left->moe_resident_bytes == right->moe_resident_bytes &&
           left->resident_moe_experts == right->resident_moe_experts &&
           left->moe_offload_tier == right->moe_offload_tier &&
           left->moe_cache_size_bytes == right->moe_cache_size_bytes &&
           left->moe_cache_cpu_share == right->moe_cache_cpu_share &&
           left->expected_model_file_io_bytes ==
               right->expected_model_file_io_bytes &&
           left->expected_page_io_bytes == right->expected_page_io_bytes;
}

ContinuousBatchScheduler::ContinuousBatchScheduler(
    const SchedulerConfig& config,
    PagedKVCache* kv_cache
) : config_(config),
    kv_cache_(kv_cache),
    metrics_collector_(nullptr),
    quota_manager_(nullptr),
    shard_load_cb_(),
    waiting_queue_(
        [](const std::shared_ptr<ScheduledRequest>& a,
           const std::shared_ptr<ScheduledRequest>& b) {
            // Higher priority first, then FIFO
            if (a->priority != b->priority) {
                return a->priority < b->priority;  // Max heap
            }
            return a->submitted_at > b->submitted_at;  // Earlier first
        }
    ),
    active_requests_(),
    preempted_requests_(),
    completed_requests_(),
    all_requests_(),
    mutex_(),
    cv_(),
    running_(false),
    stats_(),
    last_schedule_time_(),
    effective_prefill_chunk_size_(ensureMinimumPrefillChunkSize(config.prefill_chunk_size)) {
    
    spdlog::info("Continuous Batch Scheduler initialized (vLLM-style):");
    spdlog::info("  Max batch size: {}", config_.max_batch_size);
    spdlog::info("  Max concurrent: {}", config_.max_concurrent_requests);
    spdlog::info("  Preemption: {}", config_.enable_preemption ? "enabled" : "disabled");
    spdlog::info("  Priority scheduling: {}", config_.enable_priority_scheduling ? "enabled" : "disabled");
    stats_.adaptive_prefill_chunk_size_tokens = effective_prefill_chunk_size_;
}

ContinuousBatchScheduler::~ContinuousBatchScheduler() {
    stop();
}

std::string ContinuousBatchScheduler::submitRequest(
    const InferenceRequest& request,
    RequestPriority priority,
    std::function<void(const InferenceResponse&)> callback
) {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Enforce maximum queue depth (backpressure).  Measure combined depth of
    // waiting queue + active requests so that the limit covers all in-flight
    // work, not just the waiting queue alone.
    if (config_.max_queue_depth > 0) {
        size_t current_depth = waiting_queue_.size() + active_requests_.size() ;
        if (current_depth >= config_.max_queue_depth) {
            stats_.rejected_requests++;
            if (metrics_collector_) {
                metrics_collector_->recordBackpressureDrop();
            }
            spdlog::warn("ContinuousBatchScheduler: queue full ({}/{}) — request rejected (backpressure)",
                         current_depth, config_.max_queue_depth);
            return {};  // Empty string signals rejection to caller
        }
    }

    if (!config_.exact_tokenizer || !config_.lease_registry ||
        config_.host_inventory_generation == 0 ||
        config_.kv_bytes_per_token == 0) {
        stats_.rejected_requests++;
        return {};
    }
    auto admitted_request = request;
    if (!admitted_request.placement_plan ||
        admitted_request.model_id != admitted_request.placement_plan->model_id ||
        (config_.placement_plan &&
         !plansBatchCompatible(
             config_.placement_plan, admitted_request.placement_plan))) {
        stats_.rejected_requests++;
        return {};
    }

    size_t exact_prompt_tokens = 0;
    try {
        exact_prompt_tokens = config_.exact_tokenizer(admitted_request.prompt);
        if (admitted_request.system_prompt) {
            const auto system_tokens =
                config_.exact_tokenizer(*admitted_request.system_prompt);
            if (system_tokens > std::numeric_limits<std::size_t>::max() -
                                    exact_prompt_tokens) {
                stats_.rejected_requests++;
                return {};
            }
            exact_prompt_tokens += system_tokens;
        }
    } catch (...) {
        stats_.rejected_requests++;
        return {};
    }
    std::optional<ModelLease> admission_lease;
    try {
        if (request.max_tokens <= 0) {
            stats_.rejected_requests++;
            return {};
        }
        const auto total_tokens = exact_prompt_tokens +
            static_cast<std::uint64_t>(request.max_tokens);
        if (total_tokens == 0 || total_tokens < exact_prompt_tokens ||
            config_.kv_bytes_per_token > std::numeric_limits<std::uint64_t>::max() / total_tokens) {
            stats_.rejected_requests++;
            return {};
        }
        std::uint64_t kv_bytes_per_token = config_.kv_bytes_per_token;
        const auto& plan = *admitted_request.placement_plan;
        if (plan.maximum_kv_tokens == 0 || plan.maximum_kv_bytes == 0 ||
            plan.host_inventory_generation != config_.host_inventory_generation ||
            total_tokens > plan.maximum_kv_tokens) {
            stats_.rejected_requests++;
            return {};
        }
        const auto quotient =
            plan.maximum_kv_bytes / plan.maximum_kv_tokens;
        if (quotient == 0 ||
            quotient * plan.maximum_kv_tokens != plan.maximum_kv_bytes ||
            quotient != config_.kv_bytes_per_token ||
            plan.lookup_table_bytes !=
                config_.lookup_table_bytes_per_request) {
            stats_.rejected_requests++;
            return {};
        }
        kv_bytes_per_token = quotient;
        if (kv_bytes_per_token > std::numeric_limits<std::uint64_t>::max() / total_tokens) {
            stats_.rejected_requests++;
            return {};
        }
        admission_lease.emplace(config_.lease_registry->acquire(
            ModelLeaseRegistry::forAdmission(
                config_.host_inventory_generation,
                "admission:" + generateRequestId(),
                total_tokens * kv_bytes_per_token,
                config_.lookup_table_bytes_per_request)));
    } catch (const ModelLeaseError&) {
        stats_.rejected_requests++;
        return {};
    }

    // Per-user / per-model token quota check. Exact prompt tokens are
    // charged here (conservative pre-charge); actual tokens should also be
    // consumed via quota_manager_->consume() after the response is ready.
    if (quota_manager_) {
        const std::string& user_id  = request.request_id;  // best available key at ingestion
        const std::string& model_id = request.model_id;
        const size_t estimated = exact_prompt_tokens +
            static_cast<size_t>(std::max(0, request.max_tokens));
        auto qr = quota_manager_->check(user_id, model_id, estimated);
        if (!qr.allowed) {
            stats_.rejected_requests++;
            spdlog::warn("ContinuousBatchScheduler: quota exceeded — {}",
                         qr.reason);
            return {};
        }
        // Pre-charge the estimated tokens; callers should adjust via consume()
        quota_manager_->consume(user_id, model_id, estimated);
    }
    
    auto scheduled = std::make_shared<ScheduledRequest>();
    scheduled->request_id = generateRequestId();
    scheduled->inference_request = std::move(admitted_request);
    scheduled->placement_plan = scheduled->inference_request.placement_plan;
    scheduled->priority = priority;
    scheduled->state = RequestState::WAITING;
    scheduled->submitted_at = std::chrono::system_clock::now();
    scheduled->callback = callback;
    scheduled->sequence_id = next_sequence_id_.fetch_add(1, std::memory_order_relaxed);
    scheduled->total_prompt_tokens = exact_prompt_tokens;
    scheduled->admission_lease = std::move(admission_lease);
    
    // Add to queue and lookup
    waiting_queue_.push(scheduled);
    all_requests_[scheduled->request_id] = scheduled;
    
    stats_.total_requests++;
    
    spdlog::debug("Request submitted: {} (priority: {}, tokens: ~{})",
                  scheduled->request_id,
                  static_cast<int>(priority),
                  scheduled->total_prompt_tokens);
    
    // Wake up scheduler
    cv_.notify_one();

    // Notify shard router about updated queue depth.
    // Called inside the mutex — AdaptiveShardRouter's own lock is independent
    // so there is no circular lock ordering.
    if (shard_load_cb_) {
        shard_load_cb_(waiting_queue_.size(), stats_.avg_time_to_first_token_ms);
    }

    return scheduled->request_id;
}

/**
 * @brief Cancel Request.
 * @param[in] request_id Identifier of the request.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), empty(), freeKVCacheBlocks(), get(), erase(), std::remove_if().
 */
bool ContinuousBatchScheduler::cancelRequest(const std::string& request_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = all_requests_.find(request_id);
    if (it == all_requests_.end()) {
        return false;
    }
    
    std::shared_ptr<ScheduledRequest> request = it->second;
    if (request->state == RequestState::COMPLETED || request->state == RequestState::FAILED) {
        // Already terminal (legacy path keeps finished requests in the lookup).
        all_requests_.erase(it);
        return false;
    }
    
    // Free KV cache (also drops an empty block table left by a failed allocation)
    freeKVCacheBlocks(request.get());
    if (request->admission_lease) {
        (void)request->admission_lease->release();
    }
    
    // FAILED marks the entry as dead: scheduleNextBatch() drops it lazily from
    // the waiting queue (std::priority_queue has no erase).
    request->state = RequestState::FAILED;
    
    // Remove from active / preempted lists if present
    eraseActive(request.get());
    preempted_requests_.erase(
        std::remove_if(preempted_requests_.begin(), preempted_requests_.end(),
                      [&](const auto& r) { return r && r.get() == request.get(); }),
        preempted_requests_.end()
    );

    // Keep in-flight requests alive until processBatchResults() so the executor's
    // raw pointer remains valid.
    if (request->in_flight) {
        cancelled_in_flight_.push_back(request);
    }
    
    spdlog::info("Request cancelled: {}", request_id);
    
    all_requests_.erase(it);
    
    return true;
}

/**
 * @brief Reprioritize Request.
 * @param[in] request_id Identifier of the request.
 * @param[in] new_priority Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::debug().
 */
bool ContinuousBatchScheduler::reprioritizeRequest(
    const std::string& request_id,
    RequestPriority new_priority
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = all_requests_.find(request_id);
    if (it == all_requests_.end()) {
        return false;
    }
    
    it->second->priority = new_priority;
    
    spdlog::debug("Request {} reprioritized to {}",
                  request_id, static_cast<int>(new_priority));
    
    return true;
}

/**
 * @brief Start.
 * @details Calls: lock(), spdlog::info().
 */
void ContinuousBatchScheduler::start() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (running_) {
        return;
    }
    
    running_ = true;
    spdlog::info("Continuous Batch Scheduler started");
}

/**
 * @brief Stop.
 * @details Calls: lock(), notify_all(), spdlog::info().
 */
void ContinuousBatchScheduler::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!running_) {
        return;
    }
    
    running_ = false;
    cv_.notify_all();
    
    spdlog::info("Continuous Batch Scheduler stopped");
}

bool ContinuousBatchScheduler::isRunning() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return running_;
}

size_t ContinuousBatchScheduler::stepTokens(const ScheduledRequest* request) const {
    if (!request) {
        return 0;
    }
    if (request->state == RequestState::DECODE) {
        return 1;
    }
    if (request->state != RequestState::PREFILL ||
        request->tokens_processed >= request->total_prompt_tokens) {
        return 0;
    }

    const size_t remaining = request->total_prompt_tokens - request->tokens_processed;
    if (!config_.enable_chunked_prefill) {
        return remaining;
    }
    return std::min(remaining, effective_prefill_chunk_size_);
}

void ContinuousBatchScheduler::eraseActive(const ScheduledRequest* request) {
    if (!request) {
        return;
    }
    active_requests_.erase(
        std::remove_if(active_requests_.begin(), active_requests_.end(),
                       [request](const auto& active) {
                           return active && active.get() == request;
                       }),
        active_requests_.end());
    stats_.active_requests = active_requests_.size();
}

std::vector<ContinuousBatchScheduler::ScheduledRequest*> 
ContinuousBatchScheduler::scheduleNextBatch() {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto start_time = std::chrono::steady_clock::now();
    
    std::vector<ScheduledRequest*> batch;
    size_t total_tokens = 0;
    size_t reserved_blocks_in_batch = 0;
    std::optional<InferencePlacementPlan> batch_plan;

    const auto acceptsPlan = [&](const ScheduledRequest& request) {
        if (!batch_plan) {
            batch_plan = request.placement_plan;
            return true;
        }
        return plansBatchCompatible(batch_plan, request.placement_plan);
    };
    
    // First, continue active decode requests
    for (auto& req : active_requests_) {
        if (req->state == RequestState::DECODE) {
            if (!acceptsPlan(*req)) continue;
            // Phase 3 n_ctx / KV-budget guard: ensure at least one free block
            // is available before scheduling a decode step.  A fully exhausted
            // KV cache must not enter the decode loop — it would cause a
            // silent decode failure or corrupt the KV state.
            // Note: if all blocks are held by active decode requests, they will
            // be freed as those requests complete, so the stall is self-healing.
            // Requests that stall here for longer than request_timeout_ms will
            // be cancelled by the engine's timeout monitor (enforced externally).
            if (kv_cache_) {
                const auto kv_stats = kv_cache_->getStats();
                if (kv_stats.blocks_free == 0) {
                    spdlog::warn("KV cache exhausted; skipping decode for request {}",
                                 req->request_id);
                    stats_.kv_budget_exhausted_count++;
                    continue;
                }
            }
            if (canAddToBatch(req.get(), total_tokens, reserved_blocks_in_batch)) {
                req->in_flight = true;
                batch.push_back(req.get());
                total_tokens++;  // Each decode request adds 1 token
            }
        }
    }

    // Continue chunked prefill of already admitted requests (remaining prompt
    // chunks).  Without this, a prompt longer than one chunk would never finish.
    for (auto& req : active_requests_) {
        if (batch.size() >= config_.max_batch_size) {
            break;
        }
        if (!req || req->in_flight || req->state != RequestState::PREFILL) {
            continue;
        }
        if (!acceptsPlan(*req)) continue;
        const size_t step = stepTokens(req.get());
        if (canAddToBatch(req.get(), total_tokens, reserved_blocks_in_batch)) {
            req->in_flight = true;
            batch.push_back(req.get());
            total_tokens += step;
        }
    }
    
    // Then, process waiting requests (prefill)
    while (!waiting_queue_.empty() && batch.size() < config_.max_batch_size) {
        auto req = waiting_queue_.top();
        if (!req || req->state == RequestState::FAILED ||
            req->state == RequestState::COMPLETED) {
            // Cancelled while waiting: drop lazily (priority_queue has no erase).
            waiting_queue_.pop();
            continue;
        }
        // Bound concurrently admitted sequences (llama.cpp n_seq_max).
        if (config_.max_active_sequences > 0 &&
            active_requests_.size() >= config_.max_active_sequences) {
            break;
        }
        if (!batch.empty() &&
            !plansBatchCompatible(batch_plan, req->placement_plan)) {
            break;
        }
        waiting_queue_.pop();
        
        req->state = RequestState::PREFILL;
        req->started_at = std::chrono::system_clock::now();
        
        // Allocate KV cache blocks
        allocateKVCacheBlocks(req.get());
        
        // Check if we can add to batch
        size_t prefill_tokens = stepTokens(req.get());
        
        if (canAddToBatch(req.get(), total_tokens, reserved_blocks_in_batch)) {
            req->in_flight = true;
            batch.push_back(req.get());
            total_tokens += prefill_tokens;
            active_requests_.push_back(req);
        } else {
            // Put back in queue
            req->state = RequestState::WAITING;
            waiting_queue_.push(req);
            break;
        }
    }
    
    // Update stats
    stats_.current_batch_size = batch.size();
    stats_.max_batch_size_seen = std::max(stats_.max_batch_size_seen, batch.size());
    stats_.active_requests = active_requests_.size();
    stats_.current_queue_depth = waiting_queue_.size() + active_requests_.size();
    
    // Emit queue-length metric so Prometheus/Grafana can visualise scheduler
    // pressure in real time.  Called under the scheduler lock so the value is
    // consistent with stats_.current_queue_depth.
    if (metrics_collector_) {
        metrics_collector_->recordQueueLength(stats_.current_queue_depth);
    }
    
    auto end_time = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        end_time - start_time
    ).count();
    
    stats_.avg_scheduling_time_ms = 
        (stats_.avg_scheduling_time_ms * 0.9) + (duration * 0.1);  // EMA
    
    spdlog::debug("Scheduled batch: {} requests ({} tokens, {} ms)",
                  batch.size(), total_tokens, duration);
    
    return batch;
}

/**
 * @brief Process Batch Results.
 * @param[in] batch Input parameter.
 * @param[in] responses Input parameter.
 * @details Calls: lock(), size(), spdlog::error(), empty(), freeKVCacheBlocks(), push_back(), erase(), std::remove_if().
 */
void ContinuousBatchScheduler::processBatchResults(
    const std::vector<ScheduledRequest*>& batch,
    const std::vector<InferenceResponse>& responses
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (batch.size() != responses.size()) {
        spdlog::error("Batch size mismatch: {} requests, {} responses",
                      batch.size(),responses.size());
        return;
    }
    
    for (size_t i = 0; i < batch.size(); ++i) {
        auto* req = batch[i];
        const auto& resp = responses[i];
        const bool decode_failed = !resp.error_message.empty();
        if (decode_failed) {
            req->state = RequestState::FAILED;
            freeKVCacheBlocks(req);
            if (req->admission_lease) {
                (void)req->admission_lease->release();
            }
            active_requests_.erase(
                std::remove_if(active_requests_.begin(), active_requests_.end(),
                              [req](const auto& r) { return r && r.get() == req; }),
                active_requests_.end()
            );
            if (req->callback) {
                auto accounted = resp;
                accounted.tokens_prompt =
                    static_cast<int>(std::min<std::size_t>(
                        req->total_prompt_tokens,
                        static_cast<std::size_t>(std::numeric_limits<int>::max())));
                accounted.tokens_generated =
                    static_cast<int>(std::min<std::size_t>(
                        req->tokens_generated,
                        static_cast<std::size_t>(std::numeric_limits<int>::max())));
                req->callback(accounted);
            }
            stats_.failed_requests++;
            continue;
        }

        req->tokens_generated++;
        req->last_token_at = std::chrono::system_clock::now();
        
        // Record first token timestamp for accurate TTFT calculation
        if (req->tokens_generated == 1) {
            req->first_token_at = req->last_token_at;
        }
        
        // Check if request is complete (reached max tokens)
        bool is_complete = req->tokens_generated >= req->inference_request.max_tokens;
        
        if (is_complete) {
            req->state = RequestState::COMPLETED;
            
            // Free KV cache
            freeKVCacheBlocks(req);
            if (req->admission_lease) {
                (void)req->admission_lease->release();
            }
            
            // Remove from active
            active_requests_.erase(
                std::remove_if(active_requests_.begin(), active_requests_.end(),
                              [req](const auto& r) { 
                                  // Null-safety: Check shared_ptr is valid before comparing
                                  return r && r.get() == req; 
                              }),
                active_requests_.end()
            );
            
            // Call callback if provided
            if (req->callback) {
                auto accounted = resp;
                accounted.tokens_prompt =
                    static_cast<int>(std::min<std::size_t>(
                        req->total_prompt_tokens,
                        static_cast<std::size_t>(std::numeric_limits<int>::max())));
                accounted.tokens_generated =
                    static_cast<int>(std::min<std::size_t>(
                        req->tokens_generated,
                        static_cast<std::size_t>(std::numeric_limits<int>::max())));
                req->callback(accounted);
            }
            
            stats_.completed_requests++;
            
            spdlog::debug("Request completed: {} ({} tokens generated)",
                          req->request_id, req->tokens_generated);
        } else {
            // Transition to decode if was in prefill
            if (req->state == RequestState::PREFILL) {
                req->state = RequestState::DECODE;
            }
        }
    }

    stats_.adaptive_prefill_chunk_size_tokens = effective_prefill_chunk_size_;
    
    updateStats();

    // Notify shard router about updated queue depth after batch completion.
    if (shard_load_cb_) {
        shard_load_cb_(waiting_queue_.size(), stats_.avg_time_to_first_token_ms);
    }
}

/**
 * @brief Preempt Requests.
 * @param[in] request_ids Input parameter.
 * @details Calls: lock(), find(), end(), erase(), std::remove_if(), begin(), push_back(), spdlog::debug().
 */
void ContinuousBatchScheduler::preemptRequests(
    const std::vector<std::string>& request_ids
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    for (const auto& req_id : request_ids) {
        auto it = all_requests_.find(req_id);
        if (it == all_requests_.end()) {
            continue;
        }
        
        auto& req = it->second;
        
        if (!req->can_be_preempted || req->state == RequestState::COMPLETED) {
            continue;
        }
        
        // Move to preempted list
        req->state = RequestState::PREEMPTED;
        req->preemption_count++;
        
        active_requests_.erase(
            std::remove_if(active_requests_.begin(), active_requests_.end(),
                          [&req_id](const auto& r) { return r->request_id == req_id; }),
            active_requests_.end()
        );
        
        preempted_requests_.push_back(req);
        
        stats_.preempted_requests++;
        
        spdlog::debug("Request preempted: {} (count: {})",
                      req_id, req->preemption_count);
    }
}

/**
 * @brief Resume Requests.
 * @param[in] request_ids Input parameter.
 * @details Calls: lock(), std::find_if(), begin(), end(), erase(), push(), spdlog::debug().
 */
void ContinuousBatchScheduler::resumeRequests(
    const std::vector<std::string>& request_ids
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    for (const auto& req_id : request_ids) {
        auto it = std::find_if(
            preempted_requests_.begin(),
            preempted_requests_.end(),
            [&req_id](const auto& r) { return r->request_id == req_id; }
        );
        
        if (it == preempted_requests_.end()) {
            continue;
        }
        
        auto req = *it;
        preempted_requests_.erase(it);
        
        // Put back in waiting queue
        req->state = RequestState::WAITING;
        waiting_queue_.push(req);
        
        spdlog::debug("Request resumed: {}", req_id);
    }
}

ContinuousBatchScheduler::Stats ContinuousBatchScheduler::getStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

ContinuousBatchScheduler::LLMStats ContinuousBatchScheduler::getLLMStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    LLMStats out;
    out.pending_requests = waiting_queue_.size();

    // Compute average queue wait from all currently-waiting requests.
    // We use the delta between now and submitted_at as a proxy for queue latency.
    // This is intentionally a read-only snapshot and never modifies state.
    if (!waiting_queue_.size()) {
        out.avg_queue_ms = 0.0;
        return out;
    }

    // The priority_queue does not support iteration, so we use the pre-computed
    // current_queue_depth from stats_ and avg_time_to_first_token_ms as the
    // best approximation we have without draining the queue.
    out.avg_queue_ms = stats_.avg_time_to_first_token_ms;
    return out;
}

bool ContinuousBatchScheduler::canAddToBatch(
    const ScheduledRequest* request,
    size_t current_batch_tokens,
    size_t reserved_blocks
) const {
    // Check batch size limit
    // Note: batch already includes current requests
    
    // Check token budget
    size_t tokens_needed = (request->state == RequestState::PREFILL)
        ? std::min(request->total_prompt_tokens, effective_prefill_chunk_size_)
        : 1;  // Decode needs 1 token
    
    if (current_batch_tokens + tokens_needed > config_.max_tokens_per_batch) {
        return false;
    }
    
    // Check KV cache availability
    if (kv_cache_) {
        // Decode requests already have KV allocations and need no additional blocks.
        if (request->state == RequestState::DECODE) {
            return true;
        }

        size_t blocks_needed = request->allocated_blocks.size();
        if (blocks_needed == 0) {
            size_t total_tokens = request->total_prompt_tokens + request->inference_request.max_tokens;
            blocks_needed = (total_tokens + config_.block_size_tokens - 1) / config_.block_size_tokens;
        }
        
        auto stats = kv_cache_->getStats();
        if (stats.blocks_free < reserved_blocks + blocks_needed) {
            return false;
        }
    }
    
    return true;
}

/**
 * @brief Allocate KVCache Blocks.
 * @param[in,out] request Input/output parameter.
 * @details Calls: empty(), getBlockTable(), store(), spdlog::warn(), spdlog::debug(), allocateBlocks(), size().
 */
void ContinuousBatchScheduler::allocateKVCacheBlocks(ScheduledRequest* request) {
    if (!kv_cache_) {
        return;
    }

    // Avoid duplicate placeholder/allocation growth for queued requests that
    // are considered in multiple scheduling cycles.
    if (!request->allocated_blocks.empty()) {
        return;
    }
    
    // Estimate blocks needed for total sequence length (prompt + generation)
    size_t tokens = request->total_prompt_tokens + request->inference_request.max_tokens;
    size_t blocks_needed = (tokens + config_.block_size_tokens - 1) / config_.block_size_tokens;
    
    // Get block table for this sequence; initialize it if this is the first
    // request for the sequence ID (no prior KV-cache state).
    auto block_table = kv_cache_->getBlockTable(request->sequence_id);
    if (!block_table) {
        // Initialize the block table by storing an empty KV payload for layer 0.
        // PagedKVCache::store() creates a BlockTable entry for the sequence when
        // one does not exist, without allocating physical blocks (kv_data is empty).
        // After this call getBlockTable() is guaranteed to return a valid pointer.
        kv_cache_->store(request->sequence_id, 0, {});
        block_table = kv_cache_->getBlockTable(request->sequence_id);
        if (!block_table) {
            // KV cache failed to create a block table (e.g., out of memory).
            // Log and return without poisoning allocated_blocks with sentinels.
            spdlog::warn("allocateKVCacheBlocks: failed to create block table for "
                         "request {} (sequence {})", request->request_id, request->sequence_id);
            return;
        }
        spdlog::debug("Created block table for request {} (sequence {})",
                      request->request_id, request->sequence_id);
    }
    
    // Allocate blocks through the block table
    auto allocated = block_table->allocateBlocks(blocks_needed);
    request->allocated_blocks = allocated;
    
    spdlog::debug("Allocated {} blocks for request {} (sequence {})",
                  allocated.size(), request->request_id, request->sequence_id);
}

/**
 * @brief Free KVCache Blocks.
 * @param[in,out] request Input/output parameter.
 * @details Calls: empty(), removeSequence(), spdlog::debug(), size(), clear().
 */
void ContinuousBatchScheduler::freeKVCacheBlocks(ScheduledRequest* request) {
    if (!kv_cache_ || request->allocated_blocks.empty()) {
        return;
    }
    
    // Remove the sequence from the KV cache, which will free all blocks
    kv_cache_->removeSequence(request->sequence_id);
    
    spdlog::debug("Freed {} blocks for request {} (sequence {})",
                  request->allocated_blocks.size(), request->request_id,
                  request->sequence_id);
    
    request->allocated_blocks.clear();
}

/**
 * @brief Update Stats.
 * @details Calls: count(), total_generation_time(), getStats().
 */
void ContinuousBatchScheduler::updateStats() {
    // Calculate average time to first token using accurate first_token_at timestamp
    double total_ttft = 0.0;
    size_t ttft_count = 0;
    
    for (const auto& req : active_requests_) {
        if (req->tokens_generated > 0 && req->state == RequestState::DECODE) {
            // Use accurate first token timestamp
            auto ttft = std::chrono::duration_cast<std::chrono::milliseconds>(
                req->first_token_at - req->started_at
            ).count();
            total_ttft += ttft;
            ttft_count++;
        }
    }
    
    if (ttft_count > 0) {
        stats_.avg_time_to_first_token_ms = total_ttft / ttft_count;
    }
    
    // Calculate tokens per second throughput (decode phase only)
    // Uses time from first token to last token to exclude prefill phase
    size_t total_tokens_generated = 0;
    std::chrono::milliseconds total_generation_time(0);
    
    for (const auto& req : active_requests_) {
        if (req->tokens_generated > 1 && req->state == RequestState::DECODE) {
            // Exclude first token since timing starts from first_token_at
            total_tokens_generated += (req->tokens_generated - 1);
            // Calculate generation time from first token (excludes prefill)
            auto generation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
                req->last_token_at - req->first_token_at
            );
            total_generation_time += generation_time;
        }
    }
    
    if (total_generation_time.count() > 0) {
        // Convert to tokens per second
        double seconds = total_generation_time.count() / 1000.0;
        stats_.avg_tokens_per_second = total_tokens_generated / seconds;
    }
    
    // Consider block availability for throughput estimation
    if (kv_cache_) {
        auto kv_stats = kv_cache_->getStats();
        // Adjust throughput based on memory pressure
        if (kv_stats.blocks_free < config_.low_memory_threshold_blocks) {
            stats_.avg_tokens_per_second *= config_.memory_pressure_throughput_factor;
        }
    }
}

/**
 * @brief Generate Request Id.
 * @return Return value.
 * @details Calls: std::to_string(), fetch_add().
 */
std::string ContinuousBatchScheduler::generateRequestId() {
    return "req_" + std::to_string(next_request_id_.fetch_add(1, std::memory_order_relaxed));
}

} // namespace llm
} // namespace themis
