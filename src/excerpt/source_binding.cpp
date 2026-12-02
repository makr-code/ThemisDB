// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/excerpt_draft.h"
#include "contract_json.h"

#include <set>
#include <string_view>

namespace themis::excerpt {
namespace {
using namespace detail;

using SourceKey = std::pair<std::string_view, std::string_view>;
using BindingKey = std::pair<std::string_view, std::uint64_t>;

KnowledgeEntityResult<std::monostate> invalidBindingSnapshot() {
    return invalid("invalid excerpt source binding snapshot");
}

} // namespace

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
