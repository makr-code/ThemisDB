/**
 * @file i_maintenance_task_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.13
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include "maintenance/maintenance_task.h"
#include "utils/expected.h"
#include <stop_token>
#include <string>

namespace themis {
namespace maintenance {

/**
 * @brief Pluggable handler for a single maintenance task type.
 *
 * Implementations are expected to be thread-safe: the orchestrator may call
 * execute() from any thread.
 */
class IMaintenanceTaskHandler {
public:
    virtual ~IMaintenanceTaskHandler() = default;

    /**
     * @brief Execute the maintenance task.
     *
     * @param job_id    The orchestrator job identifier (for logging/tracing).
     * @param task_type The task type being executed.
     * @return Ok with a human-readable result summary string on success,
     *         or an Error on failure (the orchestrator will propagate the
     *         error message to the job's error_message field).
     */
    [[nodiscard]] virtual Result<std::string> execute(const std::string& job_id,
                                        MaintenanceTaskType task_type) = 0;

    /**
     * @brief Execute the maintenance task with cooperative cancellation.
     *
     * Handlers that perform multi-step or blocking work should override this
     * method, poll @p stop_token, and return promptly when cancellation is
     * requested. The default preserves source compatibility for handlers
     * whose underlying operation cannot be interrupted.
     *
     * @param job_id The orchestrator job identifier (for logging/tracing).
     * @param task_type The task type being executed.
     * @param stop_token Requested when the job or orchestrator is stopping.
     * @return The same result contract as execute(); no partial-effect rollback
     *         is implied by cancellation.
     */
    [[nodiscard]] virtual Result<std::string> execute(
        const std::string& job_id,
        MaintenanceTaskType task_type,
        std::stop_token stop_token)
    {
        (void)stop_token;
        return execute(job_id, task_type);
    }

    /**
     * @brief Human-readable handler name for diagnostics.
     *
     * Returned by GET /api/v1/maintenance/task-handlers.
     * Should be unique and stable across restarts (e.g. "StorageCompactionHandler").
     */
    [[nodiscard]] virtual std::string handlerName() const = 0;
};

} // namespace maintenance
} // namespace themis
