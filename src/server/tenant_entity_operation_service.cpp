#include "server/tenant_entity_operation_service.h"

#include "storage/base_entity.h"
#include "security/encryption.h"
#include "storage/key_schema.h"
#include "transaction/transaction_manager.h"

#include <algorithm>
#include <tuple>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace themis::server {
namespace {

bool validPrimaryKey(std::string_view primary_key) {
    return KeySchema::isValidNamespaceComponent(primary_key);
}

bool validBoundedMetadataString(
    std::string_view value,
    std::size_t maximum_bytes) {
    if (value.empty() || value.size() > maximum_bytes) {
        return false;
    }
    return std::ranges::all_of(value, [](const unsigned char ch) {
        return ch >= 0x20 && ch != 0x7f;
    });
}

bool validUuidV4(std::string_view value) {
    if (value.size() != 36) {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(value[index]);
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (ch != '-') {
                return false;
            }
        } else if (!((ch >= '0' && ch <= '9') ||
                     (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return value[14] == '4' &&
           (value[19] == '8' || value[19] == '9' ||
            value[19] == 'a' || value[19] == 'b');
}

bool nonNegativeInteger(const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        return true;
    }
    return value.is_number_integer() && value.get<std::int64_t>() >= 0;
}

bool positiveInteger(const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>() > 0;
    }
    return value.is_number_integer() && value.get<std::int64_t>() > 0;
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
        const auto value =
            transaction->readEntityJsonChecked(collection, primary_key);
        if (!value) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    value.error().message(),
                    std::nullopt};
        }
        auto completed = complete(*transaction_id, *authorization);
        if (!completed.ok()) {
            return completed;
        }
        if (!*value) {
            return {Failure::NotFound,
                    "Tenant entity was not found",
                    std::nullopt};
        }
        completed.entity_json = **value;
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
        if (!*version) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity has no shared version",
                    std::nullopt};
        }
        const auto current =
            transaction->readEntityJsonChecked(collection, primary_key);
        if (!current) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    current.error().message(),
                    std::nullopt};
        }
        if (**version == 0 ? expected_json.has_value()
                          : !expected_json.has_value() ||
                                !*current ||
                                **current != *expected_json) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        auto entity =
            BaseEntity::fromJson(std::string(primary_key), entity_json);
        const auto staged =
            transaction->optimisticPut(collection, entity, **version);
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
        if (!*version) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    "Tenant entity has no shared version",
                    std::nullopt};
        }
        const auto current =
            transaction->readEntityJsonChecked(collection, primary_key);
        if (!current) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::TransactionFailure,
                    current.error().message(),
                    std::nullopt};
        }
        if (**version == 0 ? expected_json.has_value()
                          : !expected_json.has_value() ||
                                !*current ||
                                **current != *expected_json) {
            transactions_->rollbackTransaction(*transaction_id);
            return {Failure::AuthorizationDenied,
                    "Entity compare-and-put precondition failed",
                    std::nullopt};
        }
        auto entity =
            BaseEntity::fromJson(std::string(primary_key), entity_json);
        const auto staged =
            transaction->optimisticPut(collection, entity, **version);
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
                transaction->readEntityJsonChecked(
                    fence.collection, fence.primary_key);
            if (!fence_version) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::TransactionFailure,
                        fence_version.error().message(), std::nullopt};
            }
            if (!fence_json) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::TransactionFailure,
                        fence_json.error().message(), std::nullopt};
            }
            if (!*fence_version || !*fence_json ||
                **fence_json != fence.expected_json) {
                transactions_->rollbackTransaction(*transaction_id);
                return {Failure::AuthorizationDenied,
                        "Publication dependency changed",
                        std::nullopt};
            }
            const auto fence_value =
                BaseEntity::fromJson(fence.primary_key, **fence_json);
            const auto fence_staged = transaction->optimisticPut(
                fence.collection, fence_value, **fence_version);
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
            case TransactionManager::FinalizationOutcome::
                RolledBackCompensationPending:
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

std::optional<TenantEntityOperationService::ReadAuthorizationSnapshot>
TenantEntityOperationService::prepareReadAuthorization(
    const Identity& identity,
    std::string_view collection,
    Result& failure) const {
    auto authorization = authorize(
        identity, nullptr, collection, "read", "data:read", failure);
    if (!authorization || authorization->grants.size() != 1 ||
        authorization->credentials.size() != 1) {
        return std::nullopt;
    }
    return ReadAuthorizationSnapshot{
        authorization->grants.front(),
        authorization->tenant_snapshot,
        std::move(authorization->credentials)};
}

