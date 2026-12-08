/**
 * @file policy_engine.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/policy_engine.h"
#include <algorithm>
#include <stdexcept>
#include <limits>
#include "utils/audit_logger.h"
#include "utils/logger.h"
#include "observability/metrics_collector.h"
#include <ctime>
#include <fstream>
#include <filesystem>
#include <yaml-cpp/yaml.h>

namespace themis {

using json = nlohmann::json;

/**
 * @brief Starts with.
 * @param[in] s Input parameter.
 * @param[in] prefix Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), std::equal(), begin(), end().
 */
static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size()
           && std::equal(prefix.begin(), prefix.end(), s.begin());
}

// Emit a POLICY_UPDATED audit event if a logger is attached.
// Called while the policy mutex is NOT held so the logger can take its own locks.
static void emitPolicyAudit(utils::AuditLogger* logger,
                             const std::string& action,
                             const std::string& policy_id,
                             const std::string& detail = {}) {
    if (!logger) {
      return;
    }
    nlohmann::json meta;
    meta["action"]    = action;
    meta["policy_id"] = policy_id;
    if (!detail.empty()) {
      meta["detail"] = detail;
    }
    logger->logSecurityEvent(utils::SecurityEventType::POLICY_UPDATED,
                             "policy_engine",   // user / source
                             "policy/" + policy_id,
                             meta);
}

/**
 * @brief Load From File.
 * @param[in] path Input parameter.
 * @param[in,out] err Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), compare(), ends_with(), YAML::LoadFile(), insert(), push_back(), THEMIS_WARN(), IsSequence().
 */
bool PolicyEngine::loadFromFile(const std::string& path, std::string* err) {
    try {
        auto ends_with = [](const std::string& s, const std::string& suffix) {
            return s.size() >= suffix.size()
                   && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
        };

        std::vector<Policy> loaded;

        if (ends_with(path, ".yaml") || ends_with(path, ".yml")) {
            // YAML parsing
            YAML::Node root = YAML::LoadFile(path);
            auto parse_policy_node = [&]([[maybe_unused]] const YAML::Node& n) -> std::optional<Policy> {
                try {
                    Policy p = {};
                    if (n["id"]) {
                      p.id = n["id"].as<std::string>("");
                    }
                    if (n["name"]) {
                      p.name = n["name"].as<std::string>("");
                    }
                    if (n["subjects"]) {
                        for (const auto& s : n["subjects"]) {
                          p.subjects.insert(s.as<std::string>());
                        }
                    }
                    if (n["actions"]) {
                        for (const auto& a : n["actions"]) {
                          p.actions.insert(a.as<std::string>());
                        }
                    }
                    if (n["resources"]) {
                        for (const auto& r : n["resources"]) {
                          p.resources.push_back(r.as<std::string>());
                        }
                    }
                    if (n["effect"]) {
                        auto eff = n["effect"].as<std::string>("allow");
                        p.effect_allow = (eff == "allow");
                    } else {
                        p.effect_allow = true;
                    }
                    if (n["allowed_ip_prefixes"]) {
                        for (const auto& ip : n["allowed_ip_prefixes"]) {
                          p.allowed_ip_prefixes.push_back(ip.as<std::string>());
                        }
                    }
                    if (n["time_window_utc_hours_start"]) {
                      p.time_window_utc_hours_start = n["time_window_utc_hours_start"].as<int>(-1);
                    }
                    if (n["time_window_utc_hours_end"]) {
                      p.time_window_utc_hours_end   = n["time_window_utc_hours_end"].as<int>(-1);
                    }
                    if (n["allowed_user_agent_patterns"]) {
                        for (const auto& ua : n["allowed_user_agent_patterns"]) {
                          p.allowed_user_agent_patterns.push_back(ua.as<std::string>());
                        }
                    }
                    return p;
                } catch (...) {
                    THEMIS_WARN("policy_engine: unhandled exception caught");
                    return std::nullopt;
                }
            };

            if (root.IsSequence()) {
                for (const auto& item : root) {
                    auto p = parse_policy_node(item);
                    if (p) {
                      loaded.push_back(std::move(*p));
                    }
                }
            } else if (root.IsMap() && root["policies"]) {
                const auto& arr = root["policies"];
                if (arr && arr.IsSequence()) {
                    for (const auto& item : arr) {
                        auto p = parse_policy_node(item);
                        if (p) {
                          loaded.push_back(std::move(*p));
                        }
                    }
                }
            } else {
                if (err) *err = "unsupported YAML structure (expect sequence or {policies: [...]})";
                return false;
            }
        } else {
            // JSON parsing
            std::ifstream f(path);
            if (!f) {
                if (err) {
                  *err = "cannot open policies file";
                }
                return false;
            }
            json j; f >> j;
            if (j.is_array()) {
                for (const auto& pj : j) {
                    auto p = fromJson(pj);
                    if (p) {
                      loaded.push_back(std::move(*p));
                    }
                }
            } else if (j.is_object() && j.contains("policies")) {
                for (const auto& pj : j["policies"]) {
                    auto p = fromJson(pj);
                    if (p) {
                      loaded.push_back(std::move(*p));
                    }
                }
            }
        }

        setPolicies(std::move(loaded));
        // Remember path and file mtime for hot-reload
        loaded_file_path_ = path;
        try {
            auto mtime = std::filesystem::last_write_time(path);
            last_loaded_mtime_ = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                mtime - decltype(mtime)::clock::now() + std::chrono::system_clock::now());
        } catch (...) {
            THEMIS_WARN("policy_engine: unhandled exception caught");
            last_loaded_mtime_ = std::chrono::system_clock::now();
        }
        return true;
    } catch (const std::exception& e) {
        if (err) {
          *err = e.what();
        }
        return false;
    }
}

