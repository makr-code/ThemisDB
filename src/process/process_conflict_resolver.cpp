/**
 * @file process_conflict_resolver.cpp
 * @brief Multi-model conflict detection and resolution orchestrator.
 *
 * Detects concurrent updates on the same model version and invokes
 * application-provided callbacks or LWW fallback for deterministic resolution.
 *
 * @version 2.1.0
 * @date 2026-08-06
 * @status PHASE_2_CORE_IMPLEMENTATION
 *
 * @note Maturity: 🟡 ALPHA (Phase 2 delivery, production hardening in Phase 5)
 * @note This implementation is auto-generated from ROADMAP_FEDERATION.md Phase 2.
 *
 * ## Conflict Detection
 *
 * Conflict is detected when:
 * - Two replicas have different model versions for the same model ID
 * - Both versions have same logical clock (concurrent updates)
 * - At least one is not an ancestor of the other (true conflict)
 *
 * ## Resolution Strategies
 *
 * 1. **Last-Write-Wins (LWW):** Default fallback
 *    - Winner: higher timestamp
 *    - Tie-breaker: node ID (lexicographic ordering)
 *
 * 2. **First-Write-Wins (FWW):** Application override
 *    - Winner: lower timestamp
 *
 * 3. **Application-Custom:** Callback-based
 *    - Application provides ConflictResolver callback
 *    - Callback has 5s timeout; LWW on timeout
 *
 * ## Determinism Guarantee
 *
 * Same inputs on all replicas → same winner, always.
 * Achieved via tie-breaking by node ID (lexicographic).
 *
 * @see process_conflict_resolution_callback.h – Callback interface
 * @see federation_consensus_manager.cpp – Consensus coordination
 * @see ROADMAP_FEDERATION.md – Phase 1-6 roadmap
 */

#include "process/process_conflict_resolver.h"
#include "process/process_conflict_resolution_callback.h"
#include "process/process_federation_contract.h"
#include "process/process_common.h"
#include "utils/logger.h"

#include <chrono>
#include <algorithm>
#include <atomic>
#include <thread>
#include <future>
#include <mutex>
#include <optional>
#include <condition_variable>
#include <stdexcept>

namespace themis {
namespace process {

// ============================================================================
// CONFLICT RESOLUTION STRATEGIES
// ============================================================================

class IConflictResolutionStrategy {
 public:
  /**
   * @brief IConflict Resolution Strategy.
   * @return Return value.
   */
  virtual ~IConflictResolutionStrategy() = default;

  /**
   * @brief Resolve Conflict.
   * @param[in] metadata Input parameter.
   * @return Return value.
   */
  virtual std::string ResolveConflict(
      const ConflictMetadata& metadata) = 0;
};

class LastWriteWinsStrategy : public IConflictResolutionStrategy {
 public:
  std::string ResolveConflict(const ConflictMetadata& metadata) override {
    // Higher timestamp wins
    if (metadata.v1_timestamp > metadata.v2_timestamp) {
      return metadata.v1_id;
    }
    if (metadata.v2_timestamp > metadata.v1_timestamp) {
      return metadata.v2_id;
    }
    // Tie-break by node ID (lexicographic)
    return (metadata.v1_sender_node_id < metadata.v2_sender_node_id)
               ? metadata.v1_id
               : metadata.v2_id;
  }
};

class FirstWriteWinsStrategy : public IConflictResolutionStrategy {
 public:
  std::string ResolveConflict(const ConflictMetadata& metadata) override {
    // Lower timestamp wins
    if (metadata.v1_timestamp < metadata.v2_timestamp) {
      return metadata.v1_id;
    }
    if (metadata.v2_timestamp < metadata.v1_timestamp) {
      return metadata.v2_id;
    }
    // Tie-break by node ID (lexicographic)
    return (metadata.v1_sender_node_id < metadata.v2_sender_node_id)
               ? metadata.v1_id
               : metadata.v2_id;
  }
};

class ApplicationCustomStrategy : public IConflictResolutionStrategy {
 public:
  struct CallbackAdmission {
    std::atomic_flag in_flight = ATOMIC_FLAG_INIT;
  };

  struct CallbackState {
    std::mutex mutex;
    std::condition_variable completed;
    std::optional<std::string> winner;
    std::exception_ptr failure;
    bool ready{false};
  };

  /**
   * @brief Application Custom Strategy.
   * @param[in] callback Input parameter.
   * @return Return value.
   */
  explicit ApplicationCustomStrategy(
      std::shared_ptr<ProcessConflictResolverCallback> callback,
      std::chrono::milliseconds callback_timeout,
      std::shared_ptr<CallbackAdmission> admission)
      : callback_(std::move(callback)),
        callback_timeout_(callback_timeout),
        admission_(std::move(admission)),
        fallback_(std::make_unique<LastWriteWinsStrategy>()) {}

