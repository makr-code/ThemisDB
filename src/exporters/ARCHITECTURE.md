---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References: "include/exporters/*.h; src/exporters/*.cpp; tests/exporters/CMakeLists.txt"
Related: "Issue #7346; DOC-WEEKLY-2026-44"
---

# Architecture - Exporters Module

Exact model backend not verifiable from final document text alone.

<!-- Status: reviewed against source 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The exporters module serializes caller-supplied entities into format-specific artifacts and composes stream, incremental, and join workflows with optional export safety controls. It does not own source query planning or collection reads.

## Provider / consumer boundary

**Provides.** [`IExporter::exportEntities`](../../include/exporters/exporter_interface.h)
accepts a caller-owned entity vector and options, returning counts/errors or
throwing. The [server handler](../server/export_api_handler.cpp) attempts to
load `jsonl_llm_exporter` via `PluginManager` and invokes its instance only
after a successful load; this is not proof that the artifact is installed.
[`TrainingDataIterator`](../../include/llm/training_data_iterator.h) holds a
shared JSONL exporter for configuration and quality policy; its header alone
does not establish streaming file emission by the exporter.

**Consumes.** The server scans storage and supplies the vector; streaming
instead accepts a caller cursor, while incremental export receives a vector
([streaming](streaming_exporter.cpp), [incremental](incremental_exporter.cpp)).
Options borrow raw policy/audit pointers, which must outlive the call; format
support depends on build flags and backends. Arrow filter parity and optional
Hub upload are path-specific ([roadmap](ROADMAP.md)).

**Contract.** In [JSONL](jsonl_llm_exporter.cpp), policy denial occurs before
opening output when a policy engine is supplied; a null engine is a no-op.
[`StreamingExporter::exportFromCursor`](streaming_exporter.cpp) does not call
the policy guard itself, unlike its `exportEntities` entry point.
Optional tenant context checks scopes, not proof that every input belongs to
that tenant. The HTTP host's actual policy binding and scan order are traced
below; an admin token and request-body identity alone do not establish trusted
per-tenant authorization. The caller owns authorization, source snapshot and
output access. Stats/exception paths can leave partial artifacts; do not assume
rollback or a universal cancellation operation. Buffer thresholds and join
budget are not total-memory bounds. Caller synchronization and borrowed
dependency lifetime are required where shared instances are used; no general
thread-safety guarantee is established.

**Target (proposed).** Keep serialization, upstream reads and authorization
separate with direct typed dependencies. The [roadmap](ROADMAP.md) tracks
trusted identity and policy wiring as well as existing recovery, feature
matrix and measured-baseline work. [Focused tests](../../tests/exporters/CMakeLists.txt)
register cases, not proof of a loaded server plugin or production performance.

## Source-to-publication traces (current implementation)

These are separate compositions, not one shared production pipeline. The
developer wiki's 2026-11-30 incremental refresh is context, not verification
of this worktree. Source and the
[export contract](../../include/exporters/exporters_api_contract.h) take
precedence over synthesized documentation.

### HTTP JSONL training export

