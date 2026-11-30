---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Implemented Excerpt library contract slice

These are illustrative version-1 JSON values for the standalone Excerpt C++
library, not host requests or proof of a deployed API. Use a host capability
only when it is explicitly exposed and separately authorized. Never treat a
valid value, a selected identifier, or a successful reference check as
authentication, permission, source fidelity, a committed write or publication.

The base and its one compatible profile are separate from evidence. A
personal entity instead uses kind `personal`, `personal_profile` and
`subject_ref`; it must not include the domain profile or `domain_ref`.

```json
{
  "base": {
    "schema_version": 1, "knowledge_entity_id": "entity-1",
    "knowledge_entity_kind": "domain", "tenant_id": "tenant-1",
    "workspace_id": "workspace-1", "owner_ref": "owner-1",
    "policy_ref": "policy-1", "revision": 1, "state": "active",
    "created_at_ms": 100, "updated_at_ms": 101
  },
  "domain_profile": {
    "schema_version": 1, "profile_revision": 1,
    "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
    "domain_ref": "domain-1", "scope": "Study"
  }
}
```

An excerpt draft keeps its quotation or paraphrase kind, source revision,
locator and optional annotations distinct. These invented sample strings are
not evidence that a source exists or that the quotation is accurate.

```json
{
  "schema_version": 1, "excerpt_id": "excerpt-1",
  "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
  "revision": 1, "question": "What does the source say?", "state": "draft",
  "entries": [{
    "kind": "quotation", "text": "Example words",
    "source": {"source_id": "source-1", "revision_id": "revision-1",
               "scheme": "page", "value": "p. 1"}
  }],
  "annotations": [{"entry_index": 0, "text": "Example annotation"}]
}
```

A synthesis draft keeps support, counterevidence and unresolved questions
separate. Excerpt references are selectors scoped to the enclosing entity.

```json
{
  "schema_version": 1, "synthesis_id": "synthesis-1",
  "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
  "revision": 1, "state": "draft",
  "claims": [{
    "text": "Example claim",
    "supporting_excerpts": [{"excerpt_id": "excerpt-1", "revision": 1}],
    "counterevidence": []
  }],
  "unresolved_questions": [{"text": "What remains unknown?"}]
}
```

The library codecs reject unknown, duplicate, malformed and unsupported
fields; each document is at most 65536 UTF-8 bytes and 32 nesting levels.
Versions and revisions must be positive as specified by their independent
contracts. Both evidence shapes are draft-only. The in-memory
`checkSynthesisDraftReferences` validates exact IDs, revisions and entity
scope only against supplied drafts, with at most 8192 candidates and 8 MiB
of combined encoded drafts. It does not resolve trusted storage or check
freshness, rights, source fidelity, review or a publication fence.

The trusted host must independently resolve identity, authorize every action,
verify actual source and skill revisions, and enforce review/publication.
Source, skill-binding, persistence and host-executor contracts remain open.