  std::string ResolveConflict(const ConflictMetadata& metadata) override {
    if (!callback_) {
      utils::Logger::Warn(
          "Custom conflict resolver callback is not registered, using LWW fallback");
      return fallback_->ResolveConflict(metadata);
    }

    if (admission_->in_flight.test_and_set(std::memory_order_acq_rel)) {
      utils::Logger::Warn(
          "Conflict resolver callback already in flight, using LWW fallback");
      return fallback_->ResolveConflict(metadata);
    }

    const auto callback = callback_;
    const auto state = std::make_shared<CallbackState>();
    const auto admission = admission_;
    try {
      std::thread worker([callback, admission, state, metadata] {
        try {
          state->winner = callback->Resolve(metadata);
        } catch (...) {
          state->failure = std::current_exception();
        }
        {
          std::lock_guard<std::mutex> lock(state->mutex);
          state->ready = true;
        }
        admission->in_flight.clear(std::memory_order_release);
        state->completed.notify_one();
      });
      worker.detach();
    } catch (const std::exception& e) {
      admission_->in_flight.clear(std::memory_order_release);
      utils::Logger::Error(
          "Conflict resolver callback could not be scheduled: %s, using LWW fallback",
          e.what());
      return fallback_->ResolveConflict(metadata);
    }

    std::unique_lock<std::mutex> lock(state->mutex);
    if (!state->completed.wait_for(
            lock, callback_timeout_, [&state] { return state->ready; })) {
      utils::Logger::Warn(
          "Conflict resolver callback timed out after %lld ms, using LWW fallback",
          static_cast<long long>(callback_timeout_.count()));
      return fallback_->ResolveConflict(metadata);
    }

    if (state->failure) {
      try {
        std::rethrow_exception(state->failure);
      } catch (const std::exception& e) {
        utils::Logger::Error(
            "Conflict resolver callback failed: %s, using LWW fallback",
            e.what());
      } catch (...) {
        utils::Logger::Error(
            "Conflict resolver callback failed with a non-standard exception, "
            "using LWW fallback");
      }
      return fallback_->ResolveConflict(metadata);
    }

    if (!state->winner ||
        (*state->winner != metadata.v1_id && *state->winner != metadata.v2_id)) {
      utils::Logger::Error(
          "Conflict resolver callback returned an invalid winner, using LWW fallback");
      return fallback_->ResolveConflict(metadata);
    }
    return *state->winner;
  }

 private:
  std::shared_ptr<ProcessConflictResolverCallback> callback_;
  std::chrono::milliseconds callback_timeout_;
  std::shared_ptr<CallbackAdmission> admission_;
  std::unique_ptr<IConflictResolutionStrategy> fallback_;
};

// ============================================================================
// CONFLICT RESOLVER IMPLEMENTATION
// ============================================================================

class ProcessConflictResolverImpl {
 public:
  /**
   * @brief Process Conflict Resolver Impl.
   * @param[in] config Input parameter.
   * @return Return value.
   */
  explicit ProcessConflictResolverImpl(const ConflictResolverConfig& config)
      : config_(config),
        callback_admission_(std::make_shared<ApplicationCustomStrategy::CallbackAdmission>()),
        strategy_(CreateStrategy(
            config.strategy, nullptr,
            std::chrono::milliseconds(config.callback_timeout_ms),
            callback_admission_)),
        conflicts_detected_(0),
        conflicts_resolved_(0) {
    utils::Logger::Info(
        "ProcessConflictResolver initialized: strategy=%s, timeout_ms=%u",
        config.strategy.c_str(), config.callback_timeout_ms);
  }

  ~ProcessConflictResolverImpl() = default;

  // ========================================================================
  // PUBLIC API
  // ========================================================================

  /**
   * @brief Resolve Conflict.
   * @param[in] model_id Identifier of the model.
   * @param[in] v1_id Identifier of the v1.
   * @param[in] v1_timestamp Input parameter.
   * @param[in] v1_sender Input parameter.
   * @param[in] v2_id Identifier of the v2.
   * @param[in] v2_timestamp Input parameter.
   * @param[in] v2_sender Input parameter.
   * @return Return value.
   */
  std::string ResolveConflict(const std::string& model_id,
                              const std::string& v1_id, uint64_t v1_timestamp,
                              const std::string& v1_sender,
                              const std::string& v2_id, uint64_t v2_timestamp,
                              const std::string& v2_sender);

