---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../include/utils/audit_logger.h"
  - "../../include/utils/saga_logger.h"
  - "audit_logger.cpp"
  - "saga_logger.cpp"
  - "../server/http_server.cpp"
  - "../server/audit_api_handler.cpp"
  - "../../include/plugins/saga_audit_provider.h"
  - "../../config/compliance/audit/audit.yaml"
  - "../../cmake/ModularBuild.cmake"
  - "../../tests/audit/CMakeLists.txt"
  - "../../benchmarks/CMakeLists.txt"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

> Exact model backend not verifiable from final document text alone.

# Architecture - Utils Module

<!-- Status: current | validated: 2026-12-04 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The utils module groups foundational helper subsystems that other ThemisDB modules consume for logging, privacy, key handling, compression, tracing, concurrency, and generic support behavior.

## Komponenten

1. Observability plane
- structured logging, audit logging, saga logging, and tracing behavior

2. Privacy and key plane
- PII detection, pseudonymization, key derivation, and local key lifecycle behavior

3. Runtime services plane
- compression, serialization, thread-pool, rate-limiter, timestamp, cron, and numeric helper behavior

## Schnittstellen

| Contract | Behavior |
|---|---|
| observability contract | explicit logging, audit, and tracing helper behavior |
| privacy/key contract | bounded privacy scan and key helper semantics |
| runtime service contract | reusable support behavior without business-domain ownership |

## Fehlerpfade und Resilienz

- utility failures must remain explicit and must not silently change consuming module behavior.
- failure handling is component-specific: callers must inspect each helper's documented result, exception, timeout, or diagnostic rather than assume one shared fallback.
- hot-path helpers remain bounded and measurable through benchmark-backed verification.

## Audit logger source behavior

The traced HTTP host constructs a shared `AuditLogger` and `AuditApiHandler`
with hardcoded settings and a separately configured PKI signing client; it
does not load `config/compliance/audit/audit.yaml`. Construction failure is
warning-only, so the server can continue without an audit logger
([host wiring](../server/http_server.cpp),
[logger construction](audit_logger.cpp)).

Audit producers synchronously serialize, optionally encrypt, sign, extend the
hash chain and append to the primary JSONL file before optional synchronous
SIEM forwarding. There is no queue or async batching; `max_queued_events`
limits lifetime `entry_count`, not queue depth. `logEvent` does not return
write status. PKI signing failure does not retry and still persists a record
marked `signature.ok=false`. For encrypted records the signature covers
SHA-256 of `iv || ciphertext || tag`, not timestamp/category/chain/signature
metadata; plaintext mode signs serialized JSON. `ofstream::flush()` does not
establish stable-storage durability; production fsync is disabled, and even
when enabled its result is ignored. Chain-state persistence and secondary
stream errors are not reliably surfaced, and SIEM delivery has no durable
retry queue. These are implementation observations, not execution evidence
([audit write path](audit_logger.cpp),
[chain verification and persistence](audit_logger.cpp),
[SIEM path](audit_logger.cpp)).

The audit reader endpoint reads the primary JSONL file directly; it does not
read chain state or verify signatures. Missing files return an empty success,
and decryption failures produce placeholders. Plaintext writes use
`payload.data_b64`, while the endpoint reader recognizes encrypted
`ciphertext_b64` or a legacy string, so plaintext-mode reads are incompatible.
Endpoint authorization uses `audit:read` only when authentication/policy
configuration enables that check; it is not a filesystem access boundary
([reader](../server/audit_api_handler.cpp),
[authorization wiring](../server/http_server.cpp),
[writer payload format](audit_logger.cpp)).

## SAGA logger source behavior

`HttpServer` no longer constructs or owns `SAGALogger`. The SAGA audit HTTP
surface is externalized through
`include/plugins/saga_audit_provider.h`; the server owns only admission,
authorization and exact status/body publication. No external provider is
provisioned in this repository, so production routes return HTTP 503 and the
repository makes no live SAGA audit registration claim. The utility logger
remains an in-tree utility source, but it is not wired by the HTTP host and has
no production event producer.

