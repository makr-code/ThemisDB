// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_entity_repository.h"

#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "transaction/transaction_manager.h"

#include <openssl/evp.h>
#include <nlohmann/json.hpp>

#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace themis::server {
namespace {

using Json = nlohmann::json;
using Repository = TrustedExcerptEntityRepository;
using Outcome = Repository::Outcome;
using Operation = Repository::Operation;

constexpr std::string_view kEntityTable = "excerpt_entities";
constexpr std::string_view kOperationTable = "excerpt_operations";

enum class RecordState { Pending, Committed, Conflict, Invalid, NoCommit };

struct StoredRow {
    std::optional<Error> read_error;
    bool found = false;
    std::uint64_t version = 0;
    std::string json;
};

struct ParsedRecord {
    bool valid = false;
    std::string operation;
    std::string state;
    std::string entity_id;
    std::string digest;
    std::uint64_t base_revision = 0;
    std::uint64_t profile_revision = 0;
};

std::string operationName(Operation operation) {
    return operation == Operation::Create ? "create" : "replace";
}

std::optional<std::string> sha256Hex(std::string_view bytes) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), bytes.data(), bytes.size()) != 1) {
        return std::nullopt;
    }

    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(context.get(), digest.data(), &length) != 1) {
        return std::nullopt;
    }

    constexpr char kHex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(static_cast<std::size_t>(length) * 2);
    for (unsigned int i = 0; i < length; ++i) {
        encoded.push_back(kHex[digest[i] >> 4]);
        encoded.push_back(kHex[digest[i] & 0x0f]);
    }
    return encoded;
}

bool validIdempotencyKey(std::string_view key) {
    if (key.empty() || key.size() > 256) {
        return false;
    }
    for (const unsigned char ch : key) {
        if (ch < 0x20 || ch == 0x7f) {
            return false;
        }
    }
    return true;
}

