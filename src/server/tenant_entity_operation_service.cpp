#include "server/tenant_entity_operation_service.h"

#include "storage/base_entity.h"
#include "transaction/transaction_manager.h"

#include <tuple>
#include <utility>

namespace themis::server {
namespace {

bool validPrimaryKey(std::string_view primary_key) {
    if (primary_key.empty() || primary_key.size() > 1024) {
        return false;
    }
    for (const unsigned char ch : primary_key) {
        if (ch < 0x20 || ch == 0x7f || ch == ':') {
            return false;
        }
    }
    return true;
}

} // namespace

TenantEntityOperationService::TenantEntityOperationService(
    std::shared_ptr<TransactionManager> transactions,
    std::shared_ptr<AuthMiddleware> auth,
    PolicyEngine* policies,
    TenantManager* tenants)
    : transactions_(std::move(transactions)),
      auth_(std::move(auth)),
      policies_(policies),
      tenants_(tenants) {}

std::optional<TenantEntityOperationService::Authorization>
TenantEntityOperationService::authorize(
    const Identity& identity,
    const Identity* approver,
    std::string_view collection,
    std::string_view action,
    std::string_view scope,
    Result& failure) const {
    if (!PolicyEngine::canonicalTenantCollectionResource(
            identity.tenant_id, collection)) {
        failure = {Failure::InvalidInput, "Invalid tenant, collection, or key", std::nullopt};
        return std::nullopt;
    }
    if (identity.principal.empty() || identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty() || !auth_ ||
        !auth_->isEnabled()) {
        failure = {Failure::AuthenticationRequired,
                   "A supported authenticated tenant identity is required",
                   std::nullopt};
        return std::nullopt;
    }
    if (approver &&
        (approver->principal.empty() || approver->tenant_id != identity.tenant_id ||
         approver->credential_revision_handle.empty() || !auth_->isEnabled())) {
        failure = {Failure::AuthenticationRequired,
                   "A supported approver in the requester's tenant is required",
                   std::nullopt};
        return std::nullopt;
    }
    if (!transactions_ || policies_ == nullptr || tenants_ == nullptr) {
        failure = {Failure::TenantUnavailable,
                   "Tenant entity operation dependencies are unavailable",
                   std::nullopt};
        return std::nullopt;
    }
    if (!auth_->validateCredentialRevision(
            identity.credential_revision_handle, scope)) {
        failure = {Failure::AuthorizationDenied,
                   "Requester lacks a live credential for the operation",
                   std::nullopt};
        return std::nullopt;
    }
    if (approver &&
        !auth_->validateCredentialRevision(
            approver->credential_revision_handle, "ai.approvals.write")) {
        failure = {Failure::AuthorizationDenied,
                   "Approver lacks a live approval credential",
                   std::nullopt};
        return std::nullopt;
    }

    const auto tenant_snapshot = tenants_->getTenantSnapshot(identity.tenant_id);
    if (!tenant_snapshot || !tenant_snapshot->config.enabled ||
        tenant_snapshot->config.tenant_id != identity.tenant_id) {
        failure = {Failure::TenantUnavailable,
                   "Tenant is unavailable or disabled",
                   std::nullopt};
        return std::nullopt;
    }

    const auto grant = policies_->authorizeTenantCollection(
        identity.principal, identity.tenant_id, collection, action);
    if (!grant.allowed || !grant.grant ||
        grant.grant->principal != identity.principal ||
        grant.grant->tenant_id != identity.tenant_id ||
        grant.grant->collection != collection ||
        grant.grant->action != action) {
        failure = {Failure::AuthorizationDenied,
                   "Exact tenant collection grant denied",
                   std::nullopt};
        return std::nullopt;
    }

    Authorization authorization;
    authorization.grants.push_back(*grant.grant);
    authorization.tenant_snapshot = *tenant_snapshot;
    authorization.credentials.push_back({
        identity.credential_revision_handle, identity.principal,
        identity.tenant_id, std::string(scope)});
    if (approver) {
        const auto approver_grant = policies_->authorizeTenantCollection(
            approver->principal, approver->tenant_id, collection, "approve");
        if (!approver_grant.allowed || !approver_grant.grant ||
            approver_grant.grant->principal != approver->principal ||
            approver_grant.grant->tenant_id != identity.tenant_id ||
            approver_grant.grant->collection != collection ||
            approver_grant.grant->action != "approve" ||
            approver_grant.grant->resource != grant.grant->resource ||
            approver_grant.grant->policy_generation !=
                grant.grant->policy_generation) {
            failure = {Failure::AuthorizationDenied,
                       "Exact tenant approval grant denied",
                       std::nullopt};
            return std::nullopt;
        }
        authorization.grants.push_back(*approver_grant.grant);
        authorization.credentials.push_back({
            approver->credential_revision_handle,
            approver->principal,
            approver->tenant_id,
            "ai.approvals.write"});
    }
    return authorization;
}

TenantEntityOperationService::Result TenantEntityOperationService::complete(
    std::uint64_t transaction_id,
    const Authorization& authorization,
    CommitOutcome* outcome) const {
    using Fences = std::tuple<
        PolicyEngine::AuthorizationCommitFence,
        AuthMiddleware::CredentialCommitFence,
        TenantDirectoryCommitFence>;

    const auto acquire_fences = [this, &authorization]() -> std::optional<Fences> {
        auto policy_fence =
            policies_->acquireTenantCollectionCommitFence(authorization.grants);
        if (!policy_fence) {
            return std::nullopt;
        }

        auto credential_fence =
            auth_->acquireCredentialCommitFence(authorization.credentials);
        if (!credential_fence) {
            return std::nullopt;
        }

        auto tenant_fence =
            tenants_->acquireTenantDirectoryCommitFence(
                authorization.tenant_snapshot);
        if (!tenant_fence) {
            return std::nullopt;
        }

        return Fences{
            std::move(*policy_fence),
            std::move(*credential_fence),
            std::move(*tenant_fence)};
    };

    const auto status =
        transactions_->commitTransactionWithFence(transaction_id, acquire_fences);
    if (outcome != nullptr) {
        switch (status.finalization_outcome) {
            case TransactionManager::FinalizationOutcome::Committed:
            case TransactionManager::FinalizationOutcome::RecoveryRecordPending:
            case TransactionManager::FinalizationOutcome::RecoveryRecordUnknown:
                *outcome = CommitOutcome::Committed;
                break;
            case TransactionManager::FinalizationOutcome::RolledBack:
            case TransactionManager::FinalizationOutcome::CommitFailedRolledBack:
                *outcome = CommitOutcome::DefiniteNoCommit;
                break;
            default:
                *outcome = status.ok
                    ? CommitOutcome::Committed
                    : CommitOutcome::Unknown;
                break;
        }
    }
    if (!status.ok) {
        return {Failure::TransactionFailure,
                "Tenant entity transaction failed or authorization changed",
                std::nullopt};
    }
    return {};
}

TenantEntityOperationService::Result TenantEntityOperationService::put(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key,
    std::string_view entity_json) const {
    return putWithApprover(identity, nullptr, collection, primary_key, entity_json);
}

TenantEntityOperationService::Result TenantEntityOperationService::putApproved(
    const Identity& requester,
    const Identity& approver,
    std::string_view collection,
    std::string_view primary_key,
    std::string_view entity_json) const {
    return putWithApprover(
        requester, &approver, collection, primary_key, entity_json);
}

TenantEntityOperationService::Result TenantEntityOperationService::putWithApprover(
    const Identity& identity,
    const Identity* approver,
    std::string_view collection,
    std::string_view primary_key,
    std::string_view entity_json) const {
    Result authorization_failure;
    auto authorization = authorize(
        identity, approver, collection, "write", "data:write",
        authorization_failure);
    if (!authorization) {
        return authorization_failure;
    }
    if (!validPrimaryKey(primary_key)) {
        return {Failure::InvalidInput, "Invalid entity primary key", std::nullopt};
    }

    std::optional<std::uint64_t> transaction_id;
    try {
        const auto value = nlohmann::json::parse(entity_json);
        if (!value.is_object()) {
            return {Failure::InvalidInput, "Entity value must be a JSON object", std::nullopt};
        }
        auto entity = BaseEntity::fromJson(
            std::string(primary_key), std::string(entity_json));
        transaction_id = transactions_->beginTransaction(identity.tenant_id);
        auto transaction = transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant transaction could not be opened",
                    std::nullopt};
        }

