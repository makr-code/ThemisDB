/**
 * @file tenant_entity_operation_service.h
 * @brief Tenant-scoped transaction operations for MCP entity mutations.
 */
#pragma once

#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <cstdint>

namespace themis {

class TransactionManager;

namespace server {

class TrustedExcerptEntityRepository;

/**
 * @brief Performs exact-grant entity operations in a tenant-mapped transaction.
 *
 * The service accepts only middleware-issued identity data, a logical
 * collection, and an unqualified primary key. A tenant snapshot, exact policy
 * grant, live requester-credential scope, static-credential lease, and tenant-directory lease are revalidated
 * and held through the transaction's commit. Missing or unsupported providers
 * fail closed; this service never accesses global/raw RocksDB keys.
 * It is not wired into the HTTP entity handler and does not provide parity with
 * that handler's encryption, geo, RAID, replication, or CDC side effects.
 */
class TenantEntityOperationService {
public:
    struct Identity {
        std::string principal;
        std::string tenant_id;
        std::string credential_revision_handle;
    };

    enum class Failure {
        None,
        InvalidInput,
        AuthenticationRequired,
        AuthorizationDenied,
        TenantUnavailable,
        TransactionFailure
    };

    struct Result {
        Failure failure = Failure::None;
        std::string message;
        std::optional<std::string> entity_json;

        [[nodiscard]] bool ok() const noexcept {
            return failure == Failure::None;
        }
    };

    /**
     * @brief Creates a service borrowing policy and tenant managers.
     * @param transactions Shared transaction manager; it must outlive requests.
     * @param auth Authentication middleware; it must outlive requests and fences.
     * @param policies Borrowed policy engine; it must outlive requests and fences.
     * @param tenants Borrowed tenant manager; it must outlive requests and fences.
     */
    TenantEntityOperationService(
        std::shared_ptr<TransactionManager> transactions,
        std::shared_ptr<AuthMiddleware> auth,
        PolicyEngine* policies,
        TenantManager* tenants);

    /**
     * @brief Stages and commits one tenant-mapped entity upsert.
     * @param identity Trusted principal, tenant, and credential revision.
     * @param collection Logical collection name, not a physical tenant table.
     * @param primary_key Unqualified entity primary key; colon and controls are invalid.
     * @param entity_json Valid JSON object to serialize as the entity.
     * @return Success only after the fenced transaction commits. A failure may
     *         represent an unconfirmed cleanup or a committed transaction with
     *         pending or unknown recovery-record publication.
     */
    [[nodiscard]] Result put(
        const Identity& identity,
        std::string_view collection,
        std::string_view primary_key,
        std::string_view entity_json) const;

    /**
     * @brief Stages and commits one tenant-mapped entity deletion.
     * @param identity Trusted principal, tenant, and credential revision.
     * @param collection Logical collection name, not a physical tenant table.
     * @param primary_key Unqualified entity primary key; colon and controls are invalid.
     * @return Success only after the fenced transaction commits. A failure may
     *         represent an unconfirmed cleanup or a committed transaction with
     *         pending or unknown recovery-record publication.
     */
    [[nodiscard]] Result erase(
        const Identity& identity,
        std::string_view collection,
        std::string_view primary_key) const;

    /**
     * @brief Commits an upsert authorized by both requester and approver.
     * @param requester Authenticated requester with a live data:write grant.
     * @param approver Authenticated approver in the same tenant with a live
     *        ai.approvals.write credential and an exact tenant approval grant.
     * @param collection Logical collection name, not a physical tenant table.
     * @param primary_key Unqualified entity primary key; colon and controls are invalid.
     * @param entity_json JSON object to serialize as the entity.
     * @return Success only after transaction commit. A failed revalidation
     *         attempts rollback; cleanup or commit outcome may be unknown, and
     *         recovery-record publication may fail after storage commits.
     * @note Policy, both credential revisions, and the tenant directory remain
     *       fenced through synchronous commit or abort. Unsupported providers
     *       and cross-tenant approvers fail closed.
     */
    [[nodiscard]] Result putApproved(
        const Identity& requester,
        const Identity& approver,
        std::string_view collection,
        std::string_view primary_key,
        std::string_view entity_json) const;

    /**
     * @brief Commits a deletion authorized by both requester and approver.
     * @param requester Authenticated requester with a live data:write grant.
     * @param approver Authenticated approver in the same tenant with a live
     *        ai.approvals.write credential and an exact tenant approval grant.
     * @param collection Logical collection name, not a physical tenant table.
     * @param primary_key Unqualified entity primary key; colon and controls are invalid.
     * @return Success only after transaction commit. A failed revalidation
     *         attempts rollback; cleanup or commit outcome may be unknown, and
     *         recovery-record publication may fail after storage commits.
     * @note Policy, both credential revisions, and the tenant directory remain
     *       fenced through synchronous commit or abort. Unsupported providers
     *       and cross-tenant approvers fail closed.
     */
    [[nodiscard]] Result eraseApproved(
        const Identity& requester,
        const Identity& approver,
        std::string_view collection,
        std::string_view primary_key) const;

private:
    friend class TrustedExcerptEntityRepository;

    enum class CommitOutcome {
        DefiniteNoCommit,
        Committed,
        Unknown
    };

    struct Authorization {
        std::vector<PolicyEngine::TenantCollectionGrant> grants;
        TenantDirectorySnapshot tenant_snapshot;
        std::vector<AuthMiddleware::CredentialFenceRequirement> credentials;
    };

    [[nodiscard]] std::optional<Authorization> authorize(
        const Identity& identity,
        const Identity* approver,
        std::string_view collection,
        std::string_view action,
        std::string_view scope,
        Result& failure) const;

    [[nodiscard]] Result putWithApprover(
        const Identity& requester,
        const Identity* approver,
        std::string_view collection,
        std::string_view primary_key,
        std::string_view entity_json) const;
    [[nodiscard]] Result eraseWithApprover(
        const Identity& requester,
        const Identity* approver,
        std::string_view collection,
        std::string_view primary_key) const;

    [[nodiscard]] Result complete(
        std::uint64_t transaction_id,
        const Authorization& authorization,
        CommitOutcome* outcome = nullptr) const;

    std::shared_ptr<TransactionManager> transactions_;
    std::shared_ptr<AuthMiddleware> auth_;
    PolicyEngine* policies_;
    TenantManager* tenants_;
};

} // namespace server
} // namespace themis