bool validOpaqueId(std::string_view value) {
    if (!KeySchema::isValidNamespaceComponent(value) || value.size() > 256) {
        return false;
    }
    for (const unsigned char ch : value) {
        if (ch <= 0x20) {
            return false;
        }
    }
    try {
        (void)Json(std::string(value)).dump();
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

bool validReference(
    const themis::excerpt::KnowledgeEntityReference& reference,
    std::string_view trusted_tenant) {
    return validOpaqueId(reference.tenant_id) &&
        reference.tenant_id == trusted_tenant &&
        validOpaqueId(reference.knowledge_entity_id);
}

std::string hexEncode(std::string_view input) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(input.size() * 2);
    for (const unsigned char ch : input) {
        encoded.push_back(kHex[ch >> 4]);
        encoded.push_back(kHex[ch & 0x0f]);
    }
    return encoded;
}

std::optional<std::string> requestDigest(
    Operation operation,
    const themis::excerpt::KnowledgeEntityReference& reference,
    std::uint64_t expected_base_revision,
    std::uint64_t expected_profile_revision,
    std::string_view encoded_document) {
    try {
        Json request = {
            {"operation", operationName(operation)},
            {"tenant_id", reference.tenant_id},
            {"knowledge_entity_id", reference.knowledge_entity_id},
            {"expected_base_revision", expected_base_revision},
            {"expected_profile_revision", expected_profile_revision},
            {"document", Json::parse(encoded_document)}
        };
        const auto canonical = request.dump();
        return sha256Hex(canonical);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<std::string> operationPrimaryKey(
    Operation operation,
    std::string_view idempotency_key) {
    std::string material = operationName(operation);
    material.push_back('\0');
    material.append(idempotency_key);
    return sha256Hex(material);
}

Json makeRecord(
    Operation operation,
    RecordState state,
    const themis::excerpt::KnowledgeEntityReference& reference,
    std::string_view digest,
    std::uint64_t base_revision,
    std::uint64_t profile_revision) {
    const char* state_name = "pending";
    switch (state) {
        case RecordState::Pending: state_name = "pending"; break;
        case RecordState::Committed: state_name = "committed"; break;
        case RecordState::Conflict: state_name = "conflict"; break;
        case RecordState::Invalid: state_name = "invalid"; break;
        case RecordState::NoCommit: state_name = "no_commit"; break;
    }
    return {
        {"schema_version", 1},
        {"operation", operationName(operation)},
        {"state", state_name},
        {"entity_id", reference.knowledge_entity_id},
        {"request_digest", digest},
        {"base_revision", base_revision},
        {"profile_revision", profile_revision}
    };
}

ParsedRecord parseRecord(std::string_view encoded) {
    ParsedRecord record;
    try {
        const auto value = Json::parse(encoded);
        if (!value.is_object() || value.size() != 7 ||
            value.value("schema_version", 0) != 1 ||
            !value.contains("operation") || !value.at("operation").is_string() ||
            !value.contains("state") || !value.at("state").is_string() ||
            !value.contains("entity_id") || !value.at("entity_id").is_string() ||
            !value.contains("request_digest") || !value.at("request_digest").is_string() ||
            !value.contains("base_revision") || !value.at("base_revision").is_number_unsigned() ||
            !value.contains("profile_revision") ||
                !value.at("profile_revision").is_number_unsigned()) {
            return record;
        }

        record.operation = value.at("operation").get<std::string>();
        record.state = value.at("state").get<std::string>();
        record.entity_id = value.at("entity_id").get<std::string>();
        record.digest = value.at("request_digest").get<std::string>();
        record.base_revision = value.at("base_revision").get<std::uint64_t>();
        record.profile_revision = value.at("profile_revision").get<std::uint64_t>();
        record.valid =
            (record.operation == "create" || record.operation == "replace") &&
            (record.state == "pending" || record.state == "committed" ||
             record.state == "conflict" || record.state == "invalid" ||
             record.state == "no_commit") &&
            record.entity_id.size() <= 256 && record.digest.size() == 64;
    } catch (const std::exception&) {
        return record;
    }
    return record;
}

StoredRow readRow(
    TransactionManager::Transaction& transaction,
    std::string_view table,
    std::string_view primary_key) {
    StoredRow row;
    const auto version_result =
        transaction.getEntityVersion(table, primary_key);
    if (!version_result) {
        row.read_error = version_result.error();
        return row;
    }
    const auto& version = version_result.value();
    if (!version) {
        row.read_error = Error(
            errors::ErrorCode::ERR_STORAGE_INVALID_STATE,
            "readRow: entity exists without a readable OCC version");
        return row;
    }
    if (*version == 0) {
        return row;
    }
    const auto value =
        transaction.readEntityJsonChecked(table, primary_key);
    if (!value) {
        row.read_error = value.error();
        return row;
    }
    if (!value.value()) {
        // A live OCC marker with no readable entity is never treated as
        // confirmed absence.
        row.read_error = Error(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "readRow: live OCC marker has no entity");
        return row;
    }
    row.found = true;
    row.version = *version;
    row.json = value.value().value();
    return row;
}

Outcome storageReadOutcome(const std::optional<Error>& error) {
    if (error &&
        (error->code() == errors::ErrorCode::ERR_STORAGE_CORRUPTION ||
         error->code() == errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT ||
         error->code() == errors::ErrorCode::ERR_API_INVALID_REQUEST)) {
        return Outcome::InvalidOrCorrupt;
    }
    return Outcome::OutcomeUnknown;
}

bool sameBaseFields(
    const themis::excerpt::KnowledgeBaseEntity& left,
    const themis::excerpt::KnowledgeBaseEntity& right) {
    return left.schema_version == right.schema_version &&
        left.knowledge_entity_id == right.knowledge_entity_id &&
        left.kind == right.kind &&
        left.tenant_id == right.tenant_id &&
        left.workspace_id == right.workspace_id &&
        left.owner_ref == right.owner_ref &&
        left.policy_ref == right.policy_ref &&
        left.state == right.state &&
        left.created_at_ms == right.created_at_ms &&
        left.updated_at_ms == right.updated_at_ms;
}

bool sameProfileFields(
    const themis::excerpt::KnowledgeEntityDocument& left,
    const themis::excerpt::KnowledgeEntityDocument& right) {
    if (left.profile.index() != right.profile.index()) {
        return false;
    }
    if (const auto* a =
            std::get_if<themis::excerpt::DomainEntityProfile>(&left.profile)) {
        const auto& b = std::get<themis::excerpt::DomainEntityProfile>(right.profile);
        return a->schema_version == b.schema_version &&
            a->knowledge_entity_ref.tenant_id == b.knowledge_entity_ref.tenant_id &&
            a->knowledge_entity_ref.knowledge_entity_id ==
                b.knowledge_entity_ref.knowledge_entity_id &&
            a->domain_ref == b.domain_ref && a->scope == b.scope;
    }
    const auto& a = std::get<themis::excerpt::PersonalEntityProfile>(left.profile);
    const auto& b = std::get<themis::excerpt::PersonalEntityProfile>(right.profile);
    return a.schema_version == b.schema_version &&
        a.knowledge_entity_ref.tenant_id == b.knowledge_entity_ref.tenant_id &&
        a.knowledge_entity_ref.knowledge_entity_id ==
            b.knowledge_entity_ref.knowledge_entity_id &&
        a.subject_ref == b.subject_ref && a.scope == b.scope;
}

std::uint64_t profileRevision(
    const themis::excerpt::KnowledgeEntityDocument& document) {
    if (const auto* domain =
            std::get_if<themis::excerpt::DomainEntityProfile>(&document.profile)) {
        return domain->profile_revision;
    }
    return std::get<themis::excerpt::PersonalEntityProfile>(document.profile)
        .profile_revision;
}

void setProfileRevision(
    themis::excerpt::KnowledgeEntityDocument& document,
    std::uint64_t revision) {
    if (auto* domain =
            std::get_if<themis::excerpt::DomainEntityProfile>(&document.profile)) {
        domain->profile_revision = revision;
    } else {
        std::get<themis::excerpt::PersonalEntityProfile>(document.profile)
            .profile_revision = revision;
    }
}

Repository::Result result(Outcome outcome, std::string diagnostic) {
    Repository::Result value;
    value.outcome = outcome;
    value.diagnostic = std::move(diagnostic);
    return value;
}

Outcome terminalOutcome(std::string_view state) {
    if (state == "committed") {
        return Outcome::Replay;
    }
    if (state == "conflict") {
        return Outcome::Conflict;
    }
    if (state == "invalid") {
        return Outcome::InvalidOrCorrupt;
    }
    if (state == "no_commit") {
        return Outcome::DefiniteNoCommit;
    }
    return Outcome::OutcomeUnknown;
}

} // namespace

TrustedExcerptEntityRepository::TrustedExcerptEntityRepository(
    TenantEntityOperationService& operations) noexcept
    : operations_(operations) {}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::create(
    const TenantEntityOperationService::Identity& identity,
    const themis::excerpt::KnowledgeEntityDocument& document,
    std::string_view idempotency_key) const {
    const auto encoded = themis::excerpt::encodeKnowledgeEntity(document);
    if (!encoded || document.base.revision != 1 || profileRevision(document) != 1 ||
        document.base.tenant_id != identity.tenant_id) {
        return result(Outcome::InvalidOrCorrupt,
                      "Invalid initial knowledge entity aggregate");
    }
    const themis::excerpt::KnowledgeEntityReference reference{
        document.base.tenant_id, document.base.knowledge_entity_id};
    return executeMutation(
        identity, Operation::Create, reference, &document, 0, 0, idempotency_key);
}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::read(
    const TenantEntityOperationService::Identity& identity,
    const themis::excerpt::KnowledgeEntityReference& reference) const {
    if (!validReference(reference, identity.tenant_id)) {
        return result(Outcome::InvalidOrCorrupt, "Invalid knowledge entity reference");
    }
    const auto collection = "excerpt_" + hexEncode(reference.knowledge_entity_id);
    TenantEntityOperationService::Result authorization_failure;
    auto authorization = operations_.authorize(
        identity, nullptr, collection, "read", "data:read", authorization_failure);
    if (!authorization) {
        return result(authorization_failure.failure ==
                              TenantEntityOperationService::Failure::InvalidInput
                          ? Outcome::InvalidOrCorrupt
                          : Outcome::Unauthorized,
                      "Knowledge entity read is not authorized");
    }

    std::optional<TransactionManager::TransactionId> transaction_id;
    try {
        transaction_id = operations_.transactions_->beginTransaction(
            identity.tenant_id, IsolationLevel::SERIALIZABLE);
        auto transaction = operations_.transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::DefiniteNoCommit,
                          "Knowledge entity read transaction unavailable");
        }

        const auto row = readRow(
            *transaction, kEntityTable, hexEncode(reference.knowledge_entity_id));
        if (row.read_error) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(storageReadOutcome(row.read_error),
                          "Knowledge entity storage read failed");
        }
        if (!row.found) {
            TenantEntityOperationService::CommitOutcome commit_outcome =
                TenantEntityOperationService::CommitOutcome::Unknown;
            const auto committed = operations_.complete(
                *transaction_id, *authorization, &commit_outcome);
            return committed.ok() ||
                    commit_outcome ==
                        TenantEntityOperationService::CommitOutcome::Committed
                ? result(Outcome::NotFound, "Knowledge entity not found")
                    : result(commit_outcome ==
                                     TenantEntityOperationService::CommitOutcome::Unknown
                                 ? Outcome::OutcomeUnknown
                                 : Outcome::DefiniteNoCommit,
                         "Knowledge entity read could not be completed");
        }

        auto decoded = themis::excerpt::decodeKnowledgeEntity(row.json);
        if (!decoded || decoded->base.tenant_id != reference.tenant_id ||
            decoded->base.knowledge_entity_id != reference.knowledge_entity_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::InvalidOrCorrupt,
                          "Stored knowledge entity aggregate is invalid");
        }

        TenantEntityOperationService::CommitOutcome commit_outcome =
            TenantEntityOperationService::CommitOutcome::Unknown;
        const auto committed = operations_.complete(
            *transaction_id, *authorization, &commit_outcome);
        if (!committed.ok() &&
            commit_outcome != TenantEntityOperationService::CommitOutcome::Committed) {
            return result(commit_outcome ==
                                  TenantEntityOperationService::CommitOutcome::DefiniteNoCommit
                              ? Outcome::DefiniteNoCommit
                              : Outcome::OutcomeUnknown,
                          "Knowledge entity read outcome is not confirmed");
        }
        auto value = result(Outcome::Success, {});
        value.document = std::move(*decoded);
        value.has_document = true;
        return value;
    } catch (const std::exception&) {
        if (transaction_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
        }
        return result(Outcome::DefiniteNoCommit,
                      "Knowledge entity read transaction failed");
    }
}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::replace(
    const TenantEntityOperationService::Identity& identity,
    const themis::excerpt::KnowledgeEntityReference& reference,
    std::uint64_t expected_base_revision,
    std::uint64_t expected_profile_revision,
    const themis::excerpt::KnowledgeEntityDocument& replacement,
    std::string_view idempotency_key) const {
    const auto encoded = themis::excerpt::encodeKnowledgeEntity(replacement);
    if (!encoded || expected_base_revision == 0 || expected_profile_revision == 0 ||
        reference.tenant_id != identity.tenant_id ||
        replacement.base.tenant_id != reference.tenant_id ||
        replacement.base.knowledge_entity_id != reference.knowledge_entity_id) {
        return result(Outcome::InvalidOrCorrupt,
                      "Invalid knowledge entity replacement");
    }
    return executeMutation(
        identity, Operation::Replace, reference, &replacement,
        expected_base_revision, expected_profile_revision, idempotency_key);
}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::resolve(
    const TenantEntityOperationService::Identity& identity,
    const themis::excerpt::KnowledgeEntityReference& reference,
    Operation operation,
    std::string_view idempotency_key) const {
    if ((operation != Operation::Create && operation != Operation::Replace) ||
        !validIdempotencyKey(idempotency_key) ||
        !validReference(reference, identity.tenant_id)) {
        return result(Outcome::InvalidOrCorrupt, "Invalid operation reference");
    }
    const auto primary_key = operationPrimaryKey(operation, idempotency_key);
    if (!primary_key) {
        return result(Outcome::OutcomeUnknown, "Operation key hashing failed");
    }
    const auto collection = "excerpt_" + hexEncode(reference.knowledge_entity_id);
    TenantEntityOperationService::Result authorization_failure;
    auto authorization = operations_.authorize(
        identity, nullptr, collection, "read", "data:read", authorization_failure);
    if (!authorization) {
        return result(Outcome::Unauthorized, "Operation status is not authorized");
    }

    std::optional<TransactionManager::TransactionId> transaction_id;
    try {
        transaction_id = operations_.transactions_->beginTransaction(
            identity.tenant_id, IsolationLevel::SERIALIZABLE);
        auto transaction = operations_.transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::OutcomeUnknown,
                          "Operation status transaction unavailable");
        }
        const auto row = readRow(*transaction, kOperationTable, *primary_key);
        if (row.read_error) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(storageReadOutcome(row.read_error),
                          "Operation status read failed");
        }
        if (!row.found) {
            TenantEntityOperationService::CommitOutcome commit_outcome =
                TenantEntityOperationService::CommitOutcome::Unknown;
            const auto committed = operations_.complete(
                *transaction_id, *authorization, &commit_outcome);
            return committed.ok() ||
                    commit_outcome ==
                        TenantEntityOperationService::CommitOutcome::Committed
                ? result(Outcome::OutcomeUnknown,
                         "No durable operation outcome is available")
                : result(Outcome::OutcomeUnknown,
                         "Operation status could not be completed");
        }
        const auto record = parseRecord(row.json);
        if (!record.valid || record.operation != operationName(operation) ||
            record.entity_id != reference.knowledge_entity_id ||
            row.version < 1 ||
            (record.state != "pending" && row.version < 2)) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::InvalidOrCorrupt,
                          "Stored operation outcome is invalid");
        }

        TenantEntityOperationService::CommitOutcome commit_outcome =
            TenantEntityOperationService::CommitOutcome::Unknown;
        const auto committed = operations_.complete(
            *transaction_id, *authorization, &commit_outcome);
        if (!committed.ok() &&
            commit_outcome != TenantEntityOperationService::CommitOutcome::Committed) {
            return result(Outcome::OutcomeUnknown,
                          "Operation status could not be completed");
        }
        return result(terminalOutcome(record.state),
                      record.state == "pending"
                          ? "Operation outcome remains unresolved"
                          : "Recorded operation outcome");
    } catch (const std::exception&) {
        if (transaction_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
        }
        return result(Outcome::OutcomeUnknown, "Operation status read failed");
    }
}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::executeMutation(
    const TenantEntityOperationService::Identity& identity,
    Operation operation,
    const themis::excerpt::KnowledgeEntityReference& reference,
    const themis::excerpt::KnowledgeEntityDocument* replacement,
    std::uint64_t expected_base_revision,
    std::uint64_t expected_profile_revision,
    std::string_view idempotency_key) const {
    if (!validIdempotencyKey(idempotency_key) ||
        !validReference(reference, identity.tenant_id) ||
        (operation == Operation::Create && replacement == nullptr)) {
        return result(Outcome::InvalidOrCorrupt, "Invalid mutation input");
    }
    if (replacement == nullptr) {
        return result(Outcome::InvalidOrCorrupt, "Invalid knowledge entity aggregate");
    }
    const auto encoded_document =
        themis::excerpt::encodeKnowledgeEntity(*replacement);
    if (!encoded_document) {
        return result(Outcome::InvalidOrCorrupt, "Invalid knowledge entity aggregate");
    }
    const auto digest = requestDigest(
        operation, reference, expected_base_revision, expected_profile_revision,
        *encoded_document);
    const auto operation_key = operationPrimaryKey(operation, idempotency_key);
    if (!digest || !operation_key) {
        return result(Outcome::OutcomeUnknown, "Operation digest could not be created");
    }

    const auto collection = "excerpt_" + hexEncode(reference.knowledge_entity_id);
    TenantEntityOperationService::Result authorization_failure;
    auto authorization = operations_.authorize(
        identity, nullptr, collection, "write", "data:write", authorization_failure);
    if (!authorization) {
        return result(authorization_failure.failure ==
                              TenantEntityOperationService::Failure::InvalidInput
                          ? Outcome::InvalidOrCorrupt
                          : Outcome::Unauthorized,
                      "Knowledge entity mutation is not authorized");
    }

    // Reserve the tenant/operation-scoped idempotency key before attempting the
    // aggregate write. The pending marker survives restart and is never expired.
    bool reserved = false;
    {
        std::optional<TransactionManager::TransactionId> reserve_id;
        try {
            reserve_id = operations_.transactions_->beginTransaction(
                identity.tenant_id, IsolationLevel::SERIALIZABLE);
            auto transaction = operations_.transactions_->getTransaction(*reserve_id);
            if (!transaction || transaction->getTenantId() != identity.tenant_id) {
                (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                return result(Outcome::OutcomeUnknown,
                              "Idempotency reservation transaction unavailable");
            }
            const auto existing = readRow(*transaction, kOperationTable, *operation_key);
            if (existing.read_error) {
                (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                return result(storageReadOutcome(existing.read_error),
                              "Idempotency state could not be read");
            }
            if (existing.found) {
                const auto record = parseRecord(existing.json);
                if (!record.valid || record.operation != operationName(operation) ||
                    record.entity_id != reference.knowledge_entity_id ||
                    existing.version < 1 ||
                    (record.state != "pending" && existing.version < 2)) {
                    (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                    return result(Outcome::InvalidOrCorrupt,
                                  "Stored idempotency state is invalid");
                }
                if (record.digest != *digest) {
                    (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                    return result(Outcome::Conflict,
                                  "Idempotency key was reused for a different request");
                }
                if (record.state != "pending") {
                    TenantEntityOperationService::CommitOutcome commit_outcome =
                        TenantEntityOperationService::CommitOutcome::Unknown;
                    const auto committed = operations_.complete(
                        *reserve_id, *authorization, &commit_outcome);
                    if (!committed.ok()) {
                        return result(Outcome::OutcomeUnknown,
                                      "Idempotency result could not be completed");
                    }
                    return result(terminalOutcome(record.state),
                                  "Recorded idempotent operation outcome");
                }
                (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                reserved = true;
            } else {
                const auto pending = makeRecord(
                    operation, RecordState::Pending, reference, *digest,
                    expected_base_revision, expected_profile_revision);
                const auto entity = BaseEntity::fromJson(
                    *operation_key, pending.dump());
                const auto staged = transaction->optimisticPut(
                    kOperationTable, entity, 0);
                if (!staged.ok) {
                    (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
                    return result(Outcome::OutcomeUnknown,
                                  "Idempotency reservation failed");
                }
                TenantEntityOperationService::CommitOutcome reserve_outcome =
                    TenantEntityOperationService::CommitOutcome::Unknown;
                const auto committed = operations_.complete(
                    *reserve_id, *authorization, &reserve_outcome);
                if (reserve_outcome ==
                    TenantEntityOperationService::CommitOutcome::DefiniteNoCommit) {
                    return result(Outcome::OutcomeUnknown,
                                  "Idempotency reservation did not commit");
                }
                if (reserve_outcome ==
                    TenantEntityOperationService::CommitOutcome::Unknown) {
                    return result(Outcome::OutcomeUnknown,
                                  "Idempotency reservation outcome is unknown");
                }
                (void)committed;
                reserved = true;
            }
        } catch (const std::exception&) {
            if (reserve_id) {
                (void)operations_.transactions_->rollbackTransactionOutcome(*reserve_id);
            }
            return result(Outcome::OutcomeUnknown,
                          "Idempotency reservation failed");
        }
    }
    if (!reserved) {
        return result(Outcome::OutcomeUnknown, "Idempotency state is unresolved");
    }

    // Re-authorize after reservation and hold the existing credential, tenant,
    // and policy fences through the terminal idempotency/aggregate transaction.
    authorization_failure = {};
    authorization = operations_.authorize(
        identity, nullptr, collection, "write", "data:write", authorization_failure);
    if (!authorization) {
        return result(Outcome::Unauthorized,
                      "Knowledge entity mutation is not authorized");
    }

    std::optional<TransactionManager::TransactionId> mutation_id;
    try {
        mutation_id = operations_.transactions_->beginTransaction(
            identity.tenant_id, IsolationLevel::SERIALIZABLE);
        auto transaction = operations_.transactions_->getTransaction(*mutation_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            if (mutation_id) {
                (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            }
            return recordNoCommit(
                identity, operation, reference, idempotency_key, *digest);
        }

        const auto operation_row = readRow(
            *transaction, kOperationTable, *operation_key);
        if (operation_row.read_error) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            return result(storageReadOutcome(operation_row.read_error),
                          "Idempotency state is unavailable");
        }
        if (!operation_row.found) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            return result(Outcome::OutcomeUnknown,
                          "Idempotency state is unavailable");
        }
        auto operation_record = parseRecord(operation_row.json);
        if (!operation_record.valid ||
            operation_record.operation != operationName(operation) ||
            operation_record.entity_id != reference.knowledge_entity_id ||
            operation_record.digest != *digest) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            return result(Outcome::InvalidOrCorrupt,
                          "Idempotency state does not match the request");
        }
        if (operation_record.state != "pending") {
            TenantEntityOperationService::CommitOutcome commit_outcome =
                TenantEntityOperationService::CommitOutcome::Unknown;
            const auto committed = operations_.complete(
                *mutation_id, *authorization, &commit_outcome);
            if (!committed.ok() &&
                commit_outcome !=
                    TenantEntityOperationService::CommitOutcome::Committed) {
                return result(Outcome::OutcomeUnknown,
                              "Idempotency result could not be completed");
            }
            return result(terminalOutcome(operation_record.state),
                          "Recorded idempotent operation outcome");
        }
        if (operation_row.version != 1) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            return result(Outcome::InvalidOrCorrupt,
                          "Pending idempotency version is invalid");
        }

        auto storeTerminal = [&](RecordState state,
                                 std::uint64_t base_revision,
                                 std::uint64_t profile_revision) {
            const auto terminal = makeRecord(
                operation, state, reference, *digest,
                base_revision, profile_revision);
            const auto record_entity = BaseEntity::fromJson(
                *operation_key, terminal.dump());
            const auto staged = transaction->optimisticPut(
                kOperationTable, record_entity, operation_row.version);
            return staged.ok;
        };

        auto finishTerminal = [&](RecordState state,
                                  std::uint64_t base_revision,
                                  std::uint64_t profile_revision) -> Result {
            if (!storeTerminal(state, base_revision, profile_revision)) {
                const auto cleanup =
                    operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
                return cleanup == TransactionManager::RollbackOutcome::RolledBack
                    ? recordNoCommit(identity, operation, reference,
                                     idempotency_key, *digest)
                    : result(Outcome::OutcomeUnknown,
                             "Operation terminal outcome could not be stored");
            }
            TenantEntityOperationService::CommitOutcome commit_outcome =
                TenantEntityOperationService::CommitOutcome::Unknown;
            const auto committed = operations_.complete(
                *mutation_id, *authorization, &commit_outcome);
            (void)committed;
            if (commit_outcome ==
                TenantEntityOperationService::CommitOutcome::Committed) {
                const auto mapped = state == RecordState::Conflict
                    ? Outcome::Conflict
                    : state == RecordState::Invalid
                        ? Outcome::InvalidOrCorrupt
                        : state == RecordState::NoCommit
                            ? Outcome::DefiniteNoCommit
                            : state == RecordState::Pending
                                ? Outcome::OutcomeUnknown
                                : Outcome::Success;
                return result(mapped, "Recorded operation outcome");
            }
            if (commit_outcome ==
                TenantEntityOperationService::CommitOutcome::DefiniteNoCommit) {
                return recordNoCommit(
                    identity, operation, reference, idempotency_key, *digest);
            }
            return result(Outcome::OutcomeUnknown,
                          "Operation outcome is not confirmed");
        };

        const auto entity_key = hexEncode(reference.knowledge_entity_id);
        const auto current_row = readRow(*transaction, kEntityTable, entity_key);
        if (current_row.read_error) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            return result(storageReadOutcome(current_row.read_error),
                          "Knowledge entity storage read failed");
        }

        if (operation == Operation::Create) {
            if (current_row.found) {
                return finishTerminal(
                    RecordState::Conflict, 1, 1);
            }
            BaseEntity aggregate = BaseEntity::fromJson(entity_key, *encoded_document);
            const auto entity_staged = transaction->optimisticPut(
                kEntityTable, aggregate, 0);
            if (!entity_staged.ok) {
                const auto cleanup =
                    operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
                return cleanup == TransactionManager::RollbackOutcome::RolledBack
                    ? recordNoCommit(identity, operation, reference,
                                     idempotency_key, *digest)
                    : result(Outcome::OutcomeUnknown,
                             "Knowledge entity create outcome is unknown");
            }
            return finishTerminal(RecordState::Committed, 1, 1);
        }

        if (!current_row.found) {
            return finishTerminal(
                RecordState::Conflict,
                expected_base_revision, expected_profile_revision);
        }
        auto current_document =
            themis::excerpt::decodeKnowledgeEntity(current_row.json);
        if (!current_document ||
            current_document->base.tenant_id != reference.tenant_id ||
            current_document->base.knowledge_entity_id !=
                reference.knowledge_entity_id) {
            return finishTerminal(
                RecordState::Invalid,
                expected_base_revision, expected_profile_revision);
        }
        if (current_document->base.kind != replacement->base.kind) {
            return finishTerminal(
                RecordState::Conflict,
                current_document->base.revision,
                profileRevision(*current_document));
        }
        if (current_document->base.revision != expected_base_revision ||
            profileRevision(*current_document) != expected_profile_revision) {
            return finishTerminal(
                RecordState::Conflict,
                current_document->base.revision,
                profileRevision(*current_document));
        }

        const bool base_changed =
            !sameBaseFields(current_document->base, replacement->base);
        const bool profile_changed =
            !sameProfileFields(*current_document, *replacement);
        if ((base_changed &&
             expected_base_revision == std::numeric_limits<std::uint64_t>::max()) ||
            (profile_changed &&
             expected_profile_revision == std::numeric_limits<std::uint64_t>::max()) ||
            replacement->base.revision !=
                expected_base_revision + static_cast<std::uint64_t>(base_changed) ||
            profileRevision(*replacement) !=
                expected_profile_revision + static_cast<std::uint64_t>(profile_changed)) {
            return finishTerminal(
                RecordState::Invalid,
                current_document->base.revision,
                profileRevision(*current_document));
        }

        if (base_changed || profile_changed) {
            BaseEntity aggregate = BaseEntity::fromJson(entity_key, *encoded_document);
            const auto entity_staged = transaction->optimisticPut(
                kEntityTable, aggregate, current_row.version);
            if (!entity_staged.ok) {
                const auto cleanup =
                    operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
                return cleanup == TransactionManager::RollbackOutcome::RolledBack
                    ? recordNoCommit(identity, operation, reference,
                                     idempotency_key, *digest)
                    : result(Outcome::OutcomeUnknown,
                             "Knowledge entity replacement outcome is unknown");
            }
        }
        return finishTerminal(
            RecordState::Committed,
            replacement->base.revision,
            profileRevision(*replacement));
    } catch (const std::exception&) {
        if (mutation_id) {
            const auto cleanup =
                operations_.transactions_->rollbackTransactionOutcome(*mutation_id);
            if (cleanup != TransactionManager::RollbackOutcome::RolledBack) {
                return result(Outcome::OutcomeUnknown,
                              "Knowledge entity mutation outcome is unknown");
            }
        }
        return recordNoCommit(
            identity, operation, reference, idempotency_key, *digest);
    }
}

TrustedExcerptEntityRepository::Result TrustedExcerptEntityRepository::recordNoCommit(
    const TenantEntityOperationService::Identity& identity,
    Operation operation,
    const themis::excerpt::KnowledgeEntityReference& reference,
    std::string_view idempotency_key,
    std::string_view request_digest) const {
    const auto operation_key = operationPrimaryKey(operation, idempotency_key);
    if (!operation_key) {
        return result(Outcome::OutcomeUnknown,
                      "No-commit outcome key could not be created");
    }
    const auto collection = "excerpt_" + hexEncode(reference.knowledge_entity_id);
    TenantEntityOperationService::Result authorization_failure;
    auto authorization = operations_.authorize(
        identity, nullptr, collection, "write", "data:write", authorization_failure);
    if (!authorization) {
        return result(Outcome::Unauthorized,
                      "Mutation did not commit; durable outcome unavailable");
    }

    std::optional<TransactionManager::TransactionId> transaction_id;
    try {
        transaction_id = operations_.transactions_->beginTransaction(
            identity.tenant_id, IsolationLevel::SERIALIZABLE);
        auto transaction = operations_.transactions_->getTransaction(*transaction_id);
        if (!transaction || transaction->getTenantId() != identity.tenant_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::OutcomeUnknown,
                          "Mutation did not commit; durable outcome unavailable");
        }
        const auto row = readRow(*transaction, kOperationTable, *operation_key);
        if (row.read_error) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(storageReadOutcome(row.read_error),
                          "Mutation did not commit; durable outcome unavailable");
        }
        if (!row.found) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::OutcomeUnknown,
                          "Mutation did not commit; durable outcome unavailable");
        }
        const auto record = parseRecord(row.json);
        if (!record.valid || record.digest != request_digest ||
            record.entity_id != reference.knowledge_entity_id ||
            record.operation != operationName(operation)) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::OutcomeUnknown,
                          "Durable operation state could not be reconciled");
        }
        if (record.state != "pending") {
            const auto committed = operations_.complete(*transaction_id, *authorization);
            return committed.ok()
                ? result(terminalOutcome(record.state), "Recorded operation outcome")
                : result(Outcome::OutcomeUnknown,
                         "Durable operation state could not be reconciled");
        }

        const auto no_commit = makeRecord(
            operation, RecordState::NoCommit, reference, request_digest,
            record.base_revision, record.profile_revision);
        const auto no_commit_entity = BaseEntity::fromJson(
            *operation_key, no_commit.dump());
        const auto staged = transaction->optimisticPut(
            kOperationTable, no_commit_entity, row.version);
        if (!staged.ok) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
            return result(Outcome::OutcomeUnknown,
                          "No-commit outcome is unknown");
        }
        TenantEntityOperationService::CommitOutcome commit_outcome =
            TenantEntityOperationService::CommitOutcome::Unknown;
        (void)operations_.complete(
            *transaction_id, *authorization, &commit_outcome);
        return commit_outcome ==
                       TenantEntityOperationService::CommitOutcome::Committed
            ? result(Outcome::DefiniteNoCommit, "Mutation did not commit")
            : result(Outcome::OutcomeUnknown,
                     "Mutation did not commit; durable outcome unavailable");
    } catch (const std::exception&) {
        if (transaction_id) {
            (void)operations_.transactions_->rollbackTransactionOutcome(*transaction_id);
        }
        return result(Outcome::OutcomeUnknown,
                      "Mutation did not commit; durable outcome unavailable");
    }
}

} // namespace themis::server