std::optional<TenantEntityOperationService::ReadPublicationLease>
TenantEntityOperationService::acquireReadPublicationLease(
    const ReadAuthorizationSnapshot& snapshot) const {
    auto policy =
        policies_->acquireTenantCollectionCommitFence(snapshot.grant);
    if (!policy) {
        return std::nullopt;
    }
    auto credential =
        auth_->acquireCredentialCommitFence(snapshot.credentials);
    if (!credential) {
        return std::nullopt;
    }
    auto tenant =
        tenants_->acquireTenantDirectoryCommitFence(snapshot.tenant_snapshot);
    if (!tenant) {
        return std::nullopt;
    }
    return ReadPublicationLease(
        std::move(*policy), std::move(*credential), std::move(*tenant));
}

TenantEntityOperationService::Result TenantEntityOperationService::read(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key,
    std::size_t max_result_bytes) const {
    Result failure;
    auto authorization = authorize(
        identity, nullptr, collection, "read", "data:read", failure);
    if (!authorization) {
        return failure;
    }
    if (!validPrimaryKey(primary_key) || max_result_bytes == 0) {
        return {Failure::InvalidInput, "Invalid entity key or result limit", std::nullopt};
    }

    auto policy_fence =
        policies_->acquireTenantCollectionCommitFence(authorization->grants);
    if (!policy_fence) {
        return {Failure::AuthorizationDenied, "Tenant collection grant changed", std::nullopt};
    }
    auto credential_fence =
        auth_->acquireCredentialCommitFence(authorization->credentials);
    if (!credential_fence) {
        return {Failure::AuthorizationDenied, "Credential is invalid or changed", std::nullopt};
    }
    auto tenant_fence =
        tenants_->acquireTenantDirectoryCommitFence(authorization->tenant_snapshot);
    if (!tenant_fence) {
        return {Failure::TenantUnavailable, "Tenant is unavailable or changed", std::nullopt};
    }

    const auto id = transactions_->beginTransaction(identity.tenant_id);
    Result result;
    try {
        auto transaction = transactions_->getTransaction(id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            result = {Failure::TransactionFailure, "Tenant transaction unavailable", std::nullopt};
        } else {
            auto entity = transaction->readEntityJsonChecked(
                collection, primary_key, max_result_bytes);
            if (!entity) {
                if (entity.error().code() ==
                    errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED) {
                    result = {Failure::ResultTooLarge,
                              "Tenant entity exceeds result limit", std::nullopt};
                } else {
                    result = {Failure::TransactionFailure,
                              entity.error().message(), std::nullopt};
                }
            } else {
                result.entity_json = std::move(*entity);
            }
        }
    } catch (...) {
        if (transactions_->rollbackTransactionOutcome(id) !=
            TransactionManager::RollbackOutcome::RolledBack) {
            throw std::runtime_error("Tenant read failed and rollback was not confirmed");
        }
        throw;
    }
    if (transactions_->rollbackTransactionOutcome(id) !=
        TransactionManager::RollbackOutcome::RolledBack) {
        return {Failure::TransactionFailure, "Tenant read rollback was not confirmed", std::nullopt};
    }
    return result;
}

TenantEntityOperationService::Result TenantEntityOperationService::put(
    const Identity& identity,
    std::string_view collection,
    std::string_view primary_key,
    std::string_view entity_json) const {
    return putWithApprover(identity, nullptr, collection, primary_key, entity_json);
}