        const auto staged = transaction->putEntity(collection, entity);
        if (!staged.ok) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity write could not be staged",
                    std::nullopt};
        }
        return complete(*transaction_id, *authorization);
    } catch (const std::exception&) {
        if (transaction_id) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity transaction failed",
                    std::nullopt};
        }
        return {Failure::InvalidInput, "Invalid entity JSON or transaction input", std::nullopt};
    }
}

TenantEntityOperationService::Result TenantEntityOperationService::erase(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key) const {
    return eraseWithApprover(identity, nullptr, collection, primary_key);
}

TenantEntityOperationService::Result TenantEntityOperationService::eraseApproved(
    const Identity& requester,
    const Identity& approver,
    std::string_view collection,
    std::string_view primary_key) const {
    return eraseWithApprover(requester, &approver, collection, primary_key);
}

TenantEntityOperationService::Result TenantEntityOperationService::eraseWithApprover(
    const Identity& identity,
    const Identity* approver,
    std::string_view collection,
    std::string_view primary_key) const {
    Result authorization_failure;
    auto authorization = authorize(
        identity, approver, collection, "delete", "data:write",
        authorization_failure);
    if (!authorization) {
        return authorization_failure;
    }
    if (!validPrimaryKey(primary_key)) {
        return {Failure::InvalidInput, "Invalid entity primary key", std::nullopt};
    }

    std::optional<std::uint64_t> transaction_id;
    try {
        transaction_id = transactions_->beginTransaction(identity.tenant_id);
        auto transaction = transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant transaction could not be opened",
                    std::nullopt};
        }

        const auto staged = transaction->eraseEntity(collection, primary_key);
        if (!staged.ok) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity delete could not be staged",
                    std::nullopt};
        }
        return complete(*transaction_id, *authorization);
    } catch (const std::exception&) {
        if (transaction_id) {
            transactions_->rollbackTransaction(*transaction_id);
        }
        return {Failure::TransactionFailure,
                "Tenant entity transaction failed",
                std::nullopt};
    }
}

} // namespace themis::server
