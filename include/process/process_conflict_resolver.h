/**
 * @file process_conflict_resolver.h
 * @brief Multi-model conflict detection and resolution orchestrator.
 * @version 2.1.0
 * @date 2026-08-06
 */

#ifndef THEMISDB_INCLUDE_PROCESS_PROCESS_CONFLICT_RESOLVER_H
#define THEMISDB_INCLUDE_PROCESS_PROCESS_CONFLICT_RESOLVER_H

#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <map>

namespace themis {
namespace process {

// Forward declarations
class ProcessConflictResolverImpl;
class ProcessConflictResolverCallback;

/**
 * @brief Configuration for conflict resolver.
 */
struct ConflictResolverConfig {
  std::string strategy = "LWW";  // LWW, FWW, or custom
  /// Soft callback wait budget. Zero returns fallback immediately.
  uint32_t callback_timeout_ms = 5000;
  uint32_t batch_size = 100;
};

/**
 * @brief Conflict information.
 */
struct ConflictInfo {
  std::string model_id;
  std::vector<std::string> version_ids;
  uint64_t detected_at_ms = 0;
};

/**
 * @brief Version information for conflict detection.
 */
struct VersionInfo {
  std::string model_id;
  std::string version_id;
};

/**
 * @brief Conflict resolver statistics.
 */
struct ConflictResolverStats {
  uint64_t conflicts_detected = 0;
  uint64_t conflicts_resolved = 0;
  uint64_t avg_resolution_time_ms = 0;
};

/**
 * @class ProcessConflictResolver
 * @brief Multi-model conflict detection and resolution engine.
 *
 * Detects concurrent updates on the same model version and invokes
 * application-provided callbacks or LWW fallback for deterministic resolution.
 */
class ProcessConflictResolver {
 public:
  /**
   * @brief Create a conflict resolver with a validated strategy.
   * @param config Strategy and callback wait configuration.
   * @return Resolver instance.
   * @throws std::invalid_argument if @p config.strategy is not LWW, FWW, or custom.
   */
  static std::unique_ptr<ProcessConflictResolver> Create(
      const ConflictResolverConfig& config);

  /**
   * @brief Constructor.
   */
  explicit ProcessConflictResolver(
      std::unique_ptr<ProcessConflictResolverImpl> impl);

  /**
   * @brief Destructor.
   */
  ~ProcessConflictResolver();

  /**
   * @brief Detect and resolve conflict between two versions.
   *
   * @param model_id Non-empty model identifier.
   * @param v1_id First candidate version identifier.
   * @param v1_timestamp First candidate timestamp in milliseconds.
   * @param v1_sender First candidate source node.
   * @param v2_id Second candidate version identifier; must differ from @p v1_id.
   * @param v2_timestamp Second candidate timestamp in milliseconds.
   * @param v2_sender Second candidate source node.
   * @return One of @p v1_id or @p v2_id. Invalid, failed, or timed-out
   *         custom callbacks use the deterministic LWW fallback.
   * @throws std::invalid_argument for an empty model/version ID or identical
   *         candidate version IDs.
   * @note Callback code cannot be forcibly cancelled. At most one timed-out
   *       custom callback remains in flight; later resolutions fail over to LWW
   *       until that callback returns.
   */
  std::string ResolveConflict(const std::string& model_id,
                              const std::string& v1_id,
                              uint64_t v1_timestamp,
                              const std::string& v1_sender,
                              const std::string& v2_id,
                              uint64_t v2_timestamp,
                              const std::string& v2_sender);

  /**
   * @brief Register application-provided resolver callback.
   */
  void RegisterResolver(std::shared_ptr<ProcessConflictResolverCallback> resolver);

  /**
   * @brief Detect conflicts in a batch of model versions.
   */
  std::vector<ConflictInfo> DetectConflictsBatch(
      const std::map<std::string, std::vector<std::string>>& versions);

  /**
   * @brief Get conflict resolver statistics.
   */
  ConflictResolverStats GetStats() const;

 private:
  std::unique_ptr<ProcessConflictResolverImpl> impl_;
};

}  // namespace process
}  // namespace themis

#endif  // THEMISDB_INCLUDE_PROCESS_PROCESS_CONFLICT_RESOLVER_H