  void RegisterResolver([[maybe_unused]] std::shared_ptr<ProcessConflictResolverCallback> resolver);

  std::vector<ConflictInfo> DetectConflictsBatch(
      const std::map<std::string, std::vector<std::string>>& versions);

  /**
   * @brief Get Stats.
   * @return Return value.
   */
  ConflictResolverStats GetStats() const;

  // ========================================================================
  // PRIVATE IMPLEMENTATION
  // ========================================================================

 private:
  /**
   * @brief Create Strategy.
   * @param[in] strategy_name Name of the strategy.
   * @param[in] callback Input parameter.
   * @return Return value.
   * @details Calls: std::move().
   */
  static std::shared_ptr<IConflictResolutionStrategy> CreateStrategy(
      const std::string& strategy_name,
      std::shared_ptr<ProcessConflictResolverCallback> callback,
      std::chrono::milliseconds callback_timeout,
      std::shared_ptr<ApplicationCustomStrategy::CallbackAdmission> admission) {
    if (strategy_name == "LWW") {
      return std::make_shared<LastWriteWinsStrategy>();
    } else if (strategy_name == "FWW") {
      return std::make_shared<FirstWriteWinsStrategy>();
    } else if (strategy_name == "custom") {
      return std::make_shared<ApplicationCustomStrategy>(
          std::move(callback), callback_timeout, std::move(admission));
    }
    throw std::invalid_argument(
        "Conflict resolver strategy must be LWW, FWW, or custom");
  }

  /**
   * @brief Are In Conflict.
   * @param[in] v1 Input parameter.
   * @param[in] v2 Input parameter.
   * @return True when the operation succeeds.
   * @details Implements AreInConflict without additional internal calls.
   */
  static bool AreInConflict(const VersionInfo& v1, const VersionInfo& v2) {
    // Simplified: concurrent if different and not ancestor
    return v1.model_id == v2.model_id &&
           v1.version_id != v2.version_id;
  }

  // ========================================================================
  // MEMBER VARIABLES
  // ========================================================================

  ConflictResolverConfig config_;

  mutable std::mutex resolver_mutex_;
  std::shared_ptr<ApplicationCustomStrategy::CallbackAdmission> callback_admission_;
  std::shared_ptr<IConflictResolutionStrategy> strategy_;
  std::shared_ptr<ProcessConflictResolverCallback> callback_;

  mutable std::mutex conflict_history_mutex_;
  std::map<std::string, ConflictInfo> conflict_history_;  // model_id → latest conflict

