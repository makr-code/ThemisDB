// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/synthesis_draft.h"
#include "contract_json.h"

#include <set>

namespace themis::excerpt {
namespace {
using namespace detail;

std::vector<ExcerptRevisionReference> readReferences(const Json& value, bool required) {
    if (!value.is_array() || value.size() > 64 || (required && value.empty())) {
        throw ContractError("invalid excerpt references");
    }
    std::vector<ExcerptRevisionReference> references;
    references.reserve(value.size());
    for (const auto& item : value) {
        fields(item, {"excerpt_id", "revision"});
        references.push_back({id(item, "excerpt_id"), number(item, "revision", true)});
    }
    return references;
}

Json writeReferences(const std::vector<ExcerptRevisionReference>& references, bool required) {
    if (references.size() > 64 || (required && references.empty())) {
        throw ContractError("invalid excerpt references");
    }
    Json result = Json::array();
    for (const auto& ref : references) {
        checkSize(ref.excerpt_id, 256);
        result.push_back({{"excerpt_id", ref.excerpt_id}, {"revision", ref.revision}});
    }
    return result;
}
} // namespace

KnowledgeEntityResult<SynthesisDraft> decodeSynthesisDraft(std::string_view input) {
    if (input.size() > 65536) {
        return invalid("synthesis document exceeds size limit");
    }
    try {
        const auto document = parseDocument(input);
        fields(document, {"schema_version", "synthesis_id", "knowledge_entity_ref",
                          "revision", "state", "claims", "unresolved_questions"});
        version(document);
        if (id(document, "state") != "draft") {
            throw ContractError("invalid draft state");
        }
        SynthesisDraft draft;
        draft.schema_version = 1;
        draft.synthesis_id = id(document, "synthesis_id");
        draft.knowledge_entity_ref = reference(document.at("knowledge_entity_ref"));
        draft.revision = number(document, "revision", true);
        const auto& claims = document.at("claims");
        if (!claims.is_array() || claims.empty() || claims.size() > 64) {
            throw ContractError("invalid synthesis claims");
        }
        draft.claims.reserve(claims.size());
        for (const auto& claim : claims) {
            fields(claim, {"text", "supporting_excerpts", "counterevidence"});
            draft.claims.push_back({
                text(claim, "text", 4096, false),
                readReferences(claim.at("supporting_excerpts"), true),
                readReferences(claim.at("counterevidence"), false)
            });
        }
        const auto& questions = document.at("unresolved_questions");
        if (!questions.is_array() || questions.size() > 64) {
            throw ContractError("invalid unresolved questions");
        }
        draft.unresolved_questions.reserve(questions.size());
        for (const auto& question : questions) {
            fields(question, {"text"});
            draft.unresolved_questions.push_back(text(question, "text", 4096, false));
        }
        return draft;
    } catch (const Json::parse_error&) {
        return invalid("invalid synthesis JSON");
    } catch (const Json::out_of_range&) {
        return invalid("synthesis JSON number out of range");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

KnowledgeEntityResult<std::string> encodeSynthesisDraft(const SynthesisDraft& draft) {
    try {
        checkSize(draft.synthesis_id, 256);
        if (draft.claims.empty() || draft.claims.size() > 64 ||
            draft.unresolved_questions.size() > 64) {
            throw ContractError("invalid synthesis collection size");
        }
        Json claims = Json::array();
        for (const auto& claim : draft.claims) {
            checkSize(claim.text, 4096);
            claims.push_back({
                {"text", claim.text},
                {"supporting_excerpts", writeReferences(claim.supporting_excerpts, true)},
                {"counterevidence", writeReferences(claim.counterevidence, false)}
            });
        }
        Json questions = Json::array();
        for (const auto& question : draft.unresolved_questions) {
            checkSize(question, 4096);
            questions.push_back({{"text", question}});
        }
        const Json output = {
            {"schema_version", draft.schema_version}, {"synthesis_id", draft.synthesis_id},
            {"knowledge_entity_ref", encodeReference(draft.knowledge_entity_ref)},
            {"revision", draft.revision}, {"state", "draft"}, {"claims", std::move(claims)},
            {"unresolved_questions", std::move(questions)}
        };
        auto encoded = output.dump();
        const auto validated = decodeSynthesisDraft(encoded);
        if (!validated) {
            return validated.error();
        }
        return encoded;
    } catch (const Json::type_error&) {
        return invalid("invalid UTF-8 in synthesis document");
    } catch (const ContractError& error) {
        return invalid(error.what());
    }
}

KnowledgeEntityResult<std::monostate> checkSynthesisDraftReferences(
    const SynthesisDraft& synthesis, std::span<const ExcerptDraft> excerpts) {
    constexpr std::size_t max_excerpts = 8192;
    constexpr std::size_t max_encoded_bytes = 8 * 1024 * 1024;
    if (excerpts.size() > max_excerpts) {
        return invalid("too many excerpt candidates");
    }
    if (!encodeSynthesisDraft(synthesis)) {
        return invalid("invalid synthesis draft");
    }

    using Key = std::pair<std::string_view, std::uint64_t>;
    std::set<Key> candidates;
    std::size_t encoded_bytes = 0;
    for (const auto& excerpt : excerpts) {
        if (excerpt.knowledge_entity_ref.tenant_id != synthesis.knowledge_entity_ref.tenant_id ||
            excerpt.knowledge_entity_ref.knowledge_entity_id !=
                synthesis.knowledge_entity_ref.knowledge_entity_id) {
            return invalid("excerpt entity scope mismatch");
        }
        const auto encoded = encodeExcerptDraft(excerpt);
        if (!encoded) {
            return invalid("invalid excerpt draft");
        }
        if (encoded->size() > max_encoded_bytes - encoded_bytes) {
            return invalid("excerpt candidates exceed size limit");
        }
        encoded_bytes += encoded->size();
        if (!candidates.emplace(excerpt.excerpt_id, excerpt.revision).second) {
            return invalid("duplicate excerpt revision");
        }
    }
    for (const auto& claim : synthesis.claims) {
        for (const auto& ref : claim.supporting_excerpts) {
            if (!candidates.contains(Key{ref.excerpt_id, ref.revision})) {
                return invalid("unresolved excerpt revision");
            }
        }
        for (const auto& ref : claim.counterevidence) {
            if (!candidates.contains(Key{ref.excerpt_id, ref.revision})) {
                return invalid("unresolved excerpt revision");
            }
        }
    }
    return std::monostate{};
}

} // namespace themis::excerpt
