/**
 * @file audit_startup.h
 * @brief Startup identity checks for required host audit consumers.
 */
#pragma once

#include <memory>
#include <stdexcept>

#include "server/host_readiness.h"

namespace themis::utils {
class AuditLogger;
}

namespace themis::server::detail {

/**
 * @brief Return the authoritative host logger required by retention startup.
 * @throws std::runtime_error when retention cannot consume the exact host identity.
 * @note This check intentionally has no fallback logger.
 */
inline std::shared_ptr<themis::utils::AuditLogger>
requireRetentionAuditIdentity(
    const std::shared_ptr<themis::utils::AuditLogger>& host_logger,
    const std::shared_ptr<themis::utils::AuditLogger>& consumer_logger,
    HostReadiness& readiness) {
    if (!host_logger) {
        readiness.reportFailed(
            "worker.retention", "Required host audit logger is unavailable");
        throw std::runtime_error(
            "Retention requires the host audit logger");
    }
    if (consumer_logger != host_logger) {
        readiness.reportFailed(
            "worker.retention",
            "Retention audit logger identity differs from the host logger");
        throw std::runtime_error(
            "Retention must consume the authoritative host audit logger");
    }
    return host_logger;
}

} // namespace themis::server::detail