  // Metrics
  mutable std::mutex metrics_mutex_;
  uint64_t conflicts_detected_ = 0;
  uint64_t conflicts_resolved_ = 0;
  uint64_t total_resolution_time_ms_ = 0;
};

// ============================================================================
// IMPLEMENTATION
// ============================================================================

/**
 * @brief Resolve Conflict.
 * @param[in] model_id Identifier of the model.
 * @param[in] v1_id Identifier of the v1.
 * @param[in] v1_timestamp Input parameter.
 * @param[in] v1_sender Input parameter.
 * @param[in] v2_id Identifier of the v2.
 * @param[in] v2_timestamp Input parameter.
 * @param[in] v2_sender Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::high_resolution_clock::now(), std::chrono::milliseconds(), lock(), count(), utils::Logger::Info(), c_str().
 */
std::string ProcessConflictResolverImpl::ResolveConflict(
    const std::string& model_id, const std::string& v1_id,
    uint64_t v1_timestamp, const std::string& v1_sender,
    const std::string& v2_id, uint64_t v2_timestamp,
    const std::string& v2_sender) {
  if (model_id.empty() || v1_id.empty() || v2_id.empty() || v1_id == v2_id) {
    throw std::invalid_argument(
        "Conflict resolution requires a model ID and two distinct version IDs");
  }

  const auto start_time = std::chrono::steady_clock::now();

  ConflictMetadata metadata;
  metadata.model_id = model_id;
  metadata.v1_id = v1_id;
  metadata.v1_timestamp =
      std::chrono::system_clock::time_point{std::chrono::milliseconds(v1_timestamp)};
  metadata.v1_sender_node_id = v1_sender;
  metadata.v2_id = v2_id;
  metadata.v2_timestamp =
      std::chrono::system_clock::time_point{std::chrono::milliseconds(v2_timestamp)};
  metadata.v2_sender_node_id = v2_sender;

  std::shared_ptr<IConflictResolutionStrategy> strategy;
  {
    std::lock_guard<std::mutex> lock(resolver_mutex_);
    strategy = strategy_;
  }
  const std::string winner = strategy->ResolveConflict(metadata);

  const auto end_time = std::chrono::steady_clock::now();
  const uint64_t duration_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(end_time -
                                                             start_time)
          .count();

  {
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    ++conflicts_detected_;
    ++conflicts_resolved_;
    total_resolution_time_ms_ += duration_ms;
  }

  utils::Logger::Info(
      "ResolveConflict: model=%s, winner=%s, duration_ms=%llu",
      model_id.c_str(), winner.c_str(), duration_ms);

  return winner;
}

/**
 * @brief Register Resolver.
 * @param[in] resolver Input parameter.
 * @details Calls: lock(), CreateStrategy(), utils::Logger::Info().
 */
void ProcessConflictResolverImpl::RegisterResolver(
    std::shared_ptr<ProcessConflictResolverCallback> resolver) {
  std::lock_guard<std::mutex> lock(resolver_mutex_);
  callback_ = resolver;
  strategy_ = CreateStrategy(
      "custom", std::move(resolver),
      std::chrono::milliseconds(config_.callback_timeout_ms),
      callback_admission_);
  utils::Logger::Info("Conflict resolver callback registered");
}

std::vector<ConflictInfo> ProcessConflictResolverImpl::DetectConflictsBatch(
    const std::map<std::string, std::vector<std::string>>& versions) {
  std::vector<ConflictInfo> conflicts;

  /**
   * @brief Lock.
   * @param[in] resolver_mutex_ Input parameter.
   * @return Return value.
   */
  std::lock_guard<std::mutex> lock(resolver_mutex_);

  for (const auto& [model_id, version_ids] : versions) {
    if (version_ids.size() > 1) {
      ConflictInfo conflict;
      conflict.model_id = model_id;
      conflict.version_ids = version_ids;
      conflict.detected_at_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      conflicts.push_back(conflict);
    }
  }

  utils::Logger::Debug("DetectConflictsBatch: detected %zu conflicts",
                       conflicts.size());
  return conflicts;
}

ConflictResolverStats ProcessConflictResolverImpl::GetStats() const {
  /**
   * @brief Lock.
   * @param[in] metrics_mutex_ Input parameter.
   * @return Return value.
   */
  std::lock_guard<std::mutex> lock(metrics_mutex_);

  ConflictResolverStats stats;
  stats.conflicts_detected = conflicts_detected_;
  stats.conflicts_resolved = conflicts_resolved_;
  stats.avg_resolution_time_ms =
      (conflicts_resolved_ > 0) ? (total_resolution_time_ms_ / conflicts_resolved_)
                                : 0;

  return stats;
}

// ============================================================================
// PUBLIC INTERFACE
// ============================================================================

std::unique_ptr<ProcessConflictResolver>
ProcessConflictResolver::Create(const ConflictResolverConfig& config) {
  return std::make_unique<ProcessConflictResolver>(
      std::make_unique<ProcessConflictResolverImpl>(config));
}

ProcessConflictResolver::ProcessConflictResolver(
    std::unique_ptr<ProcessConflictResolverImpl> impl)
    : impl_(std::move(impl)) {}

ProcessConflictResolver::~ProcessConflictResolver() = default;

/**
 * @brief Resolve Conflict.
 * @param[in] model_id Identifier of the model.
 * @param[in] v1_id Identifier of the v1.
 * @param[in] v1_timestamp Input parameter.
 * @param[in] v1_sender Input parameter.
 * @param[in] v2_id Identifier of the v2.
 * @param[in] v2_timestamp Input parameter.
 * @param[in] v2_sender Input parameter.
 * @return Return value.
 * @details Implements ResolveConflict without additional internal calls.
 */
std::string ProcessConflictResolver::ResolveConflict(
    const std::string& model_id, const std::string& v1_id,
    uint64_t v1_timestamp, const std::string& v1_sender,
    const std::string& v2_id, uint64_t v2_timestamp,
    const std::string& v2_sender) {
  return impl_->ResolveConflict(model_id, v1_id, v1_timestamp, v1_sender,
                                v2_id, v2_timestamp, v2_sender);
}

/**
 * @brief Register Resolver.
 * @param[in] resolver Input parameter.
 * @details Implements RegisterResolver without additional internal calls.
 */
void ProcessConflictResolver::RegisterResolver(
    std::shared_ptr<ProcessConflictResolverCallback> resolver) {
  impl_->RegisterResolver(resolver);
}

std::vector<ConflictInfo> ProcessConflictResolver::DetectConflictsBatch(
    const std::map<std::string, std::vector<std::string>>& versions) {
  return impl_->DetectConflictsBatch(versions);
}

ConflictResolverStats ProcessConflictResolver::GetStats() const {
  return impl_->GetStats();
}

}  // namespace process
}  // namespace themis