Consequently, the configured `batch_interval` is checked only when `logStep()`
runs; there is no interval worker, so an idle buffer needs an explicit flush.
Disabled logging returns without recording; oversized and serialization-failing
steps are diagnosed to stderr and then dropped without a typed result to the
caller.

The persisted shape also disagrees with the separate compaction/replay helpers.
Encrypted mode writes a `{batch_id, ciphertext_b64}` wrapper plus separate
signature metadata; plaintext mode writes a JSON array of steps. The compactor
expects a per-step object with top-level `saga_id` and `status`, while the
replayer expects top-level `action` and `status`. Neither helper decodes the
logger's batch array or encrypted wrapper, so they do not compact or replay
records emitted by `SAGALogger`. This is not a transaction WAL or a
restart-recovery guarantee.

Batch data and signature metadata are appended to separate JSONL files in
sequence, not as one atomic persistence operation. A failure between appends
can leave an unmatched record; crash consistency and surfaced incomplete-batch
outcomes remain open. `listBatches()` returns an empty vector when its metadata
file cannot be opened, while `verifyBatch()` returns `false` for absent files
as well as verification failure; callers cannot distinguish unavailable data
from an empty or tampered batch using those results alone. See the
[utils roadmap](ROADMAP.md) and
[server API contract](../server/API.md#saga-audit-batch-api).

## Datenfluss

1. A consumer includes a public declaration from `include/utils/`.
2. The corresponding implementation in `src/utils/` validates input and
   invokes its component-specific library or service dependencies.
3. The helper returns its documented result or reports failure through its
   documented error channel. The consumer owns policy decisions such as
   retrying, rejecting a request, or treating a partial scan as incomplete.

The public headers define the API and thread-safety contract. Do not infer
thread safety, fallback behavior, or ownership guarantees between different
utility components.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Producer as Audit producer
    participant Logger as AuditLogger
    participant Primary as Primary JSONL
    participant Chain as Chain state
    participant SIEM as Optional SIEM
    Producer->>Logger: logEvent (synchronous)
    Logger->>Primary: append and flush
    Logger->>Chain: update and save
    opt SIEM enabled
        Logger->>SIEM: synchronous best-effort send
    end
```

Kurzinterpretation: The source path appends the primary record before updating
chain state and optionally sending to SIEM; these operations are not one
durable atomic transaction.

## Provider / consumer boundary

**Provides.** [`ThreadPoolManager`](../../include/utils/thread_pool_manager.h)
and `ThreadPool` accept shared tasks and report submission as `bool`.
[`HealthMonitor`](../sharding/health_monitor.cpp) submits a monitoring
callback when a pool is supplied; [`ShardRepairEngine`](../sharding/shard_repair_engine.cpp)
uses the global manager and runs a rejected band inline. This is direct
composition, not a common base-class requirement. The
[`PIIStreamScanner`](../../include/utils/pii_detection_engine.h) consumes a
shared detection engine; [`utils_adapters.cpp`](utils_adapters.cpp) constructs
scanners for its detector adapter. Neither helper establishes remote publication.

**Consumes.** Pool workers own queued `shared_ptr<Task>` objects but callback
captures and their dependencies remain the caller's lifetime responsibility.
The scanner owns a shared engine and per-stream buffered state; engine selection
is injected rather than inferred from a PII API name. Core build inclusion and
optional library definitions depend on configuration; see
[`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) and
[`tests/utils/CMakeLists.txt`](../../tests/utils/CMakeLists.txt).

**Contract.** Pool submission can reject or time out; `waitAll` does not report
individual callback exceptions. Shutdown signals workers but does not preempt
callbacks or guarantee queued work completes. A bounded join can leave a
detached watcher waiting for a worker that still references the pool; callers
must not assume timeout implies worker termination. `HealthMonitor` ignores
the submission result and its pool callback captures `this`; its stop joins
only the dedicated thread, not that submitted callback. These are lifetime and
overload risks, not proof of safe cancellation. See
[`thread_pool_manager.cpp`](thread_pool_manager.cpp) and
[`thread_join_utils.h`](../../include/utils/thread_join_utils.h).
Scanner engine exceptions return a `FAIL_CLOSED` sentinel for the processed
window; held-back data is not a completed scan until the caller sends the last
chunk. Scanner state must not be shared concurrently without synchronization.
PII detection is not tenant authorization; consumers own identity, policy and
handling of findings, including incomplete streams.

