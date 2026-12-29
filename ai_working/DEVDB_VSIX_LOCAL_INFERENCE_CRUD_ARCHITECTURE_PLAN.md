---
Author: "ThemisDB Team"
Created: "2026-12-29"
Last Updated: "2026-12-29"
Status: "planned"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# DevDB VSIX Local Inference CRUD Architecture Plan

## Goal

Extend `tools/themisdb-devdb-vscode` beyond bounded GitHub issue/PR
deduplication with a separately enabled, authenticated, local-only MCP
surface for ThemisDB inference lifecycle management.

This plan does not authorize or implement CRUD. The existing
`themisdbDevdbReadOnly` provider remains read-only and unauthenticated on its
numeric loopback origin. Local inference control must be a second provider
with its own activation state, capability declaration, authorization policy,
transport contract, audit records, and user confirmations.

## Non-goals

- Do not add write tools to the DevDB read-only provider.
- Do not expose arbitrary AQL, shell commands, HTTP URLs, filesystem paths, or
  model downloads through the CRUD provider.
- Do not let Copilot select a backend endpoint, model artifact, GPU, driver,
  placement profile, fallback policy, or credential implicitly.
- Do not treat a GitHub snapshot, stored repository file, README entry, setup
  manifest, or measurement document as a loadable runtime configuration.
- Do not delete a GGUF file as a side effect of deleting a registered model.
- Do not infer success from process start, configuration parsing, health
  readiness, or tool acknowledgement. Runtime evidence must come from the
  canonical ThemisDB lifecycle APIs.
- Do not add a simulator, mock runtime, compatibility wrapper, dual provider,
  or implicit fallback to production code.

## Proposed provider boundary

Create a future provider such as `themisdbLocalInferenceControl` alongside the
existing read-only provider. The provider is unavailable until all of the
following are true:

1. A compatible ThemisDB backend is registered for the exact workspace.
2. The backend advertises an exact local-inference control contract.
3. The operator has enabled the control provider separately.
4. A short-lived bearer credential is present in VS Code SecretStorage.
5. The provider's tool manifest and destructive-capability declaration match
   the expected server contract version.
6. A per-operation capability check succeeds.

The provider uses one exact numeric-loopback origin owned by the repository
registration. It must never discover, scan, retry, or fall through to another
repository registration or listener.

## Resource model

The future MCP contract should own the following bounded local resources:

| Resource | Create/Register | Read | Update | Delete/Unload | Destructive distinction |
| --- | --- | --- | --- | --- | --- |
| Model artifact | register verified existing path and digest | inventory/status | metadata/profile binding | unregister | never deletes file |
| Runtime slot | plan and allocate | lifecycle/status | bounded mutable config | unload/terminate | exact slot authority |
| LoRA adapter | register/admit | inventory/status | scale/promotion state | unbind/unregister | base-model digest pinned |
| Inference profile | create immutable version | list/get exact ID | create new revision | retire revision | no in-place semantic rewrite |
| Inference job | submit/start | status/telemetry | cancel only | terminalize/cancel | token/deadline bounded |
| Session | create | status/context metadata | append approved input | close | no prompt disclosure in default audit |

Mutation requests must carry idempotency keys. Immutable fields, including
artifact SHA-256, model identity, quantization digest, placement decision
digest, host inventory generation, and runtime-slot ID, are never updated in
place.

## Proposed MCP tool families

Tool names are reserved for the future control provider and are not available
today:

### Model and placement

- `themis_inference_model_register`
- `themis_inference_model_get`
- `themis_inference_model_list`
- `themis_inference_model_unregister`
- `themis_inference_plan_create`
- `themis_inference_plan_get`
- `themis_inference_plan_list`
- `themis_inference_plan_cancel`

`themis_inference_plan_create` must execute through
`InferencePlacementPlanner::plan`. It must return the exact placement plan,
fingerprint, decision digest, measured byte reservations, and explicit
KV-residency decision. The tool never accepts caller-supplied byte estimates as
a substitute for planner output.

For the currently evidenced host, the reference request is:

- NVIDIA GeForce RTX 3060, 12,288 MiB
- Vulkan
- Qwen3 Coder 30B A3B Instruct, Q4_K_M
- 20 GPU layers
- 8192-token input context, 64-token output target
- 3 GiB safety reserve
- explicit `gpu-only` KV policy unless the operator separately approves a
  different productive planner profile

These values are evidence, not defaults. The planner must re-measure the exact
artifact, driver, device inventory, available capacity, and current runtime
state before admission.

### Runtime and LoRA

- `themis_runtime_slot_create`
- `themis_runtime_slot_get`
- `themis_runtime_slot_list`
- `themis_runtime_slot_update`
- `themis_runtime_slot_unload`
- `themis_lora_register`
- `themis_lora_get`
- `themis_lora_list`
- `themis_lora_bind`
- `themis_lora_unbind`
- `themis_lora_unregister`

Only terminal lifecycle states may be retried or recreated. Unload is fenced
against in-flight leases. LoRA admission requires an exact base-model ID and
artifact digest, adapter digest, byte reservation, and Ed25519-backed
promotion evidence.

### Inference execution

- `themis_inference_job_submit`
- `themis_inference_job_get`
- `themis_inference_job_cancel`
- `themis_inference_session_create`
- `themis_inference_session_get`
- `themis_inference_session_append`
- `themis_inference_session_close`

No job or session tool may accept arbitrary backend URLs. Every request is
bound to a registered profile and runtime slot. Required limits include maximum
tokens, deadline, concurrent jobs, adapter identity, cancellation behavior,
and resource reservation. Text and prompts are excluded from Prometheus labels
and default audit records.

## Authorization model

Capabilities are separated into:

- `inference:model:read`
- `inference:model:register`
- `inference:model:retire`
- `inference:plan:read`
- `inference:plan:create`
- `inference:runtime:read`
- `inference:runtime:load`
- `inference:runtime:unload`
- `inference:lora:read`
- `inference:lora:admit`
- `inference:lora:unbind`
- `inference:job:submit`
- `inference:job:read`
- `inference:job:cancel`
- `inference:session:create`
- `inference:session:read`
- `inference:session:append`
- `inference:session:close`

The extension UI must request separate consent for:

- enabling the control provider;
- registering a model path;
- creating a runtime placement;
- loading a runtime;
- admitting or loading a LoRA adapter;
- submitting inference that may consume substantial local compute;
- unloading or unregistering a live resource.

Destructive confirmation must display the exact repository, endpoint, slot or
resource ID, operation, active-job count, and expected rollback behavior.
Bearer credentials remain in VS Code SecretStorage and are never included in
logs, manifests, tool outputs, or Copilot prompts.

## Canonical backend integration

The VSIX control adapter must call bounded ThemisDB APIs only. It must not
invoke planner C++ code in-process or reconstruct placement logic in
TypeScript. Server-side authoritative owners are:

- `InferencePlacementPlanner`
- `RuntimeSlotManager`
- `ModelLeaseRegistry`
- `LLMPluginManager`
- `MultiLoRAManager`
- `AdapterRegistry`
- `ContinuousBatchScheduler`
- `InferenceEngineEnhanced`

The HTTP/MCP server must reject:

- stale host inventory generations;
- stale or mismatched request fingerprints;
- model and tokenizer digest mismatches;
- stale runtime-slot generations;
- duplicate or cross-slot adapter bindings;
- overcommitted RAM/VRAM/compute reservations;
- unsupported backend or split mode;
- unknown capability or API contract version;
- mutation after cancellation or resource fencing.

## Audit and privacy

Each accepted mutation writes an append-only local audit record containing:

- repository registration ID;
- actor scope and capability set;
- idempotency key;
- operation and target resource ID;
- ThemisDB and extension contract versions;
- artifact, profile, placement, and runtime-slot digests;
- pre/post lifecycle state;
- terminal outcome and bounded error code;
- timestamp and backend revision.

Audit records exclude prompts, completions, model contents, bearer tokens, raw
filesystem listings, and retrieved document bodies by default.

## Delivery phases

### Phase 1 — Contract and read-only readiness

