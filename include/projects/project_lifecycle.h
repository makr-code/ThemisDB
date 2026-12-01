/**
 * @file project_lifecycle.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.3
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <nlohmann/json.hpp>
#include "projects/DocumentManager/document_manager.h"
#include "storage/rocksdb_wrapper.h"

namespace themis {
namespace projects {

using json = nlohmann::json;

// ─── Project state machine ────────────────────────────────────────────────────

/**
 * @brief Valid states in the project lifecycle.
 *
 * Allowed transitions
 * ───────────────────
 *  CREATED  → ACTIVE
 *  ACTIVE   → ARCHIVED
 *  ACTIVE   → DELETED
 *  ARCHIVED → ACTIVE   (un-archive)
 *  ARCHIVED → DELETED
 *
 * The DELETED state is terminal: no further transitions are permitted.
 */
enum class ProjectState {
    CREATED,  ///< Project was initialised but not yet activated
    ACTIVE,   ///< Project is live and accepting reads/writes
    ARCHIVED, ///< Project is read-only; data is preserved
    DELETED,  ///< Project is logically deleted (terminal state)
};

/// Human-readable name for a ProjectState value.
const char* projectStateToString(ProjectState state) noexcept;

/// Parse a state string produced by projectStateToString().
/// Returns std::nullopt for unknown strings.
std::optional<ProjectState> projectStateFromString(const std::string& s) noexcept;

// ─── Audit record ─────────────────────────────────────────────────────────────

/**
 * @brief Append-only audit log entry for a single lifecycle transition.
 *
 * Audit log entries are written atomically with the state change. The record
 * is neither tamper-evident nor an authorization decision; callers must
 * provide those controls.
 */
struct ProjectStateTransition {
    std::string  project_id;  ///< Project UUID
    ProjectState from_state;  ///< State before transition
    ProjectState to_state;    ///< State after transition
    int64_t      timestamp;   ///< Unix timestamp (seconds)
    std::string  actor;       ///< User / service that triggered the transition
    std::string  reason;      ///< Optional human-readable reason

    /**
     * @brief Serialize a validated lifecycle audit entry.
     * @return JSON object containing the state transition fields.
     */
    json toJson() const;

    /**
     * @brief Deserialize and validate a lifecycle audit entry.
     * @param j JSON object containing required transition fields.
     * @return Validated transition.
     * @throws std::exception if required fields, types, states, or timestamp
     *         are invalid. Empty actors are accepted only for historical
     *         persisted records and make a checked trail read degraded.
     */
    static ProjectStateTransition fromJson(const json& j);
};

/**
 * @brief Integrity state of a lifecycle audit-trail read.
 */
enum class ProjectAuditTrailState {
    COMPLETE,   ///< All persisted records were read and validated.
    DEGRADED,   ///< Records are missing attribution or malformed.
    UNAVAILABLE ///< Storage could not complete the audit scan.
};

/**
 * @brief Checked result for a lifecycle audit-trail read.
 *
 * @note A degraded result must not be treated as a complete security or
 *       compliance audit history. Historical actor-less records are retained
 *       for migration visibility but increment unattributed_entries.
 *       UNAVAILABLE indicates that returned records are only a partial prefix.
 */
struct ProjectAuditTrailResult {
    ProjectAuditTrailState state = ProjectAuditTrailState::COMPLETE;
    std::vector<ProjectStateTransition> entries;
    std::size_t invalid_entries = 0;
    std::size_t unattributed_entries = 0;
    std::string message;

    [[nodiscard]] bool isComplete() const noexcept {
        return state == ProjectAuditTrailState::COMPLETE;
    }

    [[nodiscard]] bool isDegraded() const noexcept {
        return state != ProjectAuditTrailState::COMPLETE;
    }
};

// ─── ProjectLifecycle ─────────────────────────────────────────────────────────

/**
 * @brief Manages atomic project state transitions with an append-only audit trail.
 *
 * State transitions are validated against the allowed transition table
 * before being committed.  Both the new state record and the audit-log
 * entry are written in one locked RocksDB transaction to ensure atomic,
 * conditional state validation and audit publication.
 *
 * RocksDB key layout
 * ──────────────────
 *  lifecycle:<project_id>              → current ProjectState (string)
 *  lifecycle_log:<project_id>:<ts_ns>  → ProjectStateTransition JSON
 *
 * All methods are thread-safe within one instance (protected by an internal
 * shared_mutex). Independent instances are not a cross-process transaction or
 * ownership boundary.
 */