TenantEntityOperationService::Result
TenantEntityOperationService::persistSkillExecutionRecord(
    const Identity& identity,
    std::string_view primary_key,
    std::string_view entity_json,
    std::string_view governance_key_id) const {
    constexpr std::string_view kCollection = "__agent_skill_runs";
    Result authorization_failure;
    auto authorization = authorize(
        identity, nullptr, kCollection, "write",
        "llm.skills.audit.write", authorization_failure);
    if (!authorization) {
        return authorization_failure;
    }
    if (!validPrimaryKey(primary_key)) {
        return {Failure::InvalidInput, "Invalid governance record key", std::nullopt};
    }
    if (entity_json.size() > 1024 * 1024) {
        return {Failure::InvalidInput, "Governance record exceeds 1 MiB", std::nullopt};
    }
    if (governance_key_id.empty()) {
        return {Failure::InvalidInput,
                "Governance encryption key is required", std::nullopt};
    }

    nlohmann::json value;
    try {
        value = nlohmann::json::parse(entity_json);
        static const std::unordered_set<std::string> required_fields{
            "record_version", "execution_id", "created_at_unix_ms",
            "principal", "tenant_id", "skill",
            "manifest_revision_sha256", "manifest_content_sha256",
            "skill_manifest_encrypted", "prompt_sha256",
            "response_sha256", "response_encrypted", "mode", "collection",
            "outcome", "governance_key_id", "execution_metadata"};
        if (!value.is_object() || value.size() != required_fields.size()) {
            return {Failure::InvalidInput,
                    "Governance record does not match its closed schema",
                    std::nullopt};
        }
        for (const auto& field : required_fields) {
            if (!value.contains(field)) {
                return {Failure::InvalidInput,
                        "Governance record does not match its closed schema",
                        std::nullopt};
            }
        }
        if (value["record_version"] != 1 ||
            value["principal"] != identity.principal ||
            value["tenant_id"] != identity.tenant_id ||
            value["governance_key_id"] != std::string(governance_key_id) ||
            value["outcome"] != "committed_pending_publication" ||
            !value["execution_id"].is_string() ||
            !value["skill"].is_string() ||
            !value["mode"].is_string() ||
            !value["collection"].is_string() ||
            !value["created_at_unix_ms"].is_number_integer() ||
            !value["manifest_revision_sha256"].is_string() ||
            !value["manifest_content_sha256"].is_string() ||
            !value["prompt_sha256"].is_string() ||
            !value["response_sha256"].is_string() ||
            !value["skill_manifest_encrypted"].is_string() ||
            !value["response_encrypted"].is_string() ||
            !value["execution_metadata"].is_object()) {
            return {Failure::InvalidInput,
                    "Governance record contains invalid governed metadata",
                    std::nullopt};
        }
        const auto is_sha256 = [](const nlohmann::json& field) {
            const auto& hash = field.get_ref<const std::string&>();
            return hash.size() == 64 &&
                   std::ranges::all_of(hash, [](const unsigned char ch) {
                       return (ch >= '0' && ch <= '9') ||
                              (ch >= 'a' && ch <= 'f');
                   });
        };
        if (!is_sha256(value["manifest_revision_sha256"]) ||
            !is_sha256(value["manifest_content_sha256"]) ||
            !is_sha256(value["prompt_sha256"]) ||
            !is_sha256(value["response_sha256"]) ||
            value["manifest_revision_sha256"] !=
                value["manifest_content_sha256"]) {
            return {Failure::InvalidInput,
                    "Governance record contains invalid integrity hashes",
                    std::nullopt};
        }
        static const std::unordered_set<std::string> execution_fields{
            "mode_id", "model_id", "tool_calls", "tokens_prompt",
            "tokens_generated", "latency_total_ms"};
        const auto& execution_metadata = value["execution_metadata"];
        if (execution_metadata.size() != execution_fields.size()) {
            return {Failure::InvalidInput,
                    "Governance execution metadata has an invalid schema",
                    std::nullopt};
        }
        for (const auto& field : execution_fields) {
            if (!execution_metadata.contains(field)) {
                return {Failure::InvalidInput,
                        "Governance execution metadata has an invalid schema",
                        std::nullopt};
            }
        }
        if (!execution_metadata["mode_id"].is_string() ||
            !execution_metadata["model_id"].is_string() ||
            !execution_metadata["tool_calls"].is_array() ||
            !execution_metadata["tokens_prompt"].is_number_integer() ||
            !execution_metadata["tokens_generated"].is_number_integer() ||
            !execution_metadata["latency_total_ms"].is_number_integer() ||
            std::ranges::any_of(
                execution_metadata["tool_calls"],
                [](const auto& tool) { return !tool.is_string(); })) {
            return {Failure::InvalidInput,
                    "Governance execution metadata has invalid values",
                    std::nullopt};
        }
        const auto& execution_id =
            value["execution_id"].get_ref<const std::string&>();
        constexpr std::string_view execution_prefix = "skillrun_";
        if (!validUuidV4(execution_id) ||
            primary_key.size() != execution_prefix.size() + execution_id.size() ||
            !primary_key.starts_with(execution_prefix) ||
            primary_key.substr(execution_prefix.size()) != execution_id) {
            return {Failure::InvalidInput,
                    "Governance execution ID and record key do not match",
                    std::nullopt};
        }
        const auto& skill =
            value["skill"].get_ref<const std::string&>();
        const auto& mode =
            value["mode"].get_ref<const std::string&>();
        const auto& collection =
            value["collection"].get_ref<const std::string&>();
        const auto& metadata_mode =
            execution_metadata["mode_id"].get_ref<const std::string&>();
        const auto& model =
            execution_metadata["model_id"].get_ref<const std::string&>();
        if (!validBoundedMetadataString(skill, 128) ||
            !validBoundedMetadataString(mode, 128) ||
            !validBoundedMetadataString(collection, 1024) ||
            mode != metadata_mode ||
            !validBoundedMetadataString(model, 256) ||
            !PolicyEngine::canonicalTenantCollectionResource(
                identity.tenant_id, collection) ||
            !positiveInteger(value["created_at_unix_ms"]) ||
            !nonNegativeInteger(execution_metadata["tokens_prompt"]) ||
            !nonNegativeInteger(execution_metadata["tokens_generated"]) ||
            !nonNegativeInteger(execution_metadata["latency_total_ms"]) ||
            execution_metadata["tool_calls"].size() > 16 ||
            std::ranges::any_of(
                execution_metadata["tool_calls"],
                [](const auto& tool) {
                    const auto& name =
                        tool.template get_ref<const std::string&>();
                    return !validBoundedMetadataString(name, 128);
                })) {
            return {Failure::InvalidInput,
                    "Governance record contains invalid bounded metadata",
                    std::nullopt};
        }
        const auto manifest_blob = EncryptedBlob::fromBase64(
            value["skill_manifest_encrypted"].get<std::string>());
        const auto response_blob = EncryptedBlob::fromBase64(
            value["response_encrypted"].get<std::string>());
        if (manifest_blob.key_id != governance_key_id ||
            manifest_blob.key_version == 0 ||
            manifest_blob.iv.size() != 12 ||
            manifest_blob.ciphertext.empty() ||
            manifest_blob.tag.size() != 16 ||
            response_blob.key_id != governance_key_id ||
            response_blob.key_version == 0 ||
            response_blob.iv.size() != 12 ||
            response_blob.ciphertext.empty() ||
            response_blob.tag.size() != 16) {
            return {Failure::InvalidInput,
                    "Governance record contains an invalid encrypted payload",
                    std::nullopt};
        }
    } catch (const nlohmann::json::exception&) {
        return {Failure::InvalidInput,
                "Governance record is not valid JSON", std::nullopt};
    } catch (const std::exception&) {
        return {Failure::InvalidInput,
                "Governance record encrypted payload is invalid", std::nullopt};
    }

    std::optional<std::uint64_t> transaction_id;
    try {
        auto entity = BaseEntity::fromJson(
            std::string(primary_key), std::string(entity_json));
        transaction_id = transactions_->beginTransaction(identity.tenant_id);
        auto transaction = transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            const auto rollback =
                transactions_->rollbackTransactionOutcome(*transaction_id);
            return {Failure::TransactionFailure,
                    rollback == TransactionManager::RollbackOutcome::RolledBack
                        ? "Governance transaction could not be opened"
                        : "Governance transaction cleanup is unconfirmed",
                    std::nullopt};
        }
        const auto staged =
            transaction->optimisticPut(kCollection, entity, 0);
        if (!staged.ok) {
            const auto rollback =
                transactions_->rollbackTransactionOutcome(*transaction_id);
            return {Failure::TransactionFailure,
                    rollback == TransactionManager::RollbackOutcome::RolledBack
                        ? "Governance record already exists or could not be staged"
                        : "Governance record staging cleanup is unconfirmed",
                    std::nullopt};
        }
        return complete(*transaction_id, *authorization);
    } catch (const std::exception&) {
        if (transaction_id) {
            if (transactions_->rollbackTransactionOutcome(*transaction_id) !=
                TransactionManager::RollbackOutcome::RolledBack) {
                return {Failure::TransactionFailure,
                        "Governance transaction outcome or cleanup is unconfirmed",
                        std::nullopt};
            }
        }
        return {Failure::TransactionFailure,
                "Governance record transaction failed", std::nullopt};
    }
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
