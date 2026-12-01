/**
 * @file project_lifecycle.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.3
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "projects/project_lifecycle.h"
#include <stdexcept>

#include <chrono>
#include <sstream>
#include <string>

namespace themis {
namespace projects {

namespace {

std::vector<uint8_t> toBytes(std::string_view value) {
    return {value.begin(), value.end()};
}

Status selectAuditKey(
    RocksDBWrapper::TransactionWrapper& transaction,
    const std::string& project_id,
    int64_t timestamp_ns,
    std::string& selected_key)
{
    constexpr int64_t kMaxKeyAttempts = 1024;
    for (int64_t attempt = 0; attempt < kMaxKeyAttempts; ++attempt) {
        const std::string candidate =
            "lifecycle_log:" + project_id + ":" +
            std::to_string(timestamp_ns + attempt);
        auto existing = transaction.getChecked(candidate);
        if (!existing) {
            return Status::Error(
                "failed to inspect lifecycle audit key: " +
                existing.error().context());
        }
        if (!*existing) {
            selected_key = candidate;
            return Status::OK();
        }
    }
    return Status::Error(
        "failed to select a lifecycle audit key within the bounded attempt limit");
}

} // namespace

// ─── Free helpers ─────────────────────────────────────────────────────────────

const char* projectStateToString(ProjectState state) noexcept {
    switch (state) {
        case ProjectState::CREATED:  return "created";
        case ProjectState::ACTIVE:   return "active";
        case ProjectState::ARCHIVED: return "archived";
        case ProjectState::DELETED:  return "deleted";
    }
    return "unknown";
}

std::optional<ProjectState> projectStateFromString(const std::string& s) noexcept {
    if (s == "created") {
      return ProjectState::CREATED;
    }
    if (s == "active") {
      return ProjectState::ACTIVE;
    }
    if (s == "archived") {
      return ProjectState::ARCHIVED;
    }
    if (s == "deleted") {
      return ProjectState::DELETED;
    }
    return std::nullopt;
}

// ─── ProjectStateTransition serialisation ─────────────────────────────────────

json ProjectStateTransition::toJson() const {
    return json{
        {"project_id",  project_id},
        {"from_state",  projectStateToString(from_state)},
        {"to_state",    projectStateToString(to_state)},
        {"timestamp",   timestamp},
        {"actor",       actor},
        {"reason",      reason},
    };
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), projectStateFromString(), value_or().
 */
ProjectStateTransition ProjectStateTransition::fromJson(const json& j) {
    if (!j.is_object()) {
        throw std::invalid_argument("lifecycle audit entry must be an object");
    }

    const std::string project_id = j.at("project_id").get<std::string>();
    const auto from_state =
        projectStateFromString(j.at("from_state").get<std::string>());
    const auto to_state =
        projectStateFromString(j.at("to_state").get<std::string>());
    const int64_t timestamp = j.at("timestamp").get<int64_t>();
    const std::string actor = j.at("actor").get<std::string>();

    if (project_id.empty() || !from_state || !to_state ||
        timestamp < 0) {
        throw std::invalid_argument("lifecycle audit entry violates the contract");
    }

    return {
        project_id,
        *from_state,
        *to_state,
        timestamp,
        actor,
        j.value("reason", std::string{})
    };
}

// ─── ProjectLifecycle ─────────────────────────────────────────────────────────

ProjectLifecycle::ProjectLifecycle(std::shared_ptr<RocksDBWrapper> storage)
    : storage_(std::move(storage)) {
    if (!storage_) {
        throw std::invalid_argument(
            "ProjectLifecycle: storage must not be null");
    }
}

// ── Transition table ─────────────────────────────────────────────────────────

bool ProjectLifecycle::isValidTransition(
    ProjectState from, ProjectState to) noexcept
{
    // DELETED is a terminal state — no outgoing transitions
    if (from == ProjectState::DELETED) {
      return false;
    }

    switch (to) {
        case ProjectState::ACTIVE:
            return from == ProjectState::CREATED ||
                   from == ProjectState::ARCHIVED;
        case ProjectState::ARCHIVED:
            return from == ProjectState::ACTIVE;
        case ProjectState::DELETED:
            return from == ProjectState::ACTIVE ||
                   from == ProjectState::ARCHIVED;
        default:
            return false;
    }
}

