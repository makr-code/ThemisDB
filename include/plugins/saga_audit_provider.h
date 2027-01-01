#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>

namespace themis::plugins {

inline constexpr std::uint32_t kSagaAuditProviderContractVersion = 1;

/**
 * @brief Stable HTTP publication result returned by a SAGA audit provider.
 * @note The host publishes a valid final `status_code` and non-empty JSON
 *       object `body` exactly after route authentication and authorization.
 *       Success responses are 2xx except 204/205 and must not contain `error`;
 *       failure responses are 4xx/5xx and must contain `error`.
 *       Informational, redirect, bodyless, and status/body-mismatched outcomes
 *       are rejected. The provider owns persistence, integrity checks,
 *       signing, and lifecycle.
 */
struct SagaAuditHttpResult {
    unsigned status_code;
    nlohmann::json body;
};

/**
 * @brief Public provider boundary for the external SAGA audit plugin.
 *
 * Implementations own all SAGA logger, persistence, verification, and handler
 * lifetime. A caller registers exactly one provider before server publication.
 * `HttpServer` performs the route scope gates and does not construct or fall
 * back to an in-tree implementation.
 *
 * Implementations must be safe for concurrent HTTP requests and must distinguish
 * unavailable history, empty history, missing batches/data, invalid metadata,
 * integrity failure, and persistence/flush failure through status and JSON.
 */
class ISagaAuditProvider {
public:
    virtual ~ISagaAuditProvider() = default;

    [[nodiscard]] virtual std::uint32_t contractVersion() const noexcept = 0;
    [[nodiscard]] virtual SagaAuditHttpResult listBatches() = 0;
    [[nodiscard]] virtual SagaAuditHttpResult getBatchDetail(
        const std::string& batch_id) = 0;
    [[nodiscard]] virtual SagaAuditHttpResult verifyBatch(
        const std::string& batch_id) = 0;
    [[nodiscard]] virtual SagaAuditHttpResult flushCurrentBatch() = 0;
};

} // namespace themis::plugins
