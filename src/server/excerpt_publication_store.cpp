// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_publication_store.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <array>
#include <chrono>
#include <map>
#include <memory>

namespace themis::server {
namespace {

constexpr std::string_view kPublicationTable = "excerpt_publications";
constexpr std::string_view kExcerptTable = "excerpt_drafts";
constexpr std::string_view kSynthesisTable = "excerpt_synthesis_drafts";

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

std::optional<std::string> keyFor(
    std::string_view tenant_id,
    std::string_view entity_id,
    std::string_view artifact_id,
    PublicationArtifactKind kind) {
    if (tenant_id.empty() || entity_id.empty() || artifact_id.empty()) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(entity_id) + "_" +
        (kind == PublicationArtifactKind::Excerpt ? "e_" : "s_") +
        hex(artifact_id);
}

std::optional<std::string> recordKeyFor(
    std::string_view tenant_id,
    std::string_view entity_id,
    std::string_view record_id) {
    if (tenant_id.empty() || entity_id.empty() || record_id.empty()) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(entity_id) + "_" + hex(record_id);
}

std::optional<std::string> sha256(std::string_view value) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), value.data(), value.size()) != 1) {
        return std::nullopt;
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(context.get(), bytes.data(), &length) != 1) {
        return std::nullopt;
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(length * 2);
    for (unsigned int i = 0; i < length; ++i) {
        encoded.push_back(digits[bytes[i] >> 4]);
        encoded.push_back(digits[bytes[i] & 0x0f]);
    }
    return encoded;
}

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

struct PublicationEvidence {
    std::string source_id;
    std::string source_revision_id;
    ExcerptBindingStore::CurrentBindingRecord binding;
    std::vector<excerpt::EntitySourceBinding> binding_history;
    ExcerptRightsStore::CurrentRevisionRecord revision;
    ExcerptRightsStore::CurrentRightsRecord rights;
};

} // namespace

ExcerptPublicationStore::ExcerptPublicationStore(
    TenantEntityOperationService& operations,
    ExcerptDraftStore& excerpts,
    SynthesisDraftStore& syntheses,
    ExcerptBindingStore& bindings,
    ExcerptRightsStore& rights,
    std::uint64_t rights_max_age_ms) noexcept
    : bindings_(bindings), operations_(operations), excerpts_(excerpts),
      syntheses_(syntheses), rights_(rights),
      rights_max_age_ms_(rights_max_age_ms) {}

TenantEntityOperationService::Result ExcerptPublicationStore::publishExcerpt(
    const TenantEntityOperationService::Identity& reviewer,
    const TenantEntityOperationService::Identity& approver,
    const excerpt::KnowledgeEntityReference& entity,
    std::string_view excerpt_id,
    std::uint64_t excerpt_revision) const {
    return publish(
        reviewer, approver, entity, PublicationArtifactKind::Excerpt,
        excerpt_id, excerpt_revision);
}

TenantEntityOperationService::Result ExcerptPublicationStore::publishSynthesis(
    const TenantEntityOperationService::Identity& reviewer,
    const TenantEntityOperationService::Identity& approver,
    const excerpt::KnowledgeEntityReference& entity,
    std::string_view synthesis_id,
    std::uint64_t synthesis_revision) const {
    return publish(
        reviewer, approver, entity, PublicationArtifactKind::Synthesis,
        synthesis_id, synthesis_revision);
}