bool PolicyEngine::saveToFile(const std::string& path, std::string* err) const {
    try {
        json out = json::array();
        auto list = listPolicies();
        for (const auto& p : list) {
          out.push_back(toJson(p));
        }
        /**
         * @brief F.
         * @param[in] path Input parameter.
         * @return Return value.
         */
        std::ofstream f(path);
        if (!f) { if (err) *err = "cannot write policies file"; return false; }
        f << out.dump(2);
        return true;
    } catch (const std::exception& e) {
        if (err) {
          *err = e.what();
        }
        return false;
    }
}

/**
 * @brief Reload If Changed.
 * @param[in,out] err Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), empty(), std::filesystem::last_write_time(), clock::now(), std::chrono::system_clock::now(), std::string(), what(), loadFromFile().
 */
bool PolicyEngine::reloadIfChanged(std::string* err) {
    // Fast read of the stored path under the lock
    std::string path = {};
    std::chrono::system_clock::time_point last_mtime;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        path       = loaded_file_path_;
        last_mtime = last_loaded_mtime_;
    }

    if (path.empty()) {
        // No file was ever loaded – nothing to do
        return true;
    }

    // Check modification time without holding the policy lock
    std::chrono::system_clock::time_point current_mtime;
    try {
        auto ft = std::filesystem::last_write_time(path);
        current_mtime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            ft - decltype(ft)::clock::now() + std::chrono::system_clock::now());
    } catch (const std::exception& e) {
        if (err) {
          *err = std::string("stat failed: ") + e.what();
        }
        return false;
    }

    if (current_mtime <= last_mtime) {
        return true;  // File unchanged
    }

    // File has changed – reload
    return loadFromFile(path, err);
}

/**
 * @brief Set Policies.
 * @param[in] policies Input parameter.
 * @details Calls: size(), lock(), std::move(), emitPolicyAudit(), std::to_string().
 */
void PolicyEngine::setPolicies(std::vector<Policy> policies) {
    utils::AuditLogger* logger = nullptr;
    size_t count = policies.size();
    {
        std::unique_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
        std::lock_guard<std::mutex> lock(mutex_);
        policies_ = std::move(policies);
        ++policy_generation_;
        logger = audit_logger_;
    }
    emitPolicyAudit(logger, "set_all",
                    "(bulk)",
                    "replaced all policies, new count=" + std::to_string(count));
}

/**
 * @brief Add Policy.
 * @param[in] p Input parameter.
 * @throws std::length_error if an error occurs.
 * @details Calls: lock(), size(), std::to_string(), push_back(), emitPolicyAudit().
 */
void PolicyEngine::addPolicy(const Policy& p) {
    utils::AuditLogger* logger = nullptr;
    std::string id = p.id;
    {
        std::unique_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
        std::lock_guard<std::mutex> lock(mutex_);
        if (config_.max_policies > 0 && policies_.size() >= config_.max_policies) {
            throw std::length_error(
                "PolicyEngine: max_policies limit (" +
                std::to_string(config_.max_policies) + ") reached");
        }
        policies_.push_back(p);
        ++policy_generation_;
        logger = audit_logger_;
    }
    emitPolicyAudit(logger, "add", id);
}

/**
 * @brief Remove a retention policy by name.
 * @param[in] id Input parameter.
 * @return True when the policy existed and was removed.
 * @details Calls: lock(), size(), erase(), std::remove_if(), begin(), end(), emitPolicyAudit().
 */
