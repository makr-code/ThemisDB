// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"
#include "excerpt/excerpt_draft.h"
#include "contract_json.h"

namespace themis::excerpt {
namespace {

using namespace detail;

KnowledgeBaseEntity base(const Json& value) {
    fields(value, {"schema_version", "knowledge_entity_id", "knowledge_entity_kind",
                   "tenant_id", "workspace_id", "owner_ref", "policy_ref", "revision",
                   "state", "created_at_ms", "updated_at_ms"});
    version(value);
    const auto kind_text = id(value, "knowledge_entity_kind");
    KnowledgeEntityKind kind;
    if (kind_text == "domain") {
        kind = KnowledgeEntityKind::Domain;
    } else if (kind_text == "personal") {
        kind = KnowledgeEntityKind::Personal;
    } else {
        throw ContractError("invalid entity kind");
    }
    const auto state_text = id(value, "state");
    KnowledgeEntityState state;
    if (state_text == "active") {
        state = KnowledgeEntityState::Active;
    } else if (state_text == "archived") {
        state = KnowledgeEntityState::Archived;
    } else if (state_text == "deleting") {
        state = KnowledgeEntityState::Deleting;
    } else {
        throw ContractError("invalid entity state");
    }
    const auto created = number(value, "created_at_ms", false);
    const auto updated = number(value, "updated_at_ms", false);
    if (updated < created) {
        throw ContractError("updated timestamp precedes creation");
    }
    return {1, id(value, "knowledge_entity_id"), kind, id(value, "tenant_id"),
            id(value, "workspace_id"), id(value, "owner_ref"), id(value, "policy_ref"),
            number(value, "revision", true), state, created, updated};
}

void checkReference(const KnowledgeBaseEntity& entity, const KnowledgeEntityReference& ref) {
    if (entity.tenant_id != ref.tenant_id ||
        entity.knowledge_entity_id != ref.knowledge_entity_id) {
        throw ContractError("profile reference does not match base");
    }
}

} // namespace

KnowledgeEntityResult<KnowledgeEntityDocument> decodeKnowledgeEntity(std::string_view input) {
    if (input.size() > 65536) {
        return invalid("entity document exceeds size limit");
    }
    try {
        const auto document = parseDocument(input);
        if (!document.is_object() || !document.contains("base")) {
            throw ContractError("missing base");
        }
        auto entity = base(document.at("base"));
        if (entity.kind == KnowledgeEntityKind::Domain) {
            fields(document, {"base", "domain_profile"});
            const auto& p = document.at("domain_profile");
            fields(p, {"schema_version", "knowledge_entity_ref", "profile_revision",
                       "domain_ref", "scope"});
            version(p);
            auto ref = reference(p.at("knowledge_entity_ref"));
            checkReference(entity, ref);
            DomainEntityProfile profile{1, std::move(ref), number(p, "profile_revision", true),
                                        id(p, "domain_ref"), text(p, "scope", 4096, false)};
            return KnowledgeEntityDocument{std::move(entity), std::move(profile)};
        }
        fields(document, {"base", "personal_profile"});
        const auto& p = document.at("personal_profile");
        fields(p, {"schema_version", "knowledge_entity_ref", "profile_revision",
                   "subject_ref", "scope"});
        version(p);
        auto ref = reference(p.at("knowledge_entity_ref"));
        checkReference(entity, ref);
        PersonalEntityProfile profile{1, std::move(ref), number(p, "profile_revision", true),
                                      id(p, "subject_ref"), text(p, "scope", 4096, false)};
        return KnowledgeEntityDocument{std::move(entity), std::move(profile)};
    } catch (const Json::parse_error&) {
        return invalid("invalid entity JSON");
    } catch (const Json::out_of_range&) {
        return invalid("entity JSON number out of range");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

KnowledgeEntityResult<ExcerptDraft> decodeExcerptDraft(std::string_view input) {
    if (input.size() > 65536) {
        return invalid("draft document exceeds size limit");
    }
    try {
        const auto document = parseDocument(input);
        fields(document, {"schema_version", "excerpt_id", "knowledge_entity_ref",
                          "revision", "question", "state", "entries", "annotations"});
        version(document);
        if (id(document, "state") != "draft") {
            throw ContractError("invalid draft state");
        }
        ExcerptDraft draft;
        draft.schema_version = 1;
        draft.excerpt_id = id(document, "excerpt_id");
        draft.knowledge_entity_ref = reference(document.at("knowledge_entity_ref"));
        draft.revision = number(document, "revision", true);
        draft.question = text(document, "question", 4096, false);
        const auto& entries = document.at("entries");
        if (!entries.is_array() || entries.empty() || entries.size() > 64) {
            throw ContractError("invalid draft entries");
        }
        draft.entries.reserve(entries.size());
        for (const auto& entry : entries) {
            fields(entry, {"kind", "text", "source"});
            const auto kind_text = id(entry, "kind");
            ExcerptEntryKind kind;
            if (kind_text == "quotation") {
                kind = ExcerptEntryKind::Quotation;
            } else if (kind_text == "paraphrase") {
                kind = ExcerptEntryKind::Paraphrase;
            } else {
                throw ContractError("invalid entry kind");
            }
            const auto& source = entry.at("source");
            fields(source, {"source_id", "revision_id", "scheme", "value"});
            SourceLocator locator{id(source, "source_id"), id(source, "revision_id"),
                                  id(source, "scheme"), text(source, "value", 4096, false)};
            draft.entries.push_back({kind, text(entry, "text", 8192, false), std::move(locator)});
        }
        const auto& annotations = document.at("annotations");
        if (!annotations.is_array() || annotations.size() > 64) {
            throw ContractError("invalid draft annotations");
        }
        draft.annotations.reserve(annotations.size());
        for (const auto& annotation : annotations) {
            fields(annotation, {"entry_index", "text"});
            const auto index = number(annotation, "entry_index", false);
            if (index >= draft.entries.size()) {
                throw ContractError("annotation entry index out of range");
            }
            draft.annotations.push_back({index, text(annotation, "text", 4096, false)});
        }
        return draft;
    } catch (const Json::parse_error&) {
        return invalid("invalid draft JSON");
    } catch (const Json::out_of_range&) {
        return invalid("draft JSON number out of range");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

KnowledgeEntityResult<std::string> encodeExcerptDraft(const ExcerptDraft& draft) {
    try {
        checkSize(draft.excerpt_id, 256);
        checkSize(draft.question, 4096);
        if (draft.entries.empty() || draft.entries.size() > 64 || draft.annotations.size() > 64) {
            throw ContractError("invalid draft collection size");
        }
        Json entries = Json::array();
        for (const auto& entry : draft.entries) {
            checkSize(entry.text, 8192);
            checkSize(entry.source.source_id, 256);
            checkSize(entry.source.revision_id, 256);
            checkSize(entry.source.scheme, 256);
            checkSize(entry.source.value, 4096);
            const char* kind = nullptr;
            switch (entry.kind) {
            case ExcerptEntryKind::Quotation: kind = "quotation"; break;
            case ExcerptEntryKind::Paraphrase: kind = "paraphrase"; break;
            default: throw ContractError("invalid entry kind");
            }
            entries.push_back({{"kind", kind}, {"text", entry.text}, {"source", {
                {"source_id", entry.source.source_id}, {"revision_id", entry.source.revision_id},
                {"scheme", entry.source.scheme}, {"value", entry.source.value}
            }}});
        }
        Json annotations = Json::array();
        for (const auto& annotation : draft.annotations) {
            checkSize(annotation.text, 4096);
            annotations.push_back({{"entry_index", annotation.entry_index}, {"text", annotation.text}});
        }
        const Json output = {
            {"schema_version", draft.schema_version}, {"excerpt_id", draft.excerpt_id},
            {"knowledge_entity_ref", encodeReference(draft.knowledge_entity_ref)},
            {"revision", draft.revision}, {"question", draft.question}, {"state", "draft"},
            {"entries", std::move(entries)}, {"annotations", std::move(annotations)}
        };
        auto encoded = output.dump();
        const auto validated = decodeExcerptDraft(encoded);
        if (!validated) {
            return validated.error();
        }
        return encoded;
    } catch (const Json::type_error&) {
        return invalid("invalid UTF-8 in draft document");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

KnowledgeEntityResult<std::string> encodeKnowledgeEntity(const KnowledgeEntityDocument& document) {
    try {
        const auto& b = document.base;
        checkSize(b.knowledge_entity_id, 256);
        checkSize(b.tenant_id, 256);
        checkSize(b.workspace_id, 256);
        checkSize(b.owner_ref, 256);
        checkSize(b.policy_ref, 256);

        const char* kind = nullptr;
        switch (b.kind) {
        case KnowledgeEntityKind::Domain: kind = "domain"; break;
        case KnowledgeEntityKind::Personal: kind = "personal"; break;
        default: throw ContractError("invalid entity kind");
        }
        const char* state = nullptr;
        switch (b.state) {
        case KnowledgeEntityState::Active: state = "active"; break;
        case KnowledgeEntityState::Archived: state = "archived"; break;
        case KnowledgeEntityState::Deleting: state = "deleting"; break;
        default: throw ContractError("invalid entity state");
        }
        Json output = {{"base", {
            {"schema_version", b.schema_version}, {"knowledge_entity_id", b.knowledge_entity_id},
            {"knowledge_entity_kind", kind}, {"tenant_id", b.tenant_id},
            {"workspace_id", b.workspace_id}, {"owner_ref", b.owner_ref},
            {"policy_ref", b.policy_ref}, {"revision", b.revision}, {"state", state},
            {"created_at_ms", b.created_at_ms}, {"updated_at_ms", b.updated_at_ms}
        }}};
        if (const auto* domain = std::get_if<DomainEntityProfile>(&document.profile)) {
            checkSize(domain->domain_ref, 256);
            checkSize(domain->scope, 4096);
            output["domain_profile"] = {
                {"schema_version", domain->schema_version},
                {"knowledge_entity_ref", encodeReference(domain->knowledge_entity_ref)},
                {"profile_revision", domain->profile_revision}, {"domain_ref", domain->domain_ref},
                {"scope", domain->scope}
            };
        } else if (const auto* personal = std::get_if<PersonalEntityProfile>(&document.profile)) {
            checkSize(personal->subject_ref, 256);
            checkSize(personal->scope, 4096);
            output["personal_profile"] = {
                {"schema_version", personal->schema_version},
                {"knowledge_entity_ref", encodeReference(personal->knowledge_entity_ref)},
                {"profile_revision", personal->profile_revision}, {"subject_ref", personal->subject_ref},
                {"scope", personal->scope}
            };
        } else {
            throw ContractError("missing profile");
        }
        auto encoded = output.dump();
        const auto validated = decodeKnowledgeEntity(encoded);
        if (!validated) {
            return validated.error();
        }
        return encoded;
    } catch (const Json::type_error&) {
        return invalid("invalid UTF-8 in entity document");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

} // namespace themis::excerpt
