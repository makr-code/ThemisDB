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
#include <limits>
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
        auto existing = transaction.get(candidate);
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

json fencingTokenToJson(
    const ProjectLifecycleFencingToken& token,
    bool active)
{
    return {
        {"schema_version", 1},
        {"project_id", token.project_id},
        {"owner_id", token.owner_id},
        {"epoch", token.epoch},
        {"active", active}
    };
}

ProjectLifecycleFencingToken fencingTokenFromJson(const json& value) {
    if (!value.is_object()) {
        throw std::invalid_argument("project fencing token must be an object");
    }
    if (value.at("schema_version").get<uint32_t>() != 1) {
        throw std::invalid_argument("project fencing token schema is unsupported");
    }
    ProjectLifecycleFencingToken token{
        value.at("project_id").get<std::string>(),
        value.at("owner_id").get<std::string>(),
        value.at("epoch").get<uint64_t>()
    };
    if (token.project_id.empty() || token.owner_id.empty() ||
        token.epoch == 0) {
        throw std::invalid_argument("project fencing token is invalid");
    }
    return token;
}

const char* commitFailureMessage(
    RocksDBWrapper::TransactionWrapper::CommitFailureType type) noexcept
{
    using Failure =
        RocksDBWrapper::TransactionWrapper::CommitFailureType;
    switch (type) {
        case Failure::Busy: return "transaction conflict";
        case Failure::TimedOut: return "transaction lock timeout";
        case Failure::TryAgain: return "transaction retry requested";
        case Failure::CommitError: return "transaction commit error";
        case Failure::None: return "transaction commit failed";
    }
    return "transaction commit failed";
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
        {"fencing_owner", fencing_owner},
        {"fencing_epoch", fencing_epoch},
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
        j.value("reason", std::string{}),
        j.value("fencing_owner", std::string{}),
        j.value("fencing_epoch", uint64_t{0})
    };
}

// ─── ProjectLifecycle ─────────────────────────────────────────────────────────

ProjectLifecycle::ProjectLifecycle(std::shared_ptr<RocksDBWrapper> storage)
    : ProjectLifecycle(
        std::move(storage),
        ProjectLifecycleConfig{
            ProjectLifecycleCoordination::LOCAL_SINGLE_WRITER
        }) {}

ProjectLifecycle::ProjectLifecycle(
    std::shared_ptr<RocksDBWrapper> storage,
    ProjectLifecycleConfig config)
    : storage_(std::move(storage)), config_(config) {
    if (!storage_) {
        throw std::invalid_argument(
            "ProjectLifecycle: storage must not be null");
    }
    const auto invalid = config_.validate();
    if (!invalid.empty()) {
        throw std::invalid_argument(
            "ProjectLifecycle: " + invalid);
    }
}

std::string ProjectLifecycleConfig::validate() const {
    if (coordination != ProjectLifecycleCoordination::LOCAL_SINGLE_WRITER &&
        coordination != ProjectLifecycleCoordination::FENCED) {
        return "coordination value is invalid";
    }
    return {};
}

std::variant<ProjectLifecycleFencingToken, Status>
ProjectLifecycle::acquireFencingToken(
    const std::string& project_id,
    const std::string& owner_id)
{
    if (project_id.empty()) {
        return Status::Error(
            "acquireFencingToken: project_id must not be empty");
    }
    if (owner_id.empty()) {
        return Status::Error(
            "acquireFencingToken: owner_id must not be empty");
    }
    std::unique_lock lock(mutex_);
    const std::string lease_key = "lifecycle_fence:" + project_id;
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive()) {
        return Status::Error(
            "acquireFencingToken: failed to begin fencing transaction");
    }
    if (!transaction->getForUpdate(lease_key)) {
        return Status::Error(
            "acquireFencingToken: failed to lock lifecycle fence");
    }

    auto persisted = transaction->get(lease_key);
    if (!persisted) {
        return Status::Error(
            "acquireFencingToken: failed to read lifecycle fence: " +
            persisted.error().context());
    }

    ProjectLifecycleFencingToken token{
        project_id, owner_id, 1
    };
    if (*persisted) {
        try {
            const auto parsed = json::parse(std::string(
                reinterpret_cast<const char*>((*persisted)->data()),
                (*persisted)->size()));
            const auto previous = fencingTokenFromJson(parsed);
            const bool active = parsed.at("active").get<bool>();
            if (previous.project_id != project_id) {
                return Status::Error(
                    "acquireFencingToken: persisted lease project mismatch");
            }
            if (active && previous.owner_id != owner_id) {
                return Status::Error(
                    "acquireFencingToken: project lifecycle is fenced by another owner");
            }
            if (previous.epoch ==
                std::numeric_limits<uint64_t>::max()) {
                return Status::Error(
                    "acquireFencingToken: fencing epoch exhausted");
            }
            token.epoch = previous.epoch + 1;
        } catch (const std::exception& error) {
            return Status::Error(
                "acquireFencingToken: persisted lease is invalid: " +
                std::string(error.what()));
        }
    }

    if (!transaction->put(
            lease_key,
            toBytes(fencingTokenToJson(token, true).dump())) ||
        !transaction->commit()) {
        return Status::Error(
            std::string("acquireFencingToken: failed to commit lease: ") +
            commitFailureMessage(
                transaction->getLastCommitFailureType()));
    }
    return token;
}

