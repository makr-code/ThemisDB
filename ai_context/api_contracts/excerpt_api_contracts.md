---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt API contracts

| API | Namespace/Typ | Input Contract | Output Contract | Errors | Thread-Safety | Ownership/Lifetime | Notes |
|---|---|---|---|---|---|---|---|
| `decodeKnowledgeEntity` | `themis::excerpt` | UTF-8 JSON, <=65536 bytes, <=32 levels; closed version-1 base and exactly one matching profile | Owned `KnowledgeEntityDocument` with separate base and domain or personal profile | `KnowledgeEntityErrorCode::InvalidArgument` for malformed, duplicate, unknown, missing, mismatched or unsupported fields and size violations | Stateless; independent calls can run concurrently | Input borrowed for the call; output owns mutable strings | Shape validation only; no authorization, uniqueness, revision enforcement, persistence or runtime integration. See [field contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#implemented-version-1-shape). |
| `encodeKnowledgeEntity` | `themis::excerpt` | Base and one profile satisfying the same version-1 contract; no concurrent modification | Owned UTF-8 JSON that the decoder accepts | `KnowledgeEntityErrorCode::InvalidArgument` for invalid fields, UTF-8, enum values, versions, kinds or references | Stateless; concurrent calls require unmodified inputs | Input borrowed for the call; returned string is owned | Revalidates mutable values; does not authorize or persist. |
| `decodeExcerptDraft` | `themis::excerpt` | Closed version-1 UTF-8 JSON, <=65536 bytes, <=32 levels, 1–64 source-located quotation/paraphrase entries and 0–64 separate annotations | Owned `ExcerptDraft`; annotation indices reference entries in that draft | `KnowledgeEntityErrorCode::InvalidArgument` on malformed, unknown, duplicate, invalid or unsupported fields and resource limits | Stateless; independent calls can run concurrently | Input borrowed for the call; output owns mutable strings and collections | Draft shape only; it does not resolve a source, verify fidelity or rights, authorize, review or publish. See [field contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#version-1-draft-slice). |
| `encodeExcerptDraft` | `themis::excerpt` | Draft satisfying the same version-1 contract; no concurrent modification | Owned UTF-8 JSON with state `draft` | `KnowledgeEntityErrorCode::InvalidArgument` for invalid fields, UTF-8, enum, indices, versions or limits | Stateless; concurrent calls require unmodified inputs | Input borrowed for the call; returned string is owned | Revalidates mutable values; no review, publication or authorization. |
| `decodeSynthesisDraft` | `themis::excerpt` | Closed version-1 UTF-8 JSON, <=65536 bytes, <=32 levels, 1–64 claims and bounded support/counterevidence excerpt-revision selectors | Owned `SynthesisDraft` with separate support, counterevidence and unresolved questions | `KnowledgeEntityErrorCode::InvalidArgument` on malformed, unknown, duplicate, invalid or unsupported fields and limits | Stateless; independent calls can run concurrently | Input borrowed for the call; output owns strings and collections | Draft shape only; selectors must be resolved within the enclosing entity by the trusted host. No provenance, rights, authorization or publication checks. See [field contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#version-1-synthesis-draft-slice). |
| `encodeSynthesisDraft` | `themis::excerpt` | Draft satisfying the same version-1 contract; no concurrent modification | Owned UTF-8 JSON with state `draft` | `KnowledgeEntityErrorCode::InvalidArgument` for invalid fields, UTF-8, revisions or limits | Stateless; concurrent calls require unmodified inputs | Input borrowed for the call; returned string is owned | Revalidates mutable values without resolving references or authorizing publication. |
| `checkSynthesisDraftReferences` | `themis::excerpt` | Synthesis and <=8192 candidate excerpts with <=8 MiB combined encoded JSON; no concurrent modification | Success only when all candidates are valid, scoped to the synthesis entity, unique by ID/revision, and both support and counterevidence selectors match exact revisions | `KnowledgeEntityErrorCode::InvalidArgument` for invalid shapes, scope mismatch, duplicates, missing references or limits; diagnostics omit content | Stateless; concurrent calls require unmodified inputs | All inputs borrowed for the call; no references retained | Caller-supplied snapshot only, not authoritative storage, rights, fidelity, freshness, authorization or a publication fence. |
