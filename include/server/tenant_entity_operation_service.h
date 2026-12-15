/**
 * @file tenant_entity_operation_service.h
 * @brief Tenant-scoped transaction operations for server-side entity access.
 */
#pragma once

#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"

#include <cstddef>
#include <memory>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <cstdint>
#include <utility>
#include <vector>

namespace themis {

class TransactionManager;

namespace server {

class TrustedExcerptEntityRepository;

/**
 * @brief Performs exact-grant entity operations in a tenant-mapped transaction.
 *
 * The service accepts only middleware-issued identity data, a logical
 * collection, and an unqualified primary key. A tenant snapshot, exact policy
 * grant, static-credential lease, and tenant-directory lease are revalidated
 * and held through mutation commit or the checked read and rollback. Missing or
 * unsupported providers fail closed; this service never accesses global/raw
 * RocksDB keys.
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
        NotFound,
        TransactionFailure,
        ResultTooLarge
    };

    struct Result {
        Failure failure = Failure::None;
        std::string message;
        std::optional<std::string> entity_json;

        [[nodiscard]] bool ok() const noexcept {
            return failure == Failure::None;
        }
    };

    struct ReadAuthorizationSnapshot {
        PolicyEngine::TenantCollectionGrant grant;
        TenantDirectorySnapshot tenant_snapshot;
        std::vector<AuthMiddleware::CredentialFenceRequirement> credentials;
    };

    /**
     * @brief Holds policy, credential and tenant fences through response preparation.
     * @note Move-only. The lease must not outlive its service dependencies.
     */
    class ReadPublicationLease {
    public:
        ReadPublicationLease(ReadPublicationLease&&) noexcept = default;
        ReadPublicationLease& operator=(ReadPublicationLease&&) noexcept = default;
        ReadPublicationLease(const ReadPublicationLease&) = delete;
        ReadPublicationLease& operator=(const ReadPublicationLease&) = delete;

    private:
        friend class TenantEntityOperationService;
        ReadPublicationLease(
            PolicyEngine::AuthorizationCommitFence&& policy,
            AuthMiddleware::CredentialCommitFence&& credential,
            TenantDirectoryCommitFence&& tenant)
            : policy_(std::move(policy)),
              credential_(std::move(credential)),
              tenant_(std::move(tenant)) {}

        PolicyEngine::AuthorizationCommitFence policy_;
        AuthMiddleware::CredentialCommitFence credential_;
        TenantDirectoryCommitFence tenant_;
    };

    /// @brief Exact stored row that must remain unchanged until commit.
    struct CompareAndPutFence {
        std::string collection;
        std::string primary_key;
        std::string expected_json;
    };

    using ApprovedPublicationValidator = std::function<Result()>;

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
     * @brief Snapshot the exact authorization state for one later read.
     * @param identity Trusted middleware-issued identity.
     * @param collection Logical tenant collection.
     * @param failure Receives typed denial or availability failure.
     * @return Snapshot bound to exact policy generation, credential revision and
     *         tenant-directory generation, or null on failure.
     * @note This method does not hold fences and does not authorize provider access.
     */
    [[nodiscard]] std::optional<ReadAuthorizationSnapshot>
    prepareReadAuthorization(
        const Identity& identity,
        std::string_view collection,
        Result& failure) const;

    /**
     * @brief Acquire the original read authorization through response publication.
     * @param snapshot Snapshot returned by prepareReadAuthorization().
     * @return Move-only lease only if all original generations and revisions are
     *         still current; otherwise null.
     * @note Hold the returned lease until the response object is fully built and
     *       no additional revocable data is read or disclosed.
     */
    [[nodiscard]] std::optional<ReadPublicationLease>
    acquireReadPublicationLease(
        const ReadAuthorizationSnapshot& snapshot) const;

    /**
     * @brief Reads one tenant entity after acquiring current authorization fences.
     * @param identity Trusted middleware-issued principal, tenant and credential revision.
     * @param collection Logical tenant collection, not a physical table.
     * @param primary_key Unqualified key; colon, controls and empty keys are invalid.
     * @param max_result_bytes Maximum returned JSON bytes; must be nonzero.
     * @return Success with JSON or an empty optional if absent. Invalid input,
     *         denied or stale authorization, unavailable tenant, failed storage
     *         or rollback, corrupt content and oversized results are errors.
     * @throws Exceptions from allocation or transaction operations propagate
     *         after rollback is attempted; a failed rollback is reported.
     * @note Oversized storage values are rejected before the returned byte
     *       vector is allocated, but RocksDB may access the backing value to
     *       determine its size. JSON conversion may allocate up to the admitted
     *       limit. Policy, credential and tenant leases are held through read
     *       and confirmed rollback, not subsequent response delivery.
     *       The operation is synchronous and has no cancellation or lock timeout.
     */
    [[nodiscard]] Result read(
        const Identity& identity,
        std::string_view collection,
        std::string_view primary_key,
        std::size_t max_result_bytes) const;

