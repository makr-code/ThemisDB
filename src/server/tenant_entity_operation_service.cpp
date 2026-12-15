#include "server/tenant_entity_operation_service.h"

#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "transaction/transaction_manager.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace themis::server {
namespace {

bool validPrimaryKey(std::string_view primary_key) {
    return KeySchema::isValidNamespaceComponent(primary_key);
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

TenantEntityOperationService::Result TenantEntityOperationService::read(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key) const {
    Result authorization_failure;
    auto authorization = authorize(
        identity, nullptr, collection, "read", "data:read",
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
        const auto value = transaction->readEntityJson(collection, primary_key);
        auto completed = complete(*transaction_id, *authorization);
        if (!completed.ok()) {
            return completed;
        }
        if (!value) {
            return {Failure::NotFound,
                    "Tenant entity was not found",
                    std::nullopt};
        }
        completed.entity_json = *value;
        return completed;
    } catch (const std::exception&) {
        if (transaction_id) {
            transactions_->rollbackTransaction(*transaction_id);
        }
        return {Failure::TransactionFailure,
                "Tenant entity read transaction failed",
                std::nullopt};
    }
}

TenantEntityOperationService::Result TenantEntityOperationService::compareAndPut(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key,
    const std::optional<std::string>& expected_json,
    std::string_view entity_json) const {
    Result authorization_failure;
    auto authorization = authorize(
        identity, nullptr, collection, "write", "data:write",
        authorization_failure);
    if (!authorization) {
        return authorization_failure;
    }
    if (!validPrimaryKey(primary_key)) {
        return {Failure::InvalidInput, "Invalid entity primary key", std::nullopt};
    }

    std::optional<std::uint64_t> transaction_id;
    try {
        const auto parsed = nlohmann::json::parse(entity_json);
        if (!parsed.is_object()) {
            return {Failure::InvalidInput,
                    "Entity value must be a JSON object",
                    std::nullopt};
        }
        transaction_id = transactions_->beginTransaction(identity.tenant_id);
        auto transaction = transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant transaction could not be opened",
                    std::nullopt};
        }
        const auto version =
            transaction->getEntityVersion(collection, primary_key);
        if (!version) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity version could not be read",
                    std::nullopt};
        }
        const auto current =
            transaction->readEntityJson(collection, primary_key);
        if (*version == 0 ? expected_json.has_value()
                          : !expected_json.has_value() ||
                                !current.has_value() ||
                                *current != *expected_json) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        auto entity =
            BaseEntity::fromJson(std::string(primary_key), entity_json);
        const auto staged =
            transaction->optimisticPut(collection, entity, *version);
        if (!staged.ok) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        return complete(*transaction_id, *authorization);
    } catch (const std::exception&) {
        if (transaction_id) {
            transactions_->rollbackTransaction(*transaction_id);
        }
        return {Failure::TransactionFailure,
                "Tenant entity compare-and-put transaction failed",
                std::nullopt};
    }
}

TenantEntityOperationService::Result
TenantEntityOperationService::compareAndPutApproved(
    const Identity& reviewer,
    const Identity& approver,
    std::string_view collection,
    std::string_view primary_key,
    const std::optional<std::string>& expected_json,
    std::string_view entity_json) const {
    return compareAndPutApproved(
        reviewer, approver, collection, primary_key,
        expected_json, entity_json, {}, {});
}

TenantEntityOperationService::Result
TenantEntityOperationService::compareAndPutApproved(
    const Identity& reviewer,
    const Identity& approver,
    std::string_view collection,
    std::string_view primary_key,
    const std::optional<std::string>& expected_json,
    std::string_view entity_json,
    std::span<const CompareAndPutFence> fences,
    const ApprovedPublicationValidator& validate_before_finalize) const {
    Result authorization_failure;
    auto authorization = authorize(
        reviewer, &approver, collection, "write", "data:write",
        authorization_failure);
    if (!authorization) {
        return authorization_failure;
    }
    std::vector<std::string> fence_collections;
    for (const auto& fence : fences) {
        if (std::find(
                fence_collections.begin(), fence_collections.end(),
                fence.collection) == fence_collections.end()) {
            fence_collections.push_back(fence.collection);
        }
    }
    for (const auto& fence_collection : fence_collections) {
        Result fence_authorization_failure;
        auto fence_authorization = authorize(
            reviewer, nullptr, fence_collection, "read", "data:read",
            fence_authorization_failure);
        if (!fence_authorization) {
            return fence_authorization_failure;
        }
        for (const auto& grant : fence_authorization->grants) {
            authorization->grants.push_back(grant);
        }
    }
    if (!validPrimaryKey(primary_key)) {
        return {Failure::InvalidInput, "Invalid entity primary key", std::nullopt};
    }
    std::optional<std::uint64_t> transaction_id;
    try {
        const auto parsed = nlohmann::json::parse(entity_json);
        if (!parsed.is_object()) {
            return {Failure::InvalidInput,
                    "Entity value must be a JSON object",
                    std::nullopt};
        }
        transaction_id = transactions_->beginTransaction(reviewer.tenant_id);
        auto transaction = transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != reviewer.tenant_id) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant transaction could not be opened",
                    std::nullopt};
        }
        const auto version =
            transaction->getEntityVersion(collection, primary_key);
        if (!version) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity version could not be read",
                    std::nullopt};
        }
        const auto current =
            transaction->readEntityJson(collection, primary_key);
        if (*version == 0 ? expected_json.has_value()
                          : !expected_json.has_value() ||
                                !current.has_value() ||
                                *current != *expected_json) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        auto entity =
            BaseEntity::fromJson(std::string(primary_key), entity_json);
        const auto staged =
            transaction->optimisticPut(collection, entity, *version);
        if (!staged.ok) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        std::vector<std::pair<std::string, std::string>> staged_fences;
        for (const auto& fence : fences) {
            if (!validPrimaryKey(fence.primary_key) ||
                fence.collection.empty() ||
                fence.expected_json.empty() ||
                (fence.collection == collection &&
                 fence.primary_key == primary_key)) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::InvalidInput,
                        "Invalid publication fence",
                        std::nullopt};
            }
            const auto identity = std::make_pair(
                fence.collection, fence.primary_key);
            if (std::find(
                    staged_fences.begin(), staged_fences.end(), identity) !=
                staged_fences.end()) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::InvalidInput,
                        "Duplicate publication fence",
                        std::nullopt};
            }
            const auto fence_version =
                transaction->getEntityVersion(
                    fence.collection, fence.primary_key);
            const auto fence_json =
                transaction->readEntityJson(
                    fence.collection, fence.primary_key);
            if (!fence_version || !fence_json ||
                *fence_json != fence.expected_json) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::AuthorizationDenied,
                        "Publication dependency changed",
                        std::nullopt};
            }
            const auto fence_value =
                BaseEntity::fromJson(fence.primary_key, *fence_json);
            const auto fence_staged = transaction->optimisticPut(
                fence.collection, fence_value, *fence_version);
            if (!fence_staged.ok) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::AuthorizationDenied,
                        "Publication dependency changed",
                        std::nullopt};
            }
            staged_fences.push_back(identity);
        }
        if (validate_before_finalize) {
            const auto validation = validate_before_finalize();
            if (!validation.ok()) {
                transactions_->rollbackTransaction(*transaction_id);
                return validation;
            }
        }
        return complete(*transaction_id, *authorization);
    } catch (const std::exception&) {
        if (transaction_id) {
            transactions_->rollbackTransaction(*transaction_id);
        }
        return {Failure::TransactionFailure,
                "Approved entity transaction failed",
                std::nullopt};
    }
}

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