/**
 * @brief ── Low-level helper ─────────────────────────────────────────────────────────
 * @param[in] project_id Identifier of the project.
 * @param[in] to_state Input parameter.
 * @param[in] actor Input parameter.
 * @param[in] reason Input parameter.
 * @return Return value.
 */

Status ProjectLifecycle::applyTransition(
    const std::string& project_id,
    ProjectState       to_state,
    const std::string& actor,
    const std::string& reason)
{
    // ── Entry validation: enforce bounded runtime contract ─────────────────────
    if (project_id.empty())
        return Status::Error("applyTransition: project_id must not be empty");
    if (actor.empty())
        return Status::Error("applyTransition: actor must not be empty");

    const std::string state_key = "lifecycle:" + project_id;
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive()) {
        return Status::Error(
            "applyTransition: failed to begin lifecycle transaction");
    }
    if (!transaction->getForUpdate(state_key)) {
        return Status::Error(
            "applyTransition: failed to lock lifecycle state");
    }

    auto persisted_state = transaction->getChecked(state_key);
    if (!persisted_state) {
        return Status::Error(
            "applyTransition: failed to read lifecycle state: " +
            persisted_state.error().context());
    }
    if (!*persisted_state) {
        return Status::Error(
            "applyTransition: project lifecycle not found: " + project_id);
    }
    const std::string state_str((*persisted_state)->begin(),
                                (*persisted_state)->end());
    const auto current = projectStateFromString(state_str);
    if (!current.has_value())
        return Status::Error(
            "applyTransition: persisted lifecycle state is invalid: " + state_str);

    if (!isValidTransition(*current, to_state)) {
        return Status::Error(
            std::string("applyTransition: invalid transition from ") +
            projectStateToString(*current) + " to " +
            projectStateToString(to_state));
    }

    const auto now = static_cast<int64_t>(
        std::chrono::system_clock::now().time_since_epoch() /
        std::chrono::seconds(1));

    // Nanosecond-resolution key for audit log ordering
    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    ProjectStateTransition transition;
    transition.project_id  = project_id;
    transition.from_state  = *current;
    transition.to_state    = to_state;
    transition.timestamp   = now;
    transition.actor       = actor;
    transition.reason      = reason;

    std::string log_key;
    const auto key_status =
        selectAuditKey(*transaction, project_id, now_ns, log_key);
    if (!key_status.ok) {
        return Status::Error(
            "applyTransition: " + key_status.message);
    }

    if (!transaction->put(state_key, toBytes(projectStateToString(to_state))) ||
        !transaction->put(log_key, toBytes(transition.toJson().dump())) ||
        !transaction->commit()) {
        return Status::Error(
            "applyTransition: failed to atomically persist lifecycle state and audit entry");
    }

    return Status::OK();
}

/**
 * @brief ── Public API ───────────────────────────────────────────────────────────────
 * @param[in] project_id Identifier of the project.
 * @param[in] actor Input parameter.
 * @return Return value.
 */

Status ProjectLifecycle::initProject(
    const std::string& project_id,
    const std::string& actor)
{
    if (project_id.empty())
        return Status::Error("project_id must not be empty");
    if (actor.empty())
        return Status::Error("initProject: actor must not be empty");

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock lock(mutex_);

    const std::string state_key = "lifecycle:" + project_id;
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive()) {
        return Status::Error(
            "initProject: failed to begin lifecycle transaction");
    }
    if (!transaction->getForUpdate(state_key)) {
        return Status::Error("initProject: failed to lock lifecycle state");
    }
    auto existing = transaction->getChecked(state_key);
    if (!existing) {
        return Status::Error(
            "initProject: failed to read lifecycle state: " +
            existing.error().context());
    }
    if (*existing) {
        return Status::Error(
            "Lifecycle already initialised for project: " + project_id);
    }

    const auto now = static_cast<int64_t>(
        std::chrono::system_clock::now().time_since_epoch() /
        std::chrono::seconds(1));
    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    ProjectStateTransition t;
    t.project_id  = project_id;
    t.from_state  = ProjectState::CREATED; // sentinel — no prior state
    t.to_state    = ProjectState::CREATED;
    t.timestamp   = now;
    t.actor       = actor;
    t.reason      = "project initialised";

    std::string log_key;
    const auto key_status =
        selectAuditKey(*transaction, project_id, now_ns, log_key);
    if (!key_status.ok) {
        return Status::Error("initProject: " + key_status.message);
    }
    if (!transaction->put(
            state_key, toBytes(projectStateToString(ProjectState::CREATED))) ||
        !transaction->put(log_key, toBytes(t.toJson().dump())) ||
        !transaction->commit()) {
        return Status::Error(
            "initProject: failed to atomically persist lifecycle state and audit entry");
    }

    return Status::OK();
}

