---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-07"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM Wiki — Developer Context

## Scope and source priority

This page summarizes the runtime module in `src/llm_wiki/` for development
work. Canonical behavior is in the public header, implementation, focused
tests, and module-local contract/governance documents:

- [`include/llm_wiki/llm_wiki_plugin_interface.h`](../../include/llm_wiki/llm_wiki_plugin_interface.h)
- [`src/llm_wiki/README.md`](../../src/llm_wiki/README.md)
- [`src/llm_wiki/API.md`](../../src/llm_wiki/API.md)
- [`src/llm_wiki/ROADMAP.md`](../../src/llm_wiki/ROADMAP.md)
- [`src/llm_wiki/MODULE_GAPS.md`](../../src/llm_wiki/MODULE_GAPS.md)

Root `ROADMAP.md` remains authoritative for release status.

## Source-backed runtime boundary

- Initialization requires a non-empty JSON object and positive embedding/
  chunking bounds. Invalid configuration leaves the plugin uninitialized.
- Core ingest reads regular files, applies heading-aware chunking, and reports
  per-file and partial-batch status. Current limits are 10,000 files per
  request and 16 MiB per file. Accepted chunks are process-local.
- Core query uses bounded lexical overlap ranking and honors positive `top_k`
  and `min_score`. It does not call `WikiIndexStore`, RocksDB, HNSW, or RRF.
- Flagged queries are rejected by default. Explicit `fail_open=true` is
  labeled with `degraded=true`; it is not silent success.
- Wikipedia dump ingestion is unsupported and returns an error after gate
  checks. It does not report fabricated counts.
- Workspace pages persist provenance/revision metadata, but neither the
  workspace checksum nor the current orchestration establishes cryptographic
  integrity, tenant authorization, or atomic durable commits.

## Test and evidence boundary

The focused runtime source test is
`tests/llm_wiki/test_llm_wiki_runtime_hardening_focused.cpp`. It covers invalid
lifecycle/configuration, real content ingest, query options, guardrail
degradation, unsupported operations, and provenance persistence.

Performance evidence remains separate: existing module benchmarks are
synthetic/stub workloads and cannot satisfy production-path p95/throughput
gates. The configured CTest command and nonzero test count must be retained
with revision and build configuration as release evidence.

Issue #8848's required governance documents are present in `src/llm_wiki/`.
The regenerated compliance evidence must be used for file inventory; historical
reports that predate the files are not live status. No module-local Markdown
file has been identified as obsolete: the retained pages either satisfy the
governance contract or document a live source/test boundary.

## Operational stop/go gates

Do not claim production retrieval, durable restart behavior, Wikipedia import,
runtime licensing, tenant isolation, or representative performance from this
module. Before promotion, collect indexed-retrieval quality evidence,
production-path latency/throughput/resource results, configured tests,
sanitizer/recovery runs, and maintainer security/operations review.