**Target (proposed).** Establish safe worker/captured-owner lifetime at shutdown
and test pool rejection and in-flight callbacks; see the
[roadmap](ROADMAP.md#research-based-release-evolution-v250-and-v300).
Registered privacy, concurrency and rate-limiter tests are not proof of an
executed sanitizer run. The registered utils benchmark covers configuration and
error dispatch, not representative hot-path performance; see
[`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md).

## Build and Test

The utility implementation is built as part of the repository's core target;
there is no separate utils library target. Module tests are registered in
[`tests/utils/CMakeLists.txt`](../../tests/utils/CMakeLists.txt), which is
included by the root test build. The registered release-gate benchmark is
`bench_utils_release_gates`; see
[`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) for its scope.

The audit logger implementation is assigned to `themis_security` in modular
builds, while `AuditApiHandler` is in the server sources. Focused and `soak`
audit CTests are registered in
[`tests/audit/CMakeLists.txt`](../../tests/audit/CMakeLists.txt); registration
does not establish execution. No runtime tests were run in this source trace.
Similarly, high-volume/governance benchmark names do not prove that the
production `AuditLogger` is the measured writer
([target definitions](../../cmake/ModularBuild.cmake),
[benchmark registrations](../../benchmarks/CMakeLists.txt)).

## Sourcecode Verification (Module: utils/architecture)

- Verified files:
  - src/utils/saga_logger.cpp
  - include/utils/saga_logger.h
  - include/plugins/saga_audit_provider.h
  - tests/test_saga_logger.cpp
  - src/utils/audit_logger.cpp
  - src/utils/pii_detection_engine.cpp
  - src/utils/hkdf_helper.cpp
  - src/utils/zstd_codec.cpp
  - src/utils/thread_pool_manager.cpp
  - src/utils/tracing.cpp
  - src/utils/simd_distance.cpp
- Verified architecture claims:
  - observability, privacy/key, and runtime service plane split
  - explicit failure boundaries for shared utility behavior
  - module-local ownership of cross-cutting helper infrastructure

## Nicht-Ziele

This architecture does not promise stable-storage durability from stream
flush, successful SIEM delivery, runtime loading of the example audit YAML, or
that endpoint authorization substitutes for filesystem controls over audit
files. Those are separate failure and trust boundaries, not inferred from the
presence of helper APIs.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| Core/security and storage interfaces | For example, `security/encryption.h` and RocksDB-backed helpers | Some utility headers directly depend on shared core/security/storage types; inspect the specific header before treating a helper as standalone |
| External libraries | OpenSSL, spdlog, JSON, compression and optional tracing/network libraries | Availability and failure behavior are component- and build-configuration-specific |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| ThemisDB consumers | `include/utils/` | Utilities are shared broadly; each consuming module depends on its selected helper surfaces |

## Integration Points

### Integration Boundaries

| Surface | Ownership and caller responsibility |
|---|---|
| Logging, audit, and tracing | Use the specific header contract for event shape, initialization, flushing, and errors; no repository-wide routing or ordering guarantee is implied. |
| Thread pools and rate limiting | The caller handles rejected work and timeout outcomes and keeps captured dependencies alive for the task lifetime. |
| Compression and serialization | The caller selects the codec API and respects its documented size bounds, frame state, and error result. |

These are integration reminders, not substitutes for the API contracts in
[`API.md`](API.md) and the corresponding public headers.

## Verweise

- [Utils API contracts](API.md)
- [Utils roadmap](ROADMAP.md)
- [Audit logger implementation](audit_logger.cpp)
- [HTTP host wiring](../server/http_server.cpp)
- [Audit reader implementation](../server/audit_api_handler.cpp)