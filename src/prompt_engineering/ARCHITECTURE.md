---
Author: "ThemisDB Team"
Created: "2026-09-09"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Architecture — Prompt Engineering Module

## Scope and build boundary

Public interfaces are declared under [`../../include/prompt_engineering/`](../../include/prompt_engineering/); implementation is in this directory. The root CMake source list adds the module implementation to `themis_core`. The library provides prompt-related operations and hooks; it does not own LLM serving, transport, or host authorization.

## Main runtime paths

1. **Template lifecycle:** `PromptManager` validates, stores, reads, and renders templates. It can operate in memory or use non-owning RocksDB handles supplied by its caller. `injectContext()` performs literal placeholder substitution; it does not escape inserted values.
2. **Version and quality workflows:** `PromptVersionControl` manages prompt revisions; `PromptEvaluator` scores outputs; `PromptOptimizer` runs a bounded loop using caller-supplied callbacks and cases.
3. **Integration hooks:** `PromptEngineeringIntegration::beforeExecution()` constructs an execution context and enhanced prompt. The host performs the model call and supplies its result to `afterExecution()`.
4. **Feedback and observability:** feedback and metric objects collect module-local records; the host owns persistence policy, metrics transport, and alert routing.
5. **Rewrite API:** `RewriteEngine` executes registered rules through ordered phases. This is separate from the integration hooks and is not automatically applied to requests.

## Provider / consumer boundary

- **Provides:** [`PromptManager`](../../include/prompt_engineering/prompt_manager.h)
  manages templates; [`HttpServer`](../server/http_server.cpp) constructs one
  with storage or in-memory fallback. The
  [`integration hooks`](../../include/prompt_engineering/prompt_engineering_integration.h)
  return a context for a host model call and accept its result; their
  [tests](../../tests/test_prompt_engineering_integration.cpp) are callers, not
  proof of automatic production hook invocation. The server
  [API handler](../server/prompt_engineering_api_handler.cpp) also consumes
  injected module objects; its publication through `HttpServer` is not
  established by that handler alone.
- **Consumes:** Integration composes shared manager, optimizer, tracker,
  orchestrator, feedback and version objects; optional detector behavior is
  configured by the host. A storage-backed manager borrows the RocksDB and
  column-family handles. [Build sources](../../cmake/CMakeLists.txt) include
  prompt engineering in the core; the [focused tests](../../tests/prompt_engineering/CMakeLists.txt)
  depend on `themis_core` and `themis_llm`. Build registration is not a test run.
- **Contract:** Borrowed storage must outlive its manager; the integration
  destructor stops its worker, which joins on stop. Missing templates yield an
  empty execution context; persistence can log failure while an in-memory
  operation reports success. Literal context substitution does not escape
  input; the detector is heuristic, not authorization or downstream validation.
  Feedback may retain prompt/response text. Follow individual synchronization
  contracts, not a module-wide thread-safety assumption. The focused rewrite
  test checks interfaces, not rule execution.
- **Target:** Keep host inference and policy separate and use direct typed
  composition; the existing [roadmap](./ROADMAP.md) tracks opt-in rewrite
  integration, failure tests and real-engine performance evidence. Synthetic
  rewrite benchmarks do not establish production latency.

## Failure and concurrency boundaries

Validation results, optional lookups, and rewrite results communicate operation outcomes; callers must inspect them. Persistence failures and provider failures have operation-specific behavior—see [`IMPLEMENTATION.md`](./IMPLEMENTATION.md) and the corresponding headers. Do not infer a module-wide thread-safety guarantee; follow each interface's documented synchronization and lifetime contract.

## Source-traced functional contracts (2026-11-30)

Level1 / SOT: module-behavior; synchronization milestone: `DOC-WEEKLY-2026-49`.
This bounded worktree inspection covers three representative flows, not a runtime
test or release assessment. The developer-wiki snapshot dated
`2026-11-30T19:03:26+00:00` (8126 sources, one changed `STORAGE.md`) does not
attest these sources. The November 1 prompt wiki is secondary context.

### Flow 1 — HTTP template creation, persistence and publication

