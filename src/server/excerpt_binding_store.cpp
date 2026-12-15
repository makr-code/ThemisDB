// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_binding_store.h"

#include <nlohmann/json.hpp>

#include <array>
#include <limits>
#include <map>

namespace themis::server {
namespace {

constexpr std::string_view kBindingTable = "excerpt_source_bindings";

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

ExcerptBindingStore::ExcerptBindingStore(
    TenantEntityOperationService& operations) noexcept
    : operations_(operations) {}

std::optional<std::string> ExcerptBindingStore::primaryKey(
    std::string_view tenant_id,
    std::string_view knowledge_entity_id) {
    if (tenant_id.empty() || knowledge_entity_id.empty() ||
        tenant_id.size() > 256 || knowledge_entity_id.size() > 256) {
        return std::nullopt;
    }
    return hex(tenant_id) + "_" + hex(knowledge_entity_id);
}

excerpt::KnowledgeEntityResult<std::vector<excerpt::EntitySourceBinding>>
ExcerptBindingStore::bindingHistory(
    const excerpt::DisclosureIdentity& identity,
    std::string_view knowledge_entity_id,
    std::string_view binding_id) const {
    if (identity.principal.empty() ||
        identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty()) {
        return excerpt::KnowledgeEntityError("binding identity unavailable");
    }
    const auto key = primaryKey(identity.tenant_id, knowledge_entity_id);
    if (!key) {
        return excerpt::KnowledgeEntityError("binding selector invalid");
    }
    const TenantEntityOperationService::Identity trusted{
        identity.principal,
        identity.tenant_id,
        identity.credential_revision_handle};
    const auto row = operations_.read(trusted, kBindingTable, *key);
    if (!row.ok() || !row.entity_json) {
        return excerpt::KnowledgeEntityError("binding history unavailable");
    }
    try {
        const auto document = nlohmann::json::parse(*row.entity_json);
        if (!document.is_object() || document.value("_key", "") != *key ||
            !document.contains("bindings") ||
            !document.at("bindings").is_array()) {
            return excerpt::KnowledgeEntityError("binding history invalid");
        }
        std::vector<excerpt::EntitySourceBinding> history;
        history.reserve(document.at("bindings").size());
        for (const auto& entry : document.at("bindings")) {
            const auto decoded =
                excerpt::decodeEntitySourceBinding(entry.dump());
            if (!decoded) {
                return excerpt::KnowledgeEntityError("binding history invalid");
            }
            if (decoded->binding_id == binding_id) {
                history.push_back(*decoded);
            }
        }
        if (history.empty()) {
            return excerpt::KnowledgeEntityError("binding history unavailable");
        }
        return history;
    } catch (...) {
        return excerpt::KnowledgeEntityError("binding history invalid");
    }
}

excerpt::KnowledgeEntityResult<ExcerptBindingStore::CurrentBindingRecord>
ExcerptBindingStore::currentBindingForSource(
    const excerpt::DisclosureIdentity& identity,
    const excerpt::KnowledgeEntityReference& entity,
    std::string_view source_id,
    std::string_view source_revision_id) const {
    if (identity.tenant_id != entity.tenant_id ||
        identity.principal.empty() ||
        identity.credential_revision_handle.empty()) {
        return excerpt::KnowledgeEntityError("binding identity unavailable");
    }
    const auto key =
        primaryKey(identity.tenant_id, entity.knowledge_entity_id);
    if (!key) {
        return excerpt::KnowledgeEntityError("binding selector invalid");
    }
    const auto row = operations_.read(
        {identity.principal, identity.tenant_id,
         identity.credential_revision_handle},
        kBindingTable, *key);
    if (!row.ok() || !row.entity_json) {
        return excerpt::KnowledgeEntityError("binding history unavailable");
    }
    try {
        const auto document = nlohmann::json::parse(*row.entity_json);
        if (!document.is_object() || document.value("_key", "") != *key ||
            !document.contains("bindings") ||
            !document.at("bindings").is_array()) {
            return excerpt::KnowledgeEntityError("binding history invalid");
        }
        std::map<std::string, excerpt::EntitySourceBinding> latest;
        for (const auto& entry : document.at("bindings")) {
            const auto decoded =
                excerpt::decodeEntitySourceBinding(entry.dump());
            if (!decoded ||
                decoded->knowledge_entity_ref.tenant_id != entity.tenant_id ||
                decoded->knowledge_entity_ref.knowledge_entity_id !=
                    entity.knowledge_entity_id) {
                return excerpt::KnowledgeEntityError(
                    "binding history invalid");
            }
            auto [position, inserted] =
                latest.emplace(decoded->binding_id, *decoded);
            if (!inserted &&
                decoded->binding_revision > position->second.binding_revision) {
                position->second = *decoded;
            }
        }
        const excerpt::EntitySourceBinding* match = nullptr;
        for (const auto& [binding_id, binding] : latest) {
            (void)binding_id;
            if (binding.source_id != source_id ||
                binding.source_revision_id != source_revision_id) {
                continue;
            }
            if (match) {
                return excerpt::KnowledgeEntityError(
                    "binding source ambiguous");
            }
            match = &binding;
        }
        if (!match ||
            match->state != excerpt::EntitySourceBindingState::Active) {
            return excerpt::KnowledgeEntityError(
                "binding source revoked or unavailable");
        }
        return CurrentBindingRecord{*match, *key, *row.entity_json};
    } catch (...) {
        return excerpt::KnowledgeEntityError("binding history invalid");
    }
}

TenantEntityOperationService::Result ExcerptBindingStore::append(
    const TenantEntityOperationService::Identity& identity,
    const excerpt::EntitySourceBinding& binding) const {
    if (binding.knowledge_entity_ref.tenant_id != identity.tenant_id) {
        return {TenantEntityOperationService::Failure::AuthorizationDenied,
                "Binding tenant does not match trusted identity",
                std::nullopt};
    }
    const auto encoded = excerpt::encodeEntitySourceBinding(binding);
    const auto key = primaryKey(
        identity.tenant_id,
        binding.knowledge_entity_ref.knowledge_entity_id);
    if (!encoded || !key) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Invalid binding record or key",
                std::nullopt};
    }