    /**
     * @brief Read one tenant-mapped entity without imposing an explicit byte cap.
     * @param identity Middleware-issued principal, tenant and credential revision.
     * @param collection Logical collection name without namespace separators.
     * @param primary_key Unqualified entity primary key.
     * @return The stored JSON object or a fail-closed operation result.
     * @note Policy, credential revision and tenant directory are revalidated
     *       before opening and completing the coherent read transaction.
     */
    [[nodiscard]] Result read(
        const Identity& identity,
        std::string_view collection,
        std::string_view primary_key) const;

    /**
     * @brief Atomically persist one encrypted skill execution governance record.
     * @param identity Trusted identity with a live `llm.skills.audit.write` scope.
     * @param primary_key Deterministic record ID without ':'.
     * @param entity_json Valid, closed-schema JSON object containing only
     *        encrypted payloads and governed integrity metadata. Identity and
     *        key binding must match this invocation.
     * @param governance_key_id Configured encryption-key ID that must own both
     *        encrypted payloads; empty keys are rejected.
     * @return Success only after exact policy, credential and tenant fences confirm
     *         commit. An existing execution ID is rejected through create-only OCC;
     *         failure explicitly distinguishes denied/invalid/unknown state.
     * @note Collection is fixed to `__agent_skill_runs`; callers cannot select a
     *       destination and must supply encrypted payload fields. Record v1
     *       requires canonical UUIDv4 identity, bounded printable metadata,
     *       matching mode/key/tenant bindings, AES-GCM-shaped blobs and
     *       non-negative counters. Duplicate execution IDs are immutable.
     */
    [[nodiscard]] Result persistSkillExecutionRecord(
        const Identity& identity,
        std::string_view primary_key,
        std::string_view entity_json,
        std::string_view governance_key_id) const;

    /**
     * @brief Atomically replace an entity only when its current JSON matches.
     * @param expected_json Current JSON, or nullopt for an absent row.
     * @param entity_json Replacement JSON object.
     * @return Success after fenced commit, or Conflict/Unauthorized on mismatch.
     */
    [[nodiscard]] Result compareAndPut(
        const Identity& identity,
        std::string_view collection,
        std::string_view primary_key,
        const std::optional<std::string>& expected_json,
        std::string_view entity_json) const;

    [[nodiscard]] Result compareAndPutApproved(
        const Identity& reviewer,
        const Identity& approver,
        std::string_view collection,
        std::string_view primary_key,
        const std::optional<std::string>& expected_json,
        std::string_view entity_json) const;

    /**
     * @brief Atomically publish one approved row while fencing dependent rows.
     * @param reviewer Authenticated reviewer; must hold write on the target and
     *        read on every distinct fence collection.
     * @param approver Distinct same-tenant approver with a live approval grant.
     * @param collection Target logical collection.
     * @param primary_key Target unqualified primary key.
     * @param expected_json Current target JSON, or nullopt when absent.
     * @param entity_json Replacement target JSON.
     * @param fences Exact dependent rows. Each row is re-read in the publication
     *        transaction and staged unchanged so a concurrent replacement or
     *        revocation conflicts with the publication commit.
     * @param validate_before_finalize Optional validation invoked after every
     *        dependency is staged and immediately before transaction
     *        finalization. It must not perform unfenced persistence lookups.
     * @return Success only after target, approval and all fences commit together.
     * @note Fences are not authorization sources. Callers must derive and freshly
     *       validate every expected row before entering this API.
     */
    [[nodiscard]] Result compareAndPutApproved(
        const Identity& reviewer,
        const Identity& approver,
        std::string_view collection,
        std::string_view primary_key,
        const std::optional<std::string>& expected_json,
        std::string_view entity_json,
        std::span<const CompareAndPutFence> fences,
        const ApprovedPublicationValidator& validate_before_finalize = {}) const;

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
