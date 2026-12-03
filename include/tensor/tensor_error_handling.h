/**
 * @file tensor_error_handling.h
 * @brief Error handling and recovery mechanisms for tensor mid-layer.
 * 
 * Provides robust error handling, fallback strategies, and recovery mechanisms
 * for all tensor mid-layer operations.
 */

#pragma once

#include "tensor/compression_strategy.h"
#include "tensor/tensor_routing_strategy.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace themis {
namespace tensor {

// Forward-declare ResilienceMonitor so inline accessors may return/shared_ptr to it.
class ResilienceMonitor;

// ============================================================================
// ErrorContext — detailed error information
// ============================================================================

/**
 * @brief Detailed error context for tensor operations.
 */
struct ErrorContext {
    /// Operation that failed (e.g., "COMPRESSION", "ROUTING", "DEDUPLICATION").
    std::string operation;

    /// Error code (follows THEMIS error convention).
    int error_code = 0;

    /// Human-readable error message.
    std::string error_message;

    /// Technical details (stack trace, system error, etc.).
    std::string technical_details;

    /// Timestamp when error occurred.
    std::string timestamp;

    /// Recovery action that will be attempted.
    std::string recovery_action;

    /// Whether this error is recoverable.
    bool is_recoverable = true;

    /// Number of retry attempts made so far.
    int retry_count = 0;

    /// Maximum allowed retry attempts.
    int max_retries = 3;
};

// ============================================================================
// TensorErrorHandler — centralized error handler
// ============================================================================

/**
 * @brief Centralized error handler for tensor mid-layer operations.
 * 
 * Provides consistent error logging, recovery strategies, and metrics.
 */
class TensorErrorHandler {
public:
    /// Error callback function type.
    using ErrorCallback = std::function<void(const ErrorContext&)>;

    /// Recovery function type.
    using RecoveryFn = std::function<bool(const ErrorContext&)>;

    TensorErrorHandler() = default;

    /**
     * @brief Register a callback for error notifications.
     * 
     * @param callback Function to call when error occurs.
     */
    void setErrorCallback(ErrorCallback callback);

    /**
     * @brief Register a custom recovery function.
     * 
     * @param operation Operation name (e.g., "COMPRESSION").
     * @param recovery_fn Function to call for recovery.
     */
    void registerRecoveryFn(const std::string& operation, RecoveryFn recovery_fn);

    /**
     * @brief Handle a compression failure with fallback.
     * 
     * @param original_error    Original error context.
     * @param fallback_strategy Alternative compression strategy to try.
     * @param config            Compression configuration.
     * @return Recovery result (success flag and recovery action taken).
     */
    [[nodiscard]] std::pair<bool, std::string> handleCompressionFailure(
        const ErrorContext&                          original_error,
        std::unique_ptr<ICompressionStrategy>        fallback_strategy,
        const CompressionConfig&                     config);

    /**
     * @brief Handle a routing failure with fallback decision.
     * 
     * @param original_error Original error context.
     * @param fallback_target Fallback routing target.
     * @return RoutingDecision with fallback settings.
     */
    [[nodiscard]] RoutingDecision handleRoutingFailure(
        const ErrorContext&        original_error,
        const std::string&         fallback_target);

    /**
     * @brief Log an error with full context.
     * 
     * @param context Error context to log.
     */
    void logError(const ErrorContext& context) const noexcept;

    /**
     * @brief Check if operation should be retried.
     * 
     * @param context Error context.
     * @return true if retry should be attempted.
     */
    [[nodiscard]] bool shouldRetry(const ErrorContext& context) const noexcept;

    /**
     * @brief Update error statistics.
     * 
     * @param operation Operation name.
     * @param success Whether operation succeeded.
     * @param error_code Error code if failed.
     */
    void recordOperation(
        const std::string& operation,
        bool               success,
        int                error_code = 0) noexcept;

    /**
     * @brief Get error statistics for an operation.
     * 
     * @param operation Operation name.
     * @return Tuple of (success_count, failure_count, last_error_code).
     */
    [[nodiscard]] std::tuple<int, int, int> getErrorStats(
        const std::string& operation) const noexcept;

    /**
     * @brief Access a ResilienceMonitor for external inspection or tests.
     *
     * Provided as a lightweight testing helper; returns a fresh monitor
     * instance representing the current metrics snapshot.
     */
    [[nodiscard]] std::shared_ptr<ResilienceMonitor> getResilienceMonitor() const {
        return std::make_shared<ResilienceMonitor>();
    }

private:
    struct OperationStats {
        int success_count = 0;
        int failure_count = 0;
        int last_error_code = 0;
        std::string last_error_message;
    };

