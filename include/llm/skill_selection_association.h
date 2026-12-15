/**
 * @file skill_selection_association.h
 * @brief Host-issued, opaque association for an exact Agent Skill selection.
 */

#pragma once

#include "agent_skills/skill_registry.h"
#include "utils/expected.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace themis::llm {

/** @brief Effect recorded by the trusted host for a selected skill. */
enum class SkillSelectionPolicyDecision {
    Allow,
    Deny,
};

/**
 * @brief Opaque identity for one host-issued skill selection.
 *
 * Handles have no string, JSON, or arithmetic representation. They are
 * copyable so a trusted in-process host can retain or pass the association,
 * and equal only when copied from the same issued association.
 *
 * @note A handle is not an authorization credential and must never be
 *       accepted from tool JSON, model output, or another untrusted boundary.
 */
class SkillSelectionHandle final {
public:
    /**
     * @brief Compare two opaque identities.
     * @param other Handle to compare.
     * @return True only when both handles identify the same issuance.
     */
    [[nodiscard]] bool operator==(const SkillSelectionHandle& other) const noexcept {
        return state_ == other.state_;
    }

private:
    struct IssuerToken {};
    struct State {
        std::shared_ptr<const IssuerToken> issuer;
    };

    explicit SkillSelectionHandle(std::shared_ptr<const State> state) noexcept
        : state_(std::move(state)) {}

    std::shared_ptr<const State> state_;

    friend class SkillSelectionIssuer;
    friend class SkillSelectionAssociation;
};

/**
 * @brief Trusted-host request used to issue an exact selection association.
 *
 * All identity and policy fields must originate in authenticated host state.
 * Tool/model JSON must not be converted into this type. Resource path and
 * revision must either both be present or both be absent.
 */
struct SkillSelectionRequest {
    /// Canonicalized selected package directory at issuance.
    std::filesystem::path package_root;
    /// Exact case-sensitive discovered skill name.
    std::string name;
    /// Exact 64-character lowercase manifest SHA-256.
    std::string manifest_revision_sha256;
    /// Optional package-relative path; normalized during issuance.
    std::optional<std::string> resource_path;
    /// Optional exact lowercase resource SHA-256 paired with resource_path.
    std::optional<std::string> resource_revision_sha256;
    /// Non-empty principal from authenticated host state.
    std::string authenticated_principal;
    /// Non-empty tenant from authenticated host state.
    std::string tenant;
    /// Non-empty mode identifier resolved by the host.
    std::string resolved_mode;
    /// Effective host policy outcome; only Allow is issuable.
    SkillSelectionPolicyDecision policy_decision =
        SkillSelectionPolicyDecision::Deny;
    /// Past or present steady-clock time of the host policy evaluation.
    std::chrono::steady_clock::time_point evaluated_at{};
};

/** @brief Exact content obtained by revalidating one selection association. */
struct SkillSelectionContent {
    /// Present for a manifest-only selection.
    std::optional<SkillDocument> document;
    /// Present for a resource selection.
    std::optional<SkillResource> resource;
};

/**
 * @brief Immutable, host-issued binding of selection, identity, and policy.
 *
 * The association stores a canonical package root and exact registry
 * identities. It is deliberately not JSON-serializable and exposes no
 * mutating setters. Revalidation performs only bounded SkillRegistry reads;
 * it never invokes a tool, executes package content, or accesses a database.
 */
class SkillSelectionAssociation final {
public:
    /** @brief Return the opaque identity assigned at issuance. */
    [[nodiscard]] const SkillSelectionHandle& handle() const noexcept;
    /** @brief Return the canonical selected package root. */
    [[nodiscard]] const std::filesystem::path& packageRoot() const noexcept;
    /** @brief Return the exact selected skill name. */
    [[nodiscard]] const std::string& name() const noexcept;
    /** @brief Return the exact pinned lowercase manifest SHA-256. */
    [[nodiscard]] const std::string& manifestRevisionSha256() const noexcept;
    /** @brief Return the normalized package-relative path, when resource-bound. */
    [[nodiscard]] const std::optional<std::string>& resourcePath() const noexcept;
    /** @brief Return the exact pinned resource SHA-256, when resource-bound. */
    [[nodiscard]] const std::optional<std::string>& resourceRevisionSha256()
        const noexcept;
    /** @brief Return the authenticated principal fixed by the trusted host. */
    [[nodiscard]] const std::string& authenticatedPrincipal() const noexcept;
    /** @brief Return the authenticated tenant fixed by the trusted host. */
    [[nodiscard]] const std::string& tenant() const noexcept;
    /** @brief Return the host-resolved mode identifier. */
    [[nodiscard]] const std::string& resolvedMode() const noexcept;
    /** @brief Return the policy decision fixed by the trusted host. */
    [[nodiscard]] SkillSelectionPolicyDecision policyDecision() const noexcept;
    /** @brief Return the monotonic time at which the host evaluated policy. */
    [[nodiscard]] std::chrono::steady_clock::time_point evaluatedAt() const noexcept;

private:
    SkillSelectionAssociation(SkillSelectionRequest request,
                              SkillSelectionHandle handle);

    SkillSelectionHandle handle_;
    SkillSelectionRequest fields_;

    friend class SkillSelectionIssuer;
};

/**
 * @brief Trusted-host boundary for issuance and exact revalidation.
 *
 * The issuer retains the registry for its lifetime. Issuance verifies the
 * current registry snapshot and pins every selected identity before returning
 * an association. Revalidation repeats exact root, name, manifest and optional
 * resource checks and fails closed on any mismatch.
 *
 * @note This class does not register or invoke LLM tools and does not activate
 *       a production serving host. It records a host-supplied policy decision
 *       but does not recheck policy, credential revocation or expiry. The host
 *       must enforce those independently before every protected operation.
 */
class SkillSelectionIssuer final {
public:
    /**
     * @brief Construct an issuer bound to the trusted host's registry.
     * @param skills Non-null registry. A null registry is rejected at issuance.
     */
    explicit SkillSelectionIssuer(std::shared_ptr<SkillRegistry> skills);

    /**
     * @brief Issue an association from authenticated, host-owned inputs.
     * @param request Exact selection, identity, mode, policy decision and
     *        monotonic evaluation time. Denied/malformed requests fail closed.
     * @return Immutable association, or a typed error for invalid identity,
     *         denied policy, future evaluation time, uninitialized registry,
     *         root/name/manifest mismatch, unsafe path, or resource mismatch.
     * @note The current manifest and optional resource are read at issuance
     *       using existing pinned SkillRegistry APIs.
     */
    [[nodiscard]] ::themis::Result<SkillSelectionAssociation> issue(
        SkillSelectionRequest request) const;

    /**
     * @brief Revalidate an association immediately before host use.
     * @param selection Association previously issued by this issuer.
     * @return The exact selected instructions or resource bytes, or a typed
     *         error if the issuer registry is unavailable or root, name,
     *         manifest, path or resource identity no longer matches.
     * @note Revalidation never invokes an LLM tool, executes package content,
     *       performs a database operation, or refreshes authorization.
     */
    [[nodiscard]] ::themis::Result<SkillSelectionContent> revalidate(
        const SkillSelectionAssociation& selection) const;

private:
    std::shared_ptr<SkillRegistry> skills_;
    std::shared_ptr<const SkillSelectionHandle::IssuerToken> issuer_token_;
};

} // namespace themis::llm
