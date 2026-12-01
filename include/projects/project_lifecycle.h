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

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <variant>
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
    std::string  fencing_owner; ///< Fenced writer identity, empty for local mode
    uint64_t     fencing_epoch = 0; ///< Fencing generation, zero for local mode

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
 *       for migration visibility but increment unattributed_entries. In FENCED
 *       mode, local or incomplete fencing evidence increments unfenced_entries.
 *       UNAVAILABLE indicates that returned records are only a partial prefix.
 */
struct ProjectAuditTrailResult {
    ProjectAuditTrailState state = ProjectAuditTrailState::COMPLETE;
    std::vector<ProjectStateTransition> entries;
    std::size_t invalid_entries = 0;
    std::size_t unattributed_entries = 0;
    std::size_t unfenced_entries = 0;
    std::string message;

    [[nodiscard]] bool isComplete() const noexcept {
        return state == ProjectAuditTrailState::COMPLETE;
    }

    [[nodiscard]] bool isDegraded() const noexcept {
        return state != ProjectAuditTrailState::COMPLETE;
    }
};

/**
 * @brief Coordination policy for lifecycle mutations.
 */
enum class ProjectLifecycleCoordination {
    LOCAL_SINGLE_WRITER, ///< Compatibility mode for one owning process.
    FENCED               ///< Require a current persisted fencing token.
};

/**
 * @brief Lifecycle coordination configuration.
 */
struct ProjectLifecycleConfig {
    ProjectLifecycleCoordination coordination =
        ProjectLifecycleCoordination::FENCED;

    /**
     * @brief Validate coordination limits.
     * @return Empty on success; otherwise the invalid configuration reason.
     */
    [[nodiscard]] std::string validate() const;
};

/**
 * @brief Epoch credential authorizing one project lifecycle writer.
 *
 * Tokens must be acquired through ProjectLifecycle::acquireFencingToken().
 * Each token becomes stale after release or an explicit forced acquisition.
 */
struct ProjectLifecycleFencingToken {
    std::string project_id;
    std::string owner_id;
    uint64_t epoch = 0;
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
 *  lifecycle_fence:<project_id>         → owner, epoch, active JSON
 *
 * All methods are thread-safe within one instance. FENCED mutations also lock
 * the persisted lease key in the same transaction as the lifecycle state,
 * fencing stale owners that share the same authoritative RocksDB store.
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

    /**
     * @brief Construct lifecycle management with explicit coordination policy.
     * @param storage Non-null, caller-owned storage handle.
     * @param config FENCED for multi-manager ownership; the legacy constructor
     *        selects LOCAL_SINGLE_WRITER for compatibility.
     * @throws std::invalid_argument for null storage or invalid configuration.
     */
    ProjectLifecycle(
        std::shared_ptr<RocksDBWrapper> storage,
        ProjectLifecycleConfig config);
    ~ProjectLifecycle() = default;

    /**
     * @brief Acquire a fresh project-scoped fencing token.
     * @param project_id Non-empty project identifier.
     * @param owner_id Stable, non-empty process/service owner identity.
     * The lease has no wall-clock expiry: it remains active until release or an
     * explicit forced fencing transition.
     * @return Current token on grant, or an explicit Status error when held,
     *         storage fails, or the lease is corrupt.
     * @note This performs one bounded transaction and no retry.
     * @note Every same-owner acquisition advances the epoch, fencing any
     *       duplicate/restarted process that retained the previous token.
     */
    [[nodiscard]] std::variant<ProjectLifecycleFencingToken, Status>
    acquireFencingToken(
        const std::string& project_id,
        const std::string& owner_id);

    /**
     * @brief Forcibly supersede the current owner with a new fencing epoch.
     * @param project_id Non-empty project identifier.
     * @param new_owner_id Stable, non-empty replacement process/service owner.
     * @param reason Non-empty operational reason persisted with the fence.
     * @param actor Non-empty authenticated administrative identity.
     * @return New token; the previous token is stale immediately on commit.
     * @note This is an explicit administrative action, not an automatic retry
     *       or clock-based lease takeover. The caller owns authorization.
     */
    [[nodiscard]] std::variant<ProjectLifecycleFencingToken, Status>
    forceAcquireFencingToken(
        const std::string& project_id,
        const std::string& new_owner_id,
        const std::string& reason,
        const std::string& actor);

    /**
     * @brief Release a project fencing token.
     * @param token Previously acquired token.
     * @return OK only when the token is still current; otherwise error.
     */
    [[nodiscard]] Status releaseFencingToken(
        const ProjectLifecycleFencingToken& token);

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

    /// @copydoc initProject(const std::string&,const std::string&)
    /// @param token Current token required in FENCED mode.
    Status initProject(
        const std::string& project_id,
        const std::string& actor,
        const ProjectLifecycleFencingToken& token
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

    /// @copydoc activate(const std::string&,const std::string&)
    /// @param token Current token required in FENCED mode.
    Status activate(
        const std::string& project_id,
        const std::string& actor,
        const ProjectLifecycleFencingToken& token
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

    /// @copydoc archive(const std::string&,const std::string&,const std::string&)
    /// @param token Current token required in FENCED mode.
    Status archive(
        const std::string& project_id,
        const std::string& actor,
        const std::string& reason,
        const ProjectLifecycleFencingToken& token
    );

    /// @brief Archive with the current token and an empty reason.
    Status archive(
        const std::string& project_id,
        const std::string& actor,
        const ProjectLifecycleFencingToken& token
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

    /// @copydoc deleteProject(const std::string&,const std::string&)
    /// @param token Current token required in FENCED mode.
    Status deleteProject(
        const std::string& project_id,
        const std::string& actor,
        const ProjectLifecycleFencingToken& token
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
    ProjectLifecycleConfig config_;
    mutable std::shared_mutex       mutex_;

    /// Validate whether a transition from → to is permitted.
    static bool isValidTransition(ProjectState from, ProjectState to) noexcept;

    /// Low-level helper: write new state + audit entry in one batch.
    Status applyTransition(
        const std::string&  project_id,
        ProjectState        to_state,
        const std::string&  actor,
        const std::string&  reason,
        const ProjectLifecycleFencingToken* token
    );

    Status validateConfiguration() const;
    Status validateFencingTokenLocked(
        RocksDBWrapper::TransactionWrapper& transaction,
        const ProjectLifecycleFencingToken& token) const;
    Status rejectActiveFenceWithoutTokenLocked(
        RocksDBWrapper::TransactionWrapper& transaction,
        const std::string& project_id) const;
};

} // namespace projects
} // namespace themis
