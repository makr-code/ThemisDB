// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/source_provider.h"

#include "excerpt/source_binding.h"
#include "excerpt/knowledge_entity.h"

#include <utility>

namespace themis::excerpt {

SnapshotSourceRevisionProvider::SnapshotSourceRevisionProvider(
    std::vector<SourceRevision> revisions,
    std::vector<SourceRightsRecord> rights)
    : revisions_(std::move(revisions)),
      rights_(std::move(rights)) {}

SourceRevisionResolution SnapshotSourceRevisionProvider::resolve(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    SourceRevisionResolution resolution;

    std::optional<SourceRevision> exact_revision;
    for (const auto& revision : revisions_) {
        if (revision.source_id != source_id ||
            revision.source_revision_id != source_revision_id) {
            continue;
        }
        if (exact_revision.has_value()) {
            return resolution;
        }
        exact_revision = revision;
    }
    if (!exact_revision.has_value()) {
        return resolution;
    }

    std::optional<SourceRightsRecord> exact_rights;
    for (const auto& rights : rights_) {
        if (rights.rights_record_ref != exact_revision->rights_record_ref) {
            continue;
        }
        if (exact_rights.has_value()) {
            resolution.revision = exact_revision;
            return resolution;
        }
        exact_rights = rights;
    }
    resolution.revision = exact_revision;
    resolution.rights = exact_rights;
    return resolution;
}

CompositeSourceRevisionProvider::CompositeSourceRevisionProvider(
    std::vector<Registration> registrations)
    : registrations_(std::move(registrations)) {}

SourceRevisionResolution CompositeSourceRevisionProvider::resolve(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    SourceRevisionResolution resolution;
    const SourceRevisionProvider* match = nullptr;
    for (const auto& registration : registrations_) {
        if (registration.source_id != source_id) {
            continue;
        }
        if (match != nullptr || registration.provider == nullptr) {
            return resolution;
        }
        match = registration.provider;
    }
    if (match == nullptr) {
        return resolution;
    }
    const auto provider_result =
        match->resolve(source_id, source_revision_id);
    if (!provider_result.revision.has_value()) {
        return resolution;
    }
    return provider_result;
}

KnowledgeEntityResult<SourceRevisionResolution> admitSourceUse(
    const EntitySourceBinding& binding,
    const SourceRevisionResolution& resolution) {
    const auto reject = [] {
        return KnowledgeEntityResult<SourceRevisionResolution>(
            KnowledgeEntityError("source use is not admitted"));
    };
    if (binding.state != EntitySourceBindingState::Active ||
        !resolution.isUseAllowed()) {
        return reject();
    }
    if (!resolution.revision ||
        binding.source_id != resolution.revision->source_id ||
        binding.source_revision_id != resolution.revision->source_revision_id ||
        binding.source_id.empty() ||
        binding.source_revision_id.empty() ||
        binding.binding_policy_ref.empty()) {
        return reject();
    }
    if (!resolution.rights ||
        resolution.rights->rights_record_ref !=
            resolution.revision->rights_record_ref ||
        resolution.rights->schema_version != 1 ||
        resolution.rights->status != SourceRightsStatus::Granted ||
        resolution.rights->checked_at_ms == 0) {
        return reject();
    }
    return resolution;
}

} // namespace themis::excerpt
