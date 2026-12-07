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

# LLM Wiki Source and Documentation Audit

## Scope and method

This audit compares module documentation with the current source tree under `include/llm_wiki/`, `src/llm_wiki/`, `tests/`, and `benchmarks/`. It is a documentation/source inspection, not a security certification or maintainer release sign-off. Root-level release status remains governed by [`../../ROADMAP.md`](../../ROADMAP.md).

## Verified source surfaces

- Public interface: `include/llm_wiki/llm_wiki_plugin_interface.h` and `llm_wiki_status.h`.
- Implementation: `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`, `wiki_workspace_orchestrator.cpp`, `edition_gate.cpp`, `process_policy_manager.cpp`, `workspace_state_manager.cpp`, and `rocksdb_wiki_store.cpp`.
- Policy/schema: `src/llm_wiki/process/llm_wiki_process_policy.yaml` and `src/llm_wiki/schema/`.
- Knowledge-sphere artifacts: `schema/knowledge_spheres.schema.json`, `process/knowledge_spheres_policy.yaml`, and `runtime/knowledge_spheres.runtime.json`; source-reference inspection found no plugin loader or module tests consuming them.
- Tests: focused module tests in `tests/llm_wiki/`, integration and policy/edition/backend tests in `tests/llm/`, and `tests/integration/test_llm_wiki_soak.cpp`.
- Benchmarks: `benchmarks/llm_wiki/bench_llm_wiki_dedicated_gates.cpp` and `bench_wikipedia_throughput.cpp`.

## Audit findings

