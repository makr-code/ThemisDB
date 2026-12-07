---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-07"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki Plugin API

## Scope and canonical interface

The public C++ SDK is
[`include/llm_wiki/llm_wiki_plugin_interface.h`](../../include/llm_wiki/llm_wiki_plugin_interface.h).
It declares `ILLMWikiPlugin`, request options, result types, status, and plugin
factory symbol names. The interface is the API contract; the concrete
implementation in `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp` does not
currently fulfill every documented operation. Integrators must distinguish
declared contract from behavior verified in their build.

## Lifecycle and edition

The intended lifecycle is plugin factory/manager load, `initialize(config_json)`,
operations, then `shutdown()` before unloading. `initialize` returns `Status`
with `Ok`, `Error`, `PermissionDenied`, `InvalidArgument`, or
`NotInitialized` categories. A null C-string initialization argument returns
false in the implementation. String initialization requires a non-empty JSON
object; empty, array/null, malformed, or out-of-range configuration returns
`InvalidArgument` and leaves the plugin uninitialized.

Edition availability is determined by the
`THEMISDB_LLM_WIKI_ENTERPRISE_ENABLED` compile-time define in
`edition_gate.cpp`. In the current implementation, this resolves to
Enterprise when defined and Community otherwise; the enum values for Minimal,
Hyperscaler, and Military do not imply that runtime configuration detects
those editions. Known sub-feature checks follow the same enabled-edition
decision; the source does not perform an independent license-key validation.

## Operations

| Operation | Inputs and outputs | Contract and observed behavior |
|---|---|---|
| `ingest(path, options)` | Source path and `WikiIngestOptions`; returns status, counts, failed paths, degradation, and elapsed time | Reads matching regular files, applies heading-aware chunking, and reports partial failures explicitly. The process-local chunk vector is not a durable restart cache. |
| `query(text, options)` | Query and `WikiQueryOptions`; returns status, candidates, guardrail counters, and degradation | Uses process-local lexical overlap scoring and honors `top_k`/`min_score`. A flagged query is rejected unless `fail_open=true`, in which case `degraded` is true. Dense/vector or RocksDB retrieval is not wired into this path. |
| `wikiInit(root)` | Workspace root; returns `Status` | Initializes the workspace orchestrator. Use an absolute, service-owned path and restrict filesystem permissions. |
| `wikiIngest(path, options)` | Source path and options; returns ingestion result | Delegates to `ingest`; see the implementation limitation above. |
| `wikiQuery(text, options)` | Query and options; returns query result | Delegates to `query`; current implementation behavior and option limitations apply. |
| `wikiLint(root, max_staleness_days)` | Workspace path and staleness threshold; returns categorized findings | Intended to report orphan, backlink, stale synthesis, unresolved-task, degraded, and re-anchor findings; confirm behavior in the concrete build. |
| `ingestWikipediaDump(path, options)` | Dump path and dump options; returns ingestion result | Validates the edition/configuration gate and then returns an explicit unsupported-operation error; no successful counts are fabricated. |
| `stats(root)` | Optional workspace root; returns index/workspace stats | Returns empty stats when no workspace object exists; declared fields are not necessarily populated by all implementations. |

The request/response structures and all option defaults are defined in the
public header. Key option groups include file recursion/glob, chunk size and
overlap, embedding provider/model/dimension, skip-existing and workspace root;
query top-k, minimum score and optional saved page; and Wikipedia language,
batch size, article limit, projections, checkpoint and category filters.

## Beta ABI compatibility

The status/degradation-bearing result contract is SDK v0.2.0. Hosts and plugin
libraries compiled against v0.1.0 must not be mixed with v0.2.0 because the
returned aggregate layout changed. Rebuild and deploy both sides together.

## Thread-safety contract

The public header declares that all methods are thread-safe after successful
initialization and that plugin operations may serialize through the plugin
mutex. The implementation follows this contract:

- `initialize()`, `shutdown()`, `ingest()`, `query()`, and `wikiInit()` acquire
  an exclusive `unique_lock` on the plugin mutex. Concurrent query calls
  serialize. `wikiIngest()` and
  `wikiQuery()` delegate to the corresponding locked methods.
- `wikiLint()` and `stats()` acquire the plugin mutex before accessing
  `workspace_` and, for `stats()`, `workspace_root_`. The orchestrator's own
  mutex protects its individual `lint()`/`stats()` calls.

Configured concurrency and lifecycle validation remain required before the
blanket thread-safety claim is promoted to release evidence.

## Factory contract

The public header declares plugin ID `llm_wiki`, factory symbol
`themisdb_llm_wiki_create`, and destroy symbol
`themisdb_llm_wiki_destroy`. The plugin manager owns the instance returned by
the factory and must use the matching destroy function. Confirm the runtime
library exports both names and matches the SDK ABI before deployment.

## Errors and edge cases

- Treat a non-`Ok` `Status` as a failed operation; the message may supply
  diagnostic context.
- Ingestion results may represent partial success; inspect `errors` and
  `failed_files`, not only `files_processed`.
- `WikiIngestResult::status` and `WikiQueryResult::status` distinguish
  successful empty results from invalid lifecycle, configuration, policy,
  guardrail, and unsupported-operation states. Callers must check status first.
- `degraded=true` means an explicitly permitted fallback was used or only part
  of an ingest batch completed; it must not be interpreted as full success.
- Gate denial is an explicit permission status during initialization or
  through the edition gate. Do not interpret it as an empty successful result.
- Workspace filesystem and policy path failures should be diagnosed with
  [`RUNBOOK.md`](RUNBOOK.md).
- Core ingestion does not append a file's chunks to memory when the configured
  workspace reports an error. Accepted counts are still not a restart-durable
  commit: copy/page/state/index/log operations do not share one transaction,
  and core query reads the process-memory chunk vector rather than restoring it
  on restart. See the [source-traced paths](ARCHITECTURE.md#source-traced-functional-paths).
- The separate direct workspace query borrows an index reader and can write
  a result page. It also appends query text to `wiki/log.md` when page saving
  is   disabled. The orchestrator checks `reader.isReady()` and rejects a page-open
  failure, but the reader interface cannot distinguish every backend's silent
  empty/partial result from a genuine no-match result. This is not the core
  plugin's query path.

## Related documents

- [`IMPLEMENTATION.md`](IMPLEMENTATION.md) — current differences from the SDK contract
- [`MODULE_GUIDE.md`](MODULE_GUIDE.md) — build and integration orientation
- [`TRUST.md`](TRUST.md) — trust assumptions for inputs, workspace, and providers

> Exact model backend not verifiable from final document text alone.
