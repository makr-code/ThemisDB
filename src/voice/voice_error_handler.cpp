/**
 * @file voice_error_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.42
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "voice/voice_error_handler.h"
#include <chrono>
#include <cmath>
#include <thread>
#include <sstream>
#include <spdlog/spdlog.h>

namespace themis { namespace voice {

/**
 * @brief ---- Free functions ----
 * @param[in] code Input parameter.
 * @return Return value.
 * @details Implements errorCodeToString without additional internal calls.
 */

std::string errorCodeToString(VoiceErrorCode code) {
    switch (code) {
        case VoiceErrorCode::NONE:                  return "NONE";
        case VoiceErrorCode::INITIALIZATION_FAILED: return "INITIALIZATION_FAILED";
        case VoiceErrorCode::MODEL_NOT_LOADED:      return "MODEL_NOT_LOADED";
        case VoiceErrorCode::AUDIO_PROCESSING_FAILED: return "AUDIO_PROCESSING_FAILED";
        case VoiceErrorCode::STT_FAILED:            return "STT_FAILED";
        case VoiceErrorCode::TTS_FAILED:            return "TTS_FAILED";
        case VoiceErrorCode::LLM_FAILED:            return "LLM_FAILED";
        case VoiceErrorCode::SESSION_NOT_FOUND:     return "SESSION_NOT_FOUND";
        case VoiceErrorCode::SESSION_EXPIRED:       return "SESSION_EXPIRED";
        case VoiceErrorCode::CONSENT_MISSING:       return "CONSENT_MISSING";
        case VoiceErrorCode::RATE_LIMIT_EXCEEDED:   return "RATE_LIMIT_EXCEEDED";
        case VoiceErrorCode::NETWORK_ERROR:         return "NETWORK_ERROR";
        case VoiceErrorCode::TIMEOUT:               return "TIMEOUT";
        case VoiceErrorCode::STORAGE_FAILED:        return "STORAGE_FAILED";
        case VoiceErrorCode::SECURITY_VIOLATION:    return "SECURITY_VIOLATION";
        default:                                    return "UNKNOWN";
    }
}

/**
 * @brief Circuit State To String.
 * @param[in] state Input parameter.
 * @return Return value.
 * @details Implements circuitStateToString without additional internal calls.
 */
std::string circuitStateToString(CircuitState state) {
    switch (state) {
        case CircuitState::CLOSED:    return "CLOSED";
        case CircuitState::OPEN:      return "OPEN";
        case CircuitState::HALF_OPEN: return "HALF_OPEN";
        default:                      return "UNKNOWN";
    }
}

// ---- VoiceException ----

VoiceException::VoiceException(VoiceErrorCode code, const std::string& message)
    : std::runtime_error(message), code_(code) {}

// ---- VoiceCircuitBreaker ----

VoiceCircuitBreaker::VoiceCircuitBreaker(const std::string& name, const CircuitBreakerConfig& config)
    : name_(name), config_(config) {
    if (name_.empty()) {
        throw std::invalid_argument("circuit breaker name must not be empty");
    }
    if (config_.failure_threshold == 0 || config_.success_threshold == 0) {
        throw std::invalid_argument("circuit breaker thresholds must be greater than zero");
    }
    if (config_.open_duration_ms < 0 || config_.half_open_probe_interval_ms < 0) {
        throw std::invalid_argument("circuit breaker durations must not be negative");
    }
}

int64_t VoiceCircuitBreaker::nowMs() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

/**
 * @brief Can Call.
 * @return True when the operation succeeds.
 * @details Calls: lock(), nowMs().
 */
bool VoiceCircuitBreaker::canCall() {
    std::lock_guard<std::mutex> lock(mutex_);
    switch (state_) {
        case CircuitState::CLOSED:
            ++total_calls_;
            return true;

        case CircuitState::OPEN: {
            // Check if open duration has passed -> transition to HALF_OPEN
            int64_t now = nowMs();
            if (now - last_state_change_ms_ >= config_.open_duration_ms) {
                state_ = CircuitState::HALF_OPEN;
                success_count_ = 0;
                half_open_probe_in_flight_ = true;
                last_state_change_ms_ = now;
                ++total_calls_;
                return true;
            }
            ++rejected_calls_;
            return false;
        }

        case CircuitState::HALF_OPEN:
            if (half_open_probe_in_flight_) {
                ++rejected_calls_;
                return false;
            }
            if (nowMs() - last_state_change_ms_ < config_.half_open_probe_interval_ms) {
                ++rejected_calls_;
                return false;
            }
            half_open_probe_in_flight_ = true;
            last_state_change_ms_ = nowMs();
            ++total_calls_;
            return true;
         
        default:
            return false;
    }
}

/**
 * @brief Record Success.
 * @details Calls: lock(), nowMs().
 */
