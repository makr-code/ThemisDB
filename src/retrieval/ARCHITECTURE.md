---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-11-30"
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

The checked-in `src/retrieval/` implementation is narrower than a general retrieval engine. It contains a dual-read quality validator and a separately built LoRA artifact/manifest library. The public `include/retrieval/retrieval.h` is an umbrella-header placeholder; it does not include or declare a general ANN/search pipeline.

## Components and public interfaces

### Provider / consumer boundary

**Provides:** [`DualReadValidator`](../../include/retrieval/dual_read_validator.h)
accepts supplied judgments and exposes metric results, but its query executor
returns empty vectors and does not query either index. The separately built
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
| Dual-read validation | [`DualReadValidator`](../../include/retrieval/dual_read_validator.h) | Accept index-path strings and map-supplied judgments; current query execution returns empty result vectors, while metric helpers operate on supplied results. |
| Adapter artifacts | [`lora_package.h`](include/lora_package.h) | `LoRAPackage`, `PortableAdapterProduct`, RocksDB-backed `LoRAManifestStore`, config-loaded pinned Ed25519 verification, and gated deployment API. |

The artifact implementation is built from [`src/lora_package.cc`](src/lora_package.cc) by [`CMakeLists.txt`](CMakeLists.txt). The top-level `src/retrieval/dual_read_validator.cpp` is a separate implementation source.

## Data and event flow

1. `DualReadValidator` accepts current/previous index path strings and uses map-supplied ground truth; `RetrievalMetrics` separately exposes `HasRegression()` and `ComputeDeltas()`.
2. Its `ExecuteQuery()` implementation is a placeholder that returns an empty result vector. Consequently, `ValidateQuery()` returns current-result metrics and both result lists, logs a previous-result metric, but does not calculate or return a current-versus-previous delta or perform a live index comparison.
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
| Caller -> current/previous query -> validation result | Construction stores two path strings. `ValidateQuery()` copies judgments keyed only by query text, calls the empty executor twice and returns both lists plus current metrics. Previous recall is recomputed only for logging. | No executed index generation, corpus/model identity, side-specific completion or returned baseline/delta proves a comparison. [RET-FUNC-01](ROADMAP.md#ret-func-01--real-query-identity-and-completion) refines the existing live-adapter work; empty placeholders must not become canary evidence. |
| Result vectors / judgments -> metric helpers -> regression decision | Helpers use vector position and binary ID membership, not `rank` or `relevance_score`. Recall and nDCG count repeated relevant result IDs; judgment-vector length supplies the denominator. `ComputeDeltas(baseline)` is signed baseline-minus-current, matching the regression loss direction. | With judgments `[a]`, results `[a,a]` would produce recall 2 and nDCG above 1. This is a helper-level risk once real results exist, not observed live retrieval. Public regression helpers do not validate non-finite/out-of-range metrics or tolerance. [RET-FUNC-02](ROADMAP.md#ret-func-02--valid-metric-input-and-evidence) owns valid input, missing-evidence and cutoff semantics. |
| Judgment replacement -> sequential batch -> retained results / macro average | `SetGroundTruth()` replaces an unsynchronized map; each query reads/copies it separately. Batch validation retains both result vectors per query, averages every query's three metrics and leaves aggregate count fields at their default zero. | Missing judgments enter as zero-quality observations; batches lack a pinned judgment generation, cancellation and result-memory bound. Concurrent replacement is not a supported safe snapshot. [RET-FUNC-03](ROADMAP.md#ret-func-03--batch-snapshot-and-resource-contract) owns concurrency, aggregation and bounded execution. |

Evidence: [public result/metric contracts](../../include/retrieval/dual_read_validator.h),
[metric and validation implementation](dual_read_validator.cpp) (lines 24-40,
58-183 and 185-243). No live result currently reaches the private metric
helpers through `ExecuteQuery()`. A missing judgment and a deliberately
judged-empty query both currently return an empty vector; neither should
silently establish sufficient evidence for a future rollout gate.

The [library source list](CMakeLists.txt) excludes the validator. Its
[focused test registration](../../tests/retrieval/CMakeLists.txt) adds the
validator source explicitly and requires `themis_retrieval`; the
[test source](../../tests/retrieval/test_dual_read_validator.cpp) asserts the
empty-query behavior and separately tests manually constructed metrics.
These fixtures do not establish current/previous index execution. Semantic
reference lookup returned header/implementation references and the test
fixture, not an application consumer; this is indexed-workspace evidence,
not a claim that external embedding applications cannot exist.

**Minimal target:** use the approved existing query owner's typed interface,
preserve immutable query/index/judgment identity and explicit per-side
completion, and keep metric arithmetic in this helper. Define one ordering,
cutoff and evidence-validity contract before connecting it to a canary
consumer. Do not invent another search engine, generic provider wrapper or
coupling to prompt construction. Actual configured builds, live-index
integration, concurrency and performance evidence remain open.

## Failure domains and edge cases

- Empty ground truth produces zero-valued metric calculations; the placeholder query path also produces empty result sets.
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
