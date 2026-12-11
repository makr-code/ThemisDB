// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/excerpt_draft.h"
#include "excerpt/source_binding.h"
#include "contract_json.h"

#include <algorithm>
#include <set>
#include <string_view>
#include <utility>

namespace themis::excerpt {
namespace {
using namespace detail;

using SourceKey = std::pair<std::string_view, std::string_view>;
using BindingKey = std::pair<std::string_view, std::uint64_t>;

bool isSha256Digest(std::string_view digest) {
    return digest.size() == 64 &&
           std::all_of(digest.begin(), digest.end(), [](char value) {
               return (value >= '0' && value <= '9') ||
                      (value >= 'a' && value <= 'f');
           });
}

KnowledgeEntityResult<SourceRevision> invalidSourceRevision() {
    return invalid("invalid source revision");
}

KnowledgeEntityResult<EntitySourceBinding> invalidEntitySourceBinding() {
    return invalid("invalid entity source binding");
}

KnowledgeEntityResult<std::monostate> invalidBindingSnapshot() {
    return invalid("invalid excerpt source binding snapshot");
}

} // namespace

KnowledgeEntityResult<SourceRevision> decodeSourceRevision(std::string_view input) {
    if (input.size() > 65536) {
        return invalidSourceRevision();
    }

    try {
        const auto document = parseDocument(input);
        fields(document, {"schema_version", "source_id", "source_revision_id",
                          "content_digest_algorithm", "content_digest", "origin_ref",
                          "captured_at_ms", "rights_record_ref"});
        version(document);
        if (id(document, "content_digest_algorithm") != "sha256") {
            throw ContractError("unsupported source digest algorithm");
        }
        auto digest = id(document, "content_digest");
        if (!isSha256Digest(digest)) {
            throw ContractError("invalid source digest");
        }
        return SourceRevision{1, id(document, "source_id"),
                              id(document, "source_revision_id"),
                              std::move(digest), id(document, "origin_ref"),
                              number(document, "captured_at_ms", true),
                              id(document, "rights_record_ref")};
    } catch (const Json::parse_error&) {
        return invalidSourceRevision();
    } catch (const Json::out_of_range&) {
        return invalidSourceRevision();
    } catch (const ContractError&) {
        return invalidSourceRevision();
    }
}

KnowledgeEntityResult<std::string> encodeSourceRevision(const SourceRevision& revision) {
    try {
        const Json output = {
            {"schema_version", revision.schema_version},
            {"source_id", revision.source_id},
            {"source_revision_id", revision.source_revision_id},
            {"content_digest_algorithm", "sha256"},
            {"content_digest", revision.content_digest},
            {"origin_ref", revision.origin_ref},
            {"captured_at_ms", revision.captured_at_ms},
            {"rights_record_ref", revision.rights_record_ref}
        };
        auto encoded = output.dump();
        const auto validated = decodeSourceRevision(encoded);
        if (!validated) {
            return validated.error();
        }
        return encoded;
    } catch (const Json::type_error&) {
        return invalid("invalid UTF-8 in source revision");
    } catch (const ContractError&) {
        return invalid("invalid source revision");
    }
}

KnowledgeEntityResult<EntitySourceBinding> decodeEntitySourceBinding(
    std::string_view input) {
    if (input.size() > 65536) {
        return invalidEntitySourceBinding();
    }

    try {
        const auto document = parseDocument(input);
        fields(document, {"schema_version", "binding_id", "knowledge_entity_ref",
                          "binding_revision", "source_id", "source_revision_id",
                          "binding_policy_ref", "state", "created_at_ms"});
        version(document);
        const auto state_text = id(document, "state");
        EntitySourceBindingState state;
        if (state_text == "active") {
            state = EntitySourceBindingState::Active;
        } else if (state_text == "revoked") {
            state = EntitySourceBindingState::Revoked;
        } else {
            throw ContractError("invalid entity source binding state");
        }
        return EntitySourceBinding{
            1,
            id(document, "binding_id"),
            reference(document.at("knowledge_entity_ref")),
            number(document, "binding_revision", true),
            id(document, "source_id"),
            id(document, "source_revision_id"),
            id(document, "binding_policy_ref"),
            state,
            number(document, "created_at_ms", true)
        };
    } catch (const Json::parse_error&) {
        return invalidEntitySourceBinding();
    } catch (const Json::out_of_range&) {
        return invalidEntitySourceBinding();
    } catch (const ContractError&) {
        return invalidEntitySourceBinding();
    }
}

KnowledgeEntityResult<std::string> encodeEntitySourceBinding(
    const EntitySourceBinding& binding) {
    try {
        const char* state = nullptr;
        switch (binding.state) {
        case EntitySourceBindingState::Active:
            state = "active";
            break;
        case EntitySourceBindingState::Revoked:
            state = "revoked";
            break;
        default:
            throw ContractError("invalid entity source binding state");
        }
        const Json output = {
            {"schema_version", binding.schema_version},
            {"binding_id", binding.binding_id},
            {"knowledge_entity_ref", encodeReference(binding.knowledge_entity_ref)},
            {"binding_revision", binding.binding_revision},
            {"source_id", binding.source_id},
            {"source_revision_id", binding.source_revision_id},
            {"binding_policy_ref", binding.binding_policy_ref},
            {"state", state},
            {"created_at_ms", binding.created_at_ms}
        };
        auto encoded = output.dump();
        const auto validated = decodeEntitySourceBinding(encoded);
        if (!validated) {
            return validated.error();
        }
        return encoded;
    } catch (const Json::type_error&) {
        return invalid("invalid UTF-8 in entity source binding");
    } catch (const ContractError&) {
        return invalid("invalid entity source binding");
    }
}

KnowledgeEntityResult<std::monostate> checkExcerptDraftBindings(
    const ExcerptDraft& excerpt,
    std::span<const ExcerptSourceBindingSnapshot> bindings) {
    constexpr std::size_t max_bindings = 8192;
    if (bindings.size() > max_bindings || !encodeExcerptDraft(excerpt)) {
        return invalidBindingSnapshot();
    }

    try {
        std::set<SourceKey> sources;
        std::set<BindingKey> binding_revisions;
        for (const auto& binding : bindings) {
            if (binding.binding_id.size() > 256 || binding.source_id.size() > 256 ||
                binding.source_revision_id.size() > 256 ||
                binding.knowledge_entity_ref.tenant_id.size() > 256 ||
                binding.knowledge_entity_ref.knowledge_entity_id.size() > 256 ||
                binding.binding_revision == 0) {
                return invalidBindingSnapshot();
            }

            Json row = {
                {"knowledge_entity_ref", encodeReference(binding.knowledge_entity_ref)},
                {"binding_id", binding.binding_id},
                {"binding_revision", binding.binding_revision},
                {"source_id", binding.source_id},
                {"source_revision_id", binding.source_revision_id},
            };
            const auto encoded = row.dump();
            const auto checked = parseDocument(encoded);
            fields(checked, {"knowledge_entity_ref", "binding_id",
                             "binding_revision", "source_id", "source_revision_id"});
            const auto entity = reference(checked.at("knowledge_entity_ref"));
            if (entity.tenant_id != excerpt.knowledge_entity_ref.tenant_id ||
                entity.knowledge_entity_id !=
                    excerpt.knowledge_entity_ref.knowledge_entity_id) {
                return invalid("source binding entity scope mismatch");
            }
            static_cast<void>(id(checked, "binding_id"));
            const auto binding_revision = number(checked, "binding_revision", true);
            static_cast<void>(id(checked, "source_id"));
            static_cast<void>(id(checked, "source_revision_id"));
            if (!sources.emplace(binding.source_id, binding.source_revision_id).second ||
                !binding_revisions.emplace(binding.binding_id, binding_revision).second) {
                return invalid("duplicate source binding snapshot entry");
            }
        }

        for (const auto& entry : excerpt.entries) {
            if (!sources.contains(SourceKey{
                    entry.source.source_id, entry.source.revision_id})) {
                return invalid("excerpt source revision is unresolved in snapshot");
            }
        }
        return std::monostate{};
    } catch (const Json::type_error&) {
        return invalidBindingSnapshot();
    } catch (const Json::out_of_range&) {
        return invalidBindingSnapshot();
    } catch (const ContractError&) {
        return invalidBindingSnapshot();
    }
}

} // namespace themis::excerpt
