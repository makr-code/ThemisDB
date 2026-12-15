// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_provider.h"
#include "server/tenant_entity_operation_service.h"

namespace themis::server {

/**
 * @brief Durable tenant-scoped store for immutable Excerpt source bindings.
 * @note Reads and appends use the exact tenant/collection policy and credential
 *       fences from TenantEntityOperationService. This adapter never infers
 *       rights, ownership or admission from binding contents.
 */
class ExcerptBindingStore final : public excerpt::BindingHistoryProvider {
public:
    struct CurrentBindingRecord {
        excerpt::EntitySourceBinding binding;
        std::string primary_key;
        std::string persisted_json;
    };

    explicit ExcerptBindingStore(
        TenantEntityOperationService& operations) noexcept;

    [[nodiscard]] excerpt::KnowledgeEntityResult<
        std::vector<excerpt::EntitySourceBinding>>
    bindingHistory(
        const excerpt::DisclosureIdentity& identity,
        std::string_view knowledge_entity_id,
        std::string_view binding_id) const override;

    /**
     * @brief Resolve one unique latest active binding for an exact source locator.
     * @return The matching latest binding plus its authoritative entity-history
     *         row for transaction fencing, or a fail-closed error if the source
     *         has no unique current active binding.
     */
    [[nodiscard]] excerpt::KnowledgeEntityResult<CurrentBindingRecord>
    currentBindingForSource(
        const excerpt::DisclosureIdentity& identity,
        const excerpt::KnowledgeEntityReference& entity,
        std::string_view source_id,
        std::string_view source_revision_id) const;

    /**
     * @brief Append one immutable binding revision under a trusted identity.
     * @return Service success only after fenced tenant transaction commit.
     * @note The caller must establish operation authorization and source-rights
     *       admission before appending. This store only enforces shape and
     *       append ordering for the exact binding entity.
     */
    [[nodiscard]] TenantEntityOperationService::Result append(
        const TenantEntityOperationService::Identity& identity,
        const excerpt::EntitySourceBinding& binding) const;

private:
    static std::optional<std::string> primaryKey(
        std::string_view tenant_id,
        std::string_view knowledge_entity_id);

    TenantEntityOperationService& operations_;
};

} // namespace themis::server
