---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt architecture

## Current module boundary

`themis_excerpt` owns versioned knowledge-entity, profile, excerpt-draft and
synthesis-draft data shapes. It also checks excerpt and synthesis references
against bounded caller-supplied snapshots. It is a standalone C++ library, not
the old Wiki plugin under a new name. The Developer Wiki remains repository
engineering context and is not Excerpt runtime data.

### Provides

- `decodeKnowledgeEntity` / `encodeKnowledgeEntity`: strict base plus exactly
  one matching domain or personal profile.
- `decodeExcerptDraft` / `encodeExcerptDraft`: draft-only quotations or
  paraphrases, separate annotations and source locators.
- `checkExcerptDraftBindings`: exact source/revision selector matching against
  a bounded entity-scoped binding snapshot.
- `decodeSynthesisDraft` / `encodeSynthesisDraft` and
  `checkSynthesisDraftReferences`: draft-only claims and exact excerpt-revision
  matching against a bounded entity-scoped snapshot.

Public headers are under `include/excerpt/`; implementation is under this
directory. The public CMake target is `themis_excerpt`.

### Consumes

The implementation depends on `nlohmann_json` for bounded JSON codecs. It has
no production dependency on Agent Skills, LLM inference, Wiki, RocksDB,
authorization, or RAG. The root build registers the module before focused
tests; the standalone CMake project installs the library and headers.

## Provider/consumer handoff and trust

The trusted host supplies the authenticated tenant/entity context, resolves
current source revisions and source bindings, authorizes operations, and
constructs the candidate snapshots passed to the pure checkers. A successful
checker call means only that the supplied bounded values are structurally
valid and mutually consistent. It does not prove that the snapshot came from
authoritative storage, that a source or binding is admitted/current, or that a
principal has rights.

The `agent_skills` registry and `llm` adapter remain separate providers; Excerpt
does not discover or execute skills. The host may coordinate them only after
the independent module contracts and host authorization are implemented.
There is no production Excerpt serving path or storage adapter established by
the current target.

## Failure, lifetime and concurrency

Codecs and snapshot checkers borrow inputs for the duration of a call and
return owned values. They are stateless; independent calls may run
concurrently. Invalid JSON, unsupported versions, malformed or duplicate
fields, invalid scope, unresolved references and fixed resource-limit
violations return `KnowledgeEntityErrorCode::InvalidArgument` with
non-content-bearing diagnostics. Allocation failures propagate.

Snapshot success is not a transaction, freshness check, authorization
decision, persistence result or publication fence. Callers must not use it as
a substitute for rechecking policy or committing the exact contributing
revisions atomically.

## Validation and open gaps

`tests/excerpt/` contains focused contract tests and a standalone installed
consumer. The `knowledge_entity_excerpt_FocusedTests` target is registered in
the root project. Source admission, durable persistence, current-rights
enforcement, lifecycle transitions, publication fencing, RAG and old Wiki
cutover remain open in the [module roadmap](ROADMAP.md) and canonical
[data-contract specification](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md).