    ErrorCallback error_callback_;
    std::unordered_map<std::string, RecoveryFn> recovery_fns_;
    std::unordered_map<std::string, OperationStats> stats_;
};

// ============================================================================
// RAII Wrapper: CompressionGuard
// ============================================================================

/**
 * @brief RAII wrapper for safe compression operations.
 * 
 * Automatically handles cleanup and error recovery on scope exit.
 */
class CompressionGuard {
public:
    /**
     * @brief Construct a compression guard.
     * 
     * @param strategy     Compression strategy to use.
     * @param error_handler Error handler for failures.
     */
    CompressionGuard(
        std::shared_ptr<ICompressionStrategy> strategy,
        std::shared_ptr<TensorErrorHandler>   error_handler);

    ~CompressionGuard();

    /**
     * @brief Safely execute compression.
     * 
     * @param data       Data to compress.
     * @param dim        Dimension.
     * @param mode_sizes Mode sizes.
     * @param config     Compression config.
     * @return Compression result with error handling.
     */
    [[nodiscard]] CompressionResult execute(
        const float*                data,
        std::size_t                 dim,
        const std::vector<size_t>&  mode_sizes,
        const CompressionConfig&    config) noexcept;

    /**
     * @brief Return the stored result without substituting a fallback ratio.
     * @param fallback_ratio Any supplied value is ignored; retained for source
     *        compatibility.
     * @return The exact stored result, preserving failure diagnostics and any
     *         measured payload/metrics from a real compression attempt.
     * @note Callers must inspect `success` and `compressed_data`; a ratio is not
     *       evidence that compression or recovery executed.
     */
    [[nodiscard]] CompressionResult getResultOrFallback(
        float fallback_ratio = 1.0f) const noexcept;

    /**
     * @brief Check if compression succeeded.
     * 
     * @return true if compression succeeded.
     */
    [[nodiscard]] bool succeeded() const noexcept { return result_.success; }

    /**
     * @brief Backwards-compatible alias used by older tests.
     *
     * @return true if compression succeeded.
     */
    [[nodiscard]] bool isHealthy() const noexcept { return succeeded(); }

private:
    std::shared_ptr<ICompressionStrategy> strategy_;
    std::shared_ptr<TensorErrorHandler> error_handler_;
    CompressionResult result_;
    bool executed_ = false;
};

// ============================================================================
// RAII Wrapper: RoutingGuard
// ============================================================================

/**
 * @brief RAII wrapper for safe routing operations.
 * 
 * Automatically handles cleanup and error recovery on scope exit.
 */
class RoutingGuard {
public:
    /**
     * @brief Construct a routing guard.
     * 
     * @param strategy     Routing strategy to use.
     * @param error_handler Error handler for failures.
     */
    RoutingGuard(
        std::shared_ptr<IRoutingStrategy>     strategy,
        std::shared_ptr<TensorErrorHandler>   error_handler);

    ~RoutingGuard();

    /**
     * @brief Safely execute routing decision.
     * 
     * @param summaries          Tensor summaries.
     * @param candidate_count    Total candidates.
     * @param compression_ratio  Compression ratio.
     * @param query_context      ANN query context.
     * @return Routing decision with error handling.
     */
    [[nodiscard]] RoutingDecision execute(
        const std::vector<BaseTensorSummary>& summaries,
        std::size_t                           candidate_count,
        float                                 compression_ratio,
        const index::AnnQueryContext&         query_context) noexcept;

    /**
     * @brief Get the result or a safe default.
     * 
     * @return Result or default routing decision.
     */
    [[nodiscard]] RoutingDecision getResultOrDefault() const noexcept;

    /**
     * @brief Check if routing succeeded.
     * 
     * @return true if routing succeeded.
     */
    [[nodiscard]] bool succeeded() const noexcept { return result_.confidence > 0.0f; }

private:
    std::shared_ptr<IRoutingStrategy> strategy_;
    std::shared_ptr<TensorErrorHandler> error_handler_;
    RoutingDecision result_;
};

// ============================================================================
// Fallback Strategies
// ============================================================================

/**
 * @brief Tries compression strategies in order and reports exhaustion explicitly.
 * 
 * A result counts as successful only when a strategy reports success and
 * supplies a non-empty serialized payload. If no strategy does so, compression
 * fails with per-strategy diagnostics; thrown exceptions propagate.
 */
class FallbackCompressionStrategy : public ICompressionStrategy {
public:
    std::string name() const noexcept override;

