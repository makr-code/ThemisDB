// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/knowledge_entity.h"
#include "server/tenant_entity_operation_service.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace themis::server {

/**
 * @brief Trusted-server persistence adapter for version-1 Excerpt entities.
 *
 * This is an internal server seam, not a transport API. The caller must pass
 * identity data issued by the trusted authentication/tenant boundary. Entity
 * and tenant identifiers select a resource but grant no access. Each operation
 * reuses TenantEntityOperationService's exact collection grant and its
 * credential, tenant-directory, and policy commit fences. The adapter does not
 * admit sources or establish source rights/currentness.
 *
 * The base and one matching profile are stored in the same JSON entity row.
 * The standalone `themis_excerpt` target remains independent of server and
 * storage dependencies.
 */
class TrustedExcerptEntityRepository {
public:
    /// @brief Operation domain used when resolving a durable retry record.
    enum class Operation { Create, Replace };

    /// @brief Safe persistence result; diagnostics never include entity content.
    enum class Outcome {
        Success,
        Replay,
        NotFound,
        Conflict,
        InvalidOrCorrupt,
        Unauthorized,
        DefiniteNoCommit,
        OutcomeUnknown
    };

    struct Result {
        Outcome outcome = Outcome::DefiniteNoCommit;
        themis::excerpt::KnowledgeEntityDocument document;
        bool has_document = false;
        std::string diagnostic;

        [[nodiscard]] bool ok() const noexcept {
            return outcome == Outcome::Success || outcome == Outcome::Replay;
        }
    };

    /**
     * @brief Borrow the trusted tenant entity operation service.
     * @param operations Service that owns trusted identity checks and commit fences;
     *        it must outlive this adapter and all calls.
     */
    explicit TrustedExcerptEntityRepository(
        TenantEntityOperationService& operations) noexcept;

    /**
     * @brief Atomically create a base/profile aggregate and its idempotency state.
     * @param identity Trusted middleware-issued principal, tenant and credential revision.
     * @param document Version-1 base and exactly one matching profile; both logical
     *        revisions must be 1 and base tenant must match the trusted identity.
     * @param idempotency_key Tenant- and operation-scoped retry key, 1-256 bytes.
     * @return Success, Replay, Conflict, InvalidOrCorrupt, Unauthorized,
     *         DefiniteNoCommit or OutcomeUnknown. A replay returns no entity body.
     * @note No profile row is written separately. Authorization is not inferred from
     *       any field in document.
     */
    [[nodiscard]] Result create(
        const TenantEntityOperationService::Identity& identity,
        const themis::excerpt::KnowledgeEntityDocument& document,
        std::string_view idempotency_key) const;

    /**
     * @brief Read one coherent base/profile aggregate under a trusted read grant.
     * @param identity Trusted middleware-issued principal, tenant and credential revision.
     * @param reference Tenant/entity selector with 1-256 byte opaque IDs and
     *        no ASCII whitespace/control characters; it conveys no access rights.
     * @return Success with one decoded aggregate, NotFound only when no row exists,
     *         or a safe authorization, integrity or transaction outcome.
     * @note The trusted host must recheck authorization at its actual disclosure
     *       boundary. This adapter does not serve network requests.
     */
    [[nodiscard]] Result read(
        const TenantEntityOperationService::Identity& identity,
        const themis::excerpt::KnowledgeEntityReference& reference) const;

    /**
     * @brief Replace a complete aggregate using both expected logical revisions.
     * @param identity Trusted middleware-issued principal, tenant and credential revision.
     * @param reference Immutable tenant/entity selector with 1-256 byte opaque
     *        IDs and no ASCII whitespace/control characters; it conveys no access rights.
     * @param expected_base_revision Current expected base revision.
     * @param expected_profile_revision Current expected profile revision.
     * @param replacement Complete matching base/profile document. Each changed
     *        record must advance by exactly one; unchanged records must retain
     *        their revision. Identity and kind cannot change.
     * @param idempotency_key Tenant- and operation-scoped retry key, 1-256 bytes.
     * @return Success, Replay, Conflict, InvalidOrCorrupt, Unauthorized,
     *         DefiniteNoCommit or OutcomeUnknown. A replay returns no entity body.
     */
    [[nodiscard]] Result replace(
        const TenantEntityOperationService::Identity& identity,
        const themis::excerpt::KnowledgeEntityReference& reference,
        std::uint64_t expected_base_revision,
        std::uint64_t expected_profile_revision,
        const themis::excerpt::KnowledgeEntityDocument& replacement,
        std::string_view idempotency_key) const;

    /**
     * @brief Resolve a previously submitted durable idempotency outcome.
     * @param identity Trusted middleware-issued principal, tenant and credential revision.
     * @param reference Tenant/entity selector with 1-256 byte opaque IDs and
     *        no ASCII whitespace/control characters; it conveys no access rights.
     * @param operation The server-selected create or replace operation.
     * @param idempotency_key Original retry key.
     * @return Replay for a committed operation, Conflict or DefiniteNoCommit for
     *         recorded terminal outcomes, OutcomeUnknown for an unresolved/pending
     *         key, InvalidOrCorrupt for malformed durable state, or Unauthorized.
     * @note An absent row is not interpreted as proof that an ambiguous commit failed.
     */
    [[nodiscard]] Result resolve(
        const TenantEntityOperationService::Identity& identity,
        const themis::excerpt::KnowledgeEntityReference& reference,
        Operation operation,
        std::string_view idempotency_key) const;

private:
    [[nodiscard]] Result executeMutation(
        const TenantEntityOperationService::Identity& identity,
        Operation operation,
        const themis::excerpt::KnowledgeEntityReference& reference,
        const themis::excerpt::KnowledgeEntityDocument* replacement,
        std::uint64_t expected_base_revision,
        std::uint64_t expected_profile_revision,
        std::string_view idempotency_key) const;

    [[nodiscard]] Result recordNoCommit(
        const TenantEntityOperationService::Identity& identity,
        Operation operation,
        const themis::excerpt::KnowledgeEntityReference& reference,
        std::string_view idempotency_key,
        std::string_view request_digest) const;

    TenantEntityOperationService& operations_;
};

} // namespace themis::server
