---
Author: "ThemisDB Team"
Created: "2026-12-15"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki aggregate corpus-bound implementation plan

> Exact model backend not verifiable from final document text alone.

## Selected roadmap item

Close the aggregate process-local corpus limit slice of `LLMWIKI-FUNC-01` and
P0 Wave 2/Wave 4. This is a bounded production contract for accepted chunk text;
it does not claim durable ingest, restart recovery, or an upper bound on the
entire plugin heap.

## Scope

- `include/wikipedia/llm_wiki_plugin_impl.h`
- `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`
- focused runtime-hardening test
- module `ROADMAP.md`, `ARCHITECTURE.md`, and `README.md`

## Acceptance

- Initialization rejects a zero, negative, or over-hard-limit corpus byte cap.
- Ingestion checks an entire file's chunk text before workspace or memory
  publication and rejects files that would exceed remaining capacity.
- Rejected overflow remains a partial-failure result without changing accepted
  memory counts.
- Focused configured CMake/CTest target builds and passes with nonzero test count.