`HttpServer` constructs the manager and injects it into `PromptApiHandler`;
the template POST/list/GET/PUT dispatch cases actually call that handler
([construction](../server/http_server.cpp#L850),
[injection](../server/http_server.cpp#L1423),
[dispatch](../server/http_server.cpp#L7818)). This is distinct from the separate
`PromptEngineeringApiHandler` and from inference-hook wiring.

- [`createTemplate()`](./prompt_manager.cpp#L86) returns an empty-ID sentinel
  for invalid input. The [HTTP POST](../server/prompt_api_handler.cpp#L70)
  nevertheless returns 201 with that sentinel. Duplicate IDs are more subtle:
  the concurrent-map insertion does not replace an existing value or inspect
  the insertion result, but the subsequent RocksDB `put` writes the supplied
  value and the method returns it. Thus the optimizer's
  [same-ID deployment](./self_improvement_orchestrator.cpp#L664) can leave old
  RAM content while reporting deployment of new content; DB-first reads can
  instead expose the new value. This is not a coherent publication contract.
- [Reads](./prompt_manager.cpp#L125) prefer the DB and fall back to RAM on an
  absent/unparseable record. [Listing](./prompt_manager.cpp#L166) scans DB only
  when configured, skips corrupt records and supplies no completeness status.
  [Updates](./prompt_manager.cpp#L217) require an entry in RAM, so after restart
  a DB-readable template can still be unmodifiable. The constructor does not
  hydrate the map. A copied return value is not a cross-read revision snapshot;
  concurrent-map iteration is not proof of an atomic list snapshot.
- Storage pointers are borrowed. Although the server supplies a dedicated CF
  handle, manager calls use wrapper `put/get/scanPrefix` without that handle;
  the handle is stored but not selected by these calls. Keys are
  `prompt_template:<id>`, with no typed tenant scope in this interface.
  RAM mutation and persistence are separate, and failed writes are only logged.
  Version control likewise [persists version and branch head separately](./prompt_version_control.cpp#L146);
  it does not atomically publish a manager template and history.

Target and acceptance owner: [PRM-FUNC-01](./ROADMAP.md#prm-func-01--coherent-template-publication-p0).

### Flow 2 — Effective prompt, revision identity and completion hooks

[`beforeExecution()`](./prompt_engineering_integration.cpp#L350) reads the
template for `original_prompt`, then
[`enhancePrompt()`](./prompt_engineering_integration.cpp#L710) reads it again.
It serializes non-null JSON context values to strings and renders manager
content even when a latest version exists: latest-version *content* is not used.
The hook does not check `active`, unlike `getPromptWithContext()`. Concurrent
publication can therefore mix original text, rendered text and independently
read history. `ctx.version_id` is the latest head read **before** the new
enhanced-prompt snapshot commit; that commit's ID is discarded. The first call
can have an empty ID despite creating a version. No model/tokenizer identity,
template-version field or effective-prompt digest binds this execution record.

The [manager renderer](./prompt_manager.cpp#L372) and
[multimodal renderer](./prompt_manager.cpp#L471) repeatedly replace in the
evolving string in unordered-map order: inserted `{other_key}` text can be
expanded by a later key, unlike the RAG builder's original-template-only scan.
Missing placeholders remain literal. Images become a textual `[Images]` block,
not typed image payloads. The separate
[`IPromptTemplate` / `PromptContext`](../../include/prompt_engineering/prompt_template_compiler.h#L30)
already supports STRING/LIST/DOCUMENT_CHUNK and missing/type errors, but these
hooks do not use it. Its
[default chunk serialization](./prompt_template_compiler.cpp#L49) drops source
pairs. Neither these slot types nor the flat hook string establish system/user
chat roles; the host must construct the existing inference request explicitly.

[`afterExecution()`](./prompt_engineering_integration.cpp#L430) is `void` and
accepts text, a success boolean and caller latency, not finish reason,
cancellation or partial-output status. It increments counters even for an
unknown/already-completed execution ID. Failure feedback calls an empty
response a possible timeout and any non-empty failure a parse error; provider
error identity is lost. Optional reflection can produce feedback/metrics but
cannot replace the host response through this return type.

Active entries retain complete contexts until completion; there is no timeout,
capacity or cancellation cleanup here. Most hook config reads are unlocked
while `updateConfig()` writes under a mutex; only reflection takes a local
config/pointer snapshot. Shared ownership keeps components alive, not their
per-operation state immutable. Shutdown joins the worker, including any running
optimization callback; its one-second sleep polling is not a callback deadline.
No production `beforeExecution/afterExecution` caller was found in the bounded
`src/**/*.cpp` search; header usage and tests are not host wiring.

Targets: [PRM-FUNC-02](./ROADMAP.md#prm-func-02--effective-prompt-and-revision-binding-p0)
and [PRM-FUNC-04](./ROADMAP.md#prm-func-04--host-completion-and-evidence-p1).

### Flow 3 — RAG formatting, budgeting and actual inference handoff

The real bounded consumers are
[`LlamaWrapper::generateRAG()`](../llm/llama_wrapper.cpp#L1866) and
[`LlamaCppPlugin::generateRAG()`](../llama_cpp/llama_cpp_plugin.cpp#L506):
both call [`prepareRAGRequest()`](../llm/rag_helpers.cpp#L12), then their own
`generate(prepared)`; neither invokes the integration hooks.
The helper composes `RAGContextAssembler` and this module's `RAGPromptBuilder`
directly. It keeps `system_prompt` separate, budgets template/query overhead,
disables partial chunks, rejects non-empty evidence sets that fit no chunk,
checks the final estimated window and clamps output tokens. It returns counts
and a truncation flag, not a structured selected-source/revision/offset map.
This is existing host-side mitigation, not evidence that all builder callers
get token-precise budgeting or that the hooks call an LLM.

The standalone [builder](./rag_prompt_builder.cpp#L59) budgets `std::string`
lengths (bytes for UTF-8), always admits the first chunk even with a zero/smaller
budget, and omits header/footer overhead from selection. Full-prompt assembly
concatenates system/context/question into text; only `build()` scans original
placeholders without reinterpreting inserted values. `chunk_id` survives in
selected chunk objects but is not emitted as a structured source map.
The separate [`ContextWindowBudgetManager`](./context_window_manager.cpp#L63)
and [`RagContextBudgetManager`](./rag_context_budget_manager.cpp#L33) are not
automatically applied by `beforeExecution()` or `RAGPromptBuilder`.
The latter is reservation accounting, not tokenization: handles capture raw
`this` and must die before the manager. `reset()` zeros counters but does not
invalidate callbacks; releasing an old handle after a new allocation can
subtract the new reservation. The header's idle-only reset requirement does
not make outstanding handles no-ops.

Target: [PRM-FUNC-03](./ROADMAP.md#prm-func-03--bounded-context-and-reservation-lifetime-p1).
Retrieval internals and model-generation internals remain outside this review.

## Flat composition target and evidence limits

Keep the existing manager/version store, typed template compiler, context
budget helpers and host `InferenceRequest` as direct collaborators. Define one
immutable per-execution selection/render snapshot at the existing boundary,
not a universal façade/result wrapper, service locator or per-operation layer.
The host owns chat roles, model/tokenizer binding, model invocation and terminal
outcomes; module helpers own deterministic rendering and explicit publication
and reservation semantics. Reuse typed slots where appropriate without
silently switching the legacy rendering grammar.

The [core source list](../../cmake/CMakeLists.txt#L2321) includes these
implementations. [Module tests](../../tests/prompt_engineering/CMakeLists.txt)
glob local test files, link `themis_core`/`themis_llm`, and register the
`prompt_engineering` label. The root
[integration registration](../../tests/CMakeLists.txt#L16659) names
`prompt/test_prompt_engineering_integration.cpp`, absent at inspection; the
actual [root integration source](../../tests/test_prompt_engineering_integration.cpp#L37)
contains skipped legacy lifecycle/version tests alongside newer detector tests.
Resolve the registration/profile mapping before claiming hook coverage.
[`LlmInferenceRolesFocusedTests`](../../tests/CMakeLists.txt#L15284) names an
existing [source](../../tests/llm/test_llm_inference_roles.cpp#L172), but its
prompt test stops after `beforeExecution()`. Its real-model test is separate
and can skip without a model or stable output; it is not prompt-to-host E2E proof.
[RCB tests](../../tests/test_prompt_engineering_v190.cpp#L108) release handles
before reset and do not cover the stale-handle sequence above.

Performance risks are source-observed, not measured: repeated DB/template
reads and per-execution full-string version commits, retained active contexts,
repeated substitution/copying, sorting/copying RAG candidates, and synchronous
completion-triggered optimization/reflection. Preserve historical gates;
measure named paths and workload sizes before setting latency budgets.

## Integration references

- Public interfaces and exact declarations: [`../../include/prompt_engineering/README.md`](../../include/prompt_engineering/README.md)
- Hook sequence and error guidance: [`API.md`](./API.md)
- Persistence, rewrite, and test boundaries: [`IMPLEMENTATION.md`](./IMPLEMENTATION.md)
- Operational responsibilities: [`OPERATIONS.md`](./OPERATIONS.md)
