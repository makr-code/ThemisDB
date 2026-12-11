#include <excerpt/knowledge_entity.h>
#include <excerpt/excerpt_draft.h>
#include <excerpt/source_binding.h>
#include <excerpt/source_provider.h>
#include <excerpt/synthesis_draft.h>

int main() {
    const auto result = themis::excerpt::decodeKnowledgeEntity(R"({
        "base": {
            "schema_version": 1, "knowledge_entity_id": "entity-1",
            "knowledge_entity_kind": "domain", "tenant_id": "tenant-1",
            "workspace_id": "workspace-1", "owner_ref": "owner-1",
            "policy_ref": "policy-1", "revision": 1, "state": "active",
            "created_at_ms": 100, "updated_at_ms": 101
        },
        "domain_profile": {
            "schema_version": 1,
            "knowledge_entity_ref": {
                "tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"
            },
            "profile_revision": 1, "domain_ref": "domain-1", "scope": "Study"
        }
    })");
    if (!result || result->base.knowledge_entity_id != "entity-1") {
        return 1;
    }
    const auto invalid = themis::excerpt::decodeKnowledgeEntity("{}");
    if (invalid || invalid.error().message().empty()) {
        return 1;
    }
    const auto draft = themis::excerpt::decodeExcerptDraft(R"({
        "schema_version": 1, "excerpt_id": "excerpt-1",
        "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
        "revision": 1, "question": "What?", "state": "draft",
        "entries": [{"kind": "quotation", "text": "words",
            "source": {"source_id": "source-1", "revision_id": "revision-1",
                       "scheme": "page", "value": "p. 1"}}],
        "annotations": []
    })");
    if (!draft || draft->entries.size() != 1) {
        return 1;
    }
    const auto source = themis::excerpt::decodeSourceRevision(R"({
        "schema_version": 1, "source_id": "source-1",
        "source_revision_id": "revision-1",
        "content_digest_algorithm": "sha256",
        "content_digest": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
        "origin_ref": "origin-1", "captured_at_ms": 1760000000000,
        "rights_record_ref": "rights-1"
    })");
    if (!source || source->source_revision_id != "revision-1") {
        return 1;
    }
    const auto binding = themis::excerpt::decodeEntitySourceBinding(R"({
        "schema_version": 1, "binding_id": "binding-1",
        "knowledge_entity_ref": {
            "tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"
        },
        "binding_revision": 1, "source_id": "source-1",
        "source_revision_id": "revision-1", "binding_policy_ref": "policy-1",
        "state": "active", "created_at_ms": 1760000000000
    })");
    if (!binding || binding->knowledge_entity_ref.knowledge_entity_id != "entity-1") {
        return 1;
    }
    themis::excerpt::SnapshotSourceRevisionProvider provider(
        {*source},
        {themis::excerpt::SourceRightsRecord{
            1,
            "rights-1",
            themis::excerpt::SourceRightsStatus::Granted,
            1760000000000ULL}});
    const auto resolution =
        provider.resolve(source->source_id, source->source_revision_id);
    if (!themis::excerpt::admitSourceUse(*binding, resolution)) {
        return 1;
    }
    const auto synthesis = themis::excerpt::decodeSynthesisDraft(R"({
        "schema_version": 1, "synthesis_id": "synthesis-1",
        "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
        "revision": 1, "state": "draft", "claims": [{
            "text": "Claim", "supporting_excerpts": [{"excerpt_id": "excerpt-1", "revision": 1}],
            "counterevidence": []
        }], "unresolved_questions": []
    })");
    if (!synthesis || synthesis->claims.size() != 1) {
        return 1;
    }
    return themis::excerpt::checkSynthesisDraftReferences(*synthesis, std::span(&*draft, 1)) ? 0 : 1;
}