bool PolicyEngine::removePolicy(const std::string& id) {
    utils::AuditLogger* logger = nullptr;
    bool removed = false;
    {
        std::unique_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
        std::lock_guard<std::mutex> lock(mutex_);
        auto size_before = policies_.size();
        policies_.erase(std::remove_if(policies_.begin(), policies_.end(),
                                       [&]([[maybe_unused]] const Policy& p){ return p.id == id; }),
                        policies_.end());
        removed = policies_.size() != size_before;
        if (removed) {
            ++policy_generation_;
        }
        logger  = audit_logger_;
    }
    if (removed) {
      emitPolicyAudit(logger, "remove", id);
    }
    return removed;
}

void PolicyEngine::setOpaEvaluator(IPolicyEvaluator* evaluator) {
    std::unique_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    opa_evaluator_ = evaluator;
    ++policy_generation_;
}

std::optional<std::string> PolicyEngine::canonicalTenantCollectionResource(
    std::string_view tenant_id,
    std::string_view collection) {
    const auto valid_component = [](std::string_view value, bool allow_colon) {
        if (value.empty() || value.size() > 1024) {
            return false;
        }
        for (const unsigned char ch : value) {
            if (ch < 0x20 || ch == 0x7f || (!allow_colon && ch == ':')) {
                return false;
            }
        }
        return true;
    };
    if (!valid_component(tenant_id, true) ||
        !valid_component(collection, false)) {
        return std::nullopt;
    }

    constexpr char hex[] = "0123456789abcdef";
    const auto encode = [&](std::string_view value) {
        std::string output;
        output.reserve(value.size() * 2);
        for (const unsigned char ch : value) {
            output.push_back(hex[(ch >> 4) & 0x0f]);
            output.push_back(hex[ch & 0x0f]);
        }
        return output;
    };
    return "tenant-collection:v1:" + encode(tenant_id) + ":" + encode(collection);
}

PolicyEngine::TenantCollectionGrantDecision
PolicyEngine::authorizeTenantCollectionLocked(
    std::string_view principal,
    std::string_view tenant_id,
    std::string_view collection,
    std::string_view action,
    const std::string& resource) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (principal.empty()) {
        return {false, "principal_required", std::nullopt};
    }
    if (action != "read" && action != "write" && action != "delete" &&
        action != "approve") {
        return {false, "unsupported_action", std::nullopt};
    }
    if (opa_evaluator_ != nullptr) {
        return {false, "external_policy_generation_unsupported", std::nullopt};
    }
    if (policies_.empty()) {
        return {false, "no_policies_fail_closed", std::nullopt};
    }

    for (const auto& policy : policies_) {
        if (!policy.subjects.contains(std::string(principal)) ||
            !policy.actions.contains(std::string(action)) ||
            std::find(policy.resources.begin(), policy.resources.end(), resource) ==
                policy.resources.end() ||
            !matchConditions(policy, std::nullopt, std::nullopt)) {
            continue;
        }
        if (!policy.effect_allow) {
            return {false, "explicit_policy_deny", std::nullopt};
        }
        TenantCollectionGrant grant;
        grant.principal = principal;
        grant.tenant_id = tenant_id;
        grant.collection = collection;
        grant.action = action;
        grant.resource = resource;
        grant.policy_generation = policy_generation_;
        return {true, "explicit_exact_grant", std::move(grant)};
    }
    return {false, "no_matching_policy", std::nullopt};
}

PolicyEngine::TenantCollectionGrantDecision
PolicyEngine::authorizeTenantCollection(
    std::string_view principal,
    std::string_view tenant_id,
    std::string_view collection,
    std::string_view action) const {
    const auto resource = canonicalTenantCollectionResource(tenant_id, collection);
    if (!resource) {
        return {false, "invalid_tenant_or_collection", std::nullopt};
    }
    std::shared_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
    return authorizeTenantCollectionLocked(
        principal, tenant_id, collection, action, *resource);
}

std::optional<PolicyEngine::AuthorizationCommitFence>
PolicyEngine::acquireTenantCollectionCommitFence(
    const TenantCollectionGrant& grant) const {
    return acquireTenantCollectionCommitFence(
        std::vector<TenantCollectionGrant>{grant});
}