/**
 * @brief Activate.
 * @param[in] project_id Identifier of the project.
 * @param[in] actor Input parameter.
 * @return Return value.
 */
Status ProjectLifecycle::activate(
    const std::string& project_id,
    const std::string& actor)
{
    if (project_id.empty())
        return Status::Error("project_id must not be empty");
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock lock(mutex_);
    return applyTransition(project_id, ProjectState::ACTIVE, actor, {});
}

/**
 * @brief Archive.
 * @param[in] project_id Identifier of the project.
 * @param[in] actor Input parameter.
 * @param[in] reason Input parameter.
 * @return Return value.
 */
Status ProjectLifecycle::archive(
    const std::string& project_id,
    const std::string& actor,
    const std::string& reason)
{
    if (project_id.empty())
        return Status::Error("project_id must not be empty");
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock lock(mutex_);
    return applyTransition(project_id, ProjectState::ARCHIVED, actor, reason);
}

/**
 * @brief Delete Project.
 * @param[in] project_id Identifier of the project.
 * @param[in] actor Input parameter.
 * @return Return value.
 */
Status ProjectLifecycle::deleteProject(
    const std::string& project_id,
    const std::string& actor)
{
    if (project_id.empty())
        return Status::Error("project_id must not be empty");
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock lock(mutex_);
    return applyTransition(project_id, ProjectState::DELETED, actor, {});
}

std::optional<ProjectState> ProjectLifecycle::getState(
    const std::string& project_id) const
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(mutex_);
    std::string val = {};
    if (!storage_->get("lifecycle:" + project_id, val))
        return std::nullopt;
    return projectStateFromString(val);
}

std::vector<ProjectStateTransition> ProjectLifecycle::getAuditTrail(
    const std::string& project_id) const
{
    return getAuditTrailChecked(project_id).entries;
}

ProjectAuditTrailResult ProjectLifecycle::getAuditTrailChecked(
    const std::string& project_id) const
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lock(mutex_);
    ProjectAuditTrailResult result;
    if (project_id.empty()) {
        result.state = ProjectAuditTrailState::UNAVAILABLE;
        result.message = "getAuditTrailChecked: project_id must not be empty";
        return result;
    }

    const std::string prefix = "lifecycle_log:" + project_id + ":";
    auto scan = storage_->scanPrefixChecked(
        prefix, [&](std::string_view, std::string_view val) {
            try {
                auto entry = ProjectStateTransition::fromJson(
                    json::parse(std::string(val)));
                if (entry.project_id != project_id) {
                    throw std::invalid_argument(
                        "lifecycle audit entry has a different project_id");
                }
                if (entry.actor.empty()) {
                    ++result.unattributed_entries;
                }
                result.entries.push_back(std::move(entry));
            } catch (const std::exception &) {
                ++result.invalid_entries;
            }
            return true;
        });

    if (!scan) {
        result.state = ProjectAuditTrailState::UNAVAILABLE;
        result.message =
            "getAuditTrailChecked: failed to scan persisted audit entries: " +
            scan.error().context();
    } else if (result.invalid_entries != 0 ||
               result.unattributed_entries != 0) {
        result.state = ProjectAuditTrailState::DEGRADED;
        result.message =
            "getAuditTrailChecked: skipped " +
            std::to_string(result.invalid_entries) +
            " malformed audit entries; retained " +
            std::to_string(result.unattributed_entries) +
            " historical unattributed entries";
    }

    // Entries are already ordered by key (nanosecond timestamp suffix).
    return result;
}

} // namespace projects
} // namespace themis
