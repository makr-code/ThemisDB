// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/source_provider.h"

#include <set>
#include <chrono>
#include <set>
#include <span>
#include <string>
#include <utility>

namespace themis::excerpt {
namespace {

KnowledgeEntityResult<std::monostate> denied(std::string message) {
    return KnowledgeEntityError(std::move(message));
}

bool equalBinding(const EntitySourceBinding& lhs,
                  const EntitySourceBinding& rhs) {
    return lhs.schema_version == rhs.schema_version &&
           lhs.binding_id == rhs.binding_id &&
           lhs.knowledge_entity_ref.tenant_id == rhs.knowledge_entity_ref.tenant_id &&
           lhs.knowledge_entity_ref.knowledge_entity_id ==
               rhs.knowledge_entity_ref.knowledge_entity_id &&
           lhs.binding_revision == rhs.binding_revision &&
           lhs.source_id == rhs.source_id &&
           lhs.source_revision_id == rhs.source_revision_id &&
           lhs.binding_policy_ref == rhs.binding_policy_ref &&
           lhs.state == rhs.state &&
           lhs.created_at_ms == rhs.created_at_ms;
}

} // namespace

SnapshotSourceProvider::SnapshotSourceProvider(
    std::vector<SourceRevision> revisions,
    std::vector<SourceRightsSnapshot> rights_snapshots)
    : revisions_(std::move(revisions)),
      rights_snapshots_(std::move(rights_snapshots)) {}

KnowledgeEntityResult<SourceRevision>
SnapshotSourceProvider::resolveRevision(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    const SourceRevision* match = nullptr;
    for (const auto& revision : revisions_) {
        if (revision.source_id != source_id ||
            revision.source_revision_id != source_revision_id) {
            continue;
        }
        if (match) {
            return KnowledgeEntityError("source revision ambiguous");
        }
        match = &revision;
    }
    if (!match) {
        return KnowledgeEntityError("source revision unavailable");
    }
    if (!encodeSourceRevision(*match)) {
        return KnowledgeEntityError("source revision invalid");
    }
    return *match;
}

KnowledgeEntityResult<SourceRightsSnapshot>
SnapshotSourceProvider::resolveCurrentRights(
    std::string_view rights_record_ref) const {
    const SourceRightsSnapshot* match = nullptr;
    for (const auto& rights : rights_snapshots_) {
        if (rights.rights_record_ref != rights_record_ref) {
            continue;
        }
        if (match) {
            return KnowledgeEntityError("source rights ambiguous");
        }
        match = &rights;
    }
    if (!match) {
        return KnowledgeEntityError("source rights unavailable");
    }
    return *match;
}

CompositeSourceProvider::CompositeSourceProvider(
    std::vector<Registration> registrations)
    : registrations_(std::move(registrations)) {}

KnowledgeEntityResult<const SourceProvider*>
CompositeSourceProvider::providerFor(std::string_view source_id) const {
    const SourceProvider* match = nullptr;
    for (const auto& registration : registrations_) {
        if (registration.source_id != source_id) {
            continue;
        }
        if (!registration.provider || match) {
            return KnowledgeEntityError("source provider ambiguous");
        }
        match = registration.provider;
    }
    if (!match) {
        return KnowledgeEntityError("source provider unavailable");
    }
    return match;
}

KnowledgeEntityResult<SourceRevision>
CompositeSourceProvider::resolveRevision(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    const auto provider = providerFor(source_id);
    if (!provider) {
        return provider.error();
    }
    return (*provider)->resolveRevision(source_id, source_revision_id);
}

KnowledgeEntityResult<SourceRightsSnapshot>
CompositeSourceProvider::resolveCurrentRights(
    std::string_view rights_record_ref) const {
    const SourceRightsSnapshot* match = nullptr;
    std::size_t matches = 0;
    SourceRightsSnapshot resolved;
    for (const auto& registration : registrations_) {
        if (!registration.provider) {
            return KnowledgeEntityError("source provider unavailable");
        }
        const auto rights =
            registration.provider->resolveCurrentRights(rights_record_ref);
        if (!rights) {
            continue;
        }
        if (matches++) {
            return KnowledgeEntityError("source rights provider ambiguous");
        }
        resolved = *rights;
        match = &resolved;
    }
    if (!match) {
        return KnowledgeEntityError("source rights unavailable");
    }
    return *match;
}

SnapshotBindingHistoryProvider::SnapshotBindingHistoryProvider(
    std::vector<EntitySourceBinding> bindings)
    : bindings_(std::move(bindings)) {}

KnowledgeEntityResult<std::vector<EntitySourceBinding>>
SnapshotBindingHistoryProvider::bindingHistory(
    const DisclosureIdentity& identity,
    std::string_view knowledge_entity_id,
    std::string_view binding_id) const {
    std::vector<EntitySourceBinding> result;
    for (const auto& binding : bindings_) {
        if (binding.knowledge_entity_ref.tenant_id != identity.tenant_id ||
            binding.knowledge_entity_ref.knowledge_entity_id !=
                knowledge_entity_id ||
            binding.binding_id != binding_id) {
            continue;
        }
        if (!encodeEntitySourceBinding(binding)) {
            return KnowledgeEntityError("binding history invalid");
        }
        result.push_back(binding);
    }
    if (result.empty()) {
        return KnowledgeEntityError("binding history unavailable");
    }
    return result;
}

KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history,
    const SourceRightsObservation& observation) {
    class LegacyAdmissionProvider final : public SourceProvider {
    public:
        explicit LegacyAdmissionProvider(const SourceProvider& provider)
            : provider_(provider) {}
        KnowledgeEntityResult<SourceRevision> resolveRevision(
            std::string_view source_id,
            std::string_view revision_id) const override {
            return provider_.resolveRevision(source_id, revision_id);
        }
        KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
            std::string_view rights_record_ref) const override {
            return provider_.resolveCurrentRights(rights_record_ref);
        }
    private:
        const SourceProvider& provider_;
    } adapter(provider);
    return admitEntitySourceBinding(
        adapter, binding, binding_history, observation, {});
}

KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history,
    const SourceRightsObservation& observation,
    const DisclosureIdentity& identity) {
    constexpr std::size_t max_history = 8192;
    if (binding_history.size() > max_history || binding_history.empty() ||
        !encodeEntitySourceBinding(binding)) {
        return denied("binding admission unavailable");
    }

    const EntitySourceBinding* latest = nullptr;
    bool candidate_present = false;
    std::set<std::uint64_t> seen_revisions;
    for (const auto& entry : binding_history) {
        if (!encodeEntitySourceBinding(entry)) {
            return denied("binding history unavailable");
        }
        if (entry.binding_id != binding.binding_id ||
            entry.knowledge_entity_ref.tenant_id !=
                binding.knowledge_entity_ref.tenant_id ||
            entry.knowledge_entity_ref.knowledge_entity_id !=
                binding.knowledge_entity_ref.knowledge_entity_id) {
            return denied("binding history scope unavailable");
        }
        if (equalBinding(entry, binding)) {
            candidate_present = true;
        }
        if (!seen_revisions.emplace(entry.binding_revision).second) {
            return denied("binding history ambiguous");
        }
        if (!latest || entry.binding_revision > latest->binding_revision) {
            latest = &entry;
        } else if (entry.binding_revision == latest->binding_revision &&
                   !equalBinding(entry, *latest)) {
            return denied("binding history ambiguous");
        }
    }
    if (!candidate_present || !latest ||
        !equalBinding(*latest, binding) ||
        latest->state != EntitySourceBindingState::Active) {
        return denied("binding revoked or stale");
    }

    const auto revision =
        provider.resolveRevision(binding.source_id, binding.source_revision_id);
    if (!revision) {
        return denied("source revision unavailable");
    }
    if (revision->source_id != binding.source_id ||
        revision->source_revision_id != binding.source_revision_id ||
        !encodeSourceRevision(*revision)) {
        return denied("source revision mismatch");
    }

    const auto rights = identity.principal.empty() ||
            identity.tenant_id.empty() ||
            identity.credential_revision_handle.empty()
        ? provider.resolveCurrentRights(revision->rights_record_ref)
        : provider.resolveCurrentRights(
            identity, revision->rights_record_ref);
    if (!rights) {
        return denied("current rights unavailable");
    }
    if (rights->schema_version != 1 ||
        rights->rights_record_ref != revision->rights_record_ref ||
        rights->resolved_at_ms == 0 ||
        rights->decision != SourceRightsDecision::Allowed) {
        return denied("current rights unavailable");
    }
    if (observation.observed_at_ms == 0 ||
        rights->resolved_at_ms > observation.observed_at_ms ||
        observation.observed_at_ms - rights->resolved_at_ms >
            observation.max_age_ms) {
        return denied("current rights stale or future");
    }
    const bool has_valid_from = rights->valid_from_ms != 0;
    const bool has_valid_until = rights->valid_until_ms != 0;
    if (has_valid_from && has_valid_until &&
        rights->valid_from_ms > rights->valid_until_ms) {
        return denied("current rights validity window unavailable");
    }
    if ((has_valid_from &&
         (rights->resolved_at_ms < rights->valid_from_ms ||
          observation.observed_at_ms < rights->valid_from_ms)) ||
        (has_valid_until &&
         (rights->resolved_at_ms > rights->valid_until_ms ||
          observation.observed_at_ms > rights->valid_until_ms))) {
        return denied("current rights validity window unavailable");
    }

    return std::monostate{};
}

