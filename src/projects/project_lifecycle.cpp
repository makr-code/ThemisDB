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

RocksDBWrapper::KeyValuePair makePair(std::string key, std::string_view value) {
    return {std::move(key), toBytes(value)};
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
        timestamp < 0 || actor.empty()) {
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

    // Read current state (already held under unique_lock by callers)
    std::string state_str = {};
    std::optional<ProjectState> current = {};

    if (storage_->get("lifecycle:" + project_id, state_str))
        current = projectStateFromString(state_str);

    if (!current.has_value())
        return Status::Error("applyTransition: project lifecycle not found: " + project_id);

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

    const std::string log_key =
        "lifecycle_log:" + project_id + ":" +
        std::to_string(now_ns);

    const std::vector<RocksDBWrapper::KeyValuePair> writes = {
        makePair("lifecycle:" + project_id, projectStateToString(to_state)),
        makePair(log_key, transition.toJson().dump())
    };
    if (!storage_->putBatch(writes)) {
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
    std::string existing = {};
    if (storage_->get(state_key, existing))
        return Status::Error(
            "Lifecycle already initialised for project: " + project_id);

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

    const std::vector<RocksDBWrapper::KeyValuePair> writes = {
        makePair(state_key, projectStateToString(ProjectState::CREATED)),
        makePair(
            "lifecycle_log:" + project_id + ":" + std::to_string(now_ns),
            t.toJson().dump())
    };
    if (!storage_->putBatch(writes)) {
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
    } else if (result.invalid_entries != 0) {
        result.state = ProjectAuditTrailState::DEGRADED;
        result.message = "getAuditTrailChecked: skipped " +
            std::to_string(result.invalid_entries) +
            " malformed audit entries";
    }

    // Entries are already ordered by key (nanosecond timestamp suffix).
    return result;
}

} // namespace projects
} // namespace themis
