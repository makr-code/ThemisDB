// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_rights_store.h"

#include <nlohmann/json.hpp>

namespace themis::server {
namespace {

constexpr std::string_view kRightsTable = "excerpt_source_rights";
constexpr std::string_view kRevisionTable = "excerpt_source_revisions";

std::string hex(std::string_view value) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() * 2);
    for (const unsigned char ch : value) {
        out.push_back(digits[ch >> 4]);
        out.push_back(digits[ch & 0x0f]);
    }
    return out;
}

} // namespace

ExcerptRightsStore::ExcerptRightsStore(
    TenantEntityOperationService& operations,
    const excerpt::SourceProvider& revision_provider) noexcept
    : operations_(operations), revision_provider_(revision_provider) {}

std::optional<std::string> ExcerptRightsStore::primaryKey(
    std::string_view tenant_id,
    std::string_view rights_record_ref) {
    if (tenant_id.empty() || rights_record_ref.empty() ||
        tenant_id.size() > 256 || rights_record_ref.size() > 256) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(rights_record_ref);
}

std::optional<std::string> ExcerptRightsStore::revisionPrimaryKey(
    std::string_view tenant_id,
    std::string_view source_id,
    std::string_view source_revision_id) {
    if (tenant_id.empty() || source_id.empty() ||
        source_revision_id.empty() ||
        tenant_id.size() > 256 || source_id.size() > 256 ||
        source_revision_id.size() > 256) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(source_id) + "_" +
        hex(source_revision_id);
}

std::optional<excerpt::SourceRightsSnapshot> ExcerptRightsStore::decode(
    std::string_view json) {
    try {
        const auto document = nlohmann::json::parse(json);
        if (!document.is_object() ||
            document.size() != 7 ||
            document.value("schema_version", 0U) != 1 ||
            !document.contains("rights_record_ref") ||
            !document.at("rights_record_ref").is_string() ||
            !document.contains("decision") ||
            !document.at("decision").is_string() ||
            !document.contains("resolved_at_ms") ||
            !document.at("resolved_at_ms").is_number_unsigned() ||
            !document.contains("valid_from_ms") ||
            !document.at("valid_from_ms").is_number_unsigned() ||
            !document.contains("valid_until_ms") ||
            !document.at("valid_until_ms").is_number_unsigned()) {
            return std::nullopt;
        }
        excerpt::SourceRightsSnapshot rights;
        rights.schema_version = 1;
        rights.rights_record_ref =
            document.at("rights_record_ref").get<std::string>();
        const auto decision = document.at("decision").get<std::string>();
        if (decision == "allowed") {
            rights.decision = excerpt::SourceRightsDecision::Allowed;
        } else if (decision == "denied") {
            rights.decision = excerpt::SourceRightsDecision::Denied;
        } else if (decision == "unavailable") {
            rights.decision = excerpt::SourceRightsDecision::Unavailable;
        } else {
            return std::nullopt;
        }
        rights.resolved_at_ms =
            document.at("resolved_at_ms").get<std::uint64_t>();
        rights.valid_from_ms =
            document.at("valid_from_ms").get<std::uint64_t>();
        rights.valid_until_ms =
            document.at("valid_until_ms").get<std::uint64_t>();
        if (rights.rights_record_ref.empty() ||
            rights.rights_record_ref.size() > 256 ||
            rights.resolved_at_ms == 0 ||
            (rights.valid_from_ms != 0 &&
             rights.valid_until_ms != 0 &&
             rights.valid_from_ms > rights.valid_until_ms)) {
            return std::nullopt;
        }
        return rights;
    } catch (...) {
        return std::nullopt;
    }
}

excerpt::KnowledgeEntityResult<excerpt::SourceRevision>
ExcerptRightsStore::resolveRevision(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    return revision_provider_.resolveRevision(
        source_id, source_revision_id);
}

excerpt::KnowledgeEntityResult<excerpt::SourceRightsSnapshot>
ExcerptRightsStore::resolveCurrentRights(
    std::string_view) const {
    return excerpt::KnowledgeEntityError(
        "rights lookup requires trusted disclosure identity");
}

excerpt::KnowledgeEntityResult<excerpt::SourceRightsSnapshot>
ExcerptRightsStore::resolveCurrentRights(
    const excerpt::DisclosureIdentity& identity,
    std::string_view rights_record_ref) const {
    const auto record = currentRightsRecord(identity, rights_record_ref);
    if (!record) {
        return record.error();
    }
    return record->rights;
}