KnowledgeEntityResult<std::monostate> admitEntitySourceBinding(
    const SourceProvider& provider,
    const EntitySourceBinding& binding,
    std::span<const EntitySourceBinding> binding_history) {
    (void)provider;
    (void)binding;
    (void)binding_history;
    return denied("freshness observation unavailable");
}

SourceBindingDisclosureRevalidator::SourceBindingDisclosureRevalidator(
    const SourceProvider& provider,
    const BindingHistoryProvider& binding_history,
    SourceRightsObservation observation) noexcept
    : provider_(provider),
      binding_history_(binding_history),
      observation_(observation) {}

DisclosureRevalidationStatus
SourceBindingDisclosureRevalidator::revalidate(
    const DisclosureRevalidationRequest& request) const {
    if (request.identity.principal.empty() ||
        request.identity.tenant_id.empty() ||
        request.resource_id.empty() ||
        request.entity.tenant_id.empty() ||
        request.entity.tenant_id != request.identity.tenant_id ||
        request.binding_id.empty() ||
        request.binding_revision == 0 ||
        request.source_revision_id.empty()) {
        return DisclosureRevalidationStatus::AuthenticationRequired;
    }

    const auto history = binding_history_.bindingHistory(
        request.identity,
        request.entity.knowledge_entity_id,
        request.binding_id);
    if (!history) {
        return DisclosureRevalidationStatus::RevalidationUnavailable;
    }

    const EntitySourceBinding* candidate = nullptr;
    for (const auto& binding : *history) {
        if (binding.binding_id == request.binding_id &&
            binding.binding_revision == request.binding_revision &&
            binding.knowledge_entity_ref.tenant_id ==
                request.identity.tenant_id &&
            binding.knowledge_entity_ref.knowledge_entity_id ==
                request.entity.knowledge_entity_id &&
            binding.source_revision_id == request.source_revision_id) {
            if (candidate) {
                return DisclosureRevalidationStatus::RevalidationUnavailable;
            }
            candidate = &binding;
        }
    }
    if (!candidate) {
        return DisclosureRevalidationStatus::BindingRevoked;
    }

    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (now <= 0) {
        return DisclosureRevalidationStatus::RevalidationUnavailable;
    }

    SourceRightsObservation observation = observation_;
    observation.observed_at_ms = static_cast<std::uint64_t>(now);
    class AdmissionProvider final : public SourceProvider {
    public:
        AdmissionProvider(
            const SourceProvider& provider,
            const DisclosureIdentity& identity)
            : provider_(provider), identity_(identity) {}
        KnowledgeEntityResult<SourceRevision> resolveRevision(
            std::string_view source_id,
            std::string_view revision_id) const override {
            return provider_.resolveRevision(source_id, revision_id);
        }
        KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
            std::string_view rights_record_ref) const override {
            return provider_.resolveCurrentRights(identity_, rights_record_ref);
        }
    private:
        const SourceProvider& provider_;
        const DisclosureIdentity& identity_;
    } admission_provider(provider_, request.identity);

    const auto admitted = admitEntitySourceBinding(
        admission_provider, *candidate, *history, observation);
    if (!admitted) {
        if (candidate->state != EntitySourceBindingState::Active) {
            return DisclosureRevalidationStatus::BindingRevoked;
        }
        return DisclosureRevalidationStatus::SourceRightsUnavailable;
    }
    return DisclosureRevalidationStatus::Active;
}

} // namespace themis::excerpt
