/**
 * @file tensor_error_handling.cpp
 * @brief Error handling and recovery implementation for tensor mid-layer.
 */

#include "tensor/tensor_error_handling.h"
#include "observability/field_diagnostics_collector.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <utility>

namespace themis {
namespace tensor {

namespace {
constexpr std::size_t kMaxFallbackAttempts = 8;
}  // namespace

/**
 * @brief ============================================================================ Helper: Get current ISO-8601 timestamp ============================================================================
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), std::put_time(), std::gmtime(), str().
 */

static std::string getCurrentTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    std::ostringstream oss = {};
    oss << std::put_time(std::gmtime(&time_t_now), "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

// ============================================================================
// TensorErrorHandler implementation
// ============================================================================

/**
 * @brief Set Error Callback.
 * @param[in] callback Input parameter.
 * @details Calls: std::move().
 */
void TensorErrorHandler::setErrorCallback(ErrorCallback callback) {
    error_callback_ = std::move(callback);
}

/**
 * @brief Register Recovery Fn.
 * @param[in] operation Input parameter.
 * @param[in] recovery_fn Input parameter.
 * @details Calls: std::move().
 */
void TensorErrorHandler::registerRecoveryFn(
    const std::string& operation,
    RecoveryFn recovery_fn) {
    recovery_fns_[operation] = std::move(recovery_fn);
}

std::pair<bool, std::string> TensorErrorHandler::handleCompressionFailure(
    const ErrorContext&                          original_error,
    std::unique_ptr<ICompressionStrategy>        fallback_strategy,
    const CompressionConfig&                     config) {

    (void)config;

    if (!fallback_strategy) {
        return {false, "No fallback strategy available"};
    }

    ErrorContext recovery_context = original_error;
    recovery_context.recovery_action =
        "FALLBACK_NOT_EXECUTED: no compression input is available";
    logError(recovery_context);
    return {
        false,
        "Fallback compression was not attempted because the recovery API "
        "does not provide input data"
    };
}

/**
 * @brief Handle Routing Failure.
 * @param[in] original_error Input parameter.
 * @param[in] fallback_target Input parameter.
 * @return Return value.
 * @details Calls: logError().
 */
RoutingDecision TensorErrorHandler::handleRoutingFailure(
    const ErrorContext&        original_error,
    const std::string&         fallback_target) {

    ErrorContext error = original_error;
    error.recovery_action = "ROUTING_FALLBACK: " + fallback_target;
    logError(error);

    RoutingDecision fallback;
    fallback.primary_target = fallback_target;
    fallback.fallback_target = "ENRICHMENT";
    fallback.confidence = 0.5f;
    fallback.reason = "Recovery from routing failure";
    fallback.reason_code = "RECOVERY";

    return fallback;
}

void TensorErrorHandler::logError(const ErrorContext& context) const noexcept {
    try {
        std::ostringstream oss = {};
        oss << "[" << context.timestamp << "] TENSOR_ERROR"
            << " operation=" << context.operation
            << " code=" << context.error_code
            << " message=" << context.error_message
            << " recovery=" << context.recovery_action
            << " recoverable=" << (context.is_recoverable ? "yes" : "no");

        // In production, would use THEMIS_ERROR macro
        std::cerr << oss.str() << std::endl;

        // Call registered callback
        if (error_callback_) {
            error_callback_(context);
        }
    } catch (...) {
        // Ignore exceptions during error logging
    }
}

bool TensorErrorHandler::shouldRetry(const ErrorContext& context) const noexcept {
    return context.is_recoverable && 
           context.retry_count < context.max_retries;
}

void TensorErrorHandler::recordOperation(
    const std::string& operation,
    bool               success,
    int                error_code) noexcept {

    auto& stats = stats_[operation];
    if (success) {
        stats.success_count++;
    } else {
        stats.failure_count++;
        stats.last_error_code = error_code;
    }
}

std::tuple<int, int, int> TensorErrorHandler::getErrorStats(
    const std::string& operation) const noexcept {

    auto it = stats_.find(operation);
    if (it == stats_.end()) {
        return std::make_tuple(0, 0, 0);
    }

    return std::make_tuple(
        it->second.success_count,
        it->second.failure_count,
        it->second.last_error_code);
}

// ============================================================================
// CompressionGuard implementation
// ============================================================================

CompressionGuard::CompressionGuard(
    std::shared_ptr<ICompressionStrategy> strategy,
    std::shared_ptr<TensorErrorHandler>   error_handler)
    : strategy_(std::move(strategy)),
      error_handler_(std::move(error_handler)) {

    result_.compression_ratio = 0.0f;
    result_.error_message =
        strategy_ ? "Not executed" : "No compression strategy available";
}

CompressionGuard::~CompressionGuard() {
    if (error_handler_ && executed_) {
        error_handler_->recordOperation(
            strategy_ ? strategy_->name() : "UNKNOWN",
            result_.success,
            result_.success ? 0 : -1);
    }
}

CompressionResult CompressionGuard::execute(
    const float*                data,
    std::size_t                 dim,
    const std::vector<size_t>&  mode_sizes,
    const CompressionConfig&    config) noexcept {

    (void)mode_sizes;
    (void)config;

    if (!strategy_) {
        result_.success = false;
        result_.compression_ratio = 0.0f;
        result_.error_message = "No compression strategy available";
        return result_;
    }

    executed_ = true;
    result_ = CompressionResult{};
    result_.compression_ratio = 0.0f;
    try {
        result_ = strategy_->compress(data, dim, mode_sizes, config);
        if (result_.success && result_.compressed_data.empty()) {
            result_.success = false;
            result_.original_size = 0;
            result_.compressed_size = 0;
            result_.compression_ratio = 0.0f;
            result_.achieved_error = 0.0f;
            result_.achieved_rank = 0;
            result_.compression_metadata.clear();
            result_.error_message =
                "Compression reported success without a serialized payload";
        }
        return result_;
    } catch (const std::exception& e) {
        result_.success = false;
        result_.error_message = std::string("Exception: ") + e.what();
        
        if (error_handler_) {
            ErrorContext ctx;
            ctx.operation = "COMPRESSION";
            ctx.error_code = -1;
            ctx.error_message = result_.error_message;
            ctx.timestamp = getCurrentTimestamp();
            ctx.is_recoverable = true;
            error_handler_->logError(ctx);
        }
        
        return result_;
    } catch (...) {
        result_.success = false;
        result_.error_message = "Compression failed with a non-standard exception";
        return result_;
    }
}

CompressionResult CompressionGuard::getResultOrFallback(
    float fallback_ratio) const noexcept {
    (void)fallback_ratio;
    return result_;
}

// ============================================================================
// RoutingGuard implementation
// ============================================================================

RoutingGuard::RoutingGuard(
    std::shared_ptr<IRoutingStrategy>     strategy,
    std::shared_ptr<TensorErrorHandler>   error_handler)
    : strategy_(std::move(strategy)),
      error_handler_(std::move(error_handler)) {

    result_.confidence = 0.0f;
    result_.reason = "Not executed";
}

RoutingGuard::~RoutingGuard() {
    if (error_handler_) {
        error_handler_->recordOperation(
            strategy_ ? strategy_->name() : "ROUTING",
            result_.confidence > 0.0f,
            result_.confidence > 0.0f ? 0 : -1);
    }
}

RoutingDecision RoutingGuard::execute(
    const std::vector<BaseTensorSummary>& summaries,
    std::size_t                           candidate_count,
    float                                 compression_ratio,
    const index::AnnQueryContext&         query_context) noexcept {

    (void)candidate_count;
    (void)compression_ratio;
    (void)query_context;

    if (!strategy_) {
        result_.primary_target = "FALLBACK";
        result_.confidence = 0.0f;
        result_.reason = "No routing strategy available";
        return result_;
    }

    try {
        result_ = strategy_->route(
            summaries, candidate_count, compression_ratio, query_context);
        return result_;
    } catch (const std::exception& e) {
        result_.primary_target = "FALLBACK";
        result_.confidence = 0.0f;
        result_.reason = std::string("Exception: ") + e.what();

        if (error_handler_) {
            ErrorContext ctx;
            ctx.operation = "ROUTING";
            ctx.error_code = -1;
            ctx.error_message = result_.reason;
            ctx.timestamp = getCurrentTimestamp();
            ctx.is_recoverable = true;
            error_handler_->logError(ctx);
        }

        return result_;
    }
}

RoutingDecision RoutingGuard::getResultOrDefault() const noexcept {
    if (result_.confidence > 0.0f) {
        return result_;
    }

    RoutingDecision safe_default;
    safe_default.primary_target = "FALLBACK";
    safe_default.fallback_target = "ENRICHMENT";
    safe_default.confidence = 0.5f;
    safe_default.reason = "Safe default due to routing failure";
    safe_default.reason_code = "FALLBACK_DEFAULT";
    return safe_default;
}

// ============================================================================
// FallbackCompressionStrategy implementation
// ============================================================================

std::string FallbackCompressionStrategy::name() const noexcept {
    return "FALLBACK_COMPRESSION";
}

CompressionResult FallbackCompressionStrategy::compress(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    return trySequentially(data, dim, mode_sizes, config);
}

CompressionResult FallbackCompressionStrategy::compressTTTrain(
    const storage::TTTrain&   train,
    const CompressionConfig&  config) const {

    std::string failures;
    CompressionResult successful_result;
    bool has_pushed_strategy = false;
    for (const auto& strategy : strategies_) {
        has_pushed_strategy = has_pushed_strategy || static_cast<bool>(strategy);
    }
    const auto attempt = [&](ICompressionStrategy& strategy) {
        auto candidate = strategy.compressTTTrain(train, config);
        if (candidate.success && !candidate.compressed_data.empty()) {
            if (!candidate.compression_metadata.empty()) {
                candidate.compression_metadata += " ";
            }
            candidate.compression_metadata += "(via " + strategy.name() + ")";
            successful_result = std::move(candidate);
            return true;
        }

        if (!failures.empty()) {
            failures += "; ";
        }
        failures += strategy.name();
        failures += ": ";
        failures += candidate.success
            ? "reported success without a serialized payload"
            : (candidate.error_message.empty()
                   ? "reported failure without a reason"
                   : candidate.error_message);
        return false;
    };

    if (has_pushed_strategy) {
        std::size_t attempts = 0;
        for (const auto& strategy : strategies_) {
            if (!strategy) {
                continue;
            }
            if (attempts++ >= kMaxFallbackAttempts) {
                break;
            }
            if (attempt(*strategy)) {
                return successful_result;
            }
        }
    } else {
        auto strategy = CompressionFactory::create("TT_DECOMPOSITION");
        if (strategy && attempt(*strategy)) {
            return successful_result;
        }
    }

    CompressionResult result;
    result.error_message =
        "No compression strategy produced a TTTrain payload within the " +
        std::to_string(kMaxFallbackAttempts) + "-attempt limit";
    if (!failures.empty()) {
        result.error_message += ": " + failures;
    } else if (!has_pushed_strategy) {
        result.error_message += ": no configured strategy was available";
    }
    return result;
}

float FallbackCompressionStrategy::estimateRatio(
    const float*              data,
    std::size_t               dim,
    const CompressionConfig&  config) const {

    (void)data;
    (void)dim;
    (void)config;
    return 2.0f;  // Conservative estimate
}

CompressionResult FallbackCompressionStrategy::trySequentially(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    std::string failures;
    CompressionResult successful_result;
    bool has_pushed_strategy = false;
    for (const auto& strategy : strategies_) {
        has_pushed_strategy = has_pushed_strategy || static_cast<bool>(strategy);
    }
    const auto attempt = [&](ICompressionStrategy& strategy) {
        auto candidate = strategy.compress(data, dim, mode_sizes, config);
        if (candidate.success && !candidate.compressed_data.empty()) {
            if (!candidate.compression_metadata.empty()) {
                candidate.compression_metadata += " ";
            }
            candidate.compression_metadata += "(via " + strategy.name() + ")";
            successful_result = std::move(candidate);
            return true;
        }

        if (!failures.empty()) {
            failures += "; ";
        }
        failures += strategy.name();
        failures += ": ";
        failures += candidate.success
            ? "reported success without a serialized payload"
            : (candidate.error_message.empty()
                   ? "reported failure without a reason"
                   : candidate.error_message);
        return false;
    };

    if (has_pushed_strategy) {
        std::size_t attempts = 0;
        for (const auto& strategy : strategies_) {
            if (!strategy) {
                continue;
            }
            if (attempts++ >= kMaxFallbackAttempts) {
                break;
            }
            if (attempt(*strategy)) {
                return successful_result;
            }
        }
    } else {
        auto strategy = CompressionFactory::create("TT_DECOMPOSITION");
        if (strategy && attempt(*strategy)) {
            return successful_result;
        }
    }

    CompressionResult result;
    result.error_message =
        "No compression strategy produced a serialized payload within the " +
        std::to_string(kMaxFallbackAttempts) + "-attempt limit";
    if (!failures.empty()) {
        result.error_message += ": " + failures;
    } else if (!has_pushed_strategy) {
        result.error_message += ": no configured strategy was available";
    }
    return result;
}

// ============================================================================
// FallbackRoutingStrategy implementation
// ============================================================================

std::string FallbackRoutingStrategy::name() const noexcept {
    return "FALLBACK_ROUTING";
}

RoutingDecision FallbackRoutingStrategy::route(
    const std::vector<BaseTensorSummary>& summaries,
    std::size_t                           candidate_count,
    float                                 compression_ratio,
    const index::AnnQueryContext&         query_context) const {

    (void)summaries;
    (void)candidate_count;
    (void)compression_ratio;
    (void)query_context;

    return createSafeDefault(summaries);
}

bool FallbackRoutingStrategy::shouldRetryOnFailure(
    const std::string& reason,
    int                attempt_count,
    int                max_attempts) const noexcept {

    (void)reason;

    return attempt_count < max_attempts;
}

RoutingDecision FallbackRoutingStrategy::createSafeDefault(
    const std::vector<BaseTensorSummary>& summaries) const noexcept {

    (void)summaries;

    RoutingDecision decision;
    decision.primary_target = "FALLBACK";
    decision.fallback_target = "ENRICHMENT";
    decision.confidence = 0.5f;
    decision.reason = "Conservative fallback routing";
    decision.reason_code = "FALLBACK_SAFE";
    decision.priority = 50;
    decision.enable_caching = false;

    return decision;
}

// ============================================================================
// ResilienceMonitor implementation
// ============================================================================

ResilienceMetrics ResilienceMonitor::getMetrics() const noexcept {
    /**
     * @brief Lock.
     * @param[in] metrics_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    return metrics_;
}

void ResilienceMonitor::resetMetrics() noexcept {
    /**
     * @brief Lock.
     * @param[in] metrics_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    metrics_ = ResilienceMetrics();
}

void ResilienceMonitor::recordResult(
    bool               success,
    const std::string& error_message,
    double             recovery_time_ms) noexcept {

    /**
     * @brief Lock.
     * @param[in] metrics_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(metrics_mutex_);

    metrics_.total_operations++;

    if (success) {
        metrics_.successful_operations++;
    } else {
        metrics_.failed_operations++;
        metrics_.last_error_message = error_message;
        metrics_.last_error_timestamp = getCurrentTimestamp();
    }

    if (recovery_time_ms > 0.0) {
        metrics_.recovered_operations++;
        metrics_.total_error_handling_ms += recovery_time_ms;
        metrics_.avg_recovery_latency_ms = 
            metrics_.total_error_handling_ms / metrics_.recovered_operations;
    }

    if (metrics_.total_operations > 0) {
        metrics_.success_rate = 
            static_cast<float>(metrics_.successful_operations) / metrics_.total_operations;
        metrics_.recovery_rate = metrics_.failed_operations > 0 ?
            static_cast<float>(metrics_.recovered_operations) / metrics_.failed_operations :
            0.0f;
    }
}

bool ResilienceMonitor::isHealthy(float min_success_rate) const noexcept {
    /**
     * @brief Lock.
     * @param[in] metrics_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(metrics_mutex_);
    return metrics_.success_rate >= min_success_rate;
}

std::string ResilienceMonitor::getHealthStatus() const noexcept {
    /**
     * @brief Lock.
     * @param[in] metrics_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(metrics_mutex_);

    std::ostringstream oss;
    oss << "ResilienceMetrics{"
        << "total=" << metrics_.total_operations
        << " success=" << metrics_.successful_operations
        << " failed=" << metrics_.failed_operations
        << " recovered=" << metrics_.recovered_operations
        << " success_rate=" << (metrics_.success_rate * 100) << "%"
        << " recovery_rate=" << (metrics_.recovery_rate * 100) << "%"
        << " avg_recovery_ms=" << std::fixed << std::setprecision(2)
        << metrics_.avg_recovery_latency_ms << "}";

    return oss.str();
}

// ============================================================================
// Diagnostic Emission Implementations — Phase 3 Task 3.2 Unified Incidents
// ============================================================================

static void emitUnifiedDiagnostic(
    TensorIncidentClass incident_class,
    const std::string& error_code,
    const std::string& error_message,
    const std::map<std::string, std::string>& context) noexcept {
    
    try {
        // Acquire global diagnostics collector
        auto& collector = themis::observability::FieldDiagnosticsCollector::getInstance();
        
        // Construct diagnostic event
        themis::observability::DiagnosticEvent evt;
        evt.timestamp = std::chrono::system_clock::now();
        evt.failure_category = themis::observability::DiagnosticFailureCategory::RESOURCE_PRESSURE;
        evt.module_name = "tensor";
        evt.error_message = error_message;
        evt.severity_level = themis::observability::DiagnosticSeverity::FAILURE;
        evt.deployment_environment = "production";
        evt.context_data["error_code"] = error_code;
        evt.context_data["incident_class"] = incidentClassToString(incident_class);
        
        // Add context if provided
        for (const auto& [key, value] : context) {
            evt.context_data[key] = value;
        }
        
        // Emit event via collector masking path to avoid leaking PII from context.
        collector.emitWithPIIMasking(evt);
    } catch (...) {
        // Silently ignore emission failures to avoid cascading errors
        // In production, these should be logged to stderr or a fallback handler
    }
}

void emitTensorDiagnostic(
    TensorIncidentClass incident_class,
    const std::string& error_code,
    const std::string& error_message,
    const std::map<std::string, std::string>& context) noexcept {
    
    emitUnifiedDiagnostic(incident_class, error_code, error_message, context);
}

void emitFingerprintDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& adapter_key) noexcept {
    
    std::map<std::string, std::string> context;
    context["component"] = "fingerprint_graph";
    context["detail"] = detail;
    
    if (!adapter_key.empty()) {
        context["adapter_key"] = adapter_key;
    }
    
    emitTensorDiagnostic(TensorIncidentClass::FINGERPRINT, error_code, 
                         "Fingerprint graph error: " + detail, context);
}

void emitIndexDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& index_key) noexcept {
    
    std::map<std::string, std::string> context;
    context["component"] = "index_manager";
    context["detail"] = detail;
    
    if (!index_key.empty()) {
        context["index_key"] = index_key;
    }
    
    emitTensorDiagnostic(TensorIncidentClass::INDEX, error_code, 
                         "Index manager error: " + detail, context);
}

void emitBridgeDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& bridge_id) noexcept {
    
    std::map<std::string, std::string> context;
    context["component"] = "bridge_layer";
    context["detail"] = detail;
    
    if (!bridge_id.empty()) {
        context["bridge_id"] = bridge_id;
    }
    
    emitTensorDiagnostic(TensorIncidentClass::BRIDGE, error_code, 
                         "Bridge layer error: " + detail, context);
}

void emitDedupDiagnostic(
    const std::string& error_code,
    const std::string& detail,
    const std::string& dedup_id) noexcept {
    
    std::map<std::string, std::string> context;
    context["component"] = "deduplication";
    context["detail"] = detail;
    
    if (!dedup_id.empty()) {
        context["dedup_id"] = dedup_id;
    }
    
    emitTensorDiagnostic(TensorIncidentClass::DEDUP, error_code, 
                         "Deduplication error: " + detail, context);
}

} // namespace tensor
} // namespace themis
