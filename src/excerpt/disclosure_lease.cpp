// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/disclosure_lease.h"

#include <algorithm>
#include <stdexcept>

namespace themis::excerpt {

namespace {

std::string makeLeaseId(
    const DisclosureRevalidationRequest& request,
    std::uint64_t sequence) {
    const auto digest_seed =
        request.identity.tenant_id + "\x1f" +
        request.entity.knowledge_entity_id + "\x1f" +
        request.binding_id + "\x1f" +
        std::to_string(request.binding_revision) + "\x1f" +
        request.source_revision_id + "\x1f" +
        std::to_string(sequence);
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char ch : digest_seed) {
        hash ^= ch;
        hash *= 1099511628211ULL;
    }
    char encoded[17]{};
    constexpr char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; --i) {
        encoded[i] = hex[hash & 0x0f];
        hash >>= 4;
    }
    return std::string(encoded, 16);
}

DisclosureLeaseStatus mapStatus(DisclosureRevalidationStatus status) noexcept {
    switch (status) {
        case DisclosureRevalidationStatus::Active:
            return DisclosureLeaseStatus::Active;
        case DisclosureRevalidationStatus::AuthenticationRequired:
            return DisclosureLeaseStatus::AuthenticationRequired;
        case DisclosureRevalidationStatus::AuthorizationDenied:
            return DisclosureLeaseStatus::AuthorizationDenied;
        case DisclosureRevalidationStatus::BindingRevoked:
            return DisclosureLeaseStatus::Revoked;
        case DisclosureRevalidationStatus::CrossTenant:
            return DisclosureLeaseStatus::CrossTenant;
        case DisclosureRevalidationStatus::SourceRightsUnavailable:
            return DisclosureLeaseStatus::SourceUnavailable;
        case DisclosureRevalidationStatus::RevalidationUnavailable:
            return DisclosureLeaseStatus::RevalidationUnavailable;
    }
    return DisclosureLeaseStatus::RevalidationUnavailable;
}

} // namespace

bool DisclosureLease::active(std::chrono::steady_clock::time_point now) const noexcept {
    return !revoked_ && now < expires_at_;
}

DisclosureLeaseManager::DisclosureLeaseManager(
    const IDisclosureRevalidator* revalidator,
    std::chrono::seconds ttl,
    std::size_t max_leases)
    : revalidator_(revalidator), ttl_(ttl), max_leases_(max_leases) {
    if (ttl_.count() <= 0) {
        throw std::invalid_argument("Disclosure lease TTL must be positive");
    }
    if (max_leases_ == 0) {
        throw std::invalid_argument("Disclosure lease limit must be positive");
    }
}

std::pair<DisclosureLeaseStatus, DisclosureLease>
DisclosureLeaseManager::acquire(
    const DisclosureRevalidationRequest& request,
    Clock::time_point now) {
    if (request.identity.principal.empty() ||
        request.identity.tenant_id.empty()) {
        return {DisclosureLeaseStatus::AuthenticationRequired, {}};
    }
    if (request.entity.tenant_id.empty() ||
        request.entity.tenant_id != request.identity.tenant_id) {
        return {DisclosureLeaseStatus::CrossTenant, {}};
    }
    if (!revalidator_) {
        return {DisclosureLeaseStatus::RevalidationUnavailable, {}};
    }

    const auto provider_status = revalidator_->revalidate(request);
    const auto status = mapStatus(provider_status);
    if (status != DisclosureLeaseStatus::Active) {
        return {status, {}};
    }

    DisclosureLease lease;
    std::lock_guard<std::mutex> lock(mutex_);
    lease.id_ = makeLeaseId(request, next_sequence_);
    if (next_sequence_ == UINT64_MAX) {
        next_sequence_ = 1;
    } else {
        ++next_sequence_;
    }
    lease.request_ = request;
    lease.expires_at_ = now + ttl_;

    for (auto it = leases_.begin(); it != leases_.end();) {
        if (!it->second.active(now)) {
            it = leases_.erase(it);
        } else {
            ++it;
        }
    }
    if (leases_.size() >= max_leases_) {
        auto oldest = leases_.begin();
        for (auto it = leases_.begin(); it != leases_.end(); ++it) {
            if (it->second.expires_at_ < oldest->second.expires_at_) {
                oldest = it;
            }
        }
        leases_.erase(oldest);
    }
    leases_[lease.id_] = lease;
    return {DisclosureLeaseStatus::Active, lease};
}

DisclosureLeaseStatus DisclosureLeaseManager::revalidate(
    const DisclosureLease& lease,
    Clock::time_point now) const {
    if (lease.request().identity.principal.empty() ||
        lease.request().identity.tenant_id.empty()) {
        return DisclosureLeaseStatus::AuthenticationRequired;
    }
    if (!lease.active(now)) {
        return DisclosureLeaseStatus::Expired;
    }
    if (lease.request().entity.tenant_id !=
        lease.request().identity.tenant_id) {
        return DisclosureLeaseStatus::CrossTenant;
    }
    if (!revalidator_) {
        return DisclosureLeaseStatus::RevalidationUnavailable;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto stored = leases_.find(std::string(lease.id()));
    if (stored == leases_.end() || stored->second.revoked_) {
        return DisclosureLeaseStatus::Revoked;
    }
    if (!stored->second.active(now)) {
        return DisclosureLeaseStatus::Expired;
    }
    const auto provider_status = revalidator_->revalidate(lease.request());
    return mapStatus(provider_status);
}

DisclosureLeaseStatus DisclosureLeaseManager::revalidateEvidence(
    const DisclosureRevalidationRequest& request) const {
    if (request.identity.principal.empty() ||
        request.identity.tenant_id.empty() ||
        request.identity.credential_revision_handle.empty()) {
        return DisclosureLeaseStatus::AuthenticationRequired;
    }
    if (request.entity.tenant_id.empty() ||
        request.entity.tenant_id != request.identity.tenant_id) {
        return DisclosureLeaseStatus::CrossTenant;
    }
    if (!revalidator_) {
        return DisclosureLeaseStatus::RevalidationUnavailable;
    }
    return mapStatus(revalidator_->revalidate(request));
}

std::size_t DisclosureLeaseManager::revoke(
    std::string_view tenant_id,
    std::string_view entity_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (auto& [id, lease] : leases_) {
        if (lease.request_.identity.tenant_id != tenant_id ||
            (!entity_id.empty() &&
             lease.request_.entity.knowledge_entity_id != entity_id)) {
            continue;
        }
        if (!lease.revoked_) {
            lease.revoked_ = true;
            ++count;
        }
    }
    return count;
}

std::size_t DisclosureLeaseManager::pruneExpired(
    Clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (auto it = leases_.begin(); it != leases_.end();) {
        if (!it->second.active(now)) {
            it = leases_.erase(it);
            ++count;
        } else {
            ++it;
        }
    }
    return count;
}

std::size_t DisclosureLeaseManager::retainedLeaseCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return leases_.size();
}

} // namespace themis::excerpt
