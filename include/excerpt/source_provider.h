// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_binding.h"
#include "excerpt/disclosure_lease.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace themis::excerpt {

/// @brief Result of resolving a source rights record at a point in time.
enum class SourceRightsDecision {
    Allowed, ///< The authority explicitly allows the requested source use.
    Denied, ///< The authority explicitly denies the requested source use.
    Unavailable ///< Rights are missing, stale or ambiguous; callers must fail closed.
};

/// @brief Provider-owned current-rights resolution snapshot.
/// @note This is evidence from the provider, not an Excerpt grant or fallback
///       allow flag. Callers must still enforce entity authorization.
struct SourceRightsSnapshot {
    std::uint32_t schema_version = 1; ///< Independent rights-snapshot schema; version 1 is supported.
    std::string rights_record_ref; ///< Exact opaque rights-record reference resolved by the provider.
    SourceRightsDecision decision = SourceRightsDecision::Unavailable;
    std::uint64_t resolved_at_ms = 0; ///< Positive provider-observed Unix timestamp in milliseconds.
    std::uint64_t valid_from_ms = 0; ///< Optional inclusive start of the provider-owned validity window; 0 means unbounded.
    std::uint64_t valid_until_ms = 0; ///< Optional inclusive end of the provider-owned validity window; 0 means unbounded.
};

/// @brief Host observation used to prove that provider rights evidence is fresh.
/// @note Both values are Unix milliseconds as observed by the trusted host.
struct SourceRightsObservation {
    std::uint64_t observed_at_ms = 0; ///< Positive trusted-host observation timestamp.
    std::uint64_t max_age_ms = 0; ///< Maximum permitted age of resolved_at_ms at observation time; 0 permits only the exact observation timestamp.
};

/**
 * @brief SPI for source-specific revision and current-rights resolution.
 * @note Implementations resolve authority-provided values; Excerpt never
 *       infers rights from a source ID, digest, license label or caller data.
 *       Implementations must reject unavailable or ambiguous authority data
 *       rather than returning an implicit allow.
 */
class SourceProvider {
public:
    virtual ~SourceProvider() = default;

    /**
     * @brief Resolve one exact immutable source revision.
     * @param source_id Stable opaque source selector; must be 1-256 bytes.
     * @param source_revision_id Stable opaque revision selector; must be 1-256 bytes.
     * @return The provider-resolved SourceRevision, or InvalidArgument if the
     *         provider cannot establish a unique valid revision.
     * @throws std::bad_alloc if the provider or result allocation fails.
     * @note The result must match the requested selectors and contain a valid
     *       SHA-256 digest, origin reference and rights-record reference.
     *       Unknown, partial and ambiguous lookup results are failures.
     */
    [[nodiscard]] virtual KnowledgeEntityResult<SourceRevision> resolveRevision(
        std::string_view source_id,
        std::string_view source_revision_id) const = 0;

    /**
     * @brief Resolve the current state of one opaque rights record.
     * @param rights_record_ref Exact opaque rights-authority reference.
     * @return Allowed, denied or unavailable current-rights evidence.
     * @throws std::bad_alloc if the provider or result allocation fails.
     * @note Only Allowed is admissible. Denied and unavailable are terminal
     *       fail-closed outcomes. A provider must not synthesize an allow when
     *       the authority response is missing, stale or contradictory.
     */
    [[nodiscard]] virtual KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
        std::string_view rights_record_ref) const = 0;

    /**
     * @brief Resolve rights with trusted disclosure identity when required.
     * @note Providers that do not require tenant context may override only the
     *       legacy method; the default forwards to it. Durable providers must
     *       override this identity-aware method and fail closed without identity.
     */
    [[nodiscard]] virtual KnowledgeEntityResult<SourceRightsSnapshot>
    resolveCurrentRights(
        const DisclosureIdentity&,
        std::string_view rights_record_ref) const {
        return resolveCurrentRights(rights_record_ref);
    }
};

/**
 * @brief Host-held snapshot implementation of the source-provider SPI.
 * @note This does not discover external authority. It admits only a unique
 *       exact revision and a unique exact rights snapshot supplied by the host.
 */
class SnapshotSourceProvider final : public SourceProvider {
public:
    SnapshotSourceProvider(
        std::vector<SourceRevision> revisions,
        std::vector<SourceRightsSnapshot> rights_snapshots);

    [[nodiscard]] KnowledgeEntityResult<SourceRevision> resolveRevision(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

    [[nodiscard]] KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
        std::string_view rights_record_ref) const override;

private:
    std::vector<SourceRevision> revisions_;
    std::vector<SourceRightsSnapshot> rights_snapshots_;
};

/**
 * @brief Routes exact source IDs to unique borrowed provider implementations.
 * @note Duplicate or null registrations and unknown source IDs fail closed.
 */
class CompositeSourceProvider final : public SourceProvider {
public:
    struct Registration {
        std::string source_id;
        const SourceProvider* provider = nullptr;
    };