The [HTTP route](../server/http_server.cpp) dispatches to the handler when
`export_api_` exists; the [handler](../server/export_api_handler.cpp) checks
the admin token and must successfully load the named plugin and obtain an
`IExporter` instance. This trace is conditional on that instance actually
being the [JSONL implementation](jsonl_llm_exporter.cpp), not proof that the
plugin is installed or loaded. Specifically, the handler calls
`PluginManager::loadPlugin("jsonl_llm_exporter")`; that call requires a
manifest entry already discovered by `scanPluginDirectory`. The inspected
server bootstrap does not perform this scan, and the checked-in manifest has
`auto_load: false`, so successful route-time activation remains unproven.
This is tracked as [SVR-EXT-02](../server/ROADMAP.md#in-progress), separate
from exporter serialization/publication work. The handler builds an AQL
predicate string for logging, but does not execute it as a query. It scans all raw default storage
keys via [`scanAll`](../storage/rocksdb_wrapper.cpp), constructs
`BaseEntity::fromJson(key, value)`, parses `toJson()` and applies its own
filters; its 100,000 cap is on accepted records. Missing/non-string equality
fields and missing/non-number rating do not reject a record; decode/filter
exceptions skip it. The scan does not constrain the keyspace to the named
collection. In contrast, [indexed entity writes](../index/secondary_index.cpp)
use a relational key and `entity.serialize()`, which can produce binary bytes;
[`fromJson`](../storage/base_entity.cpp) marks bytes JSON and decoding is lazy.
Consequently this is not a general typed entity scan. `scanAll` owns one
RocksDB iterator and operation guard for the callback, passes borrowed
key/value views valid during iteration, returns `void`, and does not check
iterator status; neither a reusable snapshot token nor scan-error/EOF
distinction reaches the handler.

The HTTP host also does not bind the handler's optional policy engine:
`HttpServer` owns `themis::PolicyEngine`, while `ExportApiHandler` expects
`themis::governance::PolicyEngine`; the inspected construction sets the audit
logger but not the policy setter. The handler copies `requesting_user` from
the request body into export options, and a null policy engine makes
`enforceExportPolicy` a no-op. Even after a compatible provider is wired, the
handler currently scans and materializes records before calling the exporter,
so exporter-side policy alone cannot prevent an unauthorized scan. The admin
token check is separate from trusted principal and collection authorization.
The [provider/consumer follow-up](ROADMAP.md#provider-consumer-follow-up-proposed)
owns this boundary and its pre-scan denial tests.

The accepted entities are materialized in a vector. With default JSONL config,
`question` and `answer` string accessors feed `instruction` and `output`
(the accessor also converts numeric and boolean scalars to strings),
optional nonempty `context` becomes `input`, `weight` is enabled, and configured
`source`, `category`, `tags` metadata are included only when their string
accessor returns a value ([configuration](../../include/exporters/jsonl_llm_exporter.h),
[formatting](jsonl_llm_exporter.cpp)). Quality, duplicate and predicate
filters may reduce cardinality; this is a training projection, not a
lossless entity dump. The exporter writes newline-delimited objects and returns
`ExportStats` counts and error strings; some rejects are not counted as
`skipped_entities`. The handler does not inspect those errors, reads the
whole file into a `string_body` without checking the read stream, removes the
file and returns HTTP 200. Thus a partial or unreadable artifact can be
presented as success. The accepted vector, duplicate-hash set and response
body add independent memory costs; the endpoint is not a backpressured stream.

### Caller cursor to streaming JSONL

[`exportFromCursor`](streaming_exporter.cpp) borrows `ExportCursor&` for the
synchronous call; no RocksDB cursor implementation or production caller is
established by this trace. The built-in
[`VectorExportCursor`](../../include/exporters/streaming_exporter.h) borrows
its input vector for its lifetime, copies each page, and seeks by element
offset. `hasNext()` is boolean, `nextPage()` returns an owned vector,
`totalCount()` can be zero/unknown, and `currentOffset()`/`seekTo()` expose
only an ordinal; the interface has no explicit error/EOF result, snapshot,
transaction lifetime or cancellation contract. `exportEntities` constructs
this vector cursor locally. Any external cursor owns consistency and must
remain alive through the call; stable ordering and cross-page snapshot
identity are not supplied by the exporter.

For each nonempty field map, streaming writes `_id` from the primary key then
selected fields: null is JSON null, float vectors arrays, binary bytes
zero-padded hex strings without an encoding tag, and other values JSON
scalars. A selected source `_id` overwrites the synthesized identifier;
an empty field map produces no row. Filtered/empty rows do not increment
`skipped_entities`. `nextPage()` advances before rows are processed, while the
plain-text checkpoint is the cursor's current offset, written after the page
loop even after a max-error break and before output close. Missing or malformed
checkpoint reads as zero; failed seek logs and proceeds from the cursor's
current state. A resumed run opens the same output path in truncating mode,
so offset alone cannot reconstruct the preceding bytes. Checkpoint write or
rename failures are warnings, without a checksum, source/config identity or
sink acknowledgement. The page, a copied field map and a complete formatted
line coexist with the writer buffer. `max_buffer_bytes` is compared to
cumulative bytes written, so once reached it triggers flush on subsequent
pages, rather than bounding in-flight memory.

### Caller vector to incremental JSONL

[`IncrementalExporter`](incremental_exporter.cpp) is registered as a format
factory in the [registry](export_format_registry.cpp); that registration and
[fixtures](../../tests/exporters/test_incremental_exporter.cpp) are not
evidence of a production storage/CDC caller. It borrows a complete caller
vector, not a transaction or CDC cursor. Default `_seq` is read as int first
(including convertible numeric values), then double converted to `int64_t`;
missing/unparseable uses the minimum
sentinel and is exported by default. Rows at or below the prior watermark are
skipped; predicates run before serialization. Its mapping has the same
`_id` collision, empty-map omission, null, float-vector and untagged hex
behavior as streaming.

The watermark file contains JSON `last_sequence`, `last_export_time` and
`exported_count`; missing/invalid state selects the minimum sentinel. After
close and optional encryption, a completed non-size-limited scan attempts a
temp-file rename to advance to the maximum successfully formatted sequence;
rename failure only logs. A caught I/O exception and explicit size/error stop
avoid advancing it, but a per-entity error under `continue_on_error` can leave
the scan marked complete and let a later sequence advance past the failed
row. The state carries no artifact identity/checksum, tie-breaker, snapshot
or source-completeness proof; equal, fractional/truncated or late lower
sequences therefore need an explicit source contract rather than a claimed
exactly-once guarantee.

### Shared publication boundary

[`StreamWriter`](stream_writer.cpp) opens the destination directly in binary
output mode, buffers data, optionally uses ZSTD (including a `gzip` request),
and closes it; writes, flushes and close do not check stream state. Its byte
counters and exporter progress callbacks describe attempted/buffered work,
not durable publication. Normal output has no atomic staging/commit; optional
encryption uses a separate rename after plaintext output. Failure can leave a
partial file, and the canonical header's `STREAM_INTERRUPTED`/acknowledged
chunk semantics are not established by these paths. There is no general
cancellation or bounded downstream backpressure in these traced calls.
Targets for these specific gaps refine existing waves in the
[roadmap](ROADMAP.md), not a new universal exporter interface.

## Main Execution Planes

1. Format pipeline plane
- JSONL, Parquet, Arrow, and HuggingFace format generation
- template-driven output adaptation for LLM-oriented datasets

2. Export orchestration plane
- callers provide entity batches; cursor-based streaming pages records to output
- incremental export compares supplied entities with a sequence watermark
- join export builds an in-memory right-side hash table subject to its configured budget

3. Safety and governance plane
- policy-gated export authorization paths
- predicate filtering, PII redaction, and encryption controls

4. Operations and integration plane
- metrics and diagnostics surfaces
- registry-based format resolution and hub upload workflows

## Core Contracts

| Contract | Behavior |
|---|---|
| format contract | format-specific projection and encoding; determinism and losslessness depend on the path and configuration |
| orchestration contract | cursor/page-based streaming with writer buffering; watermark filtering of a supplied entity vector; budget-limited in-memory join state |
| safety contract | explicit policy/filter/PII/encryption gating |
| operations contract | observable metrics and registry/integration behavior |

## Failure Semantics

- invalid export configs or unsupported format paths fail with explicit errors.
- Configured policy denials precede output on guarded entry points; the direct
  streaming cursor entry point does not itself enforce the policy.
- streaming processes cursor pages through a buffered writer; `max_buffer_bytes` is a flush trigger, not a cap on total process memory.
- incremental watermark state is persisted by its path; input is still supplied as a vector and is not a cursor/CDC scan.
- join memory is bounded by the configured right-side budget; this is not a general bound on all exporter inputs.

## Sourcecode Verification (Module: exporters/architecture)

- Verified files:
  - src/exporters/jsonl_llm_exporter.cpp
  - src/exporters/streaming_exporter.cpp
  - src/exporters/incremental_exporter.cpp
  - src/exporters/join_exporter.cpp
  - src/exporters/export_format_registry.cpp
  - src/exporters/huggingface_hub_client.cpp
  - src/exporters/export_encryption.cpp
  - src/exporters/pii_detector.cpp
- Verified architecture claims:
  - explicit format/orchestration/safety/operations planes
  - path-specific policy and export failure behavior, including partial output
  - module-local ownership of export orchestration and integrations
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `include/exporters/exporter_interface.h`, `include/exporters/aql_predicate_filter.h`, `include/exporters/exporter_errors.h` | Export API handler resolves exporter implementations and applies AQL predicate filters during export runs (`include/server/export_api_handler.h`, `src/server/export_api_handler.cpp`) |
| `llm` | `include/exporters/jsonl_llm_exporter.h` | Training data iterator holds the exporter for configuration and quality policy (`include/llm/training_data_iterator.h`); this does not establish exporter-driven file emission. |
