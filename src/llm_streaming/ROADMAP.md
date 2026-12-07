---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-07"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Streaming Module Roadmap

> Research and source review date: 2026-11-06. This is a module-level proposal,
> not a release commitment. The root roadmap currently identifies v2.4.0-alpha;
> `VERSIONING.md` identifies v2.5.0 as the next planned minor. No v3.0.0
> milestone or llm_streaming release commitment was found in the canonical
> release sources reviewed.

## Current Status

`src/llm_streaming/` is documentation-only (plus `.gitkeep`), not a runtime
implementation. The actual code is split across the `llm` and `server`
subsystems:

- `StreamingHandler` in `include/llm/streaming_handler.h` and
  `src/llm/streaming_handler.cpp` formats SSE/HTTP chunk strings and adapts a
  token callback to a caller-provided sink. Its atomic counter allocates
  indices, but does not serialize concurrent sink calls or guarantee delivery
  order.
- `GET /api/v1/llm/stream` and OpenAI-compatible `POST /v1/chat/completions`
  with `stream: true` accumulate at most 1 MiB of SSE output and return a
  complete `http::string_body`; neither writes events incrementally. Query
  targets are matched to the GET route. Invalid query syntax or `max_tokens`
  values are rejected. Provider failure and output overflow return HTTP 502
  without publishing a success terminal event or partial buffered body. The GET
  handler does not use `StreamingHandler`.
- `tests/llm/test_streaming_handler.cpp` directly tests helper formatting and
  sequential callback use. The module stress test, integration soak, and
  dedicated benchmark use separate in-process stubs, not the helper, HTTP
  routes, or model backends. The existing route test covers unauthenticated
  cases, not successful authenticated generation and delivery.
- No source-backed guarantee for stream cancellation, disconnect propagation,
  bounded buffering/backpressure, stream-specific metrics, or deployment limits
  was found.

**Maturity assessment (planning estimate, not an official project score):**
early/experimental, approximately 1/5 for production streaming. There is useful
formatting code and buffered route functionality, but the streaming runtime
contract and end-to-end evidence are missing. Stub test throughput and benchmark
labels are not runtime performance evidence.

### Code and measurement evidence

| Repository source | Observation used in this roadmap |
|---|---|
| [`include/llm/streaming_handler.h`](../../include/llm/streaming_handler.h), [`src/llm/streaming_handler.cpp`](../../src/llm/streaming_handler.cpp) | Formatting helpers and callback adapter; shared atomic index does not serialize sink calls. |
| [`src/server/llm_api_handler.cpp`](../../src/server/llm_api_handler.cpp), [`src/llm/embedded_llm.cpp`](../../src/llm/embedded_llm.cpp) | GET and OpenAI-compatible routes collect SSE data and return complete `string_body` responses. |
| [`tests/llm/test_streaming_handler.cpp`](../../tests/llm/test_streaming_handler.cpp) | Direct formatting and sequential callback tests; no route transport or concurrent sink-order proof. |
| [`tests/llm/test_llm_aql_explain_stream_api.cpp`](../../tests/llm/test_llm_aql_explain_stream_api.cpp) | Route/auth failure cases; no successful authenticated stream-delivery path. |
| [`tests/llm_streaming/CMakeLists.txt`](../../tests/llm_streaming/CMakeLists.txt), [`test_llm_streaming_highcardinality_stress.cpp`](../../tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp) | Local stub stress target, stress tier, 300-second timeout; does not link the `llm` implementation. |
| [`tests/integration/test_llm_streaming_soak.cpp`](../../tests/integration/test_llm_streaming_soak.cpp) | Stub-only soak; CI uses a reduced duration, not a production route/backend. |
| [`benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp`](../../benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp) | Stub operations with descriptive labels; no executable threshold assertions or route measurements. |

### Research and state-of-the-art findings

