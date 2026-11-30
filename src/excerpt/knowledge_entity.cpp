// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace themis::excerpt {
namespace {

using Json = nlohmann::json;

class ContractError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

KnowledgeEntityError invalid(std::string message) {
    return KnowledgeEntityError(std::move(message));
}

void fields(const Json& value, std::initializer_list<std::string_view> names) {
    if (!value.is_object() || value.size() != names.size()) {
        throw ContractError("missing, extra, or non-object fields");
    }
    for (const auto name : names) {
        if (!value.contains(std::string(name))) {
            throw ContractError("missing or unknown field");
        }
    }
}

std::string text(const Json& object, const char* key, std::size_t limit,
                 bool identifier) {
    const auto& value = object.at(key);
    if (!value.is_string()) {
        throw ContractError("field must be a string");
    }
    auto result = value.get<std::string>();
    if (result.empty() || result.size() > limit ||
        std::any_of(result.begin(), result.end(), [identifier](unsigned char c) {
            return c == 0 || (identifier && (c <= 0x20 || c == 0x7f));
        }) ||
        (!identifier && std::all_of(result.begin(), result.end(),
                                    [](unsigned char c) {
                                        return c == ' ' || (c >= '\t' && c <= '\r');
                                    }))) {
        throw ContractError("invalid string field");
    }
    return result;
}

std::string id(const Json& object, const char* key) {
    return text(object, key, 256, true);
}

std::uint64_t number(const Json& object, const char* key, bool positive) {
    const auto& value = object.at(key);
    if (!value.is_number_unsigned()) {
        throw ContractError("field must be an unsigned integer");
    }
    const auto result = value.get<std::uint64_t>();
    if (positive && result == 0) {
        throw ContractError("revision must be positive");
    }
    return result;
}

void version(const Json& object) {
    if (number(object, "schema_version", true) != 1) {
        throw ContractError("unsupported schema version");
    }
}

KnowledgeEntityReference reference(const Json& value) {
    fields(value, {"tenant_id", "knowledge_entity_id"});
    return {id(value, "tenant_id"), id(value, "knowledge_entity_id")};
}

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

void checkSize(std::string_view value, std::size_t limit) {
    if (value.size() > limit) {
        throw ContractError("string field exceeds size limit");
    }
}

Json encodeReference(const KnowledgeEntityReference& ref) {
    checkSize(ref.tenant_id, 256);
    checkSize(ref.knowledge_entity_id, 256);
    return {{"tenant_id", ref.tenant_id}, {"knowledge_entity_id", ref.knowledge_entity_id}};
}

} // namespace

KnowledgeEntityResult<KnowledgeEntityDocument> decodeKnowledgeEntity(std::string_view input) {
    if (input.size() > 65536) {
        return invalid("entity document exceeds size limit");
    }
    try {
        std::vector<std::unordered_set<std::string>> keys;
        bool duplicate = false;
        const auto callback = [&keys, &duplicate](int depth, Json::parse_event_t event, Json& parsed) {
            if (depth > 32) {
                throw ContractError("entity document exceeds nesting limit");
            }
            if (event == Json::parse_event_t::object_start) {
                keys.emplace_back();
            } else if (event == Json::parse_event_t::key) {
                if (!keys.back().insert(parsed.get<std::string>()).second) {
                    duplicate = true;
                }
            } else if (event == Json::parse_event_t::object_end) {
                keys.pop_back();
            }
            return true;
        };
        const auto document = Json::parse(input.begin(), input.end(), callback);
        if (duplicate) {
            throw ContractError("duplicate field");
        }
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