TenantEntityOperationService::Result ExcerptPublicationStore::publish(
    const TenantEntityOperationService::Identity& reviewer,
    const TenantEntityOperationService::Identity& approver,
    const excerpt::KnowledgeEntityReference& entity,
    PublicationArtifactKind kind,
    std::string_view artifact_id,
    std::uint64_t artifact_revision) const {
    if (rights_max_age_ms_ == 0 ||
        reviewer.principal == approver.principal ||
        reviewer.tenant_id != approver.tenant_id ||
        entity.tenant_id != reviewer.tenant_id) {
        return {TenantEntityOperationService::Failure::AuthorizationDenied,
                "Publication requires distinct same-tenant approver",
                std::nullopt};
    }
    const excerpt::DisclosureIdentity disclosure{
        reviewer.principal, reviewer.tenant_id,
        reviewer.credential_revision_handle};
    std::string artifact_json;
    std::vector<excerpt::ExcerptDraft> source_drafts;
    std::vector<TenantEntityOperationService::CompareAndPutFence> fences;
    using FenceIdentity = std::pair<std::string, std::string>;
    std::map<FenceIdentity, std::string> fenced_rows;
    const auto addFence =
        [&](std::string_view collection, std::string_view primary_key,
            std::string_view expected_json) {
            if (expected_json.empty()) {
                return false;
            }
            const FenceIdentity row{
                std::string(collection), std::string(primary_key)};
            const auto [position, inserted] =
                fenced_rows.emplace(row, std::string(expected_json));
            if (!inserted) {
                return position->second == expected_json;
            }
            fences.push_back({row.first, row.second, position->second});
            return true;
        };
    const auto key = keyFor(
        entity.tenant_id, entity.knowledge_entity_id, artifact_id, kind);
    const auto artifact_record_key = recordKeyFor(
        entity.tenant_id, entity.knowledge_entity_id, artifact_id);
    if (!key || !artifact_record_key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid publication key",
                std::nullopt};
    }
    if (kind == PublicationArtifactKind::Excerpt) {
        const auto stored =
            excerpts_.read(disclosure, entity, artifact_id);
        if (!stored.ok() || !stored.entity_json) {
            return stored;
        }
        const auto draft = excerpt::decodeExcerptDraft(*stored.entity_json);
        if (!draft || draft->revision != artifact_revision) {
            return {TenantEntityOperationService::Failure::InvalidInput,
                    "Excerpt revision mismatch",
                    std::nullopt};
        }
        if (!addFence(
                kExcerptTable, *artifact_record_key,
                *stored.entity_json)) {
            return {TenantEntityOperationService::Failure::TransactionFailure,
                    "Excerpt CAS fence unavailable",
                    std::nullopt};
        }
        source_drafts.push_back(*draft);
        artifact_json = *stored.entity_json;
    } else {
        const auto stored =
            syntheses_.read(disclosure, entity, artifact_id);
        if (!stored.ok() || !stored.entity_json) {
            return stored;
        }
        const auto draft = excerpt::decodeSynthesisDraft(*stored.entity_json);
        if (!draft || draft->revision != artifact_revision) {
            return {TenantEntityOperationService::Failure::InvalidInput,
                    "Synthesis revision mismatch",
                    std::nullopt};
        }
        if (!addFence(
                kSynthesisTable, *artifact_record_key,
                *stored.entity_json)) {
            return {TenantEntityOperationService::Failure::TransactionFailure,
                    "Synthesis CAS fence unavailable",
                    std::nullopt};
        }
        for (const auto& claim : draft->claims) {
            const auto collect = [&](const auto& references) -> bool {
                for (const auto& ref : references) {
                    const auto found =
                        excerpts_.read(disclosure, entity, ref.excerpt_id);
                    if (!found.ok() || !found.entity_json) {
                        return false;
                    }
                    const auto excerpt_draft =
                        excerpt::decodeExcerptDraft(*found.entity_json);
                    if (!excerpt_draft ||
                        excerpt_draft->revision != ref.revision) {
                        return false;
                    }
                    const auto excerpt_key = recordKeyFor(
                        entity.tenant_id, entity.knowledge_entity_id,
                        ref.excerpt_id);
                    if (!excerpt_key ||
                        !addFence(
                            kExcerptTable, *excerpt_key,
                            *found.entity_json)) {
                        return false;
                    }
                    source_drafts.push_back(*excerpt_draft);
                }
                return true;
            };
            if (!collect(claim.supporting_excerpts) ||
                !collect(claim.counterevidence)) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Synthesis Excerpt reference changed or is unavailable",
                        std::nullopt};
            }
        }
        artifact_json = *stored.entity_json;
    }

    std::vector<std::string> rights_record_refs;
    std::vector<PublicationEvidence> evidence;
    const excerpt::SourceRightsObservation observation{
        nowMs(), rights_max_age_ms_};
    for (const auto& source_draft : source_drafts) {
        for (const auto& entry : source_draft.entries) {
            const auto current = bindings_.currentBindingForSource(
                disclosure, entity,
                entry.source.source_id, entry.source.revision_id);
            if (!current) {
                return {TenantEntityOperationService::Failure::AuthorizationDenied,
                        "Publication source binding is unavailable",
                        std::nullopt};
            }
            const auto history = bindings_.bindingHistory(
                disclosure, entity.knowledge_entity_id,
                current->binding.binding_id);
            if (!history) {
                return {TenantEntityOperationService::Failure::AuthorizationDenied,
                        "Publication source binding is invalid",
                        std::nullopt};
            }
            if (!addFence(
                    "excerpt_source_bindings", current->primary_key,
                    current->persisted_json)) {
                return {TenantEntityOperationService::Failure::TransactionFailure,
                        "Publication binding CAS fence changed",
                        std::nullopt};
            }

            const auto revision = rights_.currentRevisionRecord(
                disclosure,
                entry.source.source_id, entry.source.revision_id);
            if (!revision) {
                return {TenantEntityOperationService::Failure::AuthorizationDenied,
                        "Publication source revision mapping is unavailable",
                        std::nullopt};
            }
            const auto rights_record = rights_.currentRightsRecord(
                disclosure, revision->revision.rights_record_ref);
            if (!rights_record ||
                rights_record->rights.rights_record_ref !=
                    revision->revision.rights_record_ref ||
                rights_record->rights.decision !=
                    excerpt::SourceRightsDecision::Allowed) {
                return {TenantEntityOperationService::Failure::AuthorizationDenied,
                        "Publication rights are not granted",
                        std::nullopt};
            }
            excerpt::SnapshotSourceProvider evidence_provider(
                {revision->revision}, {rights_record->rights});
            if (!excerpt::admitEntitySourceBinding(
                    evidence_provider, current->binding, *history,
                    observation, disclosure)) {
                return {TenantEntityOperationService::Failure::AuthorizationDenied,
                        "Publication binding, mapping or rights are invalid",
                        std::nullopt};
            }
            if (!addFence(
                    "excerpt_source_revisions", revision->primary_key,
                    revision->persisted_json)) {
                return {TenantEntityOperationService::Failure::TransactionFailure,
                        "Publication source revision CAS fence changed",
                        std::nullopt};
            }
            const bool new_rights_fence = !fenced_rows.contains(
                FenceIdentity{
                    "excerpt_source_rights", rights_record->primary_key});
            if (!addFence(
                    "excerpt_source_rights", rights_record->primary_key,
                    rights_record->persisted_json)) {
                return {TenantEntityOperationService::Failure::TransactionFailure,
                        "Publication rights CAS fence changed",
                        std::nullopt};
            }
            if (new_rights_fence) {
                rights_record_refs.push_back(
                    rights_record->rights.rights_record_ref);
            }
            evidence.push_back(
                {std::string(entry.source.source_id),
                 std::string(entry.source.revision_id),
                 *current, *history, *revision, *rights_record});
        }
    }
    const auto digest = sha256(artifact_json);
    if (!digest) {
        return {TenantEntityOperationService::Failure::TransactionFailure,
                "Publication digest unavailable",
                std::nullopt};
    }

    const auto current =
        operations_.read(reviewer, kPublicationTable, *key);
    std::optional<std::string> expected_json;
    std::uint64_t publication_revision = 1;
    if (current.ok() && current.entity_json) {
        expected_json = current.entity_json;
        try {
            const auto existing = nlohmann::json::parse(*current.entity_json);
            if (!existing.is_object() ||
                !existing.contains("publication_revision") ||
                !existing.at("publication_revision").is_number_unsigned()) {
                return {TenantEntityOperationService::Failure::TransactionFailure,
                        "Existing publication record invalid",
                        std::nullopt};
            }
            publication_revision =
                existing.at("publication_revision").get<std::uint64_t>() + 1;
        } catch (...) {
            return {TenantEntityOperationService::Failure::TransactionFailure,
                    "Existing publication record invalid",
                    std::nullopt};
        }
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    }

    const nlohmann::json record{
        {"schema_version", 1},
        {"artifact_kind",
         kind == PublicationArtifactKind::Excerpt ? "excerpt" : "synthesis"},
        {"tenant_id", entity.tenant_id},
        {"entity_id", entity.knowledge_entity_id},
        {"artifact_id", artifact_id},
        {"artifact_revision", artifact_revision},
        {"rights_record_refs", rights_record_refs},
        {"reviewer_principal", reviewer.principal},
        {"approver_principal", approver.principal},
        {"reviewed_at_ms", nowMs()},
        {"content_sha256", *digest},
        {"publication_revision", publication_revision},
        {"_key", *key}};
    const auto validate_before_finalize = [&]() {
        const excerpt::SourceRightsObservation final_observation{
            nowMs(), rights_max_age_ms_};
        for (const auto& item : evidence) {
            excerpt::SnapshotSourceProvider exact_provider(
                {item.revision.revision}, {item.rights.rights});
            if (!excerpt::admitEntitySourceBinding(
                    exact_provider, item.binding.binding,
                    item.binding_history, final_observation, disclosure)) {
                return TenantEntityOperationService::Result{
                    TenantEntityOperationService::Failure::AuthorizationDenied,
                    "Publication binding, mapping or rights became invalid",
                    std::nullopt};
            }
        }
        return TenantEntityOperationService::Result{};
    };
    return operations_.compareAndPutApproved(
        reviewer, approver, kPublicationTable, *key,
        expected_json, record.dump(), fences,
        validate_before_finalize);
}

TenantEntityOperationService::Result ExcerptPublicationStore::readLatest(
    const excerpt::DisclosureIdentity& identity,
    const excerpt::KnowledgeEntityReference& entity,
    PublicationArtifactKind kind,
    std::string_view artifact_id) const {
    const auto key = keyFor(
        entity.tenant_id, entity.knowledge_entity_id, artifact_id, kind);
    if (!key || identity.tenant_id != entity.tenant_id) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid publication selector",
                std::nullopt};
    }
    return operations_.read(
        {identity.principal, identity.tenant_id,
         identity.credential_revision_handle},
        kPublicationTable, *key);
}

} // namespace themis::server