std::variant<ProjectLifecycleFencingToken, Status>
ProjectLifecycle::forceAcquireFencingToken(
    const std::string& project_id,
    const std::string& new_owner_id,
    const std::string& reason,
    const std::string& actor)
{
    if (project_id.empty() || new_owner_id.empty() ||
        reason.empty() || actor.empty()) {
        return Status::Error(
            "forceAcquireFencingToken: project, owner, reason, and actor are required");
    }

    std::unique_lock lock(mutex_);
    const std::string lease_key = "lifecycle_fence:" + project_id;
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(lease_key)) {
        return Status::Error(
            "forceAcquireFencingToken: failed to lock lifecycle fence");
    }
    auto persisted = transaction->get(lease_key);
    if (!persisted) {
        return Status::Error(
            "forceAcquireFencingToken: failed to read lifecycle fence: " +
            persisted.error().context());
    }

    uint64_t next_epoch = 1;
    std::string previous_owner;
    if (*persisted) {
        try {
            const auto parsed = json::parse(std::string(
                reinterpret_cast<const char*>((*persisted)->data()),
                (*persisted)->size()));
            const auto previous = fencingTokenFromJson(parsed);
            (void)parsed.at("active").get<bool>();
            if (previous.project_id != project_id) {
                return Status::Error(
                    "forceAcquireFencingToken: persisted lease project mismatch");
            }
            if (previous.epoch ==
                std::numeric_limits<uint64_t>::max()) {
                return Status::Error(
                    "forceAcquireFencingToken: fencing epoch exhausted");
            }
            next_epoch = previous.epoch + 1;
            previous_owner = previous.owner_id;
        } catch (const std::exception& error) {
            return Status::Error(
                "forceAcquireFencingToken: persisted lease is invalid: " +
                std::string(error.what()));
        }
    }

    const ProjectLifecycleFencingToken token{
        project_id, new_owner_id, next_epoch
    };
    const json fence_event = {
        {"schema_version", 1},
        {"project_id", project_id},
        {"previous_owner", previous_owner},
        {"new_owner", new_owner_id},
        {"previous_epoch",
         next_epoch == 0 ? uint64_t{0} : next_epoch - 1},
        {"new_epoch", next_epoch},
        {"reason", reason},
        {"actor", actor}
    };
    const std::string event_key =
        "lifecycle_fence_log:" + project_id + ":" +
        std::to_string(next_epoch);
    if (!transaction->put(
            lease_key,
            toBytes(fencingTokenToJson(token, true).dump())) ||
        !transaction->put(event_key, toBytes(fence_event.dump())) ||
        !transaction->commit()) {
        return Status::Error(
            std::string("forceAcquireFencingToken: failed to commit fence: ") +
            commitFailureMessage(
                transaction->getLastCommitFailureType()));
    }
    return token;
}

Status ProjectLifecycle::releaseFencingToken(
    const ProjectLifecycleFencingToken& token)
{
    if (token.project_id.empty() || token.owner_id.empty() ||
        token.epoch == 0) {
        return Status::Error(
            "releaseFencingToken: token is invalid");
    }

    std::unique_lock lock(mutex_);
    const std::string lease_key =
        "lifecycle_fence:" + token.project_id;
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(lease_key)) {
        return Status::Error(
            "releaseFencingToken: failed to lock lifecycle fence");
    }
    const auto validated =
        validateFencingTokenLocked(*transaction, token);
    if (!validated.ok) {
        return validated;
    }
    if (!transaction->put(
            lease_key,
            toBytes(fencingTokenToJson(token, false).dump())) ||
        !transaction->commit()) {
        return Status::Error(
            "releaseFencingToken: failed to persist release");
    }
    return Status::OK();
}

