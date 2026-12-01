---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "ThemisDB documentation orchestration assistant, GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/retrieval/retrieval.h"
  - "../../include/retrieval/dual_read_validator.h"
  - "include/lora_package.h"
  - "dual_read_validator.cpp"
  - "src/lora_package.cc"
  - "CMakeLists.txt"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W44"
---

Exact model backend not verifiable from final document text alone.

# Retrieval Module Architecture

## Scope, boundaries, and ownership

The checked-in `src/retrieval/` implementation is narrower than a general retrieval engine. It contains a dual-read quality validator and a LoRA artifact/manifest library built in the same target. The public `include/retrieval/retrieval.h` exposes the validator contract; it does not declare a general ANN/search pipeline.

## Components and public interfaces

### Provider / consumer boundary

**Provides:** [`DualReadValidator`](../../include/retrieval/dual_read_validator.h)
accepts supplied judgments and a caller-owned query adapter, returning explicit
complete/degraded/invalid evidence and two-sided metrics. The separately built
[`LoRAManifestStore`](include/lora_package.h) provides artifact persistence
and a gated deployment operation; focused tests are consumers, not proof of a
production host integration.

**Consumes:** The artifact store uses RocksDB, signer verification and
configured deployment evidence/authorization/lifecycle callbacks. It invokes
the [`RAG deployment gate`](../../include/rag/deployment_gate_controller.h)
for quality decisions; quality approval is not caller authorization. The
`themis_retrieval` target compiles that RAG source and links the dependencies
in its [CMake file](CMakeLists.txt); it does not compile the separate
dual-read source. Ownership and safe callback configuration remain the
composing application's responsibility.

**Target:** Select an owning query API and test real dual-read failures before
claiming a retrieval executor; deployment composition and evidence are open in
the [roadmap](ROADMAP.md). [Tests](../../tests/retrieval/) are source evidence,
not a current pass.

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Public include surface | [`retrieval.h`](../../include/retrieval/retrieval.h) | Umbrella include file; current contents do not wire in the implementation headers. |
| Dual-read validation | [`DualReadValidator`](../../include/retrieval/dual_read_validator.h) | Calls one injected adapter for current and baseline paths, preserves side completion states, validates evidence, and emits bounded two-sided metrics/deltas. |
| Adapter artifacts | [`lora_package.h`](include/lora_package.h) | `LoRAPackage`, `PortableAdapterProduct`, RocksDB-backed `LoRAManifestStore`, config-loaded pinned Ed25519 verification, and gated deployment API. |

The artifact implementation is built from [`src/lora_package.cc`](src/lora_package.cc) by [`CMakeLists.txt`](CMakeLists.txt). The top-level `src/retrieval/dual_read_validator.cpp` is a separate implementation source.

## Data and event flow

1. `DualReadValidator` accepts current/previous index identities, an owning `QueryExecutor`, and map-supplied ground truth.
2. Each side is queried once. Missing/failed evidence is degraded, malformed input/output is invalid, and a complete comparison returns current/previous metrics and baseline-minus-current deltas. The class performs no retry or serving fallback and does not itself provide a live index adapter.
3. The LoRA artifact path serializes package/product metadata, stores/reloads
   records through RocksDB, and fails signature verification closed unless the
   YAML configuration supplies valid pinned-key material. The store binds the
   Ed25519 verifier internally; callers cannot replace it.
4. Product deployment calls the RAG quality controller and then an independent deployment authorization callback. The quality controller is not authorization; no owner/RBAC policy or current composition wiring is claimed.

## Dual-read observation and comparison contracts

Source inspection on 2026-11-30 covers the dual-read helper below, not a new
audit of the separate signed-artifact implementation. This module is not
the provider of RAG search hits or prompt context.

| Path | Actual data and consumer contract | Gap / owning task |
|---|---|---|
| Caller -> current/previous query -> validation result | Construction stores two identities and an owner adapter. Validation calls each side once, keeps explicit `QueryState`, and returns both metric sets and signed deltas. | No repository composition supplies a production index generation/corpus/model identity. Live-adapter integration remains under [RET-FUNC-01](ROADMAP.md#ret-func-01--real-query-identity-and-completion). |
| Result vectors / judgments -> metric helpers -> regression decision | Result IDs/ranks/scores are validated; judgment IDs are deduplicated. Only normalized finite metrics produce signed baseline-minus-current deltas. Missing/judged-empty evidence never becomes zero-quality release evidence. | C++ focused tests establish helper correctness, not retrieval relevance on production data. [RET-FUNC-02](ROADMAP.md#ret-func-02--valid-metric-input-and-evidence) records the completed helper contract. |
| Judgment replacement -> sequential batch -> retained results / macro average | Replacement is synchronized, a batch pins one snapshot, retains no more than the public count bound, and stops on the first degraded/invalid query without publishing partial aggregates. | Live-adapter timing/cancellation and owner-approved memory-byte limits remain under [RET-FUNC-03](ROADMAP.md#ret-func-03--batch-snapshot-and-resource-contract). |

Evidence: [public result/metric contracts](../../include/retrieval/dual_read_validator.h),
[metric and validation implementation](dual_read_validator.cpp) (lines 24-40,
58-183 and 185-243). No live result currently reaches the private metric
helpers through `ExecuteQuery()`. A missing judgment and a deliberately
judged-empty query are distinguishable; neither silently establishes
sufficient evidence for a rollout gate.

The [library source list](CMakeLists.txt) includes the validator, and the
[test source](../../tests/retrieval/test_dual_read_validator.cpp) exercises
injected normal, degraded, and invalid outcomes.
These fixtures do not establish current/previous index execution. Semantic
reference lookup returned header/implementation references and the test
fixture, not an application consumer; this is indexed-workspace evidence,
not a claim that external embedding applications cannot exist.

**Minimal target:** use the typed callback as composition glue until the approved
query owner supplies immutable index generation/corpus/judgment identity and a
production adapter. Define one ordering,
cutoff and evidence-validity contract before connecting it to a canary
consumer. Do not invent another search engine, generic provider wrapper or
coupling to prompt construction. Actual configured builds, live-index
integration, concurrency and performance evidence remain open.

## Failure domains and edge cases

- Missing or judged-empty ground truth produces degraded validation; only a complete, successful adapter result may establish measured zero quality.
- `ValidateQueryBatch()` logs and rethrows a caught validation exception rather than converting it to a successful batch result.
- Artifact JSON parsing, manifest integrity checks, signature-verifier configuration, and local manifest-store operations are separate error points.
- The umbrella header's documented broader intent must not be read as proof of a production retrieval executor.

## Explicit non-goals

- ANN/vector query execution, hybrid search fusion, RAG context assembly, or model inference.
- Claiming the dual-read validator currently queries actual index backends.
- Treating planned EPIC files or stale README/API statements as implemented behavior.

## Verified cross-module references

The dual-read executor does not invoke a live index or search service. The
separate artifact target includes and calls the RAG deployment quality gate;
its CMake dependencies also include RocksDB, Core, YAML and OpenSSL. Search
provides a separate composition surface; see
[search architecture](../search/ARCHITECTURE.md). This dependency does not
establish a production host that wires the artifact store.

## References

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`dual_read_validator.h`](../../include/retrieval/dual_read_validator.h) · [`retrieval.h`](../../include/retrieval/retrieval.h) · [`include/lora_package.h`](include/lora_package.h)