    explicit CompositeSourceProvider(std::vector<Registration> registrations);

    [[nodiscard]] KnowledgeEntityResult<SourceRevision> resolveRevision(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

    [[nodiscard]] KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
        std::string_view rights_record_ref) const override;

private:
    [[nodiscard]] KnowledgeEntityResult<const SourceProvider*> providerFor(
        std::string_view source_id) const;

    std::vector<Registration> registrations_;
};

/**
 * @brief Durable host binding-history lookup required for disclosure admission.
 * @note Implementations must return only immutable, authoritative history for
 *       the exact binding/entity/tenant scope. Missing or unavailable history
 *       is a fail-closed result, never an implicit empty active binding.
 */
class BindingHistoryProvider {
public:
    virtual ~BindingHistoryProvider() = default;

    [[nodiscard]] virtual KnowledgeEntityResult<std::vector<EntitySourceBinding>>
    bindingHistory(
        const DisclosureIdentity& identity,
        std::string_view knowledge_entity_id,
        std::string_view binding_id) const = 0;
};

/// @brief Host-held immutable binding-history snapshot.
class SnapshotBindingHistoryProvider final : public BindingHistoryProvider {
public:
    explicit SnapshotBindingHistoryProvider(
        std::vector<EntitySourceBinding> bindings);

    [[nodiscard]] KnowledgeEntityResult<std::vector<EntitySourceBinding>>
    bindingHistory(
        const DisclosureIdentity& identity,
        std::string_view knowledge_entity_id,
        std::string_view binding_id) const override;

private:
    std::vector<EntitySourceBinding> bindings_;
};

/**
 * @brief Bridges source-provider admission into HTTP disclosure leases.
 * @note This component performs no provider lookup or persistence of its own.
 *       The host must inject authoritative provider and binding-history
 *       implementations plus a positive freshness policy.
 */
class SourceBindingDisclosureRevalidator final
    : public IDisclosureRevalidator {
public:
    SourceBindingDisclosureRevalidator(
        const SourceProvider& provider,
        const BindingHistoryProvider& binding_history,
        SourceRightsObservation observation) noexcept;

    [[nodiscard]] DisclosureRevalidationStatus revalidate(
        const DisclosureRevalidationRequest& request) const override;

private:
    const SourceProvider& provider_;
    const BindingHistoryProvider& binding_history_;
    SourceRightsObservation observation_;
};

/**
 * @brief Resolve and admit one exact active entity/source binding.
 * @param provider Source-specific authority used for revision and rights lookup.
 * @param binding Candidate immutable binding revision; must be present in history.
 * @param binding_history Current append-only revisions for the candidate binding ID;
 *        at most 8192 entries. Historical entries are borrowed for this call.
 * @param observation Trusted-host observation and maximum permitted evidence age.
 * @return Success only if the candidate is the latest binding revision, remains
 *         active, matches an exact provider-resolved revision, and current rights
 *         are explicitly allowed, fresh at observation time and within any
 *         provider-owned validity window.
 * @throws std::bad_alloc if validation or provider resolution allocates.
 * @note Revoked or stale bindings, missing/ambiguous history, provider lookup
 *       failures, stale/future rights evidence, rights denial/unavailability and
 *       revision mismatch fail closed. The provider validity boundaries are
 *       independently optional: zero means unbounded, and the resolved and
 *       observed timestamps are each checked against every configured boundary.
 *       Admission does not grant per-operation entity authorization or publication.
 *       Revocation is binding-ID scoped; a newer active or revoked revision may
 *       invalidate an older candidate. This function does not perform a concrete
 *       provider lookup without the caller supplying a provider implementation.
 *       The caller must supply a positive trusted-host observation; the provider
 *       cannot derive wall-clock freshness safely from resolved_at_ms alone.
 */
[[nodiscard]] KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history,
    const SourceRightsObservation& observation);

/**
 * @brief Admit one binding using tenant-aware current-rights resolution.
 * @param identity Trusted disclosure identity passed to the rights provider.
 * @note This overload is equivalent to the identity-free overload except that
 *       rights are resolved with the host identity. It never supplies a caller
 *       or source selector as an authorization fallback.
 */
[[nodiscard]] KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history,
    const SourceRightsObservation& observation,
    const DisclosureIdentity& identity);

/**
 * @brief Compatibility overload that intentionally fails closed when no host
 *        observation is supplied.
 * @deprecated Use admitEntitySourceBinding(provider, binding, binding_history,
 *             observation) so stale and future rights evidence can be rejected.
 * @param provider Source-specific authority used for revision and rights lookup.
 * @param binding Candidate immutable binding revision.
 * @param binding_history Current append-only revisions for the candidate binding ID.
 * @return Unavailable because freshness cannot be proven without an observation.
 */
[[deprecated("Use the overload with SourceRightsObservation")]]
[[nodiscard]] KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history);

} // namespace themis::excerpt