void VoiceCircuitBreaker::recordSuccess() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++successful_calls_;
    if (state_ == CircuitState::HALF_OPEN) {
        ++success_count_;
        half_open_probe_in_flight_ = false;
        if (success_count_ >= config_.success_threshold) {
            state_ = CircuitState::CLOSED;
            failure_count_ = 0;
            success_count_ = 0;
            last_state_change_ms_ = nowMs();
        }
    } else if (state_ == CircuitState::CLOSED) {
        failure_count_ = 0;
    }
}

/**
 * @brief Record Failure.
 * @details Calls: lock(), nowMs().
 */
void VoiceCircuitBreaker::recordFailure() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++failure_count_;
    last_failure_time_ms_ = nowMs();

    if (state_ == CircuitState::CLOSED) {
        if (failure_count_ >= config_.failure_threshold) {
            state_ = CircuitState::OPEN;
            last_state_change_ms_ = nowMs();
        }
    } else if (state_ == CircuitState::HALF_OPEN) {
        state_ = CircuitState::OPEN;
        half_open_probe_in_flight_ = false;
        last_state_change_ms_ = nowMs();
        success_count_ = 0;
    }
}

/**
 * @brief Reset the modification detection flag.
 * @details Calls: lock().
 */
void VoiceCircuitBreaker::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = CircuitState::CLOSED;
    failure_count_ = 0;
    success_count_ = 0;
    half_open_probe_in_flight_ = false;
    last_failure_time_ms_ = 0;
    last_state_change_ms_ = 0;
}

CircuitState VoiceCircuitBreaker::getState() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

json VoiceCircuitBreaker::getStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    json stats;
    stats["name"]           = name_;
    stats["state"]          = circuitStateToString(state_);
    stats["failure_count"]  = failure_count_;
    stats["success_count"]  = success_count_;
    stats["total_calls"]    = total_calls_;
    stats["successful_calls"] = successful_calls_;
    stats["rejected_calls"] = rejected_calls_;
    stats["half_open_probe_in_flight"] = half_open_probe_in_flight_;
    return stats;
}

// ---- VoiceRetryHandler ----

VoiceRetryHandler::VoiceRetryHandler(const RetryConfig& config)
    : config_(config) {
    if (config_.max_attempts == 0) {
        throw std::invalid_argument("max_attempts must be greater than zero");
    }
    if (config_.initial_delay_ms < 0 || config_.max_delay_ms < 0) {
        throw std::invalid_argument("retry delays must not be negative");
    }
    if (config_.max_delay_ms < config_.initial_delay_ms) {
        throw std::invalid_argument("max_delay_ms must be at least initial_delay_ms");
    }
    if (!std::isfinite(config_.backoff_multiplier) || config_.backoff_multiplier < 1.0f) {
        throw std::invalid_argument("backoff_multiplier must be finite and at least 1");
    }
}