| Finding | Evidence | Documentation disposition |
|---|---|---|
| Plugin ingestion reads real content and reports partial failures, but remains process-local and lacks module-wide resource/durable-commit limits | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`, `ingest()` | Remaining durability and scale gates recorded in gaps |
| Plugin query uses lexical process-memory ranking and honors `top_k`/`min_score`; it is not the production `WikiIndexStore` path | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`, `query()` | No indexed retrieval/SLA claim made |
| Wikipedia dump operation now fails explicitly as unsupported instead of returning fabricated counts | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`, `ingestWikipediaDump()` | Recorded as a bounded, observable gap |
| Edition gate is compile-time controlled and does not independently validate runtime licenses | `src/llm_wiki/edition_gate.cpp` | Recorded as a boundary, not a production authorization guarantee |
| Workspace-state checksum is 64-bit FNV-1a with a `sha256:` prefix | `src/llm_wiki/workspace_state_manager.cpp` | Recorded as non-cryptographic |
| Knowledge-sphere schema, policy, and runtime example exist but are not integrated into plugin execution | Static files under `src/llm_wiki/{schema,process,runtime}/`; no corresponding loader/registry use or focused tests found | Identified as design/configuration artifacts, not runtime guarantees |
| Public thread-safety/lock-free-query claim conflicts with plugin synchronization | Header previously said concurrent queries were lock-free; plugin operations serialize through an exclusive lock and `wikiLint()`/`stats()` previously lacked that lock | Header and implementation now document and enforce serialized access; configured concurrency evidence remains open |
| Dedicated benchmark cases use in-process stubs; Wikipedia throughput benchmark uses synthetic articles | `benchmarks/llm_wiki/*.cpp` | Performance evidence is explicitly limited to synthetic workloads |

## Validation results

- 2026-12-07: issue #8848 completes the current alignment pass for the six
  governance documents in `src/llm_wiki/`. Issue #8354's older Soll-Ist report
  combined a LOW/missing status
  with an inventory that already listed these files. Regenerated compliance
  evidence is tracked in
  [`SOLL_IST_GAP_REPORT.json`](../../ai_context/developer_llm_wiki/SOLL_IST_GAP_REPORT.json);
  zero failing tests are still snapshot data, not proof that a local lane ran.
  The live source findings above and the module roadmap take precedence.
- 2026-12-01 hardening adds focused source-level coverage for invalid
  lifecycle/configuration, real content ingestion, `top_k`/`min_score`,
  fail-closed and explicit degraded guardrails, unsupported Wikipedia import,
  and provenance persistence. This source presence is not reported as an
  executed CTest result until a configured lane produces a nonzero test count.
  Both in-tree and embedded plugin implementations now use the v0.2.0
  status/degradation contract; mixed v0.1.0/v0.2.0 host-plugin binaries are
  explicitly unsupported.
- The issue's `ai_working/sourcecode_graph.json` is not present in this checkout. The developer wiki [`WIKI_STATUS.json`](../../ai_context/developer_llm_wiki/WIKI_STATUS.json) describes a historical incremental snapshot, not a synchronization of this worktree.
- The initial local `python scripts/check_module_direct_doxygen.py --module llm_wiki` invocation could not find XML under `build/module-doxygen`. The 2026-11-30 scheduled [module Doxygen workflow run 46345291191](https://github.com/makr-code/ThemisDB/actions/runs/46345291191) subsequently generated an artifact for `develop` at `6bb75800ff3da58a38858998ce0ec3cb7304a4b9`: `llm_wiki` status PASS, Doxygen exit code 0, 20 source files, 62 compounds. That artifact predates the 2026-12-01 public-contract and implementation edits in this branch; the 0.4776 ratio and missing-symbol counts below belong specifically to this older artifact and must not be attributed to the newer scheduled run.
- Running `scripts/check_module_direct_doxygen.py` against that artifact and this checkout's source produced `source_mode=direct_doxygen_markers` because `ai_working/sourcecode_graph.json` is absent. It reported symbol presence ratio 0.4776, with 35 `missing_symbol`, 45 `missing_brief`, 26 `missing_param_docs`, and 29 `missing_return_docs`. This is actionable evidence, not a clean documentation gate: classify the findings against source and Doxygen output before closure. The scheduled workflow's aggregate gate had `enforce=false`.
- The 2026-12-07 rerun of
  `ctest --preset windows-release -R 'llm_wiki' --output-on-failure`
  exited successfully but reported `No tests were found`; it is inventory-zero
  output, not a passing test run. This Linux checkout lacks a configured
  `windows-release` test build. Earlier attempts recorded in this audit also
  failed configuration because RocksDB or fmt were unavailable. No focused
  module test executable was built or passed.
- The Doxygen workflow succeeded on `develop`, not on this branch, and its direct coverage findings remain open. Neither workflow success nor artifact generation substitutes for a passing configured test run or maintainer review.
- The latest scheduled module-Doxygen workflow run
  [47740403611](https://github.com/makr-code/ThemisDB/actions/runs/47740403611)
  completed successfully on `develop` on 2026-12-07. A local rerun of the
  module-direct gate on this checkout still failed because
  `build/module-doxygen` has no `llm_wiki` XML directory. The workflow result is
  aggregate branch evidence, not a branch-local compliance pass.
- `python -m unittest tests.test_doc_metadata_gate -q` passed all 13
  documentation metadata gate tests. A focused inventory check also confirmed
  all six required governance files and the regenerated 100%/OK Soll-Ist row.

## Documentation disposition and handoff

The module-local Markdown inventory contains governance and topic-specific
developer documents. No module-local page was shown to be obsolete or safely
removable: each is either a required governance document or is referenced from
the module navigation and describes a live source boundary. Historical reports
and absent evidence bundles therefore remain absent rather than being recreated.
Attach configured test results, the direct Doxygen report, and remaining
findings to the review; a maintainer must approve the merge and issue closure.
Neither this audit nor file presence constitutes that approval.

## Conclusion

The module documentation now describes the current implementation and its material gaps instead of claiming unsupported functionality or unverified test/benchmark results. Remaining implementation work and evidence requirements are tracked in [`ROADMAP.md`](ROADMAP.md) and [`MODULE_GAPS.md`](MODULE_GAPS.md). Maintainer review is still required.

> Exact model backend not verifiable from final document text alone.