Status ProjectLifecycle::validateFencingTokenLocked(
    RocksDBWrapper::TransactionWrapper& transaction,
    const ProjectLifecycleFencingToken& token) const
{
    if (token.project_id.empty() || token.owner_id.empty() ||
        token.epoch == 0) {
        return Status::Error("validateFencingToken: token is invalid");
    }
    const std::string lease_key =
        "lifecycle_fence:" + token.project_id;
    auto persisted = transaction.get(lease_key);
    if (!persisted) {
        return Status::Error(
            "validateFencingToken: failed to read lifecycle fence: " +
            persisted.error().context());
    }
    if (!*persisted) {
        return Status::Error(
            "validateFencingToken: no current lifecycle fence");
    }
    try {
        const auto parsed = json::parse(std::string(
            reinterpret_cast<const char*>((*persisted)->data()),
            (*persisted)->size()));
        const auto current = fencingTokenFromJson(parsed);
        const bool active = parsed.at("active").get<bool>();
        if (!active) {
            return Status::Error(
                "validateFencingToken: token has been released");
        }
        if (current.project_id != token.project_id ||
            current.owner_id != token.owner_id ||
            current.epoch != token.epoch) {
            return Status::Error(
                "validateFencingToken: token is stale");
        }
        return Status::OK();
    } catch (const std::exception& error) {
        return Status::Error(
            "validateFencingToken: persisted lease is invalid: " +
            std::string(error.what()));
    }
}

Status ProjectLifecycle::rejectActiveFenceWithoutTokenLocked(
    RocksDBWrapper::TransactionWrapper& transaction,
    const std::string& project_id) const
{
    const std::string lease_key = "lifecycle_fence:" + project_id;
    auto persisted = transaction.get(lease_key);
    if (!persisted) {
        return Status::Error(
            "rejectActiveFence: failed to read lifecycle fence: " +
            persisted.error().context());
    }
    if (!*persisted) {
        return Status::OK();
    }
    try {
        const auto parsed = json::parse(std::string(
            reinterpret_cast<const char*>((*persisted)->data()),
            (*persisted)->size()));
        (void)fencingTokenFromJson(parsed);
        if (parsed.at("active").get<bool>()) {
            return Status::Error(
                "lifecycle fence is active; a current fencing token is required");
        }
        return Status::OK();
    } catch (const std::exception& error) {
        return Status::Error(
            "persisted lifecycle fence is invalid: " +
            std::string(error.what()));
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
    const std::string& reason,
    const ProjectLifecycleFencingToken* token)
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
    if (config_.coordination ==
            ProjectLifecycleCoordination::FENCED &&
        token == nullptr) {
        return Status::Error(
            "applyTransition: fencing token is required in FENCED mode");
    }
    if (token != nullptr) {
        if (token->project_id != project_id) {
            return Status::Error(
                "applyTransition: fencing token project mismatch");
        }
        if (!transaction->getForUpdate(
                "lifecycle_fence:" + project_id)) {
            return Status::Error(
                "applyTransition: failed to lock lifecycle fence");
        }
        const auto fencing = validateFencingTokenLocked(
            *transaction, *token);
        if (!fencing.ok) {
            return fencing;
        }
    } else {
        if (!transaction->getForUpdate(
                "lifecycle_fence:" + project_id)) {
            return Status::Error(
                "applyTransition: failed to lock lifecycle fence");
        }
        const auto fence_guard =
            rejectActiveFenceWithoutTokenLocked(
                *transaction, project_id);
        if (!fence_guard.ok) {
            return fence_guard;
        }
    }
    if (!transaction->getForUpdate(state_key)) {
        return Status::Error(
            "applyTransition: failed to lock lifecycle state");
    }

    auto persisted_state = transaction->get(state_key);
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
    transition.fencing_owner = token == nullptr ? "" : token->owner_id;
    transition.fencing_epoch = token == nullptr ? 0 : token->epoch;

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
    return initProject(project_id, actor, {});
}

