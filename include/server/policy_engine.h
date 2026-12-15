/**
 * @file policy_engine.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <unordered_set>
#include <optional>
#include <mutex>
#include <shared_mutex>
#include <atomic>
#include <chrono>
#include <memory>
#include <nlohmann/json.hpp>

namespace themis {

// Forward declaration to avoid pulling in the full AuditLogger header
namespace utils { class AuditLogger; }

// Simple Ranger-like Policy Engine (MVP)
// - Subject: users or wildcard "*"
// - Actions: read, write, delete, query, admin, vector.search, vector.write
// - Resources: path patterns (e.g., "/entities/users:*", "/query", "/vector/*")
// - Conditions (optional): allowed_ip_prefixes (e.g., "10.0.", "192.168."),
//   UTC time-window, User-Agent substring allowlist
// - Optional OPA (Open Policy Agent) integration via IPolicyEvaluator/OpaAdapter
//
// Configuration formats:
// - Supports JSON and YAML files for loading policies. Saving currently writes JSON.

class PolicyEngine {
public:
    struct Config {
        size_t max_policies = 0;
    };

    struct Policy {
        std::string id = {};
        std::string name;
        std::unordered_set<std::string> subjects;   // user ids or "*"
        std::unordered_set<std::string> actions;    // e.g., "read", "write", "query", "admin", "vector.search"
        std::vector<std::string> resources;         // simple path-prefix matching (starts_with)
        bool effect_allow = true;                   // allow=true, deny=false
        // Optional conditions
        std::vector<std::string> allowed_ip_prefixes; // any match passes; empty -> ignore
        // ABAC: UTC hour-of-day window (0–23, inclusive on both ends; -1 = no restriction)
        int time_window_utc_hours_start = -1;
        int time_window_utc_hours_end   = -1;
        // ABAC: User-Agent substring allowlist (any match passes; empty = no restriction)
        std::vector<std::string> allowed_user_agent_patterns;
    };

    struct Decision {
        bool allowed = true;            // default allow when no policies configured
        std::string policy_id;          // matched policy id
        std::string reason;             // explanation
    };

    /**
     * @brief Snapshot of an explicit tenant/collection grant.
     * @note The resource is a canonical, byte-exact encoding of both tenant and
     *       collection. It contains no wildcard or administrator shortcut.
     */
    struct TenantCollectionGrant {
        std::string principal;          ///< Exact authenticated principal.
        std::string tenant_id;          ///< Trusted tenant identity.
        std::string collection;         ///< Logical collection addressed by the operation.
        std::string action;             ///< Server-selected read, write or delete action.
        std::string resource;           ///< Canonical byte-exact policy resource.
        uint64_t policy_generation = 0; ///< Generation at the successful grant decision.
    };

    /**
     * @brief Shared policy lease that orders a synchronous mutation before revocation.
     * @note Keep the lease alive through the storage transaction's commit. Policy
     *       changes wait for outstanding leases; credential/provider revocation
     *       is not covered by this policy-only fence.
     */
    class AuthorizationCommitFence {
    public:
        AuthorizationCommitFence(AuthorizationCommitFence&&) noexcept = default;
        AuthorizationCommitFence& operator=(AuthorizationCommitFence&&) noexcept = default;
        AuthorizationCommitFence(const AuthorizationCommitFence&) = delete;
        AuthorizationCommitFence& operator=(const AuthorizationCommitFence&) = delete;
        ~AuthorizationCommitFence() = default;

    private:
        friend class PolicyEngine;
        explicit AuthorizationCommitFence(std::shared_lock<std::shared_mutex>&& lock)
            : lock_(std::move(lock)) {}
        std::shared_lock<std::shared_mutex> lock_;
    };

    struct TenantCollectionGrantDecision {
        bool allowed = false; ///< True only for an explicit exact local policy grant.
        std::string reason;   ///< Sanitized allow/deny reason.
        std::optional<TenantCollectionGrant> grant; ///< Present only when allowed.
    };

    struct IPolicyEvaluator {
        /**
         * @brief IPolicy Evaluator.
         * @return Return value.
         */
        virtual ~IPolicyEvaluator() = default;
        /**
         * @brief Evaluate.
         * @param[in] user_id Identifier of the user.
         * @param[in] action Input parameter.
         * @param[in] resource_path Path to the resource.
         * @param[in] client_ip Input parameter.
         * @param[in] user_agent Input parameter.
         * @return Return value.
         */
        virtual std::optional<Decision> evaluate(
            const std::string& user_id,
            const std::string& action,
            const std::string& resource_path,
            const std::optional<std::string>& client_ip,
            const std::optional<std::string>& user_agent) const = 0;
    };

    struct Metrics {
        std::atomic<uint64_t> policy_allow_total{0};
        std::atomic<uint64_t> policy_deny_total{0};
        std::atomic<uint64_t> policy_eval_total{0};
        std::atomic<uint64_t> opa_fallback_total{0};
    };

    PolicyEngine() = default;
    explicit PolicyEngine(const Config& config) : config_(config) {}

    // Load policies from JSON or YAML file (detected by extension)
    bool loadFromFile(const std::string& path, std::string* err = nullptr);
    // Save policies to JSON file
    bool saveToFile(const std::string& path, std::string* err = nullptr) const;

    bool reloadIfChanged(std::string* err = nullptr);

    // Replace all policies
    /**
     * @brief Set Policies.
     * @param[in] policies Input parameter.
     */
    void setPolicies(std::vector<Policy> policies);
    // Append single policy
    /**
     * @brief Add Policy.
     * @param[in] p Input parameter.
     */
    void addPolicy(const Policy& p);
    // Remove by id
    /**
     * @brief Remove a retention policy by name.
     * @param[in] id Input parameter.
     * @return True when the policy existed and was removed.
     */
    bool removePolicy(const std::string& id);
    // List
    /**
     * @brief List Policies.
     * @return Return value.
     */
    std::vector<Policy> listPolicies() const;

    /**
     * @brief Evaluates an explicit grant for one exact tenant, collection and action.
     * @param[in] principal Authenticated principal; empty values are rejected.
     * @param[in] tenant_id Trusted tenant identifier; caller-provided identity is not accepted.
     * @param[in] collection Logical collection name; empty names, control bytes and ':' are rejected.
     * @param[in] action Server-selected action, restricted to `read`, `write`,
     *                   `delete` or `approve`.
     * @return An allowed decision with its policy generation, or a fail-closed denial.
     * @note Subject and resource matching are exact. Wildcard subjects/resources,
     *       empty policy sets, and configured external evaluators are denied.
     */
    [[nodiscard]] TenantCollectionGrantDecision authorizeTenantCollection(
        std::string_view principal,
        std::string_view tenant_id,
        std::string_view collection,
        std::string_view action) const;

    /**
     * @brief Revalidates a grant and acquires its policy commit fence.
     * @param[in] grant Grant snapshot returned by authorizeTenantCollection().
     * @return A lease held through commit, or std::nullopt if the grant is stale,
     *         revoked, malformed, or no longer allowed.
     * @note Policy mutation/reload blocks until the returned lease is destroyed.
     *       This does not fence credential, tenant-directory, or external-policy state.
     */
    [[nodiscard]] std::optional<AuthorizationCommitFence>
    acquireTenantCollectionCommitFence(const TenantCollectionGrant& grant) const;

    /**
     * @brief Revalidates multiple exact grants under one policy commit fence.
     * @param grants Non-empty, same-generation exact tenant/collection grants.
     * @return One lease covering every grant, or std::nullopt if any grant is
     *         stale, malformed, revoked, or unavailable.
     * @note Use this when one transaction needs authority from both a requester
     *       and an approver. A single shared lock avoids recursive acquisition
     *       of the policy fence mutex.
     */
    [[nodiscard]] std::optional<AuthorizationCommitFence>
    acquireTenantCollectionCommitFence(
        const std::vector<TenantCollectionGrant>& grants) const;

    /**
     * @brief Encodes the tenant and collection as one unambiguous exact policy resource.
     * @param[in] tenant_id Non-empty tenant identifier without control bytes or ':'.
     * @param[in] collection Non-empty collection name without control bytes or ':'.
     * @return Canonical `tenant-collection:v1:<tenant-hex>:<collection-hex>` resource,
     *         or std::nullopt for invalid components.
     */
    [[nodiscard]] static std::optional<std::string> canonicalTenantCollectionResource(
        std::string_view tenant_id,
        std::string_view collection);

    // Evaluate
    /**
     * @brief Authorizes a request using the existing empty-policy default.
     * @param[in] user_id Authenticated user identifier.
     * @param[in] action Requested action.
     * @param[in] resource_path Requested resource path.
     * @param[in] client_ip Optional client IP used by policy conditions.
     * @param[in] user_agent Optional user agent used by policy conditions.
     * @return The matching policy decision, or the legacy default-allow
     *         decision when no local policies are configured.
     */
    Decision authorize(const std::string& user_id,
                       const std::string& action,
                       const std::string& resource_path,
                       const std::optional<std::string>& client_ip  = std::nullopt,
                       const std::optional<std::string>& user_agent = std::nullopt) const;

    /**
     * @brief Authorizes a request with an explicit empty-policy decision.
     * @param[in] user_id Authenticated user identifier.
     * @param[in] action Requested action.
     * @param[in] resource_path Requested resource path.
     * @param[in] client_ip Optional client IP used by policy conditions.
     * @param[in] user_agent Optional user agent used by policy conditions.
     * @param[in] allow_when_empty When false, an unavailable OPA evaluator and
     *        empty local policy set produce a denial.
     * @param[in] exact_resource_match When true, a local rule must list the
     *        principal and resource exactly; wildcard subjects/resources are
     *        not accepted.
     * @return The external or local policy decision. OPA decisions take
     *         precedence; unavailable OPA falls back to local rules and then
     *         applies the requested empty-policy behavior.
     */
    Decision authorizeWithEmptyPolicyDefault(
        const std::string& user_id,
        const std::string& action,
        const std::string& resource_path,
        const std::optional<std::string>& client_ip,
        const std::optional<std::string>& user_agent,
        bool allow_when_empty,
        bool exact_resource_match = false) const;

    const Metrics& getMetrics() const { return metrics_; }

    /**
     * @brief Set Audit Logger.
     * @param[in,out] logger Input/output parameter.
     * @details Implements setAuditLogger without additional internal calls.
     */
    void setAuditLogger(utils::AuditLogger* logger) { audit_logger_ = logger; }

    /**
     * @brief Installs or removes the borrowed external policy evaluator.
     * @param[in,out] evaluator Evaluator whose lifetime must exceed its installation.
     * @note Changing the evaluator advances the authorization generation and waits
     *       for active tenant/collection commit fences to drain.
     */
    void setOpaEvaluator(IPolicyEvaluator* evaluator);

    // JSON helpers
    /**
     * @brief To Json.
     * @param[in] p Input parameter.
     * @return Return value.
     */
    static nlohmann::json toJson(const Policy& p);
    /**
     * @brief From Json.
     * @param[in] j Input parameter.
     * @return Return value.
     */
    static std::optional<Policy> fromJson(const nlohmann::json& j);