    nlohmann::json document{
        {"_key", *key},
        {"bindings", nlohmann::json::array()}
    };
    const auto current = operations_.read(
        identity, kBindingTable, *key);
    std::optional<std::string> expected_json;
    if (current.ok() && current.entity_json) {
        expected_json = current.entity_json;
        try {
            document = nlohmann::json::parse(*current.entity_json);
            if (!document.is_object() ||
                document.value("_key", "") != *key ||
                !document.contains("bindings") ||
                !document.at("bindings").is_array()) {
                return {TenantEntityOperationService::Failure::InvalidInput,
                        "Existing binding history is invalid",
                        std::nullopt};
            }
        } catch (...) {
            return {TenantEntityOperationService::Failure::InvalidInput,
                    "Existing binding history is invalid",
                    std::nullopt};
        }
    } else if (current.failure !=
               TenantEntityOperationService::Failure::NotFound) {
        return current;
    }

    const auto parsed = nlohmann::json::parse(*encoded);
    auto& history = document["bindings"];
    std::uint64_t latest = 0;
    for (const auto& entry : history) {
        const auto existing = excerpt::decodeEntitySourceBinding(entry.dump());
        if (!existing) {
            return {TenantEntityOperationService::Failure::AuthorizationDenied,
                    "Binding history is invalid",
                    std::nullopt};
        }
        if (existing->binding_id != binding.binding_id) {
            continue;
        }
        if (existing->binding_revision >= binding.binding_revision) {
            return {TenantEntityOperationService::Failure::AuthorizationDenied,
                    "Binding revision is stale or duplicate",
                    std::nullopt};
        }
        latest = std::max(latest, existing->binding_revision);
    }
    if (binding.binding_revision != latest + 1) {
        return {TenantEntityOperationService::Failure::InvalidInput,
                "Binding revisions must be appended consecutively",
                std::nullopt};
    }
    history.push_back(parsed);
    return operations_.compareAndPut(
        identity, kBindingTable, *key, expected_json, document.dump());
}

} // namespace themis::server