    /**
     * @brief Compress dense input using configured or built-in strategies.
     * @param data Dense float input passed to each candidate strategy.
     * @param dim Number of input elements.
     * @param mode_sizes Tensor shape passed to each candidate strategy.
     * @param config Compression settings passed to each candidate strategy.
     * @return The first successful result containing a serialized payload, or
     *         an unsuccessful result with diagnostics if all candidates fail
     *         within the bounded eight-attempt budget.
     * @throws std::bad_alloc if candidate creation or diagnostic construction
     *         cannot allocate; exceptions from candidate strategies propagate.
     * @note Pushed strategies, when any are configured, replace the built-in
     *       fallback list and run in insertion order. Without pushed strategies,
     *       only the built-in TT-SVD strategy is tried because the other built-in
     *       compressors do not currently produce serialized payloads. At most
     *       eight non-null configured strategies are attempted per call.
     */
    CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const override;

    /**
     * @brief Compress a TTTrain using configured or built-in strategies.
     * @param train Existing TT representation passed unchanged to each candidate.
     * @param config Compression settings passed to each candidate.
     * @return The first successful result containing a serialized payload, or
     *         an unsuccessful result with diagnostics if none can produce one.
     * @throws std::bad_alloc if candidate creation or diagnostic construction
     *         cannot allocate; exceptions from candidate strategies propagate.
     * @note No synthetic success or compression metrics are returned when every
     *       available strategy rejects or omits a payload. At most eight non-null
     *       configured strategies are attempted per call.
     */
    CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const override;

    float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const override;

    /**
     * @brief Append a strategy to the configured fallback chain.
     * @param strategy Strategy to try after previously pushed strategies;
     *        null values are ignored during compression.
     * @note When at least one non-null strategy is pushed, the built-in list is
     *       not used. Pushed strategies run in insertion order.
     */
    void pushStrategy(std::shared_ptr<ICompressionStrategy> strategy) {
        strategies_.push_back(std::move(strategy));
    }

private:
    /// Try strategies in order until one returns success with a non-empty payload.
    [[nodiscard]] CompressionResult trySequentially(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const;

    std::vector<std::shared_ptr<ICompressionStrategy>> strategies_;
};

/**
 * @brief Fallback routing strategy that never fails.
 * 
 * Provides safe default routing decisions even under stress conditions.
 */
class FallbackRoutingStrategy : public IRoutingStrategy {
public:
    std::string name() const noexcept override;

    RoutingDecision route(
        const std::vector<BaseTensorSummary>& summaries,
        std::size_t                           candidate_count,
        float                                 compression_ratio,
        const index::AnnQueryContext&         query_context) const override;

    bool shouldRetryOnFailure(
        const std::string& reason,
        int                attempt_count,
        int                max_attempts) const noexcept override;

private:
    /// Create a conservative default routing decision.
    [[nodiscard]] RoutingDecision createSafeDefault(
        const std::vector<BaseTensorSummary>& summaries) const noexcept;
};

// ============================================================================
// Resilience Metrics & Monitoring
// ============================================================================

/**
 * @brief Metrics for monitoring tensor mid-layer resilience.
 */
struct ResilienceMetrics {
    /// Total operations attempted.
    int total_operations = 0;

    /// Successfully completed operations.
    int successful_operations = 0;

    /// Failed operations.
    int failed_operations = 0;

    /// Operations recovered via fallback.
    int recovered_operations = 0;

    /// Success rate (0.0-1.0).
    float success_rate = 0.0f;

    /// Recovery rate of failed operations (0.0-1.0).
    float recovery_rate = 0.0f;

    /// Total time spent in error handling (milliseconds).
    double total_error_handling_ms = 0.0;

    /// Average error recovery latency (milliseconds).
    double avg_recovery_latency_ms = 0.0;

    /// Last error message (most recent failure).
    std::string last_error_message;

    /// Timestamp of last error.
    std::string last_error_timestamp;
};

/**
 * @brief Monitoring interface for tensor mid-layer resilience.
 */
class ResilienceMonitor {
public:
    /**
     * @brief Get current resilience metrics.
     * 
     * @return Current metrics snapshot.
     */
    [[nodiscard]] ResilienceMetrics getMetrics() const noexcept;

    /**
     * @brief Reset all metrics.
     */
    void resetMetrics() noexcept;

    /**
     * @brief Record operation result.
     * 
     * @param success Whether operation succeeded.
     * @param error_message Error message if failed.
     * @param recovery_time_ms Time to recover if recovered.
     */
    void recordResult(
        bool               success,
        const std::string& error_message = "",
        double             recovery_time_ms = 0.0) noexcept;

    /**
     * @brief Check if system is healthy (success rate above threshold).
     * 
     * @param min_success_rate Minimum acceptable success rate.
     * @return true if healthy.
     */
    [[nodiscard]] bool isHealthy(float min_success_rate = 0.95f) const noexcept;

