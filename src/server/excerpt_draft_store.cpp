// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_draft_store.h"

#include <algorithm>
#include <optional>

namespace themis::server {
namespace {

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
    std::string_view record_id) {
    if (tenant_id.empty() || entity_id.empty() || record_id.empty() ||
        tenant_id.size() > 256 || entity_id.size() > 256 ||
        record_id.size() > 256) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(entity_id) + "_" + hex(record_id);
}

TenantEntityOperationService::Identity trustedIdentity(
    const excerpt::DisclosureIdentity& identity) {
    return {identity.principal, identity.tenant_id,
            identity.credential_revision_handle};
}

} // namespace

ExcerptDraftStore::ExcerptDraftStore(
    TenantEntityOperationService& operations,
    ExcerptBindingStore& bindings) noexcept
    : operations_(operations), bindings_(bindings) {}

TenantEntityOperationService::Result ExcerptDraftStore::put(
    const TenantEntityOperationService::Identity& identity,
    const excerpt::ExcerptDraft& draft) const {
    const auto encoded = excerpt::encodeExcerptDraft(draft);
    if (!encoded ||
        draft.knowledge_entity_ref.tenant_id != identity.tenant_id) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid Excerpt draft", std::nullopt};
    }
    const auto key = keyFor(
        identity.tenant_id,
        draft.knowledge_entity_ref.knowledge_entity_id,
        draft.excerpt_id);
    if (!key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid Excerpt draft key", std::nullopt};
    }

    const auto current = operations_.read(identity, kExcerptTable, *key);
    std::optional<std::string> expected;
    if (current.ok() && current.entity_json) {
        expected = current.entity_json;
        const auto existing = excerpt::decodeExcerptDraft(*current.entity_json);
        if (!existing ||
            existing->revision + 1 != draft.revision) {
            return {TenantEntityOperationService::Failure::InvalidInput,
                    "Excerpt draft revisions must be consecutive",
                    std::nullopt};
        }
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    } else if (draft.revision != 1) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "New Excerpt draft revision must be 1",
                std::nullopt};
    }
    (void)bindings_;
    return operations_.compareAndPut(
        identity, kExcerptTable, *key, expected, *encoded);
}

TenantEntityOperationService::Result ExcerptDraftStore::read(
    const excerpt::DisclosureIdentity& identity,
    const excerpt::KnowledgeEntityReference& entity,
    std::string_view excerpt_id) const {
    if (identity.tenant_id != entity.tenant_id) {
        return {TenantEntityOperationService::Failure::AuthorizationDenied,
                "Excerpt draft tenant mismatch",
                std::nullopt};
    }
    const auto key =
        keyFor(identity.tenant_id, entity.knowledge_entity_id, excerpt_id);
    if (!key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid Excerpt draft key",
                std::nullopt};
    }
    auto result = operations_.read(
        trustedIdentity(identity), kExcerptTable, *key);
    if (result.ok() && result.entity_json) {
        const auto draft =
            excerpt::decodeExcerptDraft(*result.entity_json);
        if (!draft ||
            draft->knowledge_entity_ref.tenant_id != identity.tenant_id ||
            draft->knowledge_entity_ref.knowledge_entity_id !=
                entity.knowledge_entity_id ||
            draft->excerpt_id != excerpt_id) {
            return {TenantEntityOperationService::Failure::TransactionFailure,
                    "Excerpt draft record is invalid",
                    std::nullopt};
        }
    }
    return result;
}

SynthesisDraftStore::SynthesisDraftStore(
    TenantEntityOperationService& operations,
    ExcerptDraftStore& excerpts) noexcept
    : operations_(operations), excerpts_(excerpts) {}

TenantEntityOperationService::Result SynthesisDraftStore::put(
    const TenantEntityOperationService::Identity& identity,
    const excerpt::SynthesisDraft& synthesis) const {
    const auto encoded = excerpt::encodeSynthesisDraft(synthesis);
    if (!encoded ||
        synthesis.knowledge_entity_ref.tenant_id != identity.tenant_id) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid synthesis draft", std::nullopt};
    }
    for (const auto& claim : synthesis.claims) {
        for (const auto& ref : claim.supporting_excerpts) {
            const auto found = excerpts_.read(
                {identity.principal, identity.tenant_id,
                 identity.credential_revision_handle},
                synthesis.knowledge_entity_ref,
                ref.excerpt_id);
            if (!found.ok() || !found.entity_json) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Supporting Excerpt draft is unavailable",
                        std::nullopt};
            }
            const auto draft =
                excerpt::decodeExcerptDraft(*found.entity_json);
            if (!draft || draft->revision != ref.revision) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Supporting Excerpt revision mismatch",
                        std::nullopt};
            }
        }
        for (const auto& ref : claim.counterevidence) {
            const auto found = excerpts_.read(
                {identity.principal, identity.tenant_id,
                 identity.credential_revision_handle},
                synthesis.knowledge_entity_ref,
                ref.excerpt_id);
            if (!found.ok() || !found.entity_json) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Counterevidence Excerpt draft is unavailable",
                        std::nullopt};
            }
            const auto draft =
                excerpt::decodeExcerptDraft(*found.entity_json);
            if (!draft || draft->revision != ref.revision) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Counterevidence Excerpt revision mismatch",
                        std::nullopt};
            }
        }
    }

    const auto key = keyFor(
        identity.tenant_id,
        synthesis.knowledge_entity_ref.knowledge_entity_id,
        synthesis.synthesis_id);
    if (!key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid synthesis draft key", std::nullopt};
    }
    const auto current = operations_.read(identity, kSynthesisTable, *key);
    std::optional<std::string> expected;
    if (current.ok() && current.entity_json) {
        expected = current.entity_json;
        const auto existing =
            excerpt::decodeSynthesisDraft(*current.entity_json);
        if (!existing || existing->revision + 1 != synthesis.revision) {
            return {TenantEntityOperationService::Failure::InvalidInput,
                    "Synthesis revisions must be consecutive",
                    std::nullopt};
        }
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    } else if (synthesis.revision != 1) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "New synthesis draft revision must be 1",
                std::nullopt};
    }
    return operations_.compareAndPut(
        identity, kSynthesisTable, *key, expected, *encoded);
}

TenantEntityOperationService::Result SynthesisDraftStore::read(
    const excerpt::DisclosureIdentity& identity,
    const excerpt::KnowledgeEntityReference& entity,
    std::string_view synthesis_id) const {
    if (identity.tenant_id != entity.tenant_id) {
        return {TenantEntityOperationService::Failure::AuthorizationDenied,
                "Synthesis tenant mismatch",
                std::nullopt};
    }
    const auto key = keyFor(
        identity.tenant_id, entity.knowledge_entity_id, synthesis_id);
    if (!key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid synthesis key",
                std::nullopt};
    }
    auto result = operations_.read(
        trustedIdentity(identity), kSynthesisTable, *key);
    if (result.ok() && result.entity_json) {
        const auto draft =
            excerpt::decodeSynthesisDraft(*result.entity_json);
        if (!draft ||
            draft->knowledge_entity_ref.tenant_id != identity.tenant_id ||
            draft->knowledge_entity_ref.knowledge_entity_id !=
                entity.knowledge_entity_id ||
            draft->synthesis_id != synthesis_id) {
            return {TenantEntityOperationService::Failure::TransactionFailure,
                    "Synthesis draft record is invalid",
                    std::nullopt};
        }
    }
    return result;
}

} // namespace themis::server
