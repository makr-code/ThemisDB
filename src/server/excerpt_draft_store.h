// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/excerpt_draft.h"
#include "excerpt/synthesis_draft.h"
#include "server/excerpt_binding_store.h"
#include "server/tenant_entity_operation_service.h"

namespace themis::server {

/// @brief Durable tenant-scoped Excerpt draft store.
class ExcerptDraftStore {
public:
    ExcerptDraftStore(
        TenantEntityOperationService& operations,
        ExcerptBindingStore& bindings) noexcept;

    [[nodiscard]] TenantEntityOperationService::Result put(
        const TenantEntityOperationService::Identity& identity,
        const excerpt::ExcerptDraft& draft) const;

    [[nodiscard]] TenantEntityOperationService::Result read(
        const excerpt::DisclosureIdentity& identity,
        const excerpt::KnowledgeEntityReference& entity,
        std::string_view excerpt_id) const;

private:
    TenantEntityOperationService& operations_;
    ExcerptBindingStore& bindings_;
};

/// @brief Durable tenant-scoped Synthesis draft store.
class SynthesisDraftStore {
public:
    SynthesisDraftStore(
        TenantEntityOperationService& operations,
        ExcerptDraftStore& excerpts) noexcept;

    [[nodiscard]] TenantEntityOperationService::Result put(
        const TenantEntityOperationService::Identity& identity,
        const excerpt::SynthesisDraft& synthesis) const;

    [[nodiscard]] TenantEntityOperationService::Result read(
        const excerpt::DisclosureIdentity& identity,
        const excerpt::KnowledgeEntityReference& entity,
        std::string_view synthesis_id) const;

private:
    TenantEntityOperationService& operations_;
    ExcerptDraftStore& excerpts_;
};

} // namespace themis::server