private:
    /**
     * @brief Match Subject.
     * @param[in] p Input parameter.
     * @param[in] user_id Identifier of the user.
     * @return True when the operation succeeds.
     */
    bool matchSubject(const Policy& p, const std::string& user_id) const;
    /**
     * @brief Match Action.
     * @param[in] p Input parameter.
     * @param[in] action Input parameter.
     * @return True when the operation succeeds.
     */
    bool matchAction(const Policy& p, const std::string& action) const;
    /**
     * @brief Match Resource.
     * @param[in] p Input parameter.
     * @param[in] resource_path Path to the resource.
     * @return True when the operation succeeds.
     */
    bool matchResource(const Policy& p, const std::string& resource_path) const;
    /**
     * @brief Match Conditions.
     * @param[in] p Input parameter.
     * @param[in] client_ip Input parameter.
     * @param[in] user_agent Input parameter.
     * @return True when the operation succeeds.
     */
    bool matchConditions(const Policy& p,
                         const std::optional<std::string>& client_ip,
                         const std::optional<std::string>& user_agent) const;
    [[nodiscard]] TenantCollectionGrantDecision authorizeTenantCollectionLocked(
        std::string_view principal,
        std::string_view tenant_id,
        std::string_view collection,
        std::string_view action,
        const std::string& resource) const;

    mutable std::shared_mutex authorization_fence_mutex_;
    mutable std::mutex mutex_;
    Config config_;
    std::vector<Policy> policies_;
    uint64_t policy_generation_ = 0;  // Protected by authorization_fence_mutex_.
    mutable Metrics metrics_;
    utils::AuditLogger* audit_logger_ = nullptr;  // optional; non-owning
    IPolicyEvaluator*   opa_evaluator_ = nullptr;  // optional OPA evaluator; non-owning

    // Hot-reload state
    std::string loaded_file_path_;
    std::chrono::system_clock::time_point last_loaded_mtime_;
};

} // namespace themis
