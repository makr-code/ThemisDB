---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-26"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki Implementation Notes

## Purpose

This is a source-oriented map for developers changing `llm_wiki`. It describes
the implementation currently present in this checkout, not the fuller
behavior described by older design prose or interface comments.

## Component map

| Area | Source | Responsibility |
|---|---|---|
| Plugin SDK | [`../../include/llm_wiki/llm_wiki_plugin_interface.h`](../../include/llm_wiki/llm_wiki_plugin_interface.h) | Request/response types and `ILLMWikiPlugin` contract |
| Edition decision | `edition_gate.h`, `edition_gate.cpp` | Edition detection and operation/sub-feature denial |
| Query pattern screening | `guardrail_patterns.h`; plugin-local matching in `wikipedia/llm_wiki_plugin_impl.cpp` | Case-folded substring checks for configured patterns |
| Workspace persistence | [`../../include/llm_wiki/workspace_state_manager.h`](../../include/llm_wiki/workspace_state_manager.h), `workspace_state_manager.cpp` | JSON file persistence, validation, and log recovery |
| Process policy | [`../../include/llm_wiki/process_policy_manager.h`](../../include/llm_wiki/process_policy_manager.h), `process_policy_manager.cpp` | YAML parse, schema lookup, and semantic invariant checks |
| Knowledge-sphere artifacts | `schema/knowledge_spheres.schema.json`, `process/knowledge_spheres_policy.yaml`, `runtime/knowledge_spheres.runtime.json` | Static design/configuration files; no runtime loader or registry use is present in the plugin path |
| Optional page store | [`../../include/llm_wiki/rocksdb_wiki_store.h`](../../include/llm_wiki/rocksdb_wiki_store.h), `rocksdb_wiki_store.cpp` | RocksDB key/value operations when `THEMIS_USE_ROCKSDB` is defined |
| Build target | `CMakeLists.txt` | `themis_llm_wiki` static library and optional RocksDB linkage |

The public plugin interface uses namespace
`themis::plugins::llm_wiki`; workspace and policy implementation headers also
contain types in `themis::llm_wiki`. Check the owning header before choosing a
type or namespace.

## Runtime and validation path

`LLMWikiPluginImpl::initialize` first checks the edition gate, parses JSON
configuration, and loads a process policy only when a policy path is
configured. A configured policy is schema-validated and then checked for
runtime invariants: `prompt_engineering` owns planning, a second planner is
forbidden, validation and policy snapshots/reason codes remain enabled, and
adjustable knobs must have valid bounds. Hot reload is opt-in and restores the
previous in-memory policy when a candidate reload fails.

The configuration keys read by the implementation include embedding provider
and dimension, splitter limits, workspace root, `fail_open`, Wikipedia
feature flag, JSON index path, process policy path, and hot-reload flag.
Validate changes against both the declared interface and implementation;
these surfaces are not fully synchronized.

## Important implementation limits

The current `LLMWikiPluginImpl` path must not be mistaken for the broader SDK
contract:

- `ingest()` reads matching regular files, applies `WikiChunkSplitter`, and
  reports invalid paths, empty matches, unreadable files, and partial batches
  through the result status and counters. It remains process-local unless a
  workspace is configured.
- `query()` performs lexical token-overlap ranking in process memory and honors
  `top_k` and `min_score`; it does not use `WikiIndexStore` or RocksDB.
- `ingestWikipediaDump()` fails explicitly as unsupported after gate checks.
  It is not evidence that dump ingestion is operational in this implementation.
- **Synchronization:** plugin operations are thread-safe but serialized through
  the plugin mutex. `query()`, `wikiLint()`, and `stats()` all acquire the lock
  before accessing plugin or workspace state; configured concurrency evidence
  remains pending.
- `guardrail_patterns.h` and the plugin's local `containsUnsafePattern`
  helper are separate matching implementations. Do not assume the former's
  complete pattern set is applied by the latter without tracing the call path.
- `WorkspaceStateManager` persists a 64-bit FNV-1a checksum using the
  historical `sha256:` prefix. State-file and recovery-log records are checked
  against it, but this is not cryptographic integrity protection.

These are documentation of source behavior and integration risks, not a
recommendation to expand or rely on fallback behavior. See
[`MODULE_GUIDE.md`](MODULE_GUIDE.md) for contributor workflow and
[`TRUST.md`](TRUST.md) for trust consequences.

## Tests and changes

Focused source coverage is under [`../../tests/llm_wiki/`](../../tests/llm_wiki/)
and wiki integration/provenance tests under [`../../tests/llm/`](../../tests/llm/).
The state manager tests use temporary directories and cover successful
round trips, missing/corrupt state, checksum failure, recovery, and rejection
of checksum-invalid recovery-log entries. Update focused tests for behavior
changes; do not treat an integration or soak test as a substitute for an
edge-case assertion.

## Related documents

- [`API.md`](API.md) — public call contracts and implementation deltas
- [`RUNBOOK.md`](RUNBOOK.md) — failures and recovery actions
- [`ROADMAP.md`](ROADMAP.md) — planned work and status (not implementation proof)

> Exact model backend not verifiable from final document text alone.
