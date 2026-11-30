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

## Integration references

- Public interfaces and exact declarations: [`../../include/prompt_engineering/README.md`](../../include/prompt_engineering/README.md)
- Hook sequence and error guidance: [`API.md`](./API.md)
- Persistence, rewrite, and test boundaries: [`IMPLEMENTATION.md`](./IMPLEMENTATION.md)
- Operational responsibilities: [`OPERATIONS.md`](./OPERATIONS.md)
