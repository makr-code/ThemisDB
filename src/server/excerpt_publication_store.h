// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "server/excerpt_draft_store.h"
#include "server/excerpt_rights_store.h"

namespace themis::server {

enum class PublicationArtifactKind { Excerpt, Synthesis };

struct ExcerptPublicationRecord {
    std::uint32_t schema_version = 1;
    PublicationArtifactKind artifact_kind = PublicationArtifactKind::Excerpt;
    excerpt::KnowledgeEntityReference entity;
    std::string artifact_id;
    std::uint64_t artifact_revision = 0;
    std::vector<std::string> rights_record_refs;
    std::string reviewer_principal;
    std::string approver_principal;
    std::uint64_t reviewed_at_ms = 0;
    std::string content_sha256;
    std::uint64_t publication_revision = 0;
};

/**
 * @brief Durable reviewed-publication gate for Excerpt and Synthesis drafts.
 * @note Publication requires exact write/approve policy, a live approver
 *       credential, exact stored draft revision, a fresh durable rights decision
 *       and an append-only publication revision. The approved commit CAS-fences
 *       the exact primary JSON and every referenced Excerpt, binding-history and
 *       rights row read during validation; a concurrent replacement fails closed.
 */
class ExcerptPublicationStore {
public:
    ExcerptPublicationStore(
        TenantEntityOperationService& operations,
        ExcerptDraftStore& excerpts,
        SynthesisDraftStore& syntheses,
        ExcerptBindingStore& bindings,
        ExcerptRightsStore& rights,
        std::uint64_t rights_max_age_ms) noexcept;

    [[nodiscard]] TenantEntityOperationService::Result publishExcerpt(
        const TenantEntityOperationService::Identity& reviewer,
        const TenantEntityOperationService::Identity& approver,
        const excerpt::KnowledgeEntityReference& entity,
        std::string_view excerpt_id,
        std::uint64_t excerpt_revision) const;

    [[nodiscard]] TenantEntityOperationService::Result publishSynthesis(
        const TenantEntityOperationService::Identity& reviewer,
        const TenantEntityOperationService::Identity& approver,
        const excerpt::KnowledgeEntityReference& entity,
        std::string_view synthesis_id,
        std::uint64_t synthesis_revision) const;

    [[nodiscard]] TenantEntityOperationService::Result readLatest(
        const excerpt::DisclosureIdentity& identity,
        const excerpt::KnowledgeEntityReference& entity,
        PublicationArtifactKind kind,
        std::string_view artifact_id) const;

private:
    [[nodiscard]] TenantEntityOperationService::Result publish(
        const TenantEntityOperationService::Identity& reviewer,
        const TenantEntityOperationService::Identity& approver,
        const excerpt::KnowledgeEntityReference& entity,
        PublicationArtifactKind kind,
        std::string_view artifact_id,
        std::uint64_t artifact_revision) const;

    ExcerptBindingStore& bindings_;
    TenantEntityOperationService& operations_;
    ExcerptDraftStore& excerpts_;
    SynthesisDraftStore& syntheses_;
    ExcerptRightsStore& rights_;
    std::uint64_t rights_max_age_ms_;
};

} // namespace themis::server