std::optional<PolicyEngine::AuthorizationCommitFence>
PolicyEngine::acquireTenantCollectionCommitFence(
    const std::vector<TenantCollectionGrant>& grants) const {
    if (grants.empty()) {
        return std::nullopt;
    }

    std::shared_lock<std::shared_mutex> fence_lock(authorization_fence_mutex_);
    for (const auto& grant : grants) {
        const auto resource =
            canonicalTenantCollectionResource(grant.tenant_id, grant.collection);
        if (!resource || *resource != grant.resource ||
            grant.policy_generation != policy_generation_) {
            return std::nullopt;
        }
        const auto current = authorizeTenantCollectionLocked(
            grant.principal, grant.tenant_id, grant.collection, grant.action, *resource);
        if (!current.allowed || !current.grant ||
            current.grant->policy_generation != grant.policy_generation) {
            return std::nullopt;
        }
    }
    return AuthorizationCommitFence(std::move(fence_lock));
}

std::vector<PolicyEngine::Policy> PolicyEngine::listPolicies() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return policies_;
}

PolicyEngine::Decision PolicyEngine::authorize(const std::string& user_id,
                                               const std::string& action,
                                               const std::string& resource_path,
                                               const std::optional<std::string>& client_ip,
                                               const std::optional<std::string>& user_agent) const {
    return authorizeWithEmptyPolicyDefault(
        user_id, action, resource_path, client_ip, user_agent,
        /*allow_when_empty=*/true);
}