class ProjectLifecycle {
public:
    /**
     * @brief Construct lifecycle management over an existing RocksDB wrapper.
     * @param storage Non-null, caller-owned storage handle. The lifecycle object
     *        retains shared ownership until destruction.
     * @throws std::invalid_argument if storage is null.
     * @note The storage handle may be closed at call time; operations then fail
     *       explicitly rather than mutating in-memory lifecycle state.
     */
    explicit ProjectLifecycle(std::shared_ptr<RocksDBWrapper> storage);
    ~ProjectLifecycle() = default;

    /**
     * @brief Initialise lifecycle tracking for a newly created project.
     *
     * Sets the initial state to CREATED and records the first audit entry.
     * Returns an error if lifecycle state already exists for the project.
     *
     * @param project_id  Project UUID.
     * @param actor       Non-empty identity of the creator.
     * @return OK only when state and the initial audit entry commit atomically;
     *         otherwise no lifecycle mutation is reported as successful.
     */
    Status initProject(
        const std::string& project_id,
        const std::string& actor
    );

    /**
     * @brief Transition a project from CREATED or ARCHIVED to ACTIVE.
     *
     * @param project_id  Project UUID.
     * @param actor       Non-empty identity of the user performing the transition.
     * @return OK for an atomically committed state and audit record; otherwise
     *         an explicit validation, storage, or transition error.
     */
    Status activate(
        const std::string& project_id,
        const std::string& actor
    );

    /**
     * @brief Transition a project from ACTIVE to ARCHIVED.
     *
     * This method records lifecycle state only; it does not itself enforce
     * read-only access on project data. The owning caller must enforce that
     * policy after observing the state.
     *
     * @param project_id  Project UUID.
     * @param actor       Non-empty identity of the user archiving the project.
     * @param reason      Optional human-readable archival reason.
     */
    Status archive(
        const std::string& project_id,
        const std::string& actor,
        const std::string& reason = {}
    );

    /**
     * @brief Transition a project to the terminal DELETED state.
     *
     * Once deleted a project cannot be recovered through this interface.
     *
     * @param project_id  Project UUID.
     * @param actor       Non-empty identity of the user deleting the project.
     */
    Status deleteProject(
        const std::string& project_id,
        const std::string& actor
    );

    /**
     * @brief Return the current state of a project.
     * @return ProjectState if found and valid, std::nullopt for a missing or
     *         malformed state record.
     */
    std::optional<ProjectState> getState(const std::string& project_id) const;

    /**
     * @brief Return the complete append-only audit trail for a project.
     *
     * Entries are ordered chronologically (oldest first). This compatibility
     * method returns any valid entries but cannot report malformed records or
     * storage scan failure; correctness-sensitive callers must use
     * getAuditTrailChecked().
     */
    std::vector<ProjectStateTransition> getAuditTrail(
        const std::string& project_id
    ) const;

    /**
     * @brief Read and validate a project lifecycle audit trail.
     * @param project_id Non-empty project identifier.
     * @return COMPLETE with every valid entry, DEGRADED with the count of
     *         malformed records, or UNAVAILABLE after a storage scan failure.
     *         Valid records observed before an UNAVAILABLE error are retained.
     * @note This method performs no retry. Callers must decide whether to
     *       block, report degradation, or initiate bounded recovery.
     */
    [[nodiscard]] ProjectAuditTrailResult getAuditTrailChecked(
        const std::string& project_id
    ) const;

private:
    std::shared_ptr<RocksDBWrapper> storage_;
    mutable std::shared_mutex       mutex_;

    /// Validate whether a transition from → to is permitted.
    static bool isValidTransition(ProjectState from, ProjectState to) noexcept;

    /// Low-level helper: write new state + audit entry in one batch.
    Status applyTransition(
        const std::string&  project_id,
        ProjectState        to_state,
        const std::string&  actor,
        const std::string&  reason
    );
};

} // namespace projects
} // namespace themis