void VoiceRetryHandler::sleepMs(int64_t ms) const {
    if (ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
}

json VoiceRetryHandler::getStats() const {
    json stats;
    stats["total_retries"]  = total_retries_.load();
    stats["total_failures"] = total_failures_.load();
    return stats;
}

/**
 * @brief ---- VoiceFallbackStrategy ----
 * @param[in] error_context Input parameter.
 * @return Return value.
 */

VoiceFallbackStrategy::FallbackResult VoiceFallbackStrategy::sttFallback(
    const std::string& error_context)
{
    FallbackResult res;
    res.used_fallback  = true;
    res.fallback_type  = "stt_empty_transcript";
    res.result         = "";
    return res;
}

/**
 * @brief Tts Fallback.
 * @param[in] error_context Input parameter.
 * @return Return value.
 */
VoiceFallbackStrategy::FallbackResult VoiceFallbackStrategy::ttsFallback(
    const std::string& error_context)
{
    FallbackResult res;
    res.used_fallback  = true;
    res.fallback_type  = "tts_silent_audio";
    res.result         = "";
    return res;
}

/**
 * @brief Llm Fallback.
 * @param[in] param Input parameter.
 * @return Return value.
 */
VoiceFallbackStrategy::FallbackResult VoiceFallbackStrategy::llmFallback(
    const std::string& /*user_input*/)
{
    FallbackResult res;
    res.used_fallback  = true;
    res.fallback_type  = "llm_canned_response";
    res.result         = "I'm sorry, I'm having trouble processing your request right now. Please try again later.";
    return res;
}

/**
 * @brief Session Fallback.
 * @param[in] session_id Identifier of the session.
 * @return Return value.
 */
VoiceFallbackStrategy::FallbackResult VoiceFallbackStrategy::sessionFallback(
    const std::string& session_id)
{
    FallbackResult res;
    res.used_fallback  = true;
    res.fallback_type  = "temporary_session";
    res.result         = "temp_" + session_id;
    return res;
}

// ---- VoiceErrorHandler ----

VoiceErrorHandler::VoiceErrorHandler()
    : stt_circuit_("stt")
    , tts_circuit_("tts")
    , llm_circuit_("llm")
    , storage_circuit_("storage")
{}

/**
 * @brief Stt Circuit.
 * @return Return value.
 * @details Implements sttCircuit without additional internal calls.
 */
VoiceCircuitBreaker& VoiceErrorHandler::sttCircuit()     { return stt_circuit_; }
/**
 * @brief Tts Circuit.
 * @return Return value.
 * @details Implements ttsCircuit without additional internal calls.
 */
VoiceCircuitBreaker& VoiceErrorHandler::ttsCircuit()     { return tts_circuit_; }
/**
 * @brief Llm Circuit.
 * @return Return value.
 * @details Implements llmCircuit without additional internal calls.
 */
VoiceCircuitBreaker& VoiceErrorHandler::llmCircuit()     { return llm_circuit_; }
/**
 * @brief Storage Circuit.
 * @return Return value.
 * @details Implements storageCircuit without additional internal calls.
 */
VoiceCircuitBreaker& VoiceErrorHandler::storageCircuit() { return storage_circuit_; }
/**
 * @brief Get Retry Handler.
 * @return Return value.
 * @details Implements getRetryHandler without additional internal calls.
 */
VoiceRetryHandler&   VoiceErrorHandler::getRetryHandler(){ return retry_handler_; }

/**
 * @brief Handle Error.
 * @param[in] code Input parameter.
 * @param[in] context Input parameter.
 * @param[in] details Input parameter.
 * @return Return value.
 */
json VoiceErrorHandler::handleError(
    VoiceErrorCode code, const std::string& context, const std::string& details)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    ++total_errors_;

    json report;
    report["error_code"]      = errorCodeToString(code);
    report["context"]         = context;
    report["details"]         = details;
    report["total_errors"]    = total_errors_;

    // Suggest recovery action
    switch (code) {
        case VoiceErrorCode::SESSION_NOT_FOUND:
        [[fallthrough]];
        case VoiceErrorCode::SESSION_EXPIRED:
            report["recovery_action"] = "create_new_session";
            break;
        case VoiceErrorCode::CONSENT_MISSING:
            report["recovery_action"] = "request_consent";
            break;
        case VoiceErrorCode::RATE_LIMIT_EXCEEDED:
            report["recovery_action"] = "backoff_and_retry";
            break;
        case VoiceErrorCode::NETWORK_ERROR:
        [[fallthrough]];
        case VoiceErrorCode::TIMEOUT:
            report["recovery_action"] = "retry_with_backoff";
            break;
        case VoiceErrorCode::MODEL_NOT_LOADED:
            report["recovery_action"] = "reload_model";
            break;
        default:
            report["recovery_action"] = "log_and_continue";
            break;
    }

    return report;
}

bool VoiceErrorHandler::isSystemHealthy() const {
    return stt_circuit_.getState()     != CircuitState::OPEN &&
           tts_circuit_.getState()     != CircuitState::OPEN &&
           llm_circuit_.getState()     != CircuitState::OPEN &&
           storage_circuit_.getState() != CircuitState::OPEN;
}

json VoiceErrorHandler::getHealthStatus() const {
    json status;
    status["healthy"]          = isSystemHealthy();
    status["stt_circuit"]      = stt_circuit_.getStats();
    status["tts_circuit"]      = tts_circuit_.getStats();
    status["llm_circuit"]      = llm_circuit_.getStats();
    status["storage_circuit"]  = storage_circuit_.getStats();
    status["retry_stats"]      = retry_handler_.getStats();
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        status["total_errors"] = total_errors_;
    }
    return status;
}

/**
 * @brief ============================================================================ Phase 3: Error Context with Diagnostics and Audit Trail ============================================================================
 * @param[in] ctx Input parameter.
 * @return Return value.
 * @details Calls: toJson().
 */

json VoiceErrorHandler::createErrorContext(const ErrorContext& ctx) {
    // Phase 3.7: Structured error context with no sensitive data
    return ctx.toJson();
}

/**
 * @brief Log Error With Context.
 * @param[in] ctx Input parameter.
 * @details Calls: toJson(), spdlog::error(), dump(), lock().
 */
void VoiceErrorHandler::logErrorWithContext(const ErrorContext& ctx) {
    // Phase 3.7: Log error context without sensitive data (credentials masked)
    json log_entry = ctx.toJson();
    
    // Ensure sensitive fields are not logged
    log_entry["auth_token_masked"] = "[REDACTED]";
    
    // Use structured logging
    spdlog::error("VoiceError: {}", log_entry.dump());
    
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++total_errors_;
    }
}

}} // namespace themis::voice
