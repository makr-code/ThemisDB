---
Author: "ThemisDB Team"
Created: "2026-11-01"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/prompt_engineering/README.md; src/prompt_engineering/README.md; src/prompt_engineering/ARCHITECTURE.md; src/prompt_engineering/API.md; src/prompt_engineering/IMPLEMENTATION.md; src/prompt_engineering/MODULE_GUIDE.md; tests/prompt_engineering/CMakeLists.txt; benchmarks/prompt_engineering/README.md"
source: "include/prompt_engineering/README.md; include/prompt_engineering/prompt_manager.h; include/prompt_engineering/prompt_engineering_integration.h; include/prompt_engineering/prompt_evaluator.h; include/prompt_engineering/prompt_injection_detector.h; include/prompt_engineering/rewrite_engine.h; src/prompt_engineering/README.md; src/prompt_engineering/ARCHITECTURE.md; src/prompt_engineering/API.md; src/prompt_engineering/IMPLEMENTATION.md; src/prompt_engineering/MODULE_GUIDE.md; tests/prompt_engineering/CMakeLists.txt; benchmarks/prompt_engineering/README.md"
source_class: "secondary"
source_weight: 60
---

> Exact model backend not verifiable from final document text alone.

# Prompt Engineering — Developer LLM Wiki

Curated orientation for coding and review work in the prompt-engineering module.
This is secondary context, not a public API contract or release-status source.
Prefer public headers for exact declarations, implementation and focused tests
for runtime behavior, and module documentation for integration and test guidance.

## Module shape and boundaries

The module provides C++ APIs for prompt templates and rendering, version
history, evaluation and optimization, feedback, metrics, safety heuristics,
and rewrite rules. Public interfaces are declared under
[`include/prompt_engineering/`](../../include/prompt_engineering/); implementation
is under [`src/prompt_engineering/`](../../src/prompt_engineering/). Production
sources are part of `themis_core`. The module does not own model serving,
inference transport, or the host's authorization and output policies.

Start with the module
[`README.md`](../../src/prompt_engineering/README.md),
[`ARCHITECTURE.md`](../../src/prompt_engineering/ARCHITECTURE.md), and
[`API.md`](../../src/prompt_engineering/API.md). Use the
[public-header inventory](../../include/prompt_engineering/README.md) to find
interfaces and then consult the corresponding header for its exact contract.

## Runtime paths to preserve

- `PromptEngineeringIntegration::beforeExecution()` prepares an
  `ExecutionContext`; the host sends its enhanced prompt through its own LLM
  adapter and supplies the result to `afterExecution()`. The façade does not
  make that model call or enforce that the host invokes both hooks. The
  source-traced pass did not establish a production hook-pair caller.
  Actual LLM RAG preparation uses a separate assembler/formatter path.
- `PromptManager` validates, stores, reads, and renders templates. Context
  injection is sequential literal substitution: placeholders introduced by
  an earlier replacement can be interpreted by a later one. It does not
  establish escaping, authorization, chat roles or source provenance.
  Duplicate creation can retain old RAM content while persisting/returning
  supplied content; DB-first lookup does not hydrate RAM-dependent updates
  after restart. Verify publication and durability separately.
- Manager content, version heads and execution snapshots are not one atomic
  revision contract. Hooks can render one state while recording the previous
  head ID; they do not enforce the template's `active` flag. Completion needs
  explicit handling for duplicate/unknown IDs, partial failure, cancellation
  and abandoned executions rather than equating counters with model effects.
- Standalone RAG prompt formatting can admit an oversized first chunk and
  excludes framing overhead; actual RAG hosts apply additional budgeting.
  Budget-reservation callbacks depend on manager lifetime and can affect new
  allocations after reset. These paths need distinct bounds and ownership
  contracts, not an assumed module-wide guarantee.
- `PromptEvaluator` uses lexical scoring by default. Semantic scoring requires
  a caller-supplied embedding provider with the expected output contract.
- `PromptInjectionDetector` is heuristic detection, not a complete security
  boundary or an authorization decision.
- `RewriteEngine` is a separate implemented API. The integration hooks do not
  invoke it automatically; check the actual caller before assuming a request
  has been rewritten.

Read [`IMPLEMENTATION.md`](../../src/prompt_engineering/IMPLEMENTATION.md) and
[`TRUST.md`](../../src/prompt_engineering/TRUST.md) before changing persistence,
rewrite, or prompt-data handling. Do not infer a module-wide thread-safety
guarantee; follow the synchronization and lifetime contract of each interface.

## Tests and benchmarks

[`tests/prompt_engineering/CMakeLists.txt`](../../tests/prompt_engineering/CMakeLists.txt)
discovers `test_*.cpp` files, creates one focused target per file, and registers
them with the `prompt_engineering` CTest label. Configure with tests enabled,
then use the commands in [`MODULE_GUIDE.md`](../../src/prompt_engineering/MODULE_GUIDE.md)
to build a focused target or run the label. Registration is not evidence that
the tests have passed in the current build.

Benchmark targets are enabled through the repository benchmark build when
`THEMIS_BUILD_BENCHMARKS=ON` and Google Benchmark is available. The module
[benchmark guide](../../benchmarks/prompt_engineering/README.md) lists its
targets and limitations. In particular, `bench_rewrite_engine.cpp` uses
synthetic helpers and does not measure the production `RewriteEngine` or
`RewriteRuleLoader`; source thresholds are not measured release results.

The generated [Doxygen inventory](../../src/prompt_engineering/DOXYGEN.md) and
[module-gap report](../../src/prompt_engineering/MODULE_GAPS.md) are derived
snapshots. Check their generation evidence and scope before treating their
inventories or findings as current.

## Source priority and freshness

For behavior, prefer the implementation and focused test for the exact path,
then public header contracts and module API/architecture documents, then this
summary. Root governance overrides module synthesis. The generated developer
wiki inventory and `WIKI_STATUS.json` describe the last completed sync, not a
continuous source scan.