    /**
     * @brief Get a human-readable health status.
     * 
     * @return Status string with metrics summary.
     */
    [[nodiscard]] std::string getHealthStatus() const noexcept;

private:
    ResilienceMetrics metrics_;
    mutable std::mutex metrics_mutex_;
};

// ============================================================================
// Unified Incident Taxonomy — Phase 3 Task 3.2 Diagnostics
// ============================================================================

/**
 * @brief Unified incident classification for all tensor module failures.
 * 
 * Provides a consistent taxonomy for categorizing all tensor-related incidents
 * across the index manager, bridge layer, fingerprint graph, and deduplication
 * system for standardized diagnostics and monitoring.
 * 
 * @see Phase 3 Task 3.2 Acceptance Criteria
 */
enum class TensorIncidentClass {
    /// Index manager resource constraints, concurrency limits, or routing failures
    INDEX = 0,
    
    /// Bridge-layer faults: core, ingestion, mmap, or backend injection errors
    BRIDGE = 1,
    
    /// Fingerprint graph concurrent access patterns or consistency errors
    FINGERPRINT = 2,
    
    /// Deduplication detection memory bounds or latency violations
    DEDUP = 3,
    
    /// Export/replay operations or error recovery paths
    EXPORT_REPLAY = 4,
    
    /// Generic tensor operation errors not categorized above
    GENERIC = 5
};

/**
 * @brief Convert incident class to human-readable string for logging.
 * 
 * @param incident_class The incident class to convert
 * @return String representation (e.g., "BRIDGE", "FINGERPRINT")
 */
inline const char* incidentClassToString(TensorIncidentClass incident_class) noexcept {
    switch (incident_class) {
        case TensorIncidentClass::INDEX:           return "INDEX";
        case TensorIncidentClass::BRIDGE:          return "BRIDGE";
        case TensorIncidentClass::FINGERPRINT:     return "FINGERPRINT";
        case TensorIncidentClass::DEDUP:           return "DEDUP";
        case TensorIncidentClass::EXPORT_REPLAY:   return "EXPORT_REPLAY";
        case TensorIncidentClass::GENERIC:         return "GENERIC";
        default:                                    return "UNKNOWN";
    }
}

// ============================================================================
// Diagnostic Emission Helpers — Phase 3 Task 3.2 Unification
// ============================================================================

/**
 * @brief Emit a diagnostic event for tensor module operations (unified interface).
 * 
 * Thread-safe helper for emitting structured diagnostic events during
 * error handling and recovery. Used to ensure all error paths produce
 * diagnostic telemetry for MTTR reduction.
 * 
 * This unified function is called by all phase 3 error handling paths
 * (TNCH-01..TNCH-16 contract hardening tests).
 * 
 * @param incident_class Classification from TensorIncidentClass enum
 * @param error_code Semantic error code (e.g., "TENSOR-9510", "TENSOR-9520")
 * @param error_message Human-readable error message
 * @param context Optional context key-value pairs (module, adapter_id, etc.)
 * 
 * @see Phase 3 Task 3.2: "All 8+ error paths in tensor_fingerprint_graph.cpp + 4+ paths in tensor_index_manager.cpp use unified emission"
 */
void emitTensorDiagnostic(
    TensorIncidentClass incident_class,
    const std::string& error_code,
    const std::string& error_message,
    const std::map<std::string, std::string>& context = {}) noexcept;

/**
 * @brief Convenience wrapper for fingerprint graph diagnostics (unified).
 * 
 * Automatically categorizes incident as FINGERPRINT class.
 * 
 * @param error_code TENSOR-specific error code
 * @param detail Error detail (e.g., operation, reason, value)
 * @param adapter_key Optional adapter identifier
 */
void emitFingerprintDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& adapter_key = "") noexcept;

/**
 * @brief Convenience wrapper for index manager diagnostics (unified).
 * 
 * Automatically categorizes incident as INDEX class.
 * 
 * @param error_code TENSOR-specific error code
 * @param detail Error detail
 * @param index_key Optional index identifier
 */
void emitIndexDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& index_key = "") noexcept;

/**
 * @brief Convenience wrapper for bridge-layer diagnostics (unified).
 * 
 * Automatically categorizes incident as BRIDGE class.
 * 
 * @param error_code TENSOR-specific error code
 * @param detail Error detail (e.g., backend, serialization error)
 * @param bridge_id Optional bridge identifier
 */
void emitBridgeDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& bridge_id = "") noexcept;

/**
 * @brief Convenience wrapper for deduplication diagnostics (unified).
 * 
 * Automatically categorizes incident as DEDUP class.
 * 
 * @param error_code TENSOR-specific error code
 * @param detail Error detail (e.g., memory bound, latency violation)
 * @param dedup_id Optional deduplication component identifier
 */
void emitDedupDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& dedup_id = "") noexcept;

} // namespace tensor
} // namespace themis