- Define the authenticated provider contract and capability manifest.
- Add exact compatibility/version endpoint checks.
- Expose read-only host inventory, model, plan, slot, LoRA, and job status
  through the new provider while all mutations remain unavailable.
- Add threat model and per-tool annotations.
- Update `README.md`, security dashboard, and architecture documentation.

### Phase 2 — Immutable registration CRUD

- Implement model and LoRA registration, inventory, unregister, and profile
  revisioning.
- Store only verified metadata and existing local paths.
- Add idempotency, exact digest checks, and append-only audit.
- Keep runtime loading and inference disabled.

### Phase 3 — Productive placement and runtime lifecycle

- Add exact placement creation through `InferencePlacementPlanner`.
- Add runtime-slot create/get/list/unload.
- Enforce model leases, slot generation, exact load verification, and in-flight
  unload fencing.
- Add the qualified 12-GB Vulkan profile only as retained evidence; no value
  becomes an implicit default.

### Phase 4 — LoRA and multi-slot admission

- Bind exact LoRA identities to runtime slots.
- Add adapter promotion, scale, unbind, rollback, and terminal cleanup.
- Support multiple slots and multiple devices only through explicit verified
  placement plans.

### Phase 5 — Inference jobs and sessions

- Add bounded submit/get/cancel and session lifecycle tools.
- Preserve server TTFT/TPOT/E2E telemetry, model/artifact identity, placement
  digest, GPU layers, and token counts.
- Add request-aware cancellation, deadline propagation, and scheduler
  admission.

### Phase 6 — Hardening and release gate

- Fuzz schemas and validate annotation/provenance contracts.
- Run authorization, replay, idempotency, cancellation, concurrency, unload,
  rollback, and stale-generation tests.
- Package and inspect the VSIX.
- Retain real 12-GB Vulkan E2E evidence under a matching source revision.
- Require separate operator and security review before exposing any mutation
  provider in a Marketplace build.

## Tests

Required focused coverage:

- MCP schema rejection and unknown-tool fail-closed behavior;
- bearer-token isolation and no logging;
- endpoint/repository collision and no fallback;
- stale generation and digest mismatch;
- duplicate register and idempotent retry;
- exact planner output binding;
- RAM/VRAM reservation overcommit;
- runtime-slot unload with active leases;
- LoRA base-model mismatch and rollback;
- cancellation before, during, and after inference admission;
- partial output discard on terminal error;
- concurrent CRUD of independent resources;
- no implicit CPU/GPU/backend/host-KV fallback;
- VSIX package/file/skill count and provider registration.

## Acceptance criteria

- Existing DevDB MCP tool names and read-only annotations remain unchanged.
- The control provider cannot be reached without explicit enablement and a
  valid short-lived credential.
- Every operation is repository-bound and fails closed on endpoint ambiguity.
- Every mutation is idempotent and audit-linked.
- Placement requests are measured by the productive planner and exact load is
  verified after model activation.
- No production shim, wrapper, stub, mock, simulator, compatibility path, or
  silent fallback is introduced.
- Real local inference evidence identifies ThemisDB source revision, server
  binary hash, model hash, host/device, driver, exact request, response
  telemetry, and workload.
- Docs, MCP schemas, backend APIs, security dashboard, package manifest,
  package tests, and release notes change in the same delivery.

## Documentation and governance dependencies

Affected SOT areas when implementation begins:

- `tools/themisdb-devdb-vscode/README.md`
- `tools/themisdb-devdb-vscode/package.json`
- `tools/themisdb-devdb-vscode/package-lock.json`
- `tools/themisdb-devdb-vscode/src/**`
- `tools/themisdb-devdb-vscode/src/test/**`
- `src/server/**`, `src/llm/**`, `include/llm/**`
- `src/llm/API.md`
- `src/llm/ARCHITECTURE.md`
- `src/llm/ROADMAP.md`
- `ai_context/developer_llm_wiki/MODULES_AND_APIS.md`
- security and operations runbooks

This document is an implementation plan and historical working artifact. It
is not proof that any CRUD provider or local inference control exists.
