---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-07"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki Module Gaps

## Purpose and evidence

This page tracks material gaps verified against current module source. It does not assert that every item is a release blocker; release decisions belong to the root [`ROADMAP.md`](../../ROADMAP.md) and maintainer sign-off.
The [Excerpt traceability crosswalk](../../docs/architecture/ADR-excerpt-knowledge-entities.md#existing-gap-and-acceptance-traceability)
maps these gaps to proposed migration work without closing or replacing them.

## Implementation gaps

| ID | Gap | Current evidence | Required closure evidence |
|---|---|---|---|
| LW-GAP-01 | Durable/scale ingestion is not established | Core ingestion now reads and chunks content, but matching is a local regular-file traversal and the in-memory index is process-local | Production resource limits, durable restart behavior, and large-corpus tests |
| LW-GAP-02 | Plugin query is not indexed retrieval | Core query now honors `top_k` and `min_score` using lexical process-memory overlap; dense, RocksDB, cache, and cross-restart retrieval are not wired | Identical-corpus lexical/vector/hybrid evidence plus durability and scale tests |
| LW-GAP-03 | Wikipedia dump operation is unsupported | `ingestWikipediaDump()` validates gates and returns an explicit unsupported-operation error instead of fabricated counts | Pipeline integration and edition/feature-gate tests against real fixture data |
| LW-GAP-04 | Edition selection is not runtime licensing | `edition_gate.cpp` maps the compile-time macro to Enterprise or Community; feature checks do not perform independent license validation | Shipped-build and license-manager integration evidence |
| LW-GAP-05 | Process-policy configuration does not implement its full declared control plane | Policy loading validates schema and selected invariants; the YAML's full stage scheduling, ML control, telemetry, and rollout are not executed by plugin request paths | Runtime tests for every supported policy behavior or remove unsupported policy claims |
| LW-GAP-06 | Workspace checksum is not cryptographic | `workspace_state_manager.cpp` computes 64-bit FNV-1a and prefixes the value with `sha256:` | Replace or rename the integrity mechanism and add tampering tests before claiming cryptographic integrity |
| LW-GAP-07 | Workspace components have distinct state representations and synchronization contracts | The orchestrator and `WorkspaceStateManager` have separate data structures; the latter requires caller-side synchronization | Documented format ownership, migration compatibility, and concurrency tests |
| LW-GAP-08 | Knowledge-sphere artifacts are not runtime-integrated | A schema, policy YAML, and runtime JSON example exist, but no plugin loader/registry or focused tests consume them | Define the supported contract, wire schema/policy loading and lifecycle behavior if intended, and add focused integration tests; otherwise retain explicit design-only status |
| LW-GAP-09 | Public thread-safety contract conflicts with plugin implementation | Header previously promised lock-free queries, while `query()` takes an exclusive plugin lock and `wikiLint()`/`stats()` accessed plugin members without that lock | Contract now documents serialized thread-safe operations; lint and stats take the plugin lock. Focused configured concurrency and lifecycle evidence remains required before closure |

## Testing and performance evidence gaps

- Issue #8354's historical report records no actionable implementation
  findings, but that is not a closure of LW-GAP-01 through LW-GAP-09. Issue
  #8848 tracks the current documentation alignment. See the [audit](AUDIT.md)
  for the report's date and the current source review.
- Tests are distributed across `tests/llm_wiki/`, `tests/llm/`, and `tests/integration/`. A discovered file is not evidence that the test was configured or passed.
- The requested `windows-release` CTest preset found no tests in this checkout and its configure preset disables tests by default. A test-enabled supported build and a nonempty matching test run are still required; direct Doxygen also needs module XML evidence.
- The latest available Doxygen artifact generated XML for 20 `llm_wiki` source files, but its direct-marker check reported 35 missing symbols, 45 missing briefs, 26 missing parameter descriptions, and 29 missing return descriptions (symbol-presence ratio 0.4776). The checker used its fallback because the issue's source graph is absent; these findings need source-level classification and closure evidence, not dismissal as a passing gate. See [`AUDIT.md`](AUDIT.md).
- `bench_llm_wiki_dedicated_gates.cpp` measures local stub structures; `bench_wikipedia_throughput.cpp` generates synthetic article strings. Neither measures production plugin ingestion or query retrieval.
- Representative hardware results, production-path latency/throughput baselines, and resource limits remain to be established.

## Priorities

- [ ] Close durable/scale ingestion, indexed retrieval, and Wikipedia import
  before describing those production capabilities as operational (Target:
  Q1 2027). Content parsing and option-aware lexical retrieval are covered by
  `test_llm_wiki_runtime_hardening_focused.cpp`.
- [ ] Validate runtime licensing, policy behavior, and integrity guarantees before using them as production security controls (Target: Q1 2027).
- [ ] Collect configured test and representative benchmark evidence before readiness sign-off (Target: Q1 2027).

> Exact model backend not verifiable from final document text alone.
