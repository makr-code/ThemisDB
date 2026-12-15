// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_binding.h"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace themis::excerpt {

/// @brief Authenticated tenant/principal context issued by the trusted host.
struct DisclosureIdentity {
    std::string principal;
    std::string tenant_id;
    std::string credential_revision_handle;
};

/// @brief Central revalidation request for one entity disclosure.
struct DisclosureRevalidationRequest {
    DisclosureIdentity identity;
    KnowledgeEntityReference entity;
    std::string resource_id;
    std::string binding_id;
    std::uint64_t binding_revision = 0;
    std::string source_revision_id;
};

/// @brief Fail-closed outcome of the central disclosure revalidator.
enum class DisclosureRevalidationStatus {
    Active,
    AuthenticationRequired,
    AuthorizationDenied,
    BindingRevoked,
    CrossTenant,
    SourceRightsUnavailable,
    RevalidationUnavailable
};

/**
 * @brief Central source/binding revalidation seam used before materialization.
 * @note Implementations must resolve authoritative tenant/entity/binding/source
 *       state. This interface intentionally has no default allow or test switch.
 *       A missing, unavailable or unknown provider must deny with a 503 status.
 */
class IDisclosureRevalidator {
public:
    virtual ~IDisclosureRevalidator() = default;

    /// @brief Revalidate one disclosure immediately before materialization.
    [[nodiscard]] virtual DisclosureRevalidationStatus revalidate(
        const DisclosureRevalidationRequest& request) const = 0;
};

/// @brief HTTP-neutral materialization result.
struct DisclosureMaterializationResult {
    bool available = false;
    std::string content_type = "application/json";
    std::string body;
    /// @brief Exact evidence bindings validated while producing the body.
    /// @note The handler post-revalidates every request immediately before
    ///       exposing bytes. Producers must retain every materialized binding,
    ///       not only the outer disclosure selector.
    std::vector<DisclosureRevalidationRequest> evidence_requests;
};

/**
 * @brief Host-owned disclosure producer.
 * @note Implementations must have resolved source rights, binding freshness,
 *       tenant/entity authorization and a revocation-safe read before returning
 *       content. The HTTP handler invokes it only after lease acquisition and
 *       final revalidation. An unavailable producer fails closed with 503.
 */
class IDisclosureMaterializer {
public:
    virtual ~IDisclosureMaterializer() = default;

    [[nodiscard]] virtual DisclosureMaterializationResult materialize(
        const DisclosureRevalidationRequest& request,
        std::string_view operation) const = 0;
};

/// @brief HTTP-neutral status of a lease acquisition or held revalidation.
enum class DisclosureLeaseStatus {
    Active,
    AuthenticationRequired,
    AuthorizationDenied,
    Revoked,
    CrossTenant,
    SourceUnavailable,
    RevalidationUnavailable,
    Expired
};

/**
 * @brief Revocation-safe lease for a disclosure operation.
 *
 * The lease is acquired only after central revalidation and remains held across
 * async work and response completion. It is revalidated before materialization
 * and still require a final revalidation while a response is being completed.
 * Lease ownership and expiry are not an authorization grant.
 */
class DisclosureLease {
public:
    DisclosureLease() = default;

    /// @brief Return true until revoked or expired; the caller must also revalidate.
    [[nodiscard]] bool active(
        std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now()) const noexcept;

    [[nodiscard]] std::string_view id() const noexcept { return id_; }
    [[nodiscard]] const DisclosureRevalidationRequest& request() const noexcept {
        return request_;
    }

private:
    friend class DisclosureLeaseManager;
    std::string id_;
    DisclosureRevalidationRequest request_;
    std::chrono::steady_clock::time_point expires_at_{};
    bool revoked_ = false;
};

/// @brief Central lease manager; creates leases only for active revalidations.
class DisclosureLeaseManager {
public:
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Construct a manager with a required revalidator and lease lifetime.
     * @param revalidator Authoritative revalidation provider; must outlive manager.
     * @param ttl Maximum hold time. Zero or negative durations are invalid.
     * @param max_leases Maximum number of in-process leases retained for
     *        revoke/revalidate tracking. Must be greater than zero.
     * @throws std::invalid_argument if ttl is not positive or max_leases is zero.
     */
    DisclosureLeaseManager(
        const IDisclosureRevalidator* revalidator,
        std::chrono::seconds ttl = std::chrono::seconds{30},
        std::size_t max_leases = 4096);

    /**
     * @brief Acquire a lease before materialization.
     * @param request Trusted identity, entity, binding and source selector.
     * @param now Acquisition time supplied by caller/test clock.
     * @return Active lease or a fail-closed HTTP-neutral status.
     * @note Cross-tenant and missing identity are denied before provider lookup.
     *       No content or identifiers are included in a status result.
     */
    [[nodiscard]] std::pair<DisclosureLeaseStatus, DisclosureLease> acquire(
        const DisclosureRevalidationRequest& request,
        Clock::time_point now = Clock::now());

    /**
     * @brief Revalidate a held lease before materialization or response completion.
     * @param lease Held lease.
     * @param now Current time.
     * @return Active only after expiry, revocation, tenant and provider checks pass.
     */
    [[nodiscard]] DisclosureLeaseStatus revalidate(
        const DisclosureLease& lease,
        Clock::time_point now = Clock::now()) const;

    /// @brief Revalidate one retained materialization evidence request.
    /// @return Active only when the exact current binding and rights state pass.
    /// @note This check creates no authorization grant or persistent lease.
    [[nodiscard]] DisclosureLeaseStatus revalidateEvidence(
        const DisclosureRevalidationRequest& request) const;

    /**
     * @brief Revoke one lease and all leases for a tenant/entity pair.
     * @param tenant_id Exact trusted tenant; unknown values revoke nothing.
     * @param entity_id Exact knowledge entity ID; empty revokes all entity leases
     *        for the tenant.
     * @return Number of in-process leases marked revoked.
     */
    [[nodiscard]] std::size_t revoke(
        std::string_view tenant_id,
        std::string_view entity_id = {});

    /**
     * @brief Remove expired and revoked leases that are no longer useful.
     * @param now Time used for expiry checks.
     * @return Number of entries removed.
     * @note Revocation is still enforced by lease identity; removing a revoked
     *       entry is fail-closed because revalidation cannot find the lease.
     */
    std::size_t pruneExpired(
        Clock::time_point now = Clock::now());

    /// @brief Return the bounded number of leases currently retained.
    [[nodiscard]] std::size_t retainedLeaseCount() const;

private:
    const IDisclosureRevalidator* revalidator_;
    std::chrono::seconds ttl_;
    std::size_t max_leases_;
    mutable std::mutex mutex_;
    std::uint64_t next_sequence_ = 1;
    std::unordered_map<std::string, DisclosureLease> leases_;
};

} // namespace themis::excerpt
