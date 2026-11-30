#include <excerpt/knowledge_entity.h>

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
    return invalid || invalid.error().message().empty() ? 1 : 0;
}