PolicyEngine::Decision PolicyEngine::authorizeWithEmptyPolicyDefault(
    const std::string& user_id,
    const std::string& action,
    const std::string& resource_path,
    const std::optional<std::string>& client_ip,
    const std::optional<std::string>& user_agent,
    bool allow_when_empty,
    bool exact_resource_match) const {
    metrics_.policy_eval_total++;

    // If an OPA evaluator is configured, try it first.
    // Fall back to native evaluation when OPA is unavailable (returns nullopt).
    if (opa_evaluator_) {
        auto opa_result = opa_evaluator_->evaluate(
            user_id, action, resource_path, client_ip, user_agent);
        if (opa_result.has_value()) {
            if (opa_result->allowed) {
                metrics_.policy_allow_total++;
            } else {
                metrics_.policy_deny_total++;
            }
            return *opa_result;
        }
        // OPA unavailable – fall through to native evaluation.
        metrics_.opa_fallback_total++;
        observability::MetricsCollector::getInstance().addCounter(
            "governance_opa_fallback_total", 1, {{"source", "policy_engine"}});
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    // Preserve the established default for existing callers, while allowing
    // sensitive endpoints to require an explicit policy grant.
    if (policies_.empty()) {
        if (allow_when_empty) {
            metrics_.policy_allow_total++;
            return {true, "", "no_policies_default_allow"};
        }
        metrics_.policy_deny_total++;
        return {false, "", "no_policies_fail_closed"};
    }

    // Evaluate in order: first matching policy decides
    for (const auto& p : policies_) {
        const bool subject_matches = exact_resource_match
            ? p.subjects.contains(user_id)
            : matchSubject(p, user_id);
        if (!subject_matches) {
          continue;
        }
        if (!matchAction(p, action)) {
          continue;
        }
        const bool resource_matches = exact_resource_match
          ? !p.resources.empty() &&
                std::any_of(p.resources.begin(), p.resources.end(),
                    [&resource_path](const std::string& policy_resource) {
                        return policy_resource == resource_path;
                    })
          : matchResource(p, resource_path);
        if (!resource_matches) {
          continue;
        }
        if (!matchConditions(p, client_ip, user_agent)) {
          continue;
        }

        if (p.effect_allow) {
            metrics_.policy_allow_total++;
            return {true, p.id, "matched_allow_policy"};
        } else {
            metrics_.policy_deny_total++;
            return {false, p.id, "matched_deny_policy"};
        }
    }

    // No match -> deny by default (secure by default)
    metrics_.policy_deny_total++;
    return {false, "", "no_matching_policy"};
}

bool PolicyEngine::matchSubject(const Policy& p, const std::string& user_id) const {
    if (p.subjects.count("*") > 0) {
      return true;
    }
    return p.subjects.count(user_id) > 0;
}

bool PolicyEngine::matchAction(const Policy& p, const std::string& action) const {
    if (p.actions.count("*") > 0) {
      return true;
    }
    return p.actions.count(action) > 0;
}

bool PolicyEngine::matchResource(const Policy& p, const std::string& resource_path) const {
    if (p.resources.empty()) return true; // no restriction
    for (const auto& r : p.resources) {
        if (starts_with(resource_path, r)) {
          return true;
        }
    }
    return false;
}

bool PolicyEngine::matchConditions(const Policy& p,
                                   const std::optional<std::string>& client_ip,
                                   const std::optional<std::string>& user_agent) const {
    // IP condition
    if (!p.allowed_ip_prefixes.empty()) {
        if (!client_ip) return false; // IP required to evaluate
        bool ok = false;
        for (const auto& prefix : p.allowed_ip_prefixes) {
            if (starts_with(*client_ip, prefix)) { ok = true; break; }
        }
        if (!ok) {
          return false;
        }
    }

    // ABAC time-window condition (UTC hour of day)
    if (p.time_window_utc_hours_start >= 0 && p.time_window_utc_hours_end >= 0) {
        std::time_t now_t = std::chrono::system_clock::to_time_t(
            std::chrono::system_clock::now());
        std::tm utc_tm{};
#if defined(_WIN32)
        gmtime_s(&utc_tm, &now_t);
#else
        gmtime_r(&now_t, &utc_tm);
#endif
        int hour = utc_tm.tm_hour;
        bool in_window = false;
        if (p.time_window_utc_hours_start <= p.time_window_utc_hours_end) {
            // Normal range, e.g. 08–18
            in_window = (hour >= p.time_window_utc_hours_start &&
                         hour <= p.time_window_utc_hours_end);
        } else {
            // Overnight range, e.g. 22–06
            in_window = (hour >= p.time_window_utc_hours_start ||
                         hour <= p.time_window_utc_hours_end);
        }
        if (!in_window) {
          return false;
        }
    }

    // ABAC user-agent allowlist (substring match)
    if (!p.allowed_user_agent_patterns.empty()) {
        if (!user_agent) return false; // UA required when patterns configured
        bool ok = false;
        for (const auto& pat : p.allowed_user_agent_patterns) {
            if (user_agent->find(pat) != std::string::npos) { ok = true; break; }
        }
        if (!ok) {
          return false;
        }
    }

    return true;
}

/**
 * @brief To Json.
 * @param[in] p Input parameter.
 * @return Return value.
 * @details Calls: json::array(), push_back(), empty().
 */
json PolicyEngine::toJson(const Policy& p) {
    json j;
    j["id"] = p.id;
    j["name"] = p.name;
    j["subjects"] = json::array(); for (const auto& s : p.subjects) j["subjects"].push_back(s);
    j["actions"] = json::array(); for (const auto& a : p.actions) j["actions"].push_back(a);
    j["resources"] = p.resources;
    j["effect"] = p.effect_allow ? "allow" : "deny";
    if (!p.allowed_ip_prefixes.empty()) {
      j["allowed_ip_prefixes"] = p.allowed_ip_prefixes;
    }
    if (p.time_window_utc_hours_start >= 0) {
      j["time_window_utc_hours_start"] = p.time_window_utc_hours_start;
    }
    if (p.time_window_utc_hours_end   >= 0) {
      j["time_window_utc_hours_end"]   = p.time_window_utc_hours_end;
    }
    if (!p.allowed_user_agent_patterns.empty()) {
      j["allowed_user_agent_patterns"] = p.allowed_user_agent_patterns;
    }
    return j;
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), contains(), insert(), push_back(), std::string(), THEMIS_WARN().
 */
std::optional<PolicyEngine::Policy> PolicyEngine::fromJson(const json& j) {
    try {
        Policy p;
        p.id = j.value("id", "");
        p.name = j.value("name", "");
        if (j.contains("subjects")) {
          for (const auto& s : j["subjects"]) {
            p.subjects.insert(s.get<std::string>());
          }
        }
        if (j.contains("actions")) {
          for (const auto& a : j["actions"]) {
            p.actions.insert(a.get<std::string>());
          }
        }
        if (j.contains("resources")) {
          for (const auto& r : j["resources"]) {
            p.resources.push_back(r.get<std::string>());
          }
        }
        std::string eff = j.value("effect", std::string("allow"));
        p.effect_allow = (eff == "allow");
        if (j.contains("allowed_ip_prefixes")) {
          for (const auto& ip : j["allowed_ip_prefixes"]) {
            p.allowed_ip_prefixes.push_back(ip.get<std::string>());
          }
        }
        p.time_window_utc_hours_start = j.value("time_window_utc_hours_start", -1);
        p.time_window_utc_hours_end   = j.value("time_window_utc_hours_end",   -1);
        if (j.contains("allowed_user_agent_patterns")) {
          for (const auto& ua : j["allowed_user_agent_patterns"]) {
            p.allowed_user_agent_patterns.push_back(ua.get<std::string>());
          }
        }
        return p;
    } catch (...) {
        THEMIS_WARN("policy_engine: unhandled exception caught");
        return std::nullopt;
    }
}

} // namespace themis