| Finding | Evidence | Relevance and limit |
|---|---|---|
| KV-cache allocation and sharing constrain LLM serving batch size and throughput. | Kwon et al., *Efficient Memory Management for Large Language Model Serving with PagedAttention*, SOSP 2023, [arXiv:2309.06180](https://arxiv.org/abs/2309.06180); repository synthesis in [`research/LLM_PROCESSING_OPTIMIZATION_PATTERNS.md`](../../research/LLM_PROCESSING_OPTIMIZATION_PATTERNS.md) and implementation mapping in [`research/implementation_influence/by_module.md`](../../research/implementation_influence/by_module.md). | v3.0.0 should integrate with the selected inference backend's cache/scheduling facilities rather than build a competing cache manager in this documentation-only module. This paper does not benchmark ThemisDB. |
| Prefill and decode have different compute/latency profiles; chunked prefill and scheduling can improve throughput under latency constraints. | Agrawal et al., *Taming Throughput-Latency Tradeoff in LLM Inference with Sarathi-Serve*, 2024, [arXiv:2403.02310](https://arxiv.org/abs/2403.02310); repository synthesis and experimental caveats in [`research/LLM_PROCESSING_OPTIMIZATION_PATTERNS.md`](../../research/LLM_PROCESSING_OPTIMIZATION_PATTERNS.md). | Measure TTFT, inter-token latency, and throughput jointly at realistic concurrency; do not adopt the paper's hardware-specific gains as ThemisDB targets. |
| SSE has a defined `text/event-stream` format, event parsing, and reconnection/`Last-Event-ID` behavior. | [WHATWG HTML Living Standard, Server-sent events](https://html.spec.whatwg.org/multipage/server-sent-events.html). | Wire compatibility, terminal events, and reconnect semantics must be explicit. Reconnect/replay is not implied by the current ThemisDB code and needs a product decision. |
| Generative-AI risk management calls for lifecycle governance and risk identification, measurement, and management. | NIST, *AI RMF Generative AI Profile*, NIST AI 600-1 (2024), [DOI:10.6028/NIST.AI.600-1](https://doi.org/10.6028/NIST.AI.600-1). | Apply data minimization, traceable risk controls, and operational monitoring to stream logs and errors; it is a risk framework, not a streaming implementation specification. |
| Load generators can bottleneck and bias serving latency/throughput measurements under concurrency. | Chandrasekar and Kramberger, *Identifying and Mitigating Systemic Measurement Bias in Production LLM Inference Benchmarks*, 2026 preprint, [arXiv:2605.24217](https://arxiv.org/abs/2605.24217). | Keep client-side queueing/load-generator utilization visible and validate the harness before setting release gates. This is a recent preprint, not a peer-reviewed result. |

These findings support a staged, measurement-led plan, not a claim that one
transport or serving architecture is already selected. External serving
benchmarks are backend-, model-, and hardware-dependent; establish a ThemisDB
baseline before adopting numeric SLOs.

### Evidence-based gap analysis

| Focus | Current evidence | Gap and planned response |
|---|---|---|
| Performance and scaling | Routes buffer a complete response; module benchmark measures local stub operations and prints labels, not enforced gates. | Measure real route TTFT/ITL, throughput, tail latency, memory, and concurrency first (v2.5.0); only then decide on backend scheduling or cache integration (v3.0.0). |
| Use cases and usability | Two SSE-shaped HTTP APIs exist, but successful authenticated end-to-end delivery is not covered. | Define client/product contract, document buffered versus incremental behavior, and test clients against terminal/error events before expanding protocols. |
| Security and resilience | Direct helper tests include JSON escaping; route-level success, disconnect, cancellation, overload, resource bounds, and log-redaction evidence is absent. | Add boundary tests and explicit request/resource budgets; exercise client disconnect, overload, and cleanup at the actual transport boundary. |
| Governance and maintainability | Helper is separate from route; callbacks have no stated concurrency/order guarantee; stub fixtures duplicate modeled behavior. | Assign ownership, state API and failure contracts, keep synthetic results labelled, and require evidence links and human approval for SLOs and protocol changes. |
| Architecture and operations | No verified stream lifecycle/metrics/configuration/runbook; current API is buffered. | Establish production diagnostics, capacity limits, cancellation/timeout behavior, and operator procedures before any readiness claim. |

## In Progress / Planned

- [x] Trace helper, HTTP routes, callback path, and current buffering behavior.
- [x] Separate direct helper evidence from stub stress/soak/benchmark results.
- [ ] Resolve the buffered-versus-incremental delivery decision with the API
      owner and product owner before committing to transport work.
- [~] Define callback ordering, ownership, terminal/error semantics, timeout,
      cancellation, and per-request resource limits. A 1 MiB response limit,
      strict input validation, bounded single-terminal behavior, and fail-safe
      provider failure are implemented; disconnect cancellation remains open.
- [ ] Deliver route-level correctness and security evidence in the v2.5.0 plan.
- [ ] Treat v3.0.0 serving scale-out and any incompatible contract as strategic,
      contingent work; it is not approved by this roadmap.

The concise source audit and actionable gap register are maintained in
[AUDIT.md](AUDIT.md) and [MODULE_GAPS.md](MODULE_GAPS.md); measurement
posture is maintained in [PERFORMANCE_EXPECTATIONS.md](PERFORMANCE_EXPECTATIONS.md).
This cross-linking does not close any production-readiness gate.

## Bounded functional contract packets

Source review: **2026-11-30**; level1, SOT **module-behavior / api-contract**
(build-test for registration). Milestone: `DOC-WEEKLY-2026-49`, not a release
commitment. These four **OPEN** packets refine existing Waves 1–2 callback,
terminal/error and real-route tasks below; they do not add another buffering,
route, security or benchmark program. Historical waves, phases and gates remain
open. See [the three traced flows](ARCHITECTURE.md#source-traced-event-contracts-2026-11-30).
No runtime source belongs in this documentation-only directory.

### STREAM-FUNC-01 — Truthful provider outcome and terminal contract

**Priority / status:** P0 / OPEN. **Owner:** server response handling with llm
provider-outcome ownership; retain the existing Wave 2 GET dispatch prerequisite.

**Observed vs target:** GET loses status through a `.text`-only API; OpenAI
discards the plugin response entirely. Nonthrowing `success=false` can become
done/`"stop"` plus HTTP 200. GET retains partial buffered events on a thrown
standard exception; OpenAI discards them for JSON 500 (429 for admission).
Target: inspect the existing typed result and distinguish failed, partial and
successful completion, without promising that buffered partials were delivered.
Native return-status correction is shared with `llm` INF-C2, not duplicated.
**2026-12-01 update:** `EmbeddedLLM::generateStreaming` now throws on a
provider-declared failure and avoids re-emitting returned text after callback
deltas. Both server routes inspect failure, reject limit overflow, discard
buffered partial output, and return HTTP 502 without success framing.

**Exact affected files / evidence:**
[`src/server/llm_api_handler.cpp:921–963,2443–2489`](../server/llm_api_handler.cpp#L2443-L2489),
[`src/llm/embedded_llm.cpp:301–324,360–438`](../llm/embedded_llm.cpp#L301-L438),
[`include/llm/embedded_llm.h`](../../include/llm/embedded_llm.h),
[`src/llm/embedded_llm_stub.cpp:266–277`](../llm/embedded_llm_stub.cpp#L266-L277),
[`src/llama_cpp/llama_cpp_plugin.cpp:347–398`](../llama_cpp/llama_cpp_plugin.cpp#L347-L398),
[`src/llm/llama_wrapper.cpp:3339–3393`](../llm/llama_wrapper.cpp#L3339-L3393);
tests: `tests/llm/test_llm_aql_explain_stream_api.cpp`,
`tests/llm/test_openai_compat_adapter.cpp`.

**What / validation:** extend the existing route tests through `handleRequest`
and the selected real provider seam; parse the returned SSE body as a consumer,
not substring/log matching. Do not add a local replacement streaming runtime.

- [~] Assert status/content type and one terminal outcome for empty success,
      nonempty success, returned failure, provider throw, admission rejection,
      and failure after callbacks `"A"`, `"B"`. No failed case may be labelled
      successful `"stop"`/done; assert retained versus discarded partials exactly.
      Focused tests now cover nonempty success, provider-declared failure,
      admission rejection, and exactly-once deltas; remaining empty/error/callback
      combinations require follow-up route coverage.
- [~] For buffered output distinguish accumulated from consumer-delivered
      bytes. If partials are returned, parsed text is exactly `"AB"` followed
      by one failure outcome, never success; if discarded, assert JSON error
      and zero SSE delivery. Preserve provider error/partial status either way.
      The handlers now discard buffered partials on failure and return JSON 502;
      focused test coverage verifies the non-delivery case.
- [ ] Parse event order and reject data after the terminal outcome. For OpenAI,
      one terminal outcome means one final status chunk plus exactly one
      `[DONE]` framing sentinel, not two completion outcomes.
- [ ] Exercise authenticated query dispatch using the existing Wave 2 task;
      prove actual host delegation/publication before claiming network coverage.
      Keep nonnative duplicate-done behavior as a regression case, not a
      legitimized fallback. Run the existing focused route/adapter targets in
      the selected build and record backend and evidence separately.

### STREAM-FUNC-02 — Exactly-once text and correlated completion fields

**Priority / status:** P0 / OPEN. **Owner:** llm bridge callbacks and server's
OpenAI adapter. Refines Wave 1 wire fields and Wave 2 backend-difference tests.

**Observed vs target:** native regular callbacks are pieces; both EmbeddedLLM
and LlamaCppPlugin bridges can emit the whole returned text after the bridge
has already streamed. OpenAI relabels every string as `delta.content`, retains
the requested model, hardcodes final `"stop"` and emits no usage. Target:
explicit delta-only callback semantics with one emission owner and truthful
effective model/finish/usage status; unavailable fields stay explicitly
unavailable, not invented or inferred from strings.

**Exact affected files / evidence:**
[`src/llm/embedded_llm.cpp:383–400`](../llm/embedded_llm.cpp#L383-L400),
[`src/llm/embedded_llm_stub.cpp:338–363`](../llm/embedded_llm_stub.cpp#L338-L363),
[`src/llama_cpp/llama_cpp_plugin.cpp:402–439`](../llama_cpp/llama_cpp_plugin.cpp#L402-L439),
[`include/llm/llm_plugin_interface.h:195–196,269–309`](../../include/llm/llm_plugin_interface.h#L269-L309),
[`src/server/llm_api_handler.cpp:2411–2489`](../server/llm_api_handler.cpp#L2411-L2489),
[`include/llm/openai_compat_adapter.h`](../../include/llm/openai_compat_adapter.h),
[`src/llm/openai_compat_adapter.cpp:285–355`](../llm/openai_compat_adapter.cpp#L285-L355);
tests: `tests/llm/test_openai_compat_adapter.cpp`.

- [ ] Through actual bridge/handler code, emit `"A"`, `"B"` then return `"AB"`;
      parse SSE and reconstruct exactly `"AB"`, never `"ABAB"`. Test zero
      callbacks with full result, empty pieces, partial failure and explicit
      unsupported cumulative-output behavior. Do not silently guess text mode.
- [ ] Assert stable completion ID/timestamp, effective versus requested model,
      correct schema and JSON escaping. Treat OpenAI choice index 0 as a choice,
      not token order; helper JSON `id` is not an SSE replay ID.
- [ ] Assert exactly one terminal outcome in consumer order, truthful
      stop/limit/failure distinction when provided, and reported usage or
      explicitly unsupported usage. Coordinate provider finish information
      with existing INF-C2 rather than fabricate it in the server formatter.

**Validation:** extend `LlmOpenAICompatAdapterFocusedTests` to parse complete
`handleRequest()` responses from the production bridge path; direct formatter
unit assertions alone do not close this packet. Record selected backend.

### STREAM-FUNC-03 — UTF-8 and parseable event payloads

**Priority / status:** P1 / OPEN. **Owner:** llm text-piece boundary plus existing
formatters. Refines Wave 1 encoding and Wave 2 SSE framing/error cases.

**Observed vs target:** single-token detokenization copies bytes from a fixed
256-byte buffer only for lengths 1..255; no UTF-8 carry exists. Strict JSON
`dump()` can throw on a split character and the native callback catch continues,
losing the event. The helper escapes controls but passes non-control bytes;
nonnative done formatting interpolates request IDs without JSON escaping.
Target: lossless valid UTF-8 text across pieces, or an explicit failed outcome,
never silent loss or malformed SSE/JSON. Do not rewrite the entire tokenizer.

**Exact affected files / evidence:**
[`src/llm/llama_wrapper.cpp:2458–2489,2700–2712,3359–3366`](../llm/llama_wrapper.cpp#L2458-L2489),
[`src/llm/streaming_handler.cpp:31–89`](../llm/streaming_handler.cpp#L31-L89),
[`src/llm/openai_compat_adapter.cpp:285–345`](../llm/openai_compat_adapter.cpp#L285-L345),
[`src/llm/embedded_llm_stub.cpp:266–277`](../llm/embedded_llm_stub.cpp#L266-L277);
tests: `tests/llm/test_streaming_handler.cpp`,
`tests/llm/test_openai_compat_adapter.cpp`.

- [ ] Feed split UTF-8 (including a four-byte character), quote/backslash,
      newline/NUL/control bytes and escaped request IDs through actual
      callback/formatter consumers; parse SSE and then JSON, reconstructing
      original valid text with no injected events.
- [ ] Test malformed/truncated UTF-8 and token-piece lengths at 255/256/257
      through the owning conversion seam; require explicit failure or lossless
      resizing, not silently empty/truncated pieces. Bound any UTF-8 carry to
      an incomplete code point and handle it at finalization.
- [ ] Verify deterministic event order and one terminal outcome on encoding
      failure after valid partial text; do not close from ASCII substring tests.

**Validation:** extend `LlmStreamingHandlerFocusedTests` and
`LlmOpenAICompatAdapterFocusedTests`; model-backed split-piece behavior remains
separate evidence, not supplied by a new stub implementation.

### STREAM-FUNC-04 — Sink failure, callback lifetime and bounded accumulation

**Priority / status:** P1 / OPEN. **Owner:** llm callback invocation and server
consumer lifetime. Refines existing callback/slow-consumer tests, not a new
queue, facade, scheduler or broad transport redesign.

**Observed vs target:** helper sink exceptions propagate after allocating an
index; bridge retries up to three times can duplicate an accepted event;
native standard callback exceptions are logged and generation continues.
EmbeddedLLM calls its bridge and sink while holding `callback_mutex_`; reentry
to lock-taking APIs can deadlock. Server lambdas borrow stack body/IDs, with no
established asynchronous drain contract. Body `reserve(64 KiB)` is not a cap.
Target: explicit synchronous callback quiescence or owned drain, consumer-order
semantics, non-replayed failure, and a server-owned response-byte ceiling
because arbitrary bridge callbacks can outgrow token-count limits.

**Exact affected files / evidence:**
[`include/llm/streaming_handler.h`](../../include/llm/streaming_handler.h),
[`src/llm/streaming_handler.cpp:121–138`](../llm/streaming_handler.cpp#L121-L138),
[`src/llm/embedded_llm.cpp:383–407`](../llm/embedded_llm.cpp#L383-L407),
[`src/llm/embedded_llm_stub.cpp:338–377`](../llm/embedded_llm_stub.cpp#L338-L377),
[`src/llama_cpp/llama_cpp_plugin.cpp:301–322`](../llama_cpp/llama_cpp_plugin.cpp#L301-L322),
[`src/llm/llama_wrapper.cpp:3359–3366`](../llm/llama_wrapper.cpp#L3359-L3366),
[`src/server/llm_api_handler.cpp:921–937,2443–2472`](../server/llm_api_handler.cpp#L921-L937);
tests: `tests/llm/test_streaming_handler.cpp`,
`tests/llm/test_openai_compat_adapter.cpp`.

- [ ] Deterministically test throw-before-accept, accept-then-throw,
      `bad_alloc`, callback copies, concurrent calls and reentrant sink.
      Parse actual received events; no replay/duplicate, hidden success or
      indefinite lock wait. State whether concurrent/reentrant invocation is
      supported or explicitly rejected; atomics alone are not serialization.
- [ ] Test sink-owner abandonment and provider return/throw with callbacks
      drained; no callback may access destroyed response state or emit after
      the sole terminal outcome. Use barriers, not sleep-based order assertions.
- [ ] Test response byte ceiling at limit-1/limit/limit+1 with repeated and
      oversized callback values, including escaping expansion; terminate with
      explicit failed/partial status and bounded retained bytes. Do not infer
      backpressure or disconnect cancellation from this buffered-mode bound.

**Validation:** extend the existing focused helper/adapter consumer tests with
bounded completion and sanitizer checks where available; record actual provider
behavior, separate from the local stress/soak fixtures.

## Versioned Wave Plan

Effort estimates are planning ranges in person-weeks for implementation and
focused validation, assuming one experienced C++/server engineer plus part-time
test, security, and operations review. They exclude inference-engine vendor
changes, hardware procurement, and release-wide qualification. Re-estimate
after Wave 1; release owners must confirm inclusion in their release plan.

### v2.5.0 — correctness, contract, and evidence (proposed next-minor scope)

#### Wave 1 — Contract and product decision (Priority: P0; estimate: 1–2 person-weeks)

- **Goal:** define whether current buffered responses satisfy the product use
  case or true incremental delivery is required; make the existing observable
  contract testable.
- **Tasks:**
  - [ ] Document route ownership, authentication, input limits, content type,
        framing, request IDs, terminal/error behavior, and callback
        concurrency/order. (Target: v2.5.0)
  - [ ] Agree on buffered/incremental behavior, supported clients, timeout and
        cancellation semantics, and whether reconnect/replay is required.
        (Target: v2.5.0)
  - [ ] Define benchmark workload, reference hardware/backend, and provisional
        latency/throughput/resource SLOs from a measured baseline; do not reuse
        the stub labels as targets. (Target: v2.5.0)
- **Dependencies:** product/API owner, `LLMApiHandler` owner, deployment profile.
- **Risks / trade-offs:** choosing incremental delivery expands transport
  lifecycle and disconnect complexity; retaining full buffering is simpler but
  has memory and time-to-first-byte costs. Missing owner decisions block Wave 2
  feature selection.
- **Success metrics:** signed-off contract covers both streaming routes and all
  terminal/error cases; benchmark records model/backend, hardware, prompt/output
  distributions, concurrency, and baseline TTFT, ITL, p95/p99 latency,
  throughput, and peak memory.
- **Validation:** API/architecture review against current source; capture
  baseline using an independent load client and report client saturation and
  queueing separately.

#### Wave 2 — Route correctness and bounded transport (Priority: P0; estimate: 3–6 person-weeks)

- **Goal:** make the selected v2.5.0 transport semantics correct and prove them
  through the real request-to-response path.
- **Tasks:**
  - [ ] Add authenticated success-path integration tests for GET and
        OpenAI-compatible POST, including SSE framing, empty/terminal/error
        cases, backend/stub differences, and response headers. (Target: v2.5.0)
  - [ ] Fix direct GET dispatch to match the path separately from its query
        while preserving the original target for prompt parsing and JWT checks.
        Test authenticated `?prompt=...`, missing/invalid prompt, unknown path
        and unauthorized query-bearing requests through `handleRequest()`;
        ensure none bypasses authentication. Source:
        [`llm_api_handler.cpp`](../server/llm_api_handler.cpp),
        [`test_llm_aql_explain_stream_api.cpp`](../../tests/llm/test_llm_aql_explain_stream_api.cpp).
        (Target: v2.5.0 proposal; server-owned implementation.)
  - [ ] If incremental delivery is required, implement it in the server-owned
        transport path with bounded buffering, ordered writes, explicit
        backpressure, and disconnect-to-inference cancellation; do not merely
        expose the formatting helper as a runtime. Otherwise, explicitly retain
        and test bounded buffered behavior. (Target: v2.5.0)
  - [ ] Test helper callback copies, concurrent invocation, sink failure, and
        deterministic ordering only if ordering is part of the accepted
        contract. (Target: v2.5.0)
- **Dependencies:** Wave 1 contract and transport decision; existing inference
  callback/cancellation facilities must be verified before reuse.
- **Risks / trade-offs:** an unbounded queue can exhaust memory; blocking
  inference callbacks can reduce throughput; cancellation may not be supported
  by every backend. Do not promise uniform semantics where an engine cannot
  provide them.
- **Success metrics:** all agreed route contract cases pass; no unbounded
  response accumulation in incremental mode; every stream terminates exactly
  once as complete, failed, timed out, or cancelled; no post-disconnect
  inference remains past the agreed cancellation bound.
- **Validation:** focused helper unit tests; authenticated server integration
  tests against deterministic stub and at least one supported real backend;
  concurrent producer/slow-consumer and disconnect tests under sanitizers where
  available.

#### Wave 3 — Security, resilience, and operations (Priority: P1; estimate: 2–4 person-weeks)

- **Goal:** establish bounded, observable, privacy-conscious runtime behavior.
- **Tasks:**
  - [ ] Enforce/document per-request token, duration, and in-flight stream
        limits; test overload and cleanup on timeout, client disconnect,
        inference error, and server shutdown. (Target: v2.5.0)
  - [ ] Add low-cardinality metrics for active streams, time-to-first-event,
        inter-token latency, completion/error/cancellation counts, and bytes;
        exclude prompts, tokens, credentials, and raw request IDs from metric
        labels. (Target: v2.5.0)
  - [ ] Review authentication/authorization, output encoding, error disclosure,
        and log redaction at both route boundaries; add regression tests for
        sensitive-data leakage. (Target: v2.5.0)
  - [ ] Publish verified configuration and operator guidance for limits,
        timeouts, dashboards, and failure diagnosis. (Target: v2.5.0)
- **Dependencies:** Wave 2 transport and lifecycle contract; metrics/logging
  conventions of the server.
- **Risks / trade-offs:** aggressive limits can reject long generations; high
  cardinality or content-bearing telemetry can leak data and overload metrics
  storage.
- **Success metrics:** all configured limits have boundary tests; no leaked
  stream resources after each injected failure; metrics distinguish outcomes
  without content or unbounded labels; operators can diagnose a failed stream
  using documented non-sensitive identifiers.
- **Validation:** abuse/overload tests, cancellation and shutdown tests,
  security review, privacy/log inspection, and runbook walkthrough.

#### Wave 4 — Representative performance gates and v2.5.0 acceptance (Priority: P1; estimate: 1–3 person-weeks)

- **Goal:** replace stub claims with reproducible end-to-end evidence and
  version-scoped acceptance.
- **Tasks:**
  - [ ] Add a route/backend benchmark with realistic prompt/output lengths,
        concurrency steps, slow clients, and sustained load; record TTFT, ITL,
        p50/p95/p99 latency, completed requests/tokens per second, errors,
        cancellation, and peak memory. (Target: v2.5.0)
  - [ ] Set final SLOs only after comparison to the Wave 1 baseline and a
        representative deployment profile; archive raw results and exact
        hardware/model/backend/configuration. (Target: v2.5.0)
  - [ ] Keep stub stress/soak results explicitly labelled as unit-model tests;
        make any release benchmark gate fail on threshold violations rather
        than printing a threshold label. (Target: v2.5.0)
- **Dependencies:** Waves 1–3; reproducible backend and reference hardware.
- **Risks / trade-offs:** results do not generalize across models or hardware;
  noisy load clients can distort tail-latency numbers.
- **Success metrics:** repeated runs reproduce p95/p99 and throughput within
  the agreed variance; accepted workloads meet owner-approved SLOs without
  memory growth or resource leaks; release evidence is attributable and
  reviewable.
- **Validation:** benchmark-harness self-test, repeated baseline/current runs,
  load-generator saturation check, soak run, and release-owner sign-off.

### v3.0.0 — scalable serving architecture (strategic, contingent scope)

#### Wave 5 — Multi-tenant lifecycle and resource control (Priority: P1; estimate: 4–8 person-weeks)

- **Goal:** design a scalable stream lifecycle and admission policy only if
  measured v2.5.0 workloads show single-request/resource controls are
  insufficient.
- **Tasks:**
  - [ ] Specify stream state transitions, identity/tenant isolation, quotas,
        fair admission, cancellation ownership, bounded queues, and shutdown
        behavior. (Target: v3.0.0)
  - [ ] Prototype and test fairness, overload shedding, and bounded memory
        across slow and fast consumers; avoid implementing a second scheduler
        unless the inference backend cannot provide the required behavior.
        (Target: v3.0.0)
  - [ ] Define restart/retry/reconnect semantics and whether resumable streams
        are needed; do not imply replay from SSE support alone. (Target: v3.0.0)
- **Dependencies:** v2.5.0 route evidence and workload/SLO data; inference
  backend capability review.
- **Risks / trade-offs:** fairness and queueing policy can worsen single-user
  latency; tenant state and replay increase privacy, consistency, and resource
  costs.
- **Success metrics:** at the approved concurrency/tenant profile, memory and
  in-flight work remain within configured bounds; no cross-tenant delivery;
  overload outcomes are deterministic; p95/p99 latency and fairness meet
  explicitly approved SLOs.
- **Validation:** multi-tenant stress, noisy-neighbor, slow-consumer, restart,
  cancellation, and soak tests using production-path components.

#### Wave 6 — Inference-engine scheduling and scale integration (Priority: P2; estimate: 4–8 person-weeks)

- **Goal:** improve serving capacity through backend-native scheduling and
  memory management where measurement shows a bottleneck.
- **Tasks:**
  - [ ] Profile prefill/decode, queue wait, KV-cache use, and stream transport
        separately; select backend-native continuous batching, chunked prefill,
        or cache sharing only when supported and beneficial for the target
        workload. (Target: v3.0.0)
  - [ ] Define backend adapter capability contracts for incremental tokens,
        cancellation, deadlines, batching, and resource reporting; specify
        behavior for backends lacking a capability. (Target: v3.0.0)
  - [ ] Compare candidate scheduler/backend against v2.5.0 with the same model,
        workload, hardware, quality settings, and latency SLO. (Target: v3.0.0)
- **Dependencies:** Waves 4–5; inference provider support and representative
  accelerator/backend availability.
- **Risks / trade-offs:** engine-specific optimization can increase
  portability/maintenance burden; prefill/decode scheduling trades throughput
  against first-token and tail latency.
- **Success metrics:** measured improvement in accepted throughput or capacity
  at unchanged approved p95/p99 and output correctness; no regression beyond
  the agreed compatibility envelope; memory/cache utilization reported for
  each backend.
- **Validation:** backend parity tests, mixed prompt/output workloads,
  concurrency sweeps, output-equivalence checks, and representative-hardware
  benchmarks. Research paper speedups are not acceptance targets.

#### Wave 7 — Protocol/API evolution and strategic qualification (Priority: P2; estimate: 3–6 person-weeks)

- **Goal:** consolidate the mature streaming contract and qualify compatibility,
  deployment, and governance for v3.0.0.
- **Tasks:**
  - [ ] Decide whether to retain current endpoint semantics or introduce a
        versioned protocol/API; publish migration guidance and deprecation
        windows before any incompatible change. (Target: v3.0.0)
  - [ ] Verify standards-conformant SSE framing, event IDs and retry behavior
        where supported, intermediary/proxy behavior, TLS/auth policy, and
        client disconnect propagation. (Target: v3.0.0)
  - [ ] Complete capacity model, dashboards, alerts, runbooks, compliance
        evidence, and human architecture/security approval; keep content out of
        logs and traces unless an approved data policy explicitly allows it.
        (Target: v3.0.0)
- **Dependencies:** Waves 5–6; root release/version governance and API-owner
  approval. Any major-version contract change must follow `VERSIONING.md`.
- **Risks / trade-offs:** an API/protocol change imposes migration costs;
  compliance controls and retained diagnostics can conflict with privacy and
  debugging needs.
- **Success metrics:** compatibility suite passes for supported clients and
  proxy profiles; migration and rollback procedures are exercised; security,
  operations, and API owners sign off; capacity/SLO evidence is traceable.
- **Validation:** protocol conformance tests, compatibility/migration tests,
  deployment failure drills, final security/privacy review, and release
  readiness review.

## Implementation Phases

These mandatory delivery phases map to the versioned waves above. Completion
does not imply a release commitment or readiness sign-off.

### Phase 1: Design / API contract

- [ ] Wave 1: settle buffering versus incremental delivery, route behavior,
      callback ordering, lifecycle, supported clients, and owner-approved
      workload/SLO. (Target: v2.5.0)
- [ ] Wave 5: define multi-tenant and resource-control requirements from
      measured v2.5.0 evidence before choosing a v3 architecture.
      (Target: v3.0.0)

### Phase 2: Core implementation

- [ ] Wave 2: implement only the agreed route contract in the server-owned
      path; use bounded buffering and explicit cancellation/backpressure if
      incremental delivery is selected. (Target: v2.5.0)
- [ ] Waves 5–6: integrate backend-native scheduling/resource capabilities
      where the measured workload justifies them. (Target: v3.0.0)

### Phase 3: Error handling and edge cases

- [ ] Waves 2–3: handle disconnect, timeout, overload, sink/backend failure,
      shutdown, terminal events, and resource cleanup at the real runtime
      boundary. (Target: v2.5.0)
- [ ] Wave 5: test tenant isolation, fairness, and overload behavior.
      (Target: v3.0.0)

### Phase 4: Tests

- [ ] Waves 2–4: add real route integration, helper concurrency-contract,
      failure, load, and soak coverage; keep stub-only evidence distinct.
      (Target: v2.5.0)
- [ ] Waves 5–7: add multi-tenant, backend parity, protocol compatibility,
      migration, and deployment failure tests. (Target: v3.0.0)

### Phase 5: Performance / hardening

- [ ] Wave 4: measure end-to-end latency/throughput/resource KPIs, validate
      load-generator capacity, and set release thresholds from agreed workload
      and representative hardware. (Target: v2.5.0)
- [ ] Waves 5–6: evaluate scalability and scheduler trade-offs against the
      same model/workload and approved SLOs. (Target: v3.0.0)

### Phase 6: Documentation & acceptance

- [ ] Waves 3–4: synchronize API, security, metrics, and operator docs with
      tested behavior; obtain v2.5.0 API/security/operations acceptance.
      (Target: v2.5.0)
- [ ] Wave 7: publish any migration guidance and complete v3.0.0 human
      architecture/security/release approval. (Target: v3.0.0)

## KPIs and Measurement Protocol

Report all applicable metrics by model/backend and workload profile, at
concurrency steps including idle/single-client, expected production load, and
overload. Include prompt/output token distributions, warm/cold state,
authentication, client/network profile, hardware, software revision, and
configuration. Report client-side queueing and load-generator saturation
separately so the load tool is not mistaken for server latency.

| KPI | Measurement | Proposed acceptance rule |
|---|---|---|
| Time to first event (TTFT) | Request start to first complete SSE event; p50/p95/p99. | Wave 1 owners approve profile-specific SLO after baseline; v2.5 gate compares the same route/backend/workload. |
| Inter-token latency (ITL) and tail latency | Per-token interval plus end-to-end p50/p95/p99. | Meet approved latency SLO at expected concurrency; report overload separately. |
| Throughput and success | Completed requests/s and generated tokens/s, with success/error/cancel/timeout rates. | Meet approved capacity target with no silent loss; all terminal outcomes accounted for. |
| Resource bounds | Peak RSS and active streams/bytes per stream; queue high-water mark where applicable. | Stay within configured admission and buffering limits, with no monotonic leak during soak. |
| Cancellation and cleanup | Disconnect/timeout to generation stop and resource release. | Meet the Wave 1 cancellation bound; zero retained stream resources after test cleanup. |
| Fairness/isolation (v3) | Per-tenant latency, admitted capacity, and cross-tenant delivery checks. | Meet approved fairness envelope and zero cross-tenant delivery. |
| Reproducibility | Variance across repeated same-profile runs and harness utilization. | Report run-to-run variance and demonstrate the load client is not saturated before adopting thresholds. |

Numeric SLOs remain **open** until workload owner, model/backend, and reference
hardware are selected. Values in the current stub benchmark and soak sources
are not carried forward as production targets.

## Risks, Trade-offs, and Open Assumptions

1. **Buffered response vs. incremental delivery:** buffered mode has simpler
   lifecycle but holds the completed response in memory and delays delivery;
   incremental mode improves time-to-first-byte but requires explicit write
   ordering, backpressure, cancellation, and cleanup.
2. **Backend limitations:** callback cancellation/deadlines and token
   granularity differ by backend. The roadmap assumes no common capability
   until proven by adapter-level tests.
3. **Performance portability:** published serving gains depend on model,
   accelerator, scheduler, and request mix; they justify measurement, not a
   ThemisDB performance guarantee.
4. **Observability/privacy:** stream labels, logs, traces, and request
   identifiers can leak sensitive content or create unbounded cardinality.
   Record operational metadata only, with bounded labels and a reviewed
   retention policy.
5. **Compatibility:** incremental delivery changes observable behavior and
   might require response/header/client adjustments. Any incompatible API or
   wire change requires explicit v3.0.0 owner approval and migration planning.
6. **Estimate uncertainty:** person-week estimates exclude backend changes,
   infrastructure provisioning, security certification, and broad release
   qualification; estimates must be revisited after Wave 1.

### Explicit assumptions and knowledge gaps

- The API/product owner has not confirmed whether incremental network delivery
  is required or whether buffered SSE is acceptable.
- The reference inference backend, supported client/proxy matrix, production
  concurrency, request-size distribution, latency SLO, and deployment hardware
  are unspecified.
- No evidence was found that the current HTTP streaming routes use the
  `AsyncInferenceEngine` cancellation/deadline APIs.
- No successful authenticated route test, route-level performance result, or
  actual streaming-runtime benchmark was found in the reviewed paths.
- `ai_context/developer_llm_wiki/WIKI_STATUS.json` records
  `2026-11-30T19:03:26+00:00`, source count 8126 and one changed source,
  `STORAGE.md`. This is a historical inventory snapshot, not worktree proof.
  No dedicated streaming wiki page was found; `MODULES_AND_APIS.md` links this
  module's boundary work. Repository source takes precedence; no wiki refresh
  is made here.
- The referenced 2026 measurement-bias work is an arXiv preprint. Reassess
  external research and standards at design approval; avoid treating it as a
  normative specification.

## Production Readiness Checklist

- [x] Current helper, HTTP routes, callback, response buffering, and test/benchmark boundaries are source-traceable.
- [ ] Product/API owner approves transport semantics and per-backend capability contract.
- [ ] Successful authenticated route behavior and all terminal/error outcomes are integration-tested.
- [ ] Lifecycle, cancellation, disconnect, backpressure, ordering, and cleanup guarantees are implemented and tested at the owning boundary.
- [ ] Workload-specific TTFT/ITL/tail-latency/throughput/resource targets and representative measurements are approved and reproducible.
- [ ] Security/privacy, metrics cardinality, configuration, runbooks, and deployment limits are reviewed.
- [ ] v3.0.0 compatibility, migration, scalability, and release gates receive explicit owner sign-off before being treated as committed work.

## Known Issues & Limitations

1. `StreamingHandler` is not used by the GET route; both reviewed HTTP paths
   buffer SSE output rather than delivering each event incrementally.
2. The helper's atomic index does not serialize concurrent sink delivery.
3. Module stress/soak/benchmark use in-process stubs, not the helper or runtime;
   their printed thresholds are not executable release gates.
4. Existing direct helper tests do not establish end-to-end transport,
   cancellation, backpressure, or concurrent delivery guarantees.
5. No production streaming SLO, deployment limit, stream-specific metrics,
   operational procedure, or v3.0.0 product requirement is established.
6. [STREAM-FUNC-01–04](#bounded-functional-contract-packets) remain OPEN:
   discarded failure status, possible bridge full-text duplication, UTF-8
   event loss and inconsistent sink failure/lifetime behavior require actual
   consumer assertions. Existing OpenAI lifecycle/admission tests do not prove
   successful SSE delivery; host publication of these handlers is unestablished.

## Breaking Changes

No runtime contract change is made by this documentation. Incremental delivery,
new lifecycle/cancellation guarantees, or altered SSE/API semantics may change
observable behavior. Do not introduce such changes under v2.5.0 without
compatibility review; reserve incompatible protocol/API changes for an
explicitly approved v3.0.0 migration plan consistent with `VERSIONING.md`.
