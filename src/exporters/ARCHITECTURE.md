---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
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
that tenant. The server checks an admin token but takes `requesting_user` from
the request body and passes an optional policy pointer: neither is evidence of
trusted per-tenant identity. The caller owns authorization, source snapshot and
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
| format contract | deterministic format-specific export semantics |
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
  - bounded failure behavior in policy and export execution paths
  - module-local ownership of export orchestration and integrations
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `include/exporters/exporter_interface.h`, `include/exporters/aql_predicate_filter.h`, `include/exporters/exporter_errors.h` | Export API handler resolves exporter implementations and applies AQL predicate filters during export runs (`include/server/export_api_handler.h`, `src/server/export_api_handler.cpp`) |
| `llm` | `include/exporters/jsonl_llm_exporter.h` | Training data iterator holds the exporter for configuration and quality policy (`include/llm/training_data_iterator.h`); this does not establish exporter-driven file emission. |