excerpt::KnowledgeEntityResult<ExcerptRightsStore::CurrentRightsRecord>
ExcerptRightsStore::currentRightsRecord(
    const excerpt::DisclosureIdentity& identity,
    std::string_view rights_record_ref) const {
    if (identity.principal.empty() ||
        identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty()) {
        return excerpt::KnowledgeEntityError(
            "rights identity unavailable");
    }
    const auto key = primaryKey(
        identity.tenant_id, rights_record_ref);
    if (!key) {
        return excerpt::KnowledgeEntityError(
            "rights selector invalid");
    }
    const TenantEntityOperationService::Identity trusted{
        identity.principal,
        identity.tenant_id,
        identity.credential_revision_handle};
    const auto row = operations_.read(trusted, kRightsTable, *key);
    if (!row.ok() || !row.entity_json) {
        return excerpt::KnowledgeEntityError(
            "rights record unavailable");
    }
    const auto rights = decode(*row.entity_json);
    if (!rights ||
        rights->rights_record_ref != rights_record_ref) {
        return excerpt::KnowledgeEntityError(
            "rights record invalid");
    }
    return CurrentRightsRecord{*rights, *key, *row.entity_json};
}

excerpt::KnowledgeEntityResult<ExcerptRightsStore::CurrentRevisionRecord>
ExcerptRightsStore::currentRevisionRecord(
    const excerpt::DisclosureIdentity& identity,
    std::string_view source_id,
    std::string_view source_revision_id) const {
    if (identity.principal.empty() ||
        identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty()) {
        return excerpt::KnowledgeEntityError(
            "source revision identity unavailable");
    }
    const auto key = revisionPrimaryKey(
        identity.tenant_id, source_id, source_revision_id);
    if (!key) {
        return excerpt::KnowledgeEntityError(
            "source revision selector invalid");
    }
    const auto row = operations_.read(
        {identity.principal, identity.tenant_id,
         identity.credential_revision_handle},
        kRevisionTable, *key);
    if (!row.ok() || !row.entity_json) {
        return excerpt::KnowledgeEntityError(
            "source revision mapping unavailable");
    }
    try {
        const auto document = nlohmann::json::parse(*row.entity_json);
        if (!document.is_object() ||
            document.value("_key", "") != *key ||
            !document.contains("revision")) {
            return excerpt::KnowledgeEntityError(
                "source revision mapping invalid");
        }
        const auto revision =
            excerpt::decodeSourceRevision(document.at("revision").dump());
        if (!revision ||
            revision->source_id != source_id ||
            revision->source_revision_id != source_revision_id) {
            return excerpt::KnowledgeEntityError(
                "source revision mapping invalid");
        }
        return CurrentRevisionRecord{
            *revision, *key, *row.entity_json};
    } catch (...) {
        return excerpt::KnowledgeEntityError(
            "source revision mapping invalid");
    }
}

TenantEntityOperationService::Result ExcerptRightsStore::putRevision(
    const TenantEntityOperationService::Identity& identity,
    const excerpt::SourceRevision& revision) const {
    const auto encoded = excerpt::encodeSourceRevision(revision);
    const auto key = revisionPrimaryKey(
        identity.tenant_id,
        revision.source_id,
        revision.source_revision_id);
    if (!encoded || !key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid source revision mapping",
                std::nullopt};
    }
    const nlohmann::json document{
        {"_key", *key},
        {"revision", nlohmann::json::parse(*encoded)}};
    const auto current =
        operations_.read(identity, kRevisionTable, *key);
    std::optional<std::string> expected_json;
    if (current.ok() && current.entity_json) {
        expected_json = current.entity_json;
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    }
    return operations_.compareAndPut(
        identity, kRevisionTable, *key, expected_json, document.dump());
}

TenantEntityOperationService::Result ExcerptRightsStore::put(
    const TenantEntityOperationService::Identity& identity,
    const excerpt::SourceRightsSnapshot& rights) const {
    if (rights.schema_version != 1 ||
        rights.rights_record_ref.empty() ||
        rights.rights_record_ref.size() > 256 ||
        rights.resolved_at_ms == 0 ||
        (rights.valid_from_ms != 0 &&
         rights.valid_until_ms != 0 &&
         rights.valid_from_ms > rights.valid_until_ms)) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid rights snapshot",
                std::nullopt};
    }
    const auto key = primaryKey(
        identity.tenant_id, rights.rights_record_ref);
    if (!key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid rights key",
                std::nullopt};
    }
    const char* decision = "unavailable";
    switch (rights.decision) {
        case excerpt::SourceRightsDecision::Allowed:
            decision = "allowed";
            break;
        case excerpt::SourceRightsDecision::Denied:
            decision = "denied";
            break;
        case excerpt::SourceRightsDecision::Unavailable:
            break;
    }
    const nlohmann::json document{
        {"schema_version", 1},
        {"rights_record_ref", rights.rights_record_ref},
        {"decision", decision},
        {"resolved_at_ms", rights.resolved_at_ms},
        {"valid_from_ms", rights.valid_from_ms},
        {"valid_until_ms", rights.valid_until_ms},
        {"_key", *key}};
    const auto current =
        operations_.read(identity, kRightsTable, *key);
    std::optional<std::string> expected_json;
    if (current.ok() && current.entity_json) {
        expected_json = current.entity_json;
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    }
    return operations_.compareAndPut(
        identity, kRightsTable, *key, expected_json, document.dump());
}

} // namespace themis::server
