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
