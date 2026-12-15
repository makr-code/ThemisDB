// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_provider.h"
#include "server/tenant_entity_operation_service.h"

namespace themis::server {

/**
 * @brief Durable tenant-scoped store for authoritative Excerpt source rights.
 * @note The store persists host-supplied snapshots and never infers a decision
 *       from source identity, license text, origin or caller claims.
 */
class ExcerptRightsStore final : public excerpt::SourceProvider {
public:
    struct CurrentRevisionRecord {
        excerpt::SourceRevision revision;
        std::string primary_key;
        std::string persisted_json;
    };

    struct CurrentRightsRecord {
        excerpt::SourceRightsSnapshot rights;
        std::string primary_key;
        std::string persisted_json;
    };

    ExcerptRightsStore(
        TenantEntityOperationService& operations,
        const excerpt::SourceProvider& revision_provider) noexcept;

    [[nodiscard]] excerpt::KnowledgeEntityResult<excerpt::SourceRevision>
    resolveRevision(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

    [[nodiscard]] excerpt::KnowledgeEntityResult<
        excerpt::SourceRightsSnapshot>
    resolveCurrentRights(
        std::string_view rights_record_ref) const override;

    /**
     * @brief Persist one immutable rights record snapshot under exact write grant.
     * @note Revocation is represented by a new host-authoritative snapshot.
     */
    [[nodiscard]] TenantEntityOperationService::Result put(
        const TenantEntityOperationService::Identity& identity,
        const excerpt::SourceRightsSnapshot& rights) const;

    /**
     * @brief Persist one host-authoritative source-revision-to-rights mapping.
     * @return Success only after the exact deterministic JSON mapping row commits.
     * @note Publication must fence this row instead of consulting the provider
     *       directly in the commit path.
     */
    [[nodiscard]] TenantEntityOperationService::Result putRevision(
        const TenantEntityOperationService::Identity& identity,
        const excerpt::SourceRevision& revision) const;

    /**
     * @brief Set trusted disclosure identity for the lifetime of one host read.
     * @note This scoped identity is copied into the provider call; it never falls
     *       back to ambient thread state.
     */
    [[nodiscard]] excerpt::KnowledgeEntityResult<
        excerpt::SourceRightsSnapshot>
    resolveCurrentRights(
        const excerpt::DisclosureIdentity& identity,
        std::string_view rights_record_ref) const override;

    /**
     * @brief Resolve the persisted current-rights row with transaction-fence data.
     * @return The decoded rights snapshot and exact stored JSON used to prevent a
     *         concurrent rights replacement from racing publication commit.
     */
    [[nodiscard]] excerpt::KnowledgeEntityResult<CurrentRightsRecord>
    currentRightsRecord(
        const excerpt::DisclosureIdentity& identity,
        std::string_view rights_record_ref) const;

    /**
     * @brief Resolve one persisted authoritative source revision with fence data.
     * @return The exact revision mapping and stored JSON used as a publication
     *         CAS fence, or an error when no unique persisted row is available.
     */
    [[nodiscard]] excerpt::KnowledgeEntityResult<CurrentRevisionRecord>
    currentRevisionRecord(
        const excerpt::DisclosureIdentity& identity,
        std::string_view source_id,
        std::string_view source_revision_id) const;

private:
    static std::optional<std::string> revisionPrimaryKey(
        std::string_view tenant_id,
        std::string_view source_id,
        std::string_view source_revision_id);
    static std::optional<std::string> primaryKey(
        std::string_view tenant_id,
        std::string_view rights_record_ref);
    static std::optional<excerpt::SourceRightsSnapshot> decode(
        std::string_view json);

    TenantEntityOperationService& operations_;
    const excerpt::SourceProvider& revision_provider_;
};

} // namespace themis::server
