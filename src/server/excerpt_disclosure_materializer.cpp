// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_disclosure_materializer.h"

namespace themis::server {

ExcerptDisclosureMaterializer::ExcerptDisclosureMaterializer(
    TrustedExcerptEntityRepository& repository,
    ExcerptBindingStore* bindings,
    ExcerptDraftStore* drafts,
    SynthesisDraftStore* syntheses,
    ExcerptRightsStore* rights,
    std::uint64_t rights_max_age_ms) noexcept
    : repository_(repository),
      bindings_(bindings),
      drafts_(drafts),
      syntheses_(syntheses),
      rights_(rights),
      rights_max_age_ms_(rights_max_age_ms) {}

excerpt::DisclosureMaterializationResult
ExcerptDisclosureMaterializer::materialize(
    const excerpt::DisclosureRevalidationRequest& request,
    std::string_view operation) const {
    if (request.identity.principal.empty() ||
        request.identity.tenant_id.empty() ||
        request.identity.credential_revision_handle.empty() ||
        request.entity.tenant_id != request.identity.tenant_id) {
        return {};
    }
    if (operation == "excerpt.entity.read" ||
        operation == "excerpt.disclosure.materialize") {
        const TenantEntityOperationService::Identity identity{
            request.identity.principal,
            request.identity.tenant_id,
            request.identity.credential_revision_handle};
        const auto result = repository_.read(identity, request.entity);
        if (!result.ok() || !result.has_document) {
            return {};
        }
        const auto encoded =
            excerpt::encodeKnowledgeEntity(result.document);
        if (!encoded) {
            return {};
        }
        return {true, "application/json", *encoded};
    }
    if (operation == "excerpt.draft.read" && drafts_ && bindings_) {
        const auto history = bindings_->bindingHistory(
            request.identity,
            request.entity.knowledge_entity_id,
            request.binding_id);
        if (!history) {
            return {};
        }
        const excerpt::EntitySourceBinding* selected = nullptr;
        for (const auto& binding : *history) {
            if (binding.binding_revision == request.binding_revision) {
                selected = &binding;
                break;
            }
        }
        if (!selected ||
            selected->source_revision_id != request.source_revision_id) {
            return {};
        }
        const auto stored = drafts_->read(
            request.identity, request.entity, request.resource_id);
        if (!stored.ok() || !stored.entity_json) {
            return {};
        }
        const auto draft =
            excerpt::decodeExcerptDraft(*stored.entity_json);
        if (!draft) {
            return {};
        }
        if (!rights_ || rights_max_age_ms_ == 0) {
            return {};
        }
        excerpt::SourceBindingDisclosureRevalidator revalidator(
            *rights_, *bindings_,
            excerpt::SourceRightsObservation{0, rights_max_age_ms_});
        std::vector<excerpt::DisclosureRevalidationRequest> result_evidence;
        for (const auto& entry : draft->entries) {
            const auto active = bindings_->currentBindingForSource(
                request.identity, request.entity,
                entry.source.source_id, entry.source.revision_id);
            if (!active) {
                return {};
            }
            auto evidence_request =
                excerpt::DisclosureRevalidationRequest{
                    request.identity, request.entity,
                    request.resource_id,
                    active->binding.binding_id,
                    active->binding.binding_revision,
                    active->binding.source_revision_id};
            if (revalidator.revalidate(evidence_request) !=
                excerpt::DisclosureRevalidationStatus::Active) {
                return {};
            }
            result_evidence.push_back(std::move(evidence_request));
        }
        return {true, "application/json", *stored.entity_json,
                std::move(result_evidence)};
    }
    if (operation == "excerpt.synthesis.read" &&
        syntheses_ && drafts_ && bindings_ && rights_ &&
        rights_max_age_ms_ != 0) {
        const auto stored = syntheses_->read(
            request.identity, request.entity, request.resource_id);
        if (!stored.ok() || !stored.entity_json) {
            return {};
        }
        const auto synthesis =
            excerpt::decodeSynthesisDraft(*stored.entity_json);
        if (!synthesis) {
            return {};
        }
        excerpt::SourceBindingDisclosureRevalidator revalidator(
            *rights_, *bindings_,
            excerpt::SourceRightsObservation{0, rights_max_age_ms_});
        std::vector<excerpt::DisclosureRevalidationRequest> result_evidence;
        const auto validate_excerpt =
            [&](const excerpt::ExcerptRevisionReference& reference) {
                const auto excerpt_record = drafts_->read(
                    request.identity, request.entity,
                    reference.excerpt_id);
                if (!excerpt_record.ok() || !excerpt_record.entity_json) {
                    return false;
                }
                const auto draft =
                    excerpt::decodeExcerptDraft(*excerpt_record.entity_json);
                if (!draft || draft->revision != reference.revision) {
                    return false;
                }
                for (const auto& entry : draft->entries) {
                    const auto active = bindings_->currentBindingForSource(
                        request.identity, request.entity,
                        entry.source.source_id, entry.source.revision_id);
                    if (!active) {
                        return false;
                    }
                    auto evidence_request =
                        excerpt::DisclosureRevalidationRequest{
                            request.identity, request.entity,
                            reference.excerpt_id,
                            active->binding.binding_id,
                            active->binding.binding_revision,
                            active->binding.source_revision_id};
                    if (revalidator.revalidate(evidence_request) !=
                        excerpt::DisclosureRevalidationStatus::Active) {
                        return false;
                    }
                    result_evidence.push_back(
                        std::move(evidence_request));
                }
                return true;
            };
        for (const auto& claim : synthesis->claims) {
            for (const auto& supporting : claim.supporting_excerpts) {
                if (!validate_excerpt(supporting)) {
                    return {};
                }
            }
            for (const auto& counterevidence : claim.counterevidence) {
                if (!validate_excerpt(counterevidence)) {
                    return {};
                }
            }
        }
        return {true, "application/json", *stored.entity_json,
                std::move(result_evidence)};
    }
    return {};
}

} // namespace themis::server