Status ProjectLifecycle::initProject(
    const std::string& project_id,
    const std::string& actor,
    const ProjectLifecycleFencingToken& token)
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
    const bool has_token = token.epoch != 0;
    if (config_.coordination ==
            ProjectLifecycleCoordination::FENCED &&
        !has_token) {
        return Status::Error(
            "initProject: fencing token is required in FENCED mode");
    }
    if (has_token) {
        if (token.project_id != project_id) {
            return Status::Error(
                "initProject: fencing token project mismatch");
        }
        if (!transaction->getForUpdate(
                "lifecycle_fence:" + project_id)) {
            return Status::Error(
                "initProject: failed to lock lifecycle fence");
        }
        const auto fencing =
            validateFencingTokenLocked(*transaction, token);
        if (!fencing.ok) {
            return fencing;
        }
    } else {
        if (!transaction->getForUpdate(
                "lifecycle_fence:" + project_id)) {
            return Status::Error(
                "initProject: failed to lock lifecycle fence");
        }
        const auto fence_guard =
            rejectActiveFenceWithoutTokenLocked(
                *transaction, project_id);
        if (!fence_guard.ok) {
            return fence_guard;
        }
    }
    if (!transaction->getForUpdate(state_key)) {
        return Status::Error("initProject: failed to lock lifecycle state");
    }
    auto existing = transaction->get(state_key);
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
    t.fencing_owner = has_token ? token.owner_id : "";
    t.fencing_epoch = has_token ? token.epoch : 0;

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
    if (config_.coordination ==
        ProjectLifecycleCoordination::FENCED) {
        return Status::Error(
            "activate: fencing token is required in FENCED mode");
    }
    return applyTransition(
        project_id, ProjectState::ACTIVE, actor, {}, nullptr);
}

Status ProjectLifecycle::activate(
    const std::string& project_id,
    const std::string& actor,
    const ProjectLifecycleFencingToken& token)
{
    std::unique_lock lock(mutex_);
    return applyTransition(
        project_id, ProjectState::ACTIVE, actor, {}, &token);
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
    if (config_.coordination ==
        ProjectLifecycleCoordination::FENCED) {
        return Status::Error(
            "archive: fencing token is required in FENCED mode");
    }
    return applyTransition(
        project_id, ProjectState::ARCHIVED, actor, reason, nullptr);
}

Status ProjectLifecycle::archive(
    const std::string& project_id,
    const std::string& actor,
    const std::string& reason,
    const ProjectLifecycleFencingToken& token)
{
    std::unique_lock lock(mutex_);
    return applyTransition(
        project_id, ProjectState::ARCHIVED, actor, reason, &token);
}

Status ProjectLifecycle::archive(
    const std::string& project_id,
    const std::string& actor,
    const ProjectLifecycleFencingToken& token)
{
    return archive(project_id, actor, {}, token);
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
    if (config_.coordination ==
        ProjectLifecycleCoordination::FENCED) {
        return Status::Error(
            "deleteProject: fencing token is required in FENCED mode");
    }
    return applyTransition(
        project_id, ProjectState::DELETED, actor, {}, nullptr);
}

Status ProjectLifecycle::deleteProject(
    const std::string& project_id,
    const std::string& actor,
    const ProjectLifecycleFencingToken& token)
{
    std::unique_lock lock(mutex_);
    return applyTransition(
        project_id, ProjectState::DELETED, actor, {}, &token);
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
    const auto read =
        storage_->getString("lifecycle:" + project_id);
    if (!read) {
        throw std::runtime_error(
            "ProjectLifecycle state read failed: " +
            read.error().message());
    }
    if (!read.value())
        return std::nullopt;
    return projectStateFromString(read.value().value());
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
    auto scan = storage_->scanPrefix(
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
                if (config_.coordination ==
                        ProjectLifecycleCoordination::FENCED &&
                    (entry.fencing_epoch == 0 ||
                     entry.fencing_owner.empty())) {
                    ++result.unfenced_entries;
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
               result.unattributed_entries != 0 ||
               result.unfenced_entries != 0) {
        result.state = ProjectAuditTrailState::DEGRADED;
        result.message =
            "getAuditTrailChecked: skipped " +
            std::to_string(result.invalid_entries) +
            " malformed audit entries; retained " +
            std::to_string(result.unattributed_entries) +
            " historical unattributed entries; retained " +
            std::to_string(result.unfenced_entries) +
            " unfenced entries";
    }

    // Entries are already ordered by key (nanosecond timestamp suffix).
    return result;
}

} // namespace projects
} // namespace themis
