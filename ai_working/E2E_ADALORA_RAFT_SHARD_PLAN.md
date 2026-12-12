---
Author: "ThemisDB Team"
Created: "2026-11-26"
Last Updated: "2026-12-11"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# E2E plan: AdaLoRA training → Raft-committed shard distribution → Multi-LoRA serving

Exact model backend not verifiable from final document text alone.

## Implementation slice 2026-12-11: authenticated owner publish

### Acceptance criteria
- [ ] Extend the shard RPC contract with a dedicated owner-publish operation.
- [ ] Bind one authenticated X.509 principal to exactly one owner shard, tenant,
      proposer node ID and base-model digest.
- [ ] Reject payload metadata that differs from the authenticated binding or
      canonical publish operation fields.
- [ ] Return the Raft commit index, commit term and applied projection only
      after the local owner manager proves consumer apply.
- [ ] Keep consumer reconciliation as a separate local `follow` proposal;
      never expose a publisher-to-consumer direct follow RPC.
- [ ] Preserve the existing read-only manifest-state RPC and its no-retry
      corruption/digest checks.

### Next implementation boundary
- Add public `publishLoRAManifest()` client and server-side publish contracts.
- Add an owner-publish callback to `ShardRPCServer::Config`; the callback is
  expected to call `RaftShardManager::proposeAndVerifyAdapterManifest()` only
  after the RPC has verified request and X.509 identity metadata.
- Defer host construction until `main_server.cpp` owns the actual
  `RaftShardManager`, state-machine resolver and lifecycle. This remains an
  explicit wiring gate rather than an isolated RPC that appears complete.

## Implementation update 2026-12-12

- [~] `main_server.cpp` supports an opt-in `lora_manifest_rpc` host block:
  pinned federation, local state machine, Raft journal path, owner-publish
  callback, read bindings and publish bindings.
- [~] `DomainFollower` provides owner read verification and a strictly generated
  local consumer `follow` payload. Blob-retention and runtime-activation hooks
  are explicit callbacks; host implementations must supply real handlers.
- [~] Real blob seeding uses the mTLS tensor-fragment transport to fetch CAS
  bytes, verifies digest/size and creates grants/version references before
  runtime activation.
- [~] Runtime activation is wired through `LoRAOrchestrator::registerReplicatedAdapter`
  and `MultiLoRAManager`; missing/corrupt/mismatched artifacts reject activation.
- [!] Distributed multi-process E2E with real owner/consumer processes remains
  open because the process fixture and live mTLS cluster execution are not yet
  verified.

## Implementation slice 2026-12-12: production reconciliation

### Acceptance criteria
- [ ] Consumer reads only one ACTIVE owner version matching tenant, domain and
  base-model digest.
- [ ] Consumer fetches each manifest blob through an authenticated owner
  endpoint and verifies digest, size, chunk count and Merkle identity.
- [ ] Missing, mismatched or corrupt blobs leave the consumer follow and runtime
  activation uncommitted.
- [ ] CAS publication grants and version references exist before runtime activation.
- [ ] Runtime activation uses `LoRAOrchestrator` and `MultiLoRAManager`; no
  synthetic loaded state or fallback registration is allowed.
- [ ] One real GGUF blob can be loaded on a consumer only for the manifest base
  model and tenant/domain context.
- [ ] Focused tests cover owner mismatch, wrong blob digest, missing blob,
  runtime rejection and successful follow/activation.

### Implementation boundary
- Reuse the existing mTLS `FetchTensorFragment` transport for immutable CAS
  bytes by configuring a LoRA-specific artifact reader and exact identity binding.
- Keep manifest publication and blob transfer as separate authorization gates.
- The reconciler may activate only after local consumer Raft follow apply and
  CAS finalization both succeed.

## Execution update (2026-12-11 — F: manifest and explicit-model rerun)

The focused manifest codec target built in the F:-backed Debug tree with
`cmake --build F:\CopilotSessionBuilds\ThemisDB\clean-worktree\build\adalora-windows-debug --target module_llm_test_adapter_manifest_command_focused --parallel 6`.
`ctest --test-dir F:\CopilotSessionBuilds\ThemisDB\clean-worktree\build\adalora-windows-debug -R '^test_adapter_manifest_command_LlmFocusedTests$' --output-on-failure`
passed 1/1 in 1.86 seconds. The selected CTest registration covers the manifest
codec only; no Raft state-machine or distributed-publication test was run.

The registered `adalora_training_pipeline` CTest wrapper returned 1/1 in
24.81 seconds but emitted no case-level evidence and was not given a model
path, so it is not counted as model-backed validation. With
`THEMIS_TEST_MODEL_PATH=C:\Projects\ThemisDB\models\default.gguf` and
`TEMP`/`TMP` directed to the F: build's test-temp directory, the direct
`TrainsFromAqlAndServesTwoAdaptersWithoutImplicitActivation` GoogleTest passed
1/1 in 205.477 seconds. The individually registered CTest case then passed
1/1 in 204.74 seconds with the same explicit model and F: temp paths. This
confirms local CPU training/export and sequential explicit adapter-ID routing
for two resident adapters; it does not establish concurrent safety, held-out
quality, admission, Raft publication, or cross-shard serving. No production
code changed.

## Execution update (2026-12-11 — trained GGUF runtime interoperability)

In an isolated F:-backed Debug build using the repository-pinned llama.cpp
submodule, the `module_training_test_adalora_training_pipeline_focused` target
built successfully. Running its GoogleTest executable with
`THEMIS_TEST_MODEL_PATH` explicitly set to the TinyLlama
`models/default.gguf` fixture passed all 7/7 cases (748.50 seconds; no model
dependent cases skipped). The AQL training case now additionally proves that
training leaves the serving registry empty, then explicitly loads the exported
GGUF into `LlamaWrapper`, performs a one-token inference with the adapter ID,
checks successful response and `lora_used`, and unloads the adapter before
checkpoint-resume verification.

This closes local CPU artifact-load/inference interoperability for the tested
GGUF and base model. The executable was run directly because the active
CMake-Tools test panel was configured for a different build tree; this is not a
CTest-run result. It does not establish signed artifact admission, Raft
publication, replica reconciliation, authorized cross-shard activation,
Multi-LoRA concurrency, or held-out task quality. Those acceptance gates and
WP-T2 remain open.

## Execution update (2026-12-11 — two trained adapters with explicit routing)

The focused model-backed AdaLoRA test was extended and rebuilt in the isolated
F:-backed Debug tree. It trains the AQL-backed adapter and a second adapter
from an independent sample provider with a separate checkpoint, verifies both
share the loaded base-model fingerprint, and registers both GGUF artifacts in
one `LlamaWrapper`. Sequential one-token requests explicitly select each
adapter ID and verify `lora_used`; both slots are then unloaded. The filtered
GoogleTest case passed 1/1 in 184.66 seconds against the configured TinyLlama
fixture.

This proves local same-process multi-adapter residency and sequential
ID-selective routing only. It does not prove concurrent request isolation,
signed artifact admission, Raft publication, replica reconciliation,
cross-shard activation, or held-out task quality. WP-T2 and distributed E2E
gates remain open. Wiki synchronization remains deferred because the generated
wiki artifacts already have worktree changes, `MODULES_AND_APIS.md` has no
curated training/AdaLoRA or Raft LoRA-manifest entry, and `WIKI_STATUS.json`
predates this update.

## Execution update (2026-12-11 — concurrent caller experiment)

An experiment submitted the two adapter-specific requests through separate
`std::async` callers on one `LlamaWrapper`. The focused target built, but the
model-backed process exited with Windows status `0xC0000005` after logging the
second adapter as applied; no stack trace was available. The experiment was
removed, the sequential two-adapter test was rebuilt, and that filtered case
passed 1/1 in 173.85 seconds. `LlamaWrapper::generate()` takes the wrapper
mutex, so requests are serialized in this path; the crash cause is not
localized and no concurrency-safety claim is made. No production code was
changed.

## Execution update (2026-12-10 — model-backed AdaLoRA pipeline)

The local `models/default.gguf` artifact was verified as TinyLlama
(`general.architecture=llama`, 637,699,456 bytes; SHA-256
`2AF3B81862C6BE03C769683AF18EFDADB2C33F60FF32AB6F83E42C043D6C7816`).
With `THEMIS_TEST_MODEL_PATH` explicitly set to that file, the registered
Windows Debug CTest `adalora_training_pipeline` passed 1/1 in 237.93 seconds
from the F:-backed build tree. Its seven registered cases include real
model-backed weighted-provider training, checkpoint-layout validation and
warm start, AQL training plus resume, base-model identity rejection, and
read-only docs.db training. `TEMP` and `TMP` were set to the F: test temp path.

This verifies the local CPU `output.weight` training path through AQL and
docs.db providers and its GGUF/checkpoint outputs. It does not measure held-out
quality, integrate the pipeline with `ILoRATrainingBackend`, or establish
signed admission, Raft publication, replica reconciliation, or serving
activation. The backend/artifact contract blocker in WP-T2 remains open.

The read-only Developer Wiki scan found no validation findings, but its
compiled module index still has no curated training/AdaLoRA page. Wiki
generation was not applied because the generated Wiki artifacts already have
uncommitted worktree changes; preserving those edits takes precedence over
regenerating them in this task.

## Execution update (2026-12-09 — CAS and AdaLoRA edge verification)

The existing Windows focused suites for adapter blob storage, canonical manifest
commands, signed portable preparation, and AdaLoRA edge regressions pass:

- `test_adapter_blob_store_LlmFocusedTests`
- `test_adapter_manifest_command_LlmFocusedTests`
- `test_adapter_signed_portable_preparation_LlmFocusedTests`
- `test_adalora_edge_regressions_training_FocusedTests`

This verifies local CAS integrity, manifest encoding, signed portable binding,
and AdaLoRA edge behavior in the current build. It does not add transfer
authority, publication, committed membership, runtime activation, or cross-shard
serving. `prepareAdapterArtifacts()` remains explicitly fail-closed with respect
to artifact admission and authority; it may leave an earlier CAS blob stored when
a later write fails.

## Execution update (2026-12-09 — fail-closed runtime loading)

`LoRAOrchestrator::loadAdapter()` no longer creates a synthetic loaded adapter
for an unknown ID or sets `is_loaded` before runtime registration succeeds. A
known adapter is loaded only through the configured registrar and the stored
`artifact.gguf_path`; missing metadata, missing regular files, registrar
failures and registrar exceptions produce a Failed loading job and leave the
adapter unloaded.

This closes a local false-success path in the Serving stage. It does not
establish tenant authorization, Raft distribution, committed membership,
cross-shard blob authority or runtime binding to a specific base-model
instance. The complete focused
`test_lora_training_snapshot_provenance_LlmFocusedTests` CTest passed
(1/1, 40.56 seconds), including the new unknown-ID, missing-GGUF and successful
registrar loading regressions.

## Execution update (2026-12-09 — runtime unload lifecycle)

`LoRAOrchestrator::unloadAdapter()` now consults the configured
`MultiLoRAManager` before clearing the registry state. If a runtime slot exists,
its unload result is authoritative: pinned or active-context rejection leaves
both runtime and registry state intact. The force argument is forwarded to
`MultiLoRAManager::unloadLoRA()`. Unknown adapters remain false; successful
runtime or registry-only unload clears `is_loaded`.

Four focused lifecycle regressions passed for unknown IDs, missing GGUF
metadata, successful registrar loading and runtime/registry unload. The
complete `test_lora_training_snapshot_provenance_LlmFocusedTests` CTest passed
(1/1, 57.87 seconds). This remains local in-process lifecycle evidence; it does
not detach an externally owned native context or establish Raft-authorized
cross-shard activation.

## Execution update (2026-12-09 — deletion lifecycle)

`LoRAOrchestrator::deleteAdapter()` now unloads an existing runtime slot before
removing registry state. If normal runtime unload rejects the deletion, adapter
and version registry entries remain intact. `deleteVersion()` likewise refuses
removal when the current runtime slot rejects normal unload. Stored artifact
files and CAS blobs are not deleted by these registry operations.

The complete lifecycle set now covers unknown IDs, missing GGUF metadata,
successful load, runtime unload, adapter deletion and version deletion. Six
focused lifecycle regressions passed, and
`test_lora_training_snapshot_provenance_LlmFocusedTests` passed (1/1,
37.81 seconds). Cross-shard publication and authority remain separate open gates.

## Execution update (2026-12-09 — shard transfer store verification)

The generic `ShardTransferStore`/`ShardArtifactFragmentStore` executable passed
all 16 tests, covering durable checkpoints, identical replay, principal and
assignment binding, chunk limits/digests, abort, missing persisted chunks,
fragment synchronization, atomic publication/revocation and tenant-scoped
catalog pagination. This validates local transfer/fragment machinery only.

No AdaLoRA `TransferBlob`/`VerifyBlob` implementation or cross-shard owner
fencing was added. It remains unavailable until Phase A identity/genesis
authority is approved and the Phase C committed membership contract supplies
fresh source/target voter and epoch proof.

## Execution update (2026-12-09 — AdaLoRA and Multi-LoRA training verification)

The AdaLoRA/Multi-LoRA focused targets now show:

- `test_lora_adapter_application_LlmFocusedTests`: passed 2/2.
- `test_lora_auto_binding_LlmFocusedTests`: passed 2/2.
- `test_adalora_edge_regressions_training_FocusedTests`: passed.
- `test_multi_adapter_concurrent_training_FocusedTests`: passed.

The AdaLoRA TT-bridge hardening executable was built successfully. Its separate
CTest rerun was not completed because the PowerShell host lost
`C:\Program Files\PowerShell\7\pwsh.dll`; this is an execution-tool environment
blocker, not a reported test failure.

## Execution update (2026-12-09 — AdaLoRA TT bridge test-target gap)

The source file `tests/training/test_adalora_tt_bridge_hardening.cpp`
contains five AdaLoRA TT bridge GTests. Its Object file contains the
corresponding TestBody and GTest dynamic-initializer symbols, and the target
link rule includes that Object file. However, the built
`module_training_test_adalora_tt_bridge_hardening_focused.exe` reports
`Running 0 tests from 0 test suites` with `--gtest_list_tests`.

This is a test-registration/link-discovery gap, not a passing 5/5 result.
No TT bridge implementation was changed on that basis. The target requires
GTest registration/link diagnosis before TT export, orthogonality rejection,
storage reload and false-claim rejection can count as verified AdaLoRA
post-training evidence.

An attempted minimal CMake `gtest_discover_tests` registration for this target
could not be verified because reconfigure started a vcpkg dependency rebuild
and failed in dependency configuration. The CMake change was reverted; it was
not retained as an unverified fix.

The dependency blocker is `lapack-reference` on Windows/MINGW:
`second_EXT_ETIME.f` and `second_EXT_ETIME_.f` fail to link because `etime_`
and `etime__` are unavailable. This occurs in the vcpkg build-tree
configuration, outside the AdaLoRA TT bridge source. It must be resolved in
the Windows dependency/toolchain setup or treated as an explicit build
exception; no AdaLoRA Legacy fallback or migration shim should be introduced.

## Execution update (2026-12-09 — fix-all boundary)

Local AdaLoRA/CAS/Multi-LoRA lifecycle and generic shard-transfer work is
implemented and tested where the existing build is usable. The remaining
product gates are not repairable through source-only patches:

- Phase A/ADR approval is required before genesis, identity, storage ownership
  and cross-shard authority can be implemented.
- Phase C requires committed, persistent, replayed, joint-consensus membership
  and learner/revocation evidence.
- AdaLoRA blob/manifest transfer requires the approved source/target authority
  model and fresh committed projection proof.
- The TT bridge GTest target has a separate 0-test registration/link gap.
- Windows vcpkg/lapack and broad dependency reconfigure remain build blockers.

## Execution update (2026-12-10 — TT GMock/GTest root diagnosis)

The TT executable imports `MakeAndRegisterTestInfo` from `gmock.dll`, while the
passing AdaLoRA edge executable imports GTest registration from `gtest.dll`.
The training CMake target list now removes `GTest::gmock` and `gmock::gmock`
for `test_adalora_tt_bridge_hardening`, matching the existing edge-target
configuration.

Link verification could not complete after CMake/vcpkg rebuild activity:
`gtest_main.lib` and `gtest.lib` were unavailable, and the C drive reported
zero free space. This leaves the CMake fix unverified; it must not be reported
as a passing TT test fix until reconfigure/link and `--gtest_list_tests`
confirm five registered cases.

## Execution update (2026-12-10 — TT bridge test-gap resolved)

The AdaLoRA TT bridge target now registers and runs five GTests. The target
CMake link set removes GMock for this no-Mock test, and GTest dependencies were
restored in the Windows manifest build. The rebuilt executable lists exactly:

- `ExportPreservesEffectiveScalingAndUpdate`
- `ExportRoundTripPreservesLearnedLambdaAndNonPrefixMask`
- `NonOrthogonalExportIsNotMarkedValidated`
- `FalseOrthogonalityClaimIsRejected`
- `StoreRequiresEngineAndReloadsFromStorage`

The direct executable passed 5/5. The registered CTest
`test_adalora_tt_bridge_hardening_training_FocusedTests` passed 1/1 in
0.13 seconds.

A real TT roundtrip sign defect was also fixed in
`src/training/adalora_tt_bridge.cpp`: G0/G1 sign normalization previously
flipped the two folded LoRA factors independently. B/A factors now preserve
their paired product signs during TT export/import. This closes the local
TT export/import roundtrip evidence; it does not add a differentiable training
loop, llama.cpp training backend, production serving mapping or Raft
distribution.

## Execution update (2026-12-10 — isolated llama.cpp training stub removed)

`include/llm/llamacpp_training_backend.h` and
`src/llm/llamacpp_training_backend.cpp` were removed. Repository-wide source
search found no call site or CMake consumer for either type; the `.cpp` was a
23-line constructor-only stub with a mismatched namespace/type name and was
not an `ILoRATrainingBackend` implementation.

The active training contract remains
`llm/lora_framework/lora_training_backend.h` plus
`PeftSubprocessTrainingBackend`. The PEFT subprocess focused CTest passed
1/1 in 4.71 seconds. This proves the real subprocess backend suite and host
wiring context, not model-backed held-out quality or Raft/serving publication.

## Execution update (2026-12-10 — AdaLoRA training pipeline gate)

The AdaLoRA training pipeline executable was built and registered with seven
cases. In the initial invocation, `THEMIS_TEST_MODEL_PATH` was unset, so the
two provider-only/invalid-record cases ran while the five model-backed cases
skipped. The `.vscode` setting pointed to `models/default.gguf`, but that
artifact had not yet been verified at the time.

The registered CTest `adalora_training_pipeline` passed 1/1 in 1.57 seconds.
That initial result proved target registration and provider fail-closed cases
only; the model-backed rerun and its limitations are recorded in the newer
execution update above.

## Execution update (2026-12-10 — native AdaLoRA checkpoint recovery)

The native AdaLoRA checkpoint and recovery evidence is now broader:

- `ada_lora_adapter`: passed 1/1.
- `test_checkpoint_recovery_training_FocusedTests`: passed 1/1.
- `test_checkpoint_resume_stress_training_FocusedTests`: passed 1/1.
- `test_training_failsafe_edge_cases_focused_training_FocusedTests`: passed 1/1.

The native adapter implementation uses bounded binary checkpoint parsing,
FNV checksum validation, supported-version rejection and all-or-nothing
replacement of in-memory state on load. Existing tests cover round-trip,
corrupt/truncated input, duplicate names, invalid dimensions, schedule state
and large configuration values.

This does not close the roadmap's full recovery gate. Payload-to-manifest
binding, interrupted last-known-good replacement, stale/mismatched manifests,
all-candidates-invalid outcomes and exact dataset/model/config/epoch
reconstruction remain open; no migration/compatibility fallback was added.

## Execution update (2026-12-10 — artifact signing and provenance gate)

The local signed-adapter gates passed 5/5 CTest suites:

- `test_adapter_signing_focused_core_FocusedTests`
- `test_adapter_signed_portable_preparation_LlmFocusedTests`
- `test_lora_training_snapshot_provenance_LlmFocusedTests`
- `test_training_portable_binding_LlmFocusedTests`
- `test_keyprovider_signing_SecurityFocusedTests`

The suites cover Ed25519 metadata and GGUF binding verification, unsigned and
unknown-key rejection, signed tensor-data binding, tampered metadata, missing
and malformed files, snapshot tampering, truncated GGUF and KeyProvider-backed
signing. They prove local cryptographic verification and fail-closed behavior.

They do not establish production key custody/rotation authority, an approved
caller/policy context for DB reads, Raft publication authority or serving
admission. Those remain separate P0/P1 gates; no unsigned serving path or
trust-on-first-use fallback was introduced.

## Phase-A-ADR review update (2026-12-10)

The proposed ADR remains `draft` / `PROPOSED / UNAPPROVED`; no status or
authority contract was changed. Source and test evidence now establish a
partial local foundation only:

- `RaftShardManager::GenesisManifest` validates version, exact group ID,
  canonical unique voter order and Ed25519 signature binding.
- `initializeShard()` requires a per-group journal resolver when genesis
  validation is configured and fails when no external one-shot bootstrap
  permission is consumable for a new journal.
- Consumed journal permissions are not refunded or recreated after journal loss;
  later startup requires external reauthorization.
- Existing signed wrong-key, missing-manifest, wrong-group, duplicate-voter,
  noncanonical-voter, oversized-ID and journal-reuse cases fail closed.
- Isolated GenesisSignatureTest coverage passed 9/9.
- The full Raft DB state-machine CTest passed 102/103; the sole failure
  `CommittedPutReplacesMalformedEntityValue` is a separate MVCC corruption
  case and was not changed during this ADR review.

These results do not close the ADR. Missing Phase-A evidence includes:

- a complete durable provisioning record for
  `(raft_group_id, node_id, group_generation, trust_policy, DB generation,
  complete roots)`;
- authenticated certificate-to-node/SAN binding and revocation handling;
- cluster-wide or process-crossing storage-root/volume alias exclusivity;
- approved genesis/dissolution/identity namespace and anti-rollback policy;
- an accepted durability boundary for the provisioning record and journal;
- multi-process/multi-host genesis, replay, TOCTOU and crash proof.

## Phase-B/C membership review update (2026-12-10)

The Raft membership helper and runtime adapter are fail-closed:

- `RaftConfiguration::applyConfiguration()` supports only stable→joint→stable
  local transitions and idempotent replay; it is not connected to committed
  log or snapshot apply.
- `RaftConsensusAdapter::addNode()` and `removeNode()` return false.
- `RaftConsensusAdapter::propose()` rejects `CONFIG_JOINT` and `CONFIG_NEW`.
- `RaftState::setClusterMembers()` throws because direct voter replacement
  is unavailable without replicated durable reconfiguration.
- No `PeerAdmissionDescriptorTests` or
  `RaftMembershipCommittedConfigTests` implementation was found.
- No learner snapshot/log catch-up, persistent configuration epoch, joint
  commit boundary, revocation fencing or new-node pre-vote barrier is wired.

Focused evidence passed 3/3:

- `RaftConsensusAdapterFocusedTests`
- `RaftConsensusFocusedTests`
- `RaftConfigurationFocusedTests`

These tests prove local fail-closed and stable/joint configuration helpers.
They do not prove authenticated peer admission or committed membership and
must not be used to authorize AdaLoRA transfer or serving activation.

## Phase-D storage/ownership review update (2026-12-10)

Local Phase-D evidence passed:

- `WALProcessOwnershipTests`: passed 1/1.
- `RocksDBProcessOwnershipTests`: passed 1/1.
- `RaftDbStateMachineTests`: 102/103; the sole failure
  `CommittedPutReplacesMalformedEntityValue` is a separate MVCC corruption
  case outside the ownership/recovery boundary.

The manager and tests cover process-local per-group journal reservation,
reuse rejection, distinct database/DB-generation guards and restart replay.
In-process ownership guards reject the same RocksDBWrapper instance,
normalized database path or reused DB generation across active Raft groups.

Phase D remains open for the ADR-required evidence:

- real cross-process and cross-host root/volume alias/clone detection;
- shared or nested writable-volume rejection beyond process-local guards;
- coordinated DB, Raft snapshot, journal and 2PC snapshot activation;
- readiness gates for committed replay and mixed-state recovery;
- identical DB/index contents and watermark convergence across replicas;
- mismatch and wrong-generation rejection at process/host boundaries.

## Phase-F release-slice review update (2026-12-10)

There is no registered `DynamicRaftMirrorE2ETests` target and no
`lora_e2e_train_distribute_serve_gated` or 3-node LoRA script in the current
Windows build. Phase F is therefore not claimed closed.

Available neighboring evidence passed:

- `DIS10ConcurrentSerializabilityTests`: passed 1/1.
- It registers two cases: opposing conflict-order rejection and concurrent
  conflicting transactions with a serial history.
- The target required a clean rebuild; its earlier on-demand artifact was
  malformed and has now been replaced by a valid PE executable.

Phase F remains open for at least:

- three independent processes with separate local data roots;
- dynamic registration/removal and learner catch-up;
- leader loss, partition, quorum loss and revocation under fault injection;
- multiple Raft groups and multi-group 2PC recovery;
- MIRROR-convergence evidence and performance/latency measurements.
## Phase-E epoch/2PC recovery update (2026-12-10)

Five existing 2PC/epoch/fencing suites pass, and the 17-test transaction
process-crash suite now passes 17/17 after two Helper-WAL fixes:

- Missing helper WAL is a clean `absent` initial state, not unreadable/corrupt
  state.
- A reused transaction ID may begin a new incarnation after a completed one;
  prune removes completed-incarnation records and retains the latest in-flight
  incarnation.

Verified suites:

- `TwoPhaseCommitFocusedTests`
- `TwoPhaseCommitParticipantWalTests`
- `EpochFencingFocusedTests`
- `TransactionDistributed2PCFocusedTests`
- `TransactionProcessCrashRecoveryTests`
- `test_transaction_distributed_2pc_transaction_AutoFocusedTests`

This strengthens PREPARED/IN_DOUBT, participant-WAL, lost-acknowledgement,
coordinator restart and process-crash decision recovery evidence. It does not
yet prove a dynamic Raft configuration epoch pins participant decisions across
membership reconfiguration: `DynamicGroup2PCCrashRecoveryTests` remain absent
or open, and no timeout/absence decision may be inferred as commit or abort.

## Execution update (2026-12-08 — manifest group identity check)

The manifest state machine exposes its pinned group ID as a non-owning
read-only view. `RaftShardManager::initializeShard()` rejects a resolver result
whose group ID differs from the requested Raft group before Raft construction,
startup, or committed-prefix replay. This prevents a correctly bound consumer
from applying one group's committed stream into another group's projection.

This is local wiring validation only; it does not prove durable committed
membership or authorize a source/target transfer.

## Execution update (2026-12-08 — joint-quorum evaluator wiring)

Election quorum evaluation now passes granted voter IDs to
`RaftConfiguration::hasQuorum()`; proposal acknowledgements and replica-health
checks likewise evaluate distinct voter IDs instead of scalar counts. The
runtime evaluator is constructed from the existing caller-supplied stable voter
list; peer authorization remains tied to that list.

This is not committed membership: no log entry or snapshot installs a new
configuration, joint rules are not activated in runtime, learner catch-up and
replica-state reconciliation are absent, and `setClusterMembers()` remains
fail-closed. The Windows Debug build of
`test_raft_consensus_focused` and `test_raft_configuration_focused` succeeded.
The CMake Tools test runner returned `Fehler beim Buildvorgang` for both
registered suites, with no CMake diagnostics; test execution is therefore
unverified for this change.

## Execution update (2026-12-08 — membership transition guard)

`RaftConfiguration::applyConfiguration()` now enforces adjacent stable→joint
and joint→stable transitions against its current member sets. Exact replay is
idempotent; stale, replaced, or mismatched transitions fail without mutating
the current configuration. Focused tests cover these boundaries.

This is only a local configuration-helper invariant. `RaftState` still
initializes its quorum evaluator from caller-supplied voters, and the helper
is not connected to committed log apply, durable membership snapshots, or
learner catch-up. Transfer authorization remains disabled.

## Execution update (2026-12-08 — exact manifest consumer binding)

When `adapter_manifest_state_machine_resolver` is configured,
`RaftShardManager` now builds the manifest apply/snapshot consumer from the
exact returned state machine before Raft replay/start. The caller supplies the
delegated prefix but cannot separately register the reserved manifest consumer;
conflicting registration fails before group startup. This eliminates the
previous configuration in which the resolver could track one instance while
Raft applied entries to another.

The change remains local wiring evidence. It does not establish committed
membership, publisher/target authority, blob transfer, or multi-node serving.
The Windows `test_raft_db_state_machine` target builds, and
`--gtest_filter=RaftDbStateMachineTest.*Startup*:RaftDbStateMachineTest.Manifest*`
passes 22/22 tests, including rejection of a resolver state machine bound to a
different Raft group before startup or replay.
The Developer LLM Wiki still has no curated sharding context; module API and
roadmap sources remain canonical, and this curation gap is recorded here.

## Execution update (2026-12-08 — manifest resolver startup boundary)

The initial startup fix resolved the adapter-manifest state machine before Raft
construction/start and before one-shot genesis permission consumption; null or
throwing resolvers left no registered shard. Its requirement for a separately
configured matching consumer was superseded by the exact-consumer binding
update above. The initial focused startup/manifest filter passed 20/20 tests.

This closes a local partial-startup defect only; neither startup update
establishes committed membership, source/target authority, blob transfer or
multi-node serving.

## Execution update (2026-12-08 — Raft manifest publish apply proof)

`RaftShardManager` now has `proposeAndVerifyAdapterManifest()` for one strict
manifest payload: leader/quorum preflight, `proposeWithIndex`, committed entry
lookup, and a bounded wait until the registered local
`AdapterManifestStateMachine` cursor reaches exactly the committed index/term.
A configurable manifest resolver retains the state machine per shard.

This is a real Raft proposal/apply proof, not a blob or runtime activation
path. It still does not authorize a publisher, prove cross-shard owner
authority, stage CAS blobs on followers or switch `MultiLoRAManager` aliases.
The modified `themis_sharding` and `themis_server` targets compile. The Raft
suite ran 99 tests: 98 passed; `CommittedPutReplacesMalformedEntityValue`
reproduces an independent existing MVCC corruption rollback failure and remains
outside this manifest-publish change.
The focused
`ManifestRaftShardStartupRestoresSnapshotBeforeSuffixReplay` test also passed
after a real single-voter leader election and proposed a subsequent publish
through `proposeAndVerifyAdapterManifest()`, proving commit/apply cursor parity.

## Execution update (2026-12-08 — finalized artifact CAS integration)

The process-shared LoRA orchestrator now stores verified GGUF and Safetensors
outputs in the existing `AdapterBlobStore` after final provenance/artifact
validation. The convenience artifact manifest records CAS role, format,
whole-file SHA-256, size, chunk count and chunk Merkle root. The default CAS
root is `data/lora_adapter_cas` and can be replaced with
`THEMIS_LORA_CAS_ROOT`.

This closes local CAS preparation for completed training artifacts; it does
not create a publication grant, propose a manifest, authorize a target shard,
transfer blobs across nodes or activate runtime aliases. The CAS suite passes
32/32, manifest codec 15/15, snapshot provenance 57/57, and `themis_server`
rebuilds successfully.

## Execution update (2026-12-08 — tenant-bound snapshot HTTP admission)

`LoRAApiHandler` now resolves a verified tenant from `HttpServer` auth context
and calls `LoRAOrchestrator::createAdapterFromSnapshot()` for dataset-based
training. Inline samples remain rejected because they have no snapshot
provenance. The host binds `TrainingSnapshotReader` to
`THEMIS_LORA_TRAIN_TENANT` and the existing MVCC store only when that
configuration is present. Reader and authenticated tenant must match; a missing
reader or mismatched tenant creates no pollable artifact/job bypass.

The focused HTTP suite had previously been a false-positive 0-test binary
because Windows linked GMock separately. The server CMake target now removes
GMock for `test_lora_api_handler_focused`; the rebuilt suite passes 17/17,
including the verified tenant resolver and dataset/inline fail-close cases.
`themis_server` also rebuilt successfully with tenant snapshot wiring.

## Execution update (2026-12-08 — provenance signer/verifier host wiring)

`themis_server` now exposes its server-owned `KeyProvider` to the LoRA host
and, only with `THEMIS_LORA_SIGN_KEY_ID`, creates the existing
`AdapterProvenanceSigner`/`AdapterProvenanceVerifier` pair for the shared
orchestrator. The signature policy remains fail-closed for signed imports,
hot-load and training and binds the trusted key id to the configured key.
No signer means no signed deployment, even though the HTTP handler remains
registered and can answer health/status/provenance requests.

Verified suites:

- `module_llm_test_lora_training_snapshot_provenance_focused.exe` — 57/57 passed.
- `module_llm_test_adapter_signed_portable_preparation_focused.exe` — 13/13 passed.
- `themis_server` rebuilt successfully after PEFT and provenance wiring.

This closes the local provenance/snapshot component boundary, not Raft
membership, source-to-target transfer authorization or multi-node serving.

## Execution update (2026-12-08 — PEFT host backend)

`themis_server` now installs the existing `PeftSubprocessTrainingBackend` and
binds its Safetensors→GGUF converter to the process-shared orchestrator only
when `THEMIS_LORA_TRAIN_SCRIPT`/the repository trainer and
`THEMIS_LORA_CONVERT_SCRIPT`/the llama.cpp converter are regular files. Host
defaults are `scripts/lora/themis_lora_train.py`,
`llama.cpp/convert_lora_to_gguf.py`, `data/lora_training`,
`tinyllama-1.1b` and `models/default.gguf`; Python can be overridden with
`THEMIS_LORA_PYTHON`, model paths with `THEMIS_LORA_BASE_MODEL`/
`THEMIS_LORA_BASE_GGUF`.

The PEFT backend is production subprocess logic, not a simulation, and remains
behind the orchestrator's existing training/provenance flow. HTTP
dataset/inline submission still fails closed until tenant-bound snapshot
provenance exists. The PEFT subprocess suite passed 30/32 with two
platform-only skips (symlink privilege and child-only process-limit case).
`themis_server` rebuilt successfully after the backend/converter wiring.

## Execution update (2026-12-08 — process-host LoRA wiring)

`themis_server` now creates one concrete `LoRAOrchestrator` at startup,
registers that exact instance with the lightweight LoRA factory and attaches
it to `HttpServer::setLoRAOrchestrator()`. `/api/v1/llm/lora/*` routes now
delegate to the existing `LoRAApiHandler` instead of returning the previous
HTTP-local unavailable stub. The handler uses `HttpServer::requireAccess()`:
normal LoRA actions require the `llm` scope and admin regeneration/pin actions
require `admin`.

This is real process wiring, but it is not training or publication completion:
HTTP dataset/inline training remains tenant-snapshot-gated, no PEFT/native
backend is installed by this host block, and Raft transfer/publisher activation
is not added. The focused factory test verifies process-shared identity and
factory clearing; `themis_server` and `themis_network` compiled successfully
with the host changes.

## Execution update (2026-12-07 — native AdaLoRA core and regression tests)

The native `AdaLoRAAdapter` implements P·Λ·Q factors, sensitivity EMA and
triplet scoring, cubic budget scheduling, deterministic rank masking and
reactivation, orthogonality-regularized training, masked-factor export, and
v3-only checkpointing. The focused adapter suite passes 62/62 tests. The
separate edge suite previously linked GoogleMock without using it, causing its
executable to report zero tests; the training test target now omits that
dependency, and the activated suite passes 13/13 tests. Its floored schedule
expectations now match the exact cubic formula. The Multi-LoRA identity checks
pass; that suite ran 32 tests, with 27 passing and five model-dependent
integration tests skipped because `THEMIS_TEST_MODEL_PATH` was not set.

Verification:

- `cmake --build .\build-msvc-windows-debug-copilot-11bf8a43 --parallel 4 --target module_training_test_ada_lora_adapter_focused module_training_test_adalora_edge_regressions_focused module_llm_test_lora_adapters_focused` — passed.
- `.\build-msvc-windows-debug-copilot-11bf8a43\bin\tests_by_module\training\Debug\module_training_test_ada_lora_adapter_focused.exe` — passed, 62/62.
- `.\build-msvc-windows-debug-copilot-11bf8a43\bin\tests_by_module\training\Debug\module_training_test_adalora_edge_regressions_focused.exe` — passed, 13/13.
- `.\build-msvc-windows-debug-copilot-11bf8a43\bin\tests_by_module\llm\Debug\module_llm_test_lora_adapters_focused.exe` — passed, 27/32; five model-dependent tests were skipped.

This closes WP-T1's standalone AdaLoRA core, not WP-T2 backend integration.
These are local unit tests; they do not prove signed admission, Raft
authorization/transfer, reconciliation, or multi-node serving.
The Developer LLM Wiki has no curated training/AdaLoRA page; its status was
generated at 2026-12-07T16:43Z and predates this roadmap update. The module
roadmap remains canonical, and the wiki refresh is an outstanding documentation
gap.

## Execution update (2026-12-07 — legacy LoRA C-API shim removal)

Removed `src/llm/llama_lora_adapter.cpp` and its build-list entries. Semantic
references and call-hierarchy inspection found no production callers; remaining
uses were confined to the shim and its injection/availability tests. Removed
those shim-only assertions while retaining the GPU and `MultiLoRAManager`
configuration tests. `llama_lora_adapter.h` remains because it declares the
GGUF metadata and base-model compatibility contract used by
`MultiLoRAManager`; it is not the removed legacy C API.

Verification:

- `cmake --build build-msvc-windows-debug-copilot-11bf8a43 --parallel 4 --target module_llm_test_gpu_lora_integration_focused` — passed.
- `module_llm_test_gpu_lora_integration_focused.exe` — passed, 9/9 tests.
- `module_llm_test_adapter_blob_store_focused.exe` — passed, 32/32 tests.
- `git diff --check` on the changed implementation files — passed.

The focused target's first build exposed a stale anonymous receipt type that
conflicted with the newly declared `RaftDbStateMachine::TwoPhaseCommitReceipt`.
The helper now uses the public nested receipt type; the subsequent build and
tests passed. These checks cover local storage and configuration behavior only,
not Raft blob RPC, reconciliation or multi-node serving.

## Execution update (2026-12-07 — one-shot bootstrap recovery boundary)

Genesis bootstrap permission is consumed before DB-state-machine resolution and
Raft construction. If a later startup step fails before the journal is created,
the manager does not refund the permission and a retry remains denied. An
operator must review the failure and obtain a new one-shot authorization from
the external authority. `FailedStartupRequiresExternalReauthorization` proves
that a resolver failure burns the initial grant, a retry without new
authorization fails, and initialization succeeds only after explicit external
reauthorization. `RaftDbStateMachineTests` passed (1/1 CTest) after building
`test_raft_db_state_machine` in the isolated Windows Debug tree.

The source roadmap's prior Wiki status note was stale. The current generated
status is a 2026-12-07 full sync with 9,634 sources and four changed sources,
including the Sharding roadmap. No curated Sharding page exists; generated
`WIKI_STATUS.json` remains unedited.

## Execution update (2026-12-07 — persistent Raft genesis journal binding)

The opt-in manager genesis check now derives a SHA-256 identity from the
operator-provisioned public key, signed manifest bytes and signature, and
passes it to the group's Raft journal. A `G` record must be the first record
and is preserved by journal compaction and snapshot installation. Manager
startup requires a per-group journal-path resolver; an absent journal can be
created only after an external callback atomically consumes durable,
group-and-member-specific one-shot bootstrap authorization. Each initial voter
has independent permission for its own journal. Existing empty, unbound,
corrupt or mismatched journals fail closed without recovery fallback or
migration. The callback is not invoked for an existing journal, and its
consumption survives manager reconstruction and journal-file loss when backed
by the required independent external authority. The old in-memory
`bootstrap_groups` list was removed rather than retained as a fallback; this
is a source/ABI break for callers configuring signed genesis.

This is a journal/configuration consistency pin, not authenticated journal
integrity or anti-rollback. It does not establish committed membership, storage
ownership, cross-shard authorization, or production server wiring. The generic
server still does not configure the opt-in genesis check.

Focused Raft persistence tests cover explicit bootstrap, rejection of
unbound and mismatched journals, and binding preservation through compaction
and snapshot installation. Manager tests cover required per-group path
resolution, independent bootstrap authorization per voter, recovery without
re-consumption, and refusal to rebootstrap after journal loss. The shared CMake
Tools build tree was concurrently used by an unrelated storage build, so
validation used the isolated tree.
`cmake --build build-msvc-windows-debug-copilot-11bf8a43 --parallel 4 --target
test_raft_persistence_focused test_raft_db_state_machine` passed, and
`ctest --test-dir build-msvc-windows-debug-copilot-11bf8a43 --output-on-failure
-R '^(RaftPersistenceFocusedTests|RaftDbStateMachineTests)$'` passed both tests
(2/2). This is focused local Windows Debug evidence, not multi-process, network
or crash-atomicity qualification. The Developer Wiki currently has no curated
Sharding contract page; the canonical
[Sharding API](../src/sharding/API.md) and
[Sharding roadmap](../src/sharding/ROADMAP.md) were updated, and the wiki-page
gap remains explicit.

## Execution update (2026-12-06 — snapshot term guard)

Raft rejects a later snapshot boundary whose term is below the local committed
boundary before replacing the journal or hard state. The guard checks the
committed entry or compacted anchor, not an uncommitted suffix. It does not
prove shared history, genesis, membership, provenance, anti-rollback or
coordinated application snapshot activation. The Windows Debug
`test_raft_persistence_focused` build succeeded; the focused
`RaftPersistenceFocusedTests` CTest and the new case passed. This is local
evidence, not a multi-process, network or crash-atomicity qualification.

## Execution update (2026-12-06 — cooperative CAS range cancellation)

The local range reader now accepts a stop token and monotonic deadline. It
checks them before and after acquiring the digest lock, between scan and
delivery chunks, and after proof construction and sink callbacks. This is
cooperative: lock waits, I/O, proof construction and callbacks are not
preemptible. A partially delivered range is not success; verified receive
staging can be resumed. A hard RPC deadline and network authorization remain
separate requirements.

Focused source tests cover cancellation before reading, expiration before
reading, interruption followed by verified receive resume, and expiration
during the final callback. CMake Tools returned build code `-1` with empty
output and no diagnostics for the focused target. An isolated Windows Debug
build of the current test, blob-store and Merkle sources with the existing
GoogleTest and OpenSSL dependencies passed all 32 tests on 2026-12-07,
including cancellation and resume. This is not a full CMake or network test.

## Execution update (2026-12-06 — bounded local CAS ranges)

The Phase A trust root and Phase C membership contract remain open; a genesis
entry committed by caller-selected voters cannot establish its own authority.
The independent WP-D1 local range/proof prerequisite is implemented:
one full digest/Merkle pass per range, at most 256 chunks, at most 65,536 leaf
digests, exact expected metadata and per-chunk re-verification before delivery.
Tests cover odd tree widths, 256 proofs, range-to-receiver finalization,
corruption, metadata mismatches, overflow, the leaf cap and sink failure.
Callbacks may have received a partial range when a later failure occurs.
The caller supplies authorization, authoritative metadata, deadlines and
stream-completion handling; no RPC or Raft membership behavior changed.

Verification: `SCCACHE_DISABLE=1 cmake --build --preset windows-debug --target
module_llm_test_adapter_blob_store_focused --parallel 4` and `ctest --test-dir
build-msvc-windows-debug -C Debug -R '^test_adapter_blob_store_LlmFocusedTests$'
--output-on-failure --no-tests=error --timeout 180` passed. The first CTest run
revealed an existing quota test used identical content for both files, so the
second file now differs. One incremental build encountered a shared archive
lock and the retry succeeded. This is local Windows Debug evidence, not network,
multi-process, crash-injection or performance qualification.

## Execution update (2026-12-06 — WP-D1 authorization gate)

The bounded `TransferBlob` implementation was not added because the current
authority contracts cannot prove a safe reader. `RaftConsensus` and `RaftState`
membership is supplied at construction and is explicitly not durable committed
membership; `RaftConfiguration` is a local helper and does not establish or
persist committed membership. The durable manifest projection contains
per-version `voters`, but `AdapterManifestStateMachine` validates those values
against the pinned static federation voter list. Reading that projection is
necessary for freshness, but does not turn its static voter snapshot into proof
of the source group's actual committed membership. `GetLoRAManifestState` is a
metadata-read API, not transfer authorization.

There is also no committed source-to-destination grant or owner-fencing proof
for cross-shard reads. No seed-grant protocol was introduced. A configured
consumer relationship and `AdapterBlobStore::PublicationGrant` do not authorize
transfer; publication grants remain local CAS retention metadata. Accordingly,
both same-shard and cross-shard serving remain unavailable until an
independently committed voter/reader authority can be resolved and bound to
the authenticated mTLS node identity. The precise same-shard gap is a
durable committed Raft membership projection distinct from caller-supplied
initial membership and the static voter snapshot. The cross-shard gap is an
additional committed source-to-destination grant/owner-fencing record and
validation path.

The current generic `TransferBlob`/`VerifyBlob` proto methods are unimplemented.
They remain so; a later AdaLoRA-specific CAS contract will intentionally replace
them without compatibility or migration behavior. `BlobChunk` is retained for
the independent local `BlobTransferHandler` and must not be repurposed for
AdaLoRA. A future contract remains bounded to 1 MiB Merkle chunks, at most 256
chunks per stream, and an effective deadline capped at five minutes; it must
validate committed version/artifact metadata, digest, format, size, range,
proof, identity, interruption and receiver state. Client resume must preserve
only verified staging and reject partial streams. The existing
`fetchChunkToSink()` re-verifies the whole blob on each selected chunk, so
transport work requires a bounded-memory range/proof path that avoids
repeating full-file verification per chunk; see the newer local range update
above for that separate prerequisite.

This block changed documentation only; no RPC or authorization behavior is
claimed. The Developer Wiki was not modified.

## Execution update (2026-12-06 — durable blob references and startup replay)

`AdapterBlobStore` now persists version references and explicit purge
deadlines, retaining CAS blobs while active references or publication grants
still protect them. The Raft manifest consumer rejects a retained log suffix
that conflicts with its durable cursor, and a new manager-startup regression
covers snapshot restoration before suffix replay. This closes local storage
and replay-hardening work only; authenticated blob RPCs, reconciliation,
training publication and serving remain open.

Verification: the combined Windows Debug build
`cmake --build --preset windows-debug --target module_llm_test_adapter_blob_store_focused test_raft_db_state_machine --parallel 4`
succeeded with `SCCACHE_DISABLE=1`. `git diff --check` passed.
`RunCtest_CMakeTools` returned a generic build error for the requested focused
tests; `GetDiagnostics_CMakeTools` reported no diagnostics. The focused test
executables therefore compiled, but the current changes have no test-pass
evidence yet.

The first `TransferBlob` implementation review stopped before adding RPC code:
the existing `RaftState::getClusterMembers()` is caller-supplied membership,
and static federation configuration explicitly does not prove committed
membership. Seed-source authorization therefore needs a state query backed by
the durable manifest consumer and an authenticated, explicit reader binding.
`GetLoRAManifestState` has since been implemented as a prerequisite, but blob
serving remains fail-closed until the transfer path and source authorization
are implemented and verified.

## Execution update (2026-12-06 — authenticated manifest-state query)

Added the `GetLoRAManifestState` protobuf RPC, server handler, and mTLS client
API. The server requires an exact certificate-to-principal/shard binding and
configured Raft-group plus manifest-state-machine resolvers; it serves only a
READY durable projection whose cursor and term match the local committed
boundary, rechecks the commit index, and enforces a 16 MiB response limit and
five-second deadline. The client verifies peer configuration, canonical JSON,
projection shape, cursor consistency, and SHA-256. Focused gRPC tests cover
authorized reads, wrong-group/unmapped identities, missing resolvers, stale
cursors, malformed responses, digest mismatch, and deadline failure.

This is only the metadata-query prerequisite, not `TransferBlob`. The current
`src/main_server.cpp` tensor-fragment server composition does not configure the
Raft or manifest resolvers, so the endpoint is not yet available in the
production host; application wiring must supply the actual registered committed
consumer. The gRPC integration test target is Linux-only and is absent from the
current Windows configuration. CMake Tools returned a generic failure with no
diagnostics; the direct `windows-debug` target build then found MSVC C2039 for
an unsupported per-call gRPC receive-limit setter. That setter has been replaced
with a dedicated bounded-response channel. The consolidated build
`cmake --build --preset windows-debug --target themis_sharding test_raft_db_state_machine --parallel 4`
passed, compiling and linking the current sharding RPC source and Raft test
target. The focused CMake Tools test run returned a generic build error with
no diagnostics, so no test-pass evidence is claimed. The new >4 MiB client
response regression is in the Linux-only gRPC test target and was not run on
Windows.

## Execution update (2026-12-06 — manifest Raft apply and snapshots)

The bounded WP-R2 manifest state-machine block now applies committed entries
through the existing named `CommittedEntriesConsumer` seam. It tracks every
committed index (including unrelated commands), durably commits the projection
and index/term/command digest together, records deterministic transition and
request-ID rejections, and captures/restores a checksummed named extension only
at an exact index/term boundary. The projection validates owner/consumer role,
base-model catalog, and static voter/config digests from an immutable pinned
`StaticFederationConfig`. Canonical JSON duplicate-key tracking was corrected
to scope keys to each object, so repeated field names in distinct nested or
sibling objects remain valid while actual duplicates fail closed.

Replay now checks a retained entry beyond the snapshot anchor against the
durable cursor's index, term, and command digest before applying any suffix;
regressions cover term and command conflicts while preserving valid replay.
The implemented `erasure_hold` transition is owner-shard only. The consumer
mirror specified by §3.3/WP-F3 remains open: the current command carries no
verifiable owner-origin authority binding, so consumer-side application must
not be inferred or enabled by this block.

Wiki gap: the compiled `ai_context/developer_llm_wiki/MODULES_AND_APIS.md`
contains no dedicated AdaLoRA/Raft-shard contract page. This execution plan and
the source remain the evidence for this work; add curated wiki coverage after
the D2/server wiring boundaries stabilize.

This is not full AdaLoRA E2E and does not provide artifact transport,
reconciliation, runtime serving, training, or server/RPC wiring. Bootstrap
ownership is fixed at epoch 1; owner moves and epoch changes are unsupported.
The static config does not prove cluster-wide owner uniqueness, so WP-F1's
quorum-committed authority/fencing remains open. Owner uniqueness and safe
membership changes must not be inferred from this block.

Verification: with `SCCACHE_DISABLE=1`,
`cmake --build --preset windows-debug --target test_raft_db_state_machine
--parallel 4` succeeded. The direct GoogleTest
`--gtest_filter=RaftDbStateMachineTest.*Manifest*` run passed 10/10, and the
complete `test_raft_db_state_machine.exe` passed 77/77.
`git diff --check` reported no whitespace errors. This was a Windows Debug
build and direct GoogleTest executable run, not a CTest or multi-process/network
qualification. These 77-test results preceded the newly added
`ManifestRaftShardStartupRestoresSnapshotBeforeSuffixReplay` integration test.
The later combined Debug build compiled it, but its test execution remains
unverified; see the current execution update above.
AI-assisted documentation update; exact model backend is not verifiable.

## Bounded removal update (2026-12-02)

The obsolete standalone `AdapterSyncManager` HTTP push sender and the separate
in-memory `lora_artifact_distribution` implementation, build/test registrations,
push-only and disabled simulation tests, and their obsolete usage guides have
been removed. The generic secure transport, consistency checker, local storage,
training and unrelated LoRA coverage remain. `POST /api/v1/lora/receive`
remains removed. This block does not implement a Raft replacement: cross-shard
adapter publication/reconciliation is unavailable until the later manifest
and reconciler work lands. The source/API removal is intentionally breaking;
there is no shim or migration fallback. See
[`E2E_ADALORA_REMOVAL_INVENTORY.md`](E2E_ADALORA_REMOVAL_INVENTORY.md).

The native AdaLoRA pipeline now also removes
`AdaLoRATrainingConfig::load_for_inference` and its direct
`LlamaWrapper::loadLoRA` call. Training returns only the finalized GGUF
artifact. Signed admission, Raft publication, replica reconciliation, and
serving activation remain separate open E2E gates.

## Execution update (2026-12-02 — Raft shutdown fencing)

`RaftConsensus::stop()` now closes proposal admission, waits for admitted
proposals, and joins its worker threads instead of returning while they may
still reference the object. `start()` reopens admission; direct proposals
before the first start remain supported. Transport/apply callbacks must have
finite deadlines and must not re-enter `start()` or `stop()`.
`RaftConsensusFocusedTests` passed five consecutive CTest runs in
`build-wal-u1` after the focused target built successfully. The CMake Tools
build in the active benchmark configuration returned code -1 without output
or diagnostics, so that configuration is not additional build evidence.
The manager now also provides a group-scoped quorum-barrier owner read (see the
current execution update below). Neither mechanism supplies a unique
cluster-wide owner authority or trainer/publisher enforcement.
Developer-Wiki synchronization remains open: `WIKI_STATUS.json` was generated
at 2026-12-02T07:18:33Z, before this lifecycle change, and the existing
`BUILD_TEST_CI_AND_OPERATIONS.md` has unrelated concurrent edits. No generated
Wiki artifacts were overwritten.

## Execution update (2026-11-30)

The dated inventory below is historical; verify current sources before applying
any removal or Raft work. In particular, Raft now has an optional DB
committed-prefix callback, not a completed LoRA manifest state machine. The
previously recorded backup under `build/` is no longer present.

The existing `EpochFencingManager` increments a local epoch and `LeaseManager`
grants from its local map; its optional WAL write errors are logged without
failing acquisition. They are not, on their own, a quorum-committed
tenant/domain training lease. Static per-node configuration rollout likewise
does not fence an old owner during a split or partial rollout. The owner
transition must be backed by an authoritative committed epoch that both
training and publication validate; failover tests must prove this property.
Existing local snapshot and job APIs are not tenant-isolated: the snapshot key
and signed selector contain only a collection, and the handler authorizer does
not return a trusted tenant. The server's training/job routes currently return
503; no production writer for `lora_ds` snapshot keys was found. A secured
server/owner integration and authorized writer are prerequisites to binding
tenant identity through capture, regeneration, jobs and adapters. Request
headers alone must not establish that identity.
Kerberos authorization now rejects an ungranted required scope even when no
role mapping exists; its result still has no authenticated tenant. Five
isolated decision tests passed, but no real-ticket or HTTP integration test ran.
The configured Raft DB applier accepts entity commands, validated 2PC
decisions and the owner-transition command below; it rejects other command
types. Additional LoRA committed entries cannot be added merely by attaching
a second consumer: WP-R1 must coordinate validation, durable watermarks and
replay for every active applier without accepting unknown commands or
weakening existing DB/2PC recovery.
The existing DB committed-prefix drain now rejects volatile or unhealthy Raft
journals before replay or a caught-up result. Journal health is sampled, not
locked across apply, and direct single-entry apply still trusts its caller;
neither check establishes an owner lease, quorum nor coordinated snapshots.
The DB applier now projects group-scoped tenant/domain/base-digest owner
transitions, with epoch CAS and its outcome committed atomically with the DB
watermark. This is not yet a cluster-wide authority: a unique authoritative
group, quorum-bound reads, trainer/publisher enforcement and coordinated
snapshots remain required. An isolated MSVC run passed 28 selected Raft DB
tests against existing archives, not a clean build or CTest. One Windows
compaction test previously failed with access denied; later runs passed and
the cause remains unconfirmed.
`RaftShardManager::readOwnerStateWithQuorum()` now commits a recognized no-op
read barrier bound to `(tenant_id, domain, base_model_digest)` through the
specified group's normal proposal path, reads the owner projection only after
the local DB watermark reaches that committed index, and rejects a group
registration change during the read. The in-process
three-replica owner test exercises the barrier before and after a leader change;
malformed and foreign-group barriers are rejected without advancing the DB
watermark. This is a group-local consistency primitive, not proof that the
specified group is the cluster's unique authority. The callback remains
replaceable, but a replaced/disabled applier cannot produce a successful result
unless the DB watermark proves that this barrier was applied. Training and
publication still do not enforce the returned epoch.
Focused test cases also cover unavailable replication, a quorum failure after
successful reads, and a committed barrier without local DB apply. An isolated
MSVC build compiled the current Raft consensus, DB applier, shard manager and
test source and linked existing dependencies; the three focused leader-change,
missing-apply and malformed-barrier tests passed (3/3). This is not a clean
build, CTest, or multi-process/network qualification; `vcvars64.bat` still
reports extension initialization failures.
`RaftConsensus::stop()` now fences new proposals, drains admitted proposals,
and joins its workers; callbacks must still have finite deadlines. This
lifecycle contract does not establish a static DomainKey-to-authority mapping,
cross-group exclusivity, trainer/publisher fencing, or coordinated snapshot
recovery.
Invalidating an in-flight local proposal cannot revoke an already replicated
log entry: a later leader or current-term proposal may commit that prefix.
Owner fencing therefore must validate committed state rather than treating a
failed or cancelled proposal as proof that its entry can never take effect.

The current safety batch rejects unavailable HTTP job routes and wrapper
response-cache enablement, propagates snapshot storage failures, checks
adapter registration identity, and rejects sync success without transport.
These changes do not constitute distributed publication or serving. Isolated
Windows tests using newly compiled objects and existing libraries passed for
the snapshot scan, pin-failure, registry lifecycle and job-lifecycle cases
(32 cases; an earlier selector revision repeated twice), the guarded pruner
path (9 cases), adapter identity
and batch paths (6 passed), no-transport sync, HTTP
fail-closed routes, and wrapper cache rejection. Pin recovery also rejects
failed storage scans, and unreleased pins are exposed before terminal job
states for operator follow-up. Job cancellation now signals the backend;
the captured reader remains bound to its job and `waitForJob` waits or
times out. The successful batch test used a real local base model with a
test-generated compatible GGUF adapter, not a trained adapter.
The native AdaLoRA pipeline no longer loads its exported artifact directly
into `LlamaWrapper`; `AdaLoRATrainingConfig::load_for_inference` was removed.
This closes the local serving bypass, not admission or publication: successful
training remains artifact production only.
The output-projection trainer rejects non-finite causal-LM loss, gradients,
weight updates and importance before mutating its adapter. This is numerical
hardening of the existing path, not implementation of Attention/MLP AdaLoRA.
The MVCC version scans now distinguish binary keys that extend another key
after a NUL; a real RocksDB regression test reproduces the previous wrong
snapshot/GC behavior. With isolated compiled objects and existing libraries,
33 snapshot tests and 10 pruner tests pass. This does not constitute a clean
build or CTest run.
MVCC version writes now throw when direct writes or transaction staging fail;
callers must roll back earlier staged work. The native AdaLoRA adapter now
computes the full-factor orthogonality penalty and analytic gradients, but the
existing trainer does not apply them; the rest of WP-T1 remains open.
The adapter also computes an exact cubic rank-budget schedule, but neither
training nor rank allocation consumes it. Configured schedules cannot be saved
in the existing v2 checkpoint; checkpoint v3 and resume semantics remain open.
These earlier review notes predate the completed WP-T1 implementation recorded
in the 2026-12-07 execution update above. The standalone adapter now consumes
its schedule and orthogonality term during optimizer steps and persists schedule
state in checkpoint v3. Wiring it into `AdaLoRATrainingPipeline` remains a
separate WP-T2 contract gap.
Native pipeline checkpoint reuse now compares ordered shard names, dimensions,
maximum ranks and alpha with the model-derived layout before training. An
isolated adapter run passed 58 tests; the model-backed pipeline regression was
syntax-checked but not run. The public layer-statistics layout changed, so
dependent binaries require rebuilding.
Latest-value MVCC reads no longer use a per-store write cache that missed
commits from other transactions or stores. This changes object layout and
requires rebuilding dependent binaries. These live reads still do not provide
a durable snapshot barrier or distinguish absent values from storage errors.
MVCC version/base-key scans and GC now surface incomplete scans and delete
errors. An incomplete per-key selection does not delete versions; previously
completed deletions and pruner archive side effects are not rolled back.
Snapshot selection now fails when accounted key-scan or selected-record bytes
exceed their respective 64 MiB defaults. The key budget covers the whole
prefix; neither budget includes allocator, RocksDB or JSON overhead. Object
size accounting is platform-dependent. Selection additionally limits scanned
physical entries to 10 million by default, but does not bound blocking I/O.
An isolated MSVC test run passed all 36 MVCC tests, including exact byte and
scan-count boundaries and snapshot/tombstone selection; `training_snapshot.cpp`
also compiled against the new signature.
These checks use existing libraries, not a clean build or CTest.
The LLM snapshot consumer and orchestrator were subsequently recompiled and
relinked against the current store: 34 snapshot/pin/job tests passed. A separate
provenance run reproduced a Windows safetensors replacement failure caused by
the still-open input stream; closing and checking both streams fixed the failure.
All 44 snapshot, job and provenance tests then passed with freshly compiled
provenance code and existing libraries. Callers must serialize rewrites of a
file and its `.tmp`.
A prior intermittent pin-release failure with a shared corrupted backend was
not reproduced after separating the test's pin backend; its root cause remains
unconfirmed. A clean CMake build and standard CTest runs remain required.
An isolated CPU-only CMake configuration succeeded with dependency installation
disabled. Its two focused targets expanded to 1,463 build steps; the build was
stopped early to avoid a prolonged workload on the shared machine, so it is
not clean-build or CTest evidence.
`updateAdapter` rejects unsupported incremental warm starts and sends
non-incremental updates to the real training job path. The separate update
HTTP handler returns 503 until a truthful update lifecycle is wired.
MVCC stores sharing a RocksDB wrapper now fix one pin registry at first
binding or observation, rejecting replacement, detachment and access after
expiry. GC outside these stores must use the same registry. A pin database
wrapper rejects a second live persistent registry. Its lifecycle lock is
separate from the store binding lock; concurrent construction and a last
release racing a rejected binding have focused tests.
Stores sharing data also need a coordinated HLC; separate default clocks and
explicitly backdated writes are not fenced by the shared pin registry.
Each snapshot read uses one RocksDB sequence for its key and version scans;
verification uses a new sequence. An in-flight transaction may commit a
timestamp at or below T after pre-signing verification.
Verification only detects changes already visible at that point. A durable
commit barrier or equivalent reproducible snapshot contract covering all
writer paths is a prerequisite for cluster publication; a pin alone is not
that barrier.
Direct `deleteVersions` calls now hold the GC guard through deletion, while the
pruner retains its existing guard across selection, archive and deletion.
Callers must no longer hold the guard when invoking the public deletion method;
all dependent binaries need rebuilding after the wrapper and store layout
changes. The
isolated Windows pruner link initially selected no tests with GMock linked;
removing GMock from that diagnostic link allowed all nine tests to run.
Snapshot-backed training and regeneration reject absent or in-memory leases,
and requested pin acquisition during verification fails when no registry is
bound. Capture issues its timestamp while holding the GC interlock through
pin publication. Persistent pin acquisition and release use synchronous WAL.

Continue in this order, with independent training and cluster tracks parallel
only after their contracts are fixed:

1. Establish trusted tenant, domain and immutable model identities, ownership,
   fenced trainer lease, snapshot isolation/budgets and bounded jobs.
2. In parallel, integrate the real native trainer and validated llama.cpp fork;
   implement the Raft manifest state machine and fenced owner transitions.
3. Implement authenticated, verified artifact transfer and consumer reconcile;
   only committed compatible adapters may be activated. No documents travel.
4. Wire real HTTP job lifecycle and serving to these contracts; test restart,
   failover, revocation, deletion and concurrent model/adapter lifecycle.
5. Qualify real training on Vulkan first, then CUDA; measure quality, latency,
   throughput and resource limits before acceptance.

Constraint (user, 2026-11-26): complete end-to-end implementation, **no legacy and no migration
code**. Repository rules §11 (no legacy paths, no stubs/simulations in production code) apply.

Relation to existing working plans:

- Supersedes the distribution part of [E2E_LORA_PIPELINE_PLAN.md](E2E_LORA_PIPELINE_PLAN.md)
  (packages A, C, D, H stay valid and are reused).
- Absorbs the open items B (AdaLoRA math; WP-T1 now complete), L (legacy LoRA shim), S (server wiring) and P
  (signature policy) from [E2E_LORA_BLOCKED_ITEMS.md](E2E_LORA_BLOCKED_ITEMS.md). Item E
  (scheduler `stepTokens`/`eraseActive`) is implemented
  (`src/llm/continuous_batch_scheduler.cpp:285,304`).
- [PLAN_DOCS_DB_TINYLLAMA_ADALORA.md](PLAN_DOCS_DB_TINYLLAMA_ADALORA.md): the docs.db provider
  remains available for its existing local-training workflow. For a cluster-published adapter,
  the orchestrator reads the selected data through the pinned MVCC snapshot so provenance covers
  the exact training input.

Review revision (2026-11-26): a design review produced 13 findings (RV-1 … RV-13);
§15 maps them to the historical design revision. The later ownership-authority
gap above remains open and must be resolved independently.

Roadmap acceptance context: `ROADMAP.md:392-397` (P1 native specialization lifecycle),
`src/llm/ROADMAP.md:271`, `src/training/ROADMAP.md:37-45,114`,
`src/sharding/ROADMAP.md:485-489` (DIS-05).

---

## 1. Scope and non-goals

In scope:

1. Training an AdaLoRA adapter from a pinned DB snapshot with one of two explicit engines.
2. Admission: validation, signing and content-addressed storage of the artifact.
3. A Raft-committed adapter manifest per shard group.
4. Pull-based, resumable and verified blob distribution to every replica of that group.
5. Hot-load into `MultiLoRAManager`, followed by cluster-wide activation.
6. Per-request adapter routing.
7. Promote, rollback, retire and garbage collection.
8. Native Attention/MLP LoRA training, including explicit GPU qualification
   (Vulkan first, then CUDA) and AdaLoRA integration; CPU-only fork tests are the current
   baseline, not the final GPU training target (§19.3, step 2.5).

Non-goals (explicitly deferred, not stubbed):

- Full-parameter (non-LoRA) base-model fine-tuning and cross-shard gradient
  synchronization. Attention/MLP LoRA and GPU training are in scope; the
  pinned fork patch and GPU gates replace the original output-only assumption.
- The Tensor-Train bridge (`include/training/adalora_tt_bridge.h:365-428`, STUB #271). It must
  not be referenced by the canonical path.
- Adapter fusion/merging and continuous-batching executor changes, apart from the cache-key
  check in WP-S3.

---

## 2. Current state (verified 2026-12-07)

| Area | Finding | Evidence |
|------|---------|----------|
| Native training | Trains only `output_shard_N` blocks of `output.weight`; exports GGUF `output.weight.lora_a/b` with `adapter.type=lora` | `src/training/adalora_training_pipeline.cpp:252,359-372` |
| Native training | Pipeline exports GGUF only; the former direct-load side effect is removed so training cannot bypass admission and distribution | Completed by #8652 (2026-12-02); see the bounded-removal update above |
| AdaLoRA math | Standalone native adapter implements P·Λ·Q, sensitivity/uncertainty EMA and triplet scoring, cubic budget scheduling, masked rank reallocation/reactivation, orthogonality-regularized training, plain-LoRA export and v3-only checkpoints | `include/training/ada_lora_adapter.h:80,164-303`, `src/training/ada_lora_adapter.cpp:1119,1181,1222,1566`, `tests/test_ada_lora_adapter.cpp`, `tests/training/test_adalora_edge_regressions.cpp`; focused suites passed 62/62 and 13/13 on 2026-12-07 |
| PEFT engine | Real `peft.AdaLoraConfig` (P·Λ·Q, sensitivity EMA, orth reg, cubic schedule), fold to plain LoRA, GGUF conversion | `scripts/lora/themis_lora_train.py:369-445,981-1121`, `src/llm/lora_framework/peft_subprocess_backend.cpp:963-988` |
| Orchestrator | Real async jobs; the registrar callback writes to the in-memory registry; registration failure only sets `registered=false` | `include/llm/lora_framework/lora_orchestrator.h:122,223-229`, `src/llm/lora_framework/lora_orchestrator.cpp:559,779-846` |
| Server | `LoRAApiHandler` / `LLMApiHandler` are **never constructed**. `HttpServer` answers `POST /api/v1/llm/lora/adapters` with a fabricated `"queued"` job. `main_server.cpp` has no LoRA wiring | `src/server/http_server.cpp:6392-6438`; no `make_shared<LoRAApiHandler>` in `src/` |
| Registry | `AdapterRegistry` is in-memory (`unordered_map` + `shared_mutex`), with hot-load observers | `include/llm/adapter_registry.h:152-498`, `src/llm/adapter_registry.cpp:837-897` |
| Storage | `LoRAStorageService` is not isolated to the orchestrator and sync manager; source references also exist in `LoRATrainingService`, `LoRACheckpointManager`, `ThemisHelpLoRA`, query functions, the server and benchmarks. Its version/rollback API cannot become a second published-version authority | `include/llm/lora_framework/lora_storage_service.h`, `include/llm/lora_framework/lora_checkpoint_manager.h:14`, `src/llm/lora_framework/lora_training_service.cpp:13`, `include/llm/applications/themis_help_lora.h:16`, `src/query/functions/lora_functions.cpp:13`, `benchmarks/llm/bench_lora_framework.cpp:11` |
| Sync | `AdapterSyncManager` does newest-wins push via HTTPS to `/api/v1/lora/receive`; never instantiated in production | `src/llm/lora_framework/adapter_sync_manager.cpp:260-265,451-504`, `src/server/lora_api_handler.cpp:234,1517` |
| Distribution | `lora_artifact_distribution` (in-memory receipts, shard-level push model) is not referenced outside `src/sharding` | `src/sharding/lora_artifact_distribution.cpp:95,415-458,762` |
| Raft | `propose`/`proposeWithIndex` (leader-only; 1 MiB per command). **No committed-entry apply hook.** `RaftConsensusAdapter::onCommit` stores a callback that is never invoked. `last_applied` "unavailable" | `include/sharding/raft_consensus.h:142,162`, `include/sharding/raft_log.h:41-80`, `src/sharding/raft_consensus_adapter.cpp:743-753`, `include/sharding/raft_shard_manager.h:44-47` |
| Raft | `RaftShardManager` has one group per shard with gRPC mTLS peers and a 2PC decision store as the command-prefix template | `src/sharding/raft_shard_manager.cpp:100-158`, `src/sharding/raft_two_phase_commit_decision_store.cpp:25,88-100` |
| Snapshot | Named, checksummed state-machine extensions (≤ 64) are supported | `include/sharding/raft_log.h:356-359,438-491` |
| Blob RPC | `TransferBlob`/`VerifyBlob` are declared in proto but **not implemented**. `FetchTensorFragment` is implemented (bounded, streaming, mTLS) | `proto/sharding/shard_rpc.proto:40-41,452-515`, `src/sharding/shard_rpc_server.cpp:298-360`, `src/sharding/shard_rpc_client.cpp:1010-1097` |
| Legacy shim | Retired; the pre-b7974 `llama_lora_adapter_*` C API and test injection seam are absent from source and build lists | `MultiLoRAManager` remains the canonical runtime API |
| Signing | `AdapterSignaturePolicy` defaults fail-closed; signer/verifier not wired in the server | `include/llm/lora_framework/adapter_provenance.h:73-76,123,149` |
| Raft membership | `RaftShardManager` groups take `cluster_members` from the **local** replica list (`raft_shard_manager.cpp:539`). There is no replicated configuration in those groups. Joint consensus exists only in `RaftConsensusAdapter`, where `CONFIG_JOINT`/`CONFIG_NEW` are proposed but `applyConfiguration` and `setClusterMembers` run leader-locally. `proposeWithIndex` states it "does not provide safe membership changes" | `src/sharding/raft_shard_manager.cpp:539`, `src/sharding/raft_consensus_adapter.cpp:354-430,469-552`, `include/sharding/raft_consensus.h:155-158`, `include/sharding/raft_state.h:62,263-270` |
| Raft time | Proposals append `LogEntry(term, index, command)` with the default `timestamp_ns = 0`, so log entries carry no replicated time | `src/sharding/raft_log.cpp:837`, `include/sharding/raft_log.h:45-49` |
| Raft snapshot | The 2PC decision store creates snapshots that contain **only its own** extension; there is no shared snapshot owner | `src/sharding/raft_two_phase_commit_decision_store.cpp:552-570` |
| Runtime identity | Cache hits require matching canonical path, SHA-256, base-model id, scale, requested quantization/configuration and placement; changed bytes or a reused id with another artifact fail closed | `src/llm/multi_lora_manager.cpp:2464-2540`, `tests/llm/test_lora_adapters.cpp:216-228,365-379`; identity assertions passed in the focused suite (27 passed, 5 model-dependent tests skipped) on 2026-12-07 |
| Runtime memory | `unloadLoRA` detaches but keeps the handle in `bound_adapter_handles_`; `llama_adapter_lora_free` is a no-op in b7974 (freed only with the model) | `src/llm/multi_lora_manager.cpp:625-629`, `llama.cpp/src/llama-adapter.cpp:474-476` |
| Ingress paths | More than ten ingress paths copy a raw adapter id into `InferenceRequest::lora_adapter_id` (HTTP RAG, `LLMApiHandler`, gRPC, AQL handler, AQL `LORA_*`, `AIOrchestrator`, ingestion bridge, mode specs, help app, `LoRAApiHandler`). Three call `LoRAOrchestrator::loadAdapter` synchronously. Binding happens once in `LlamaWrapper` | `src/server/http_server.cpp:5993,6103-6104`, `src/server/llm_api_handler.cpp:396,724`, `src/server/llm_grpc_service.cpp:143,230`, `src/aql/llm_aql_handler.cpp:932,1133,1380`, `src/query/functions/lora_functions.cpp:283-296`, `src/llm/applications/themis_help_lora.cpp:228,495,584,676`, `src/server/lora_api_handler.cpp:957,1240`, `src/llm/llama_wrapper.cpp:3045-3047,3315-3317` |

Conclusion: training (PEFT) and runtime loading work in isolation. Nothing connects
**job → durable cluster state → replicas → serving**.

### 2.1 Best-fit against existing module contracts

The implementation should extend the current seams, not introduce parallel
training, provenance, inference, or 2PC subsystems. This section supersedes
earlier plan proposals that replaced those seams wholesale.

| Concern | Existing source-backed seam | Best-fit change |
|---|---|---|
| Training job and source | `LoRAOrchestrator`, `TrainingSnapshotReader`, `ITrainingSampleProvider`, `ILoRATrainingBackend`, `PeftSubprocessTrainingBackend` | Keep these as the single job path. `createAdapterFromSnapshot()` remains the provenanced production entry; it already pins MVCC, materializes bounded records, and verifies the fingerprint before signing. Keep AQL/docs.db providers as supported source adapters, not “legacy”; only snapshot-backed artifacts may enter the signed Raft publish path. |
| AdaLoRA engine | `AdaLoRATrainingPipeline::trainFromProvider()` and `AdaLoRAAdapter` | Adapt this pipeline to `ILoRATrainingBackend`; do not create a second sample reader or a parallel native training pipeline. The `load_for_inference` side effect is already removed. Keep request cancellation, base-model fingerprint checks, sample limits and current provider contracts. |
| Artifact validation and signing | `verifyPackage()`, `storePackage()`, `finalizeProvenance()`, `finalizeArtifact()`, `AdapterProvenanceSigner` / `Verifier`, and the PEFT converter | Add the Raft publisher after the existing finalize/verify steps. Sign the safetensors metadata first, verify it, then regenerate GGUF through the existing converter (which preserves `themis.*`). The Raft manifest binds final file digests; do not introduce a second package writer or signature canonicalizer. |
| Local artifact bytes | `LoRAOrchestrator`'s immutable per-job/version artifact directory; `BlobStorageManager` / `LoRAStorageService` | Keep job output and locally finalized artifacts in the existing managed root. Add the CAS only for digest identity, resumable transfer, grants and GC; its API must stream from finalized files with bounded memory. Do not use RocksDB values for multi-gigabyte weights: `ShardArtifactFragmentStore` is bounded to 1 GiB and reads a complete fragment, while `BlobStorageManager::get()` also materializes the complete value. Reuse an existing configured backend only if it can meet streaming, atomicity and encryption requirements; otherwise the explicit filesystem CAS is the appropriate new primitive. `LoRAStorageService` must not assign the Raft-published version or activation state. |
| Shard transport | Existing `ShardRPCServer` / `ShardRPCClient`, verified mTLS bindings, bounded streaming, deadlines and cancellation; `FetchTensorFragment` | Add the distinct resumable `TransferBlob` RPC only because offset/chunk-proof semantics differ. Reuse the server/client lifecycle, peer identity checks, limits, cancellation and RPC error mapping; do not create a second listener, TLS stack or authorization convention. |
| Raft durability | `RaftConsensus::proposeWithIndex()`, `RaftShardManager::getRaftInstance()`, named snapshot extensions, and the 2PC store's capture/restore API | Add the smallest committed-prefix dispatcher required for follower manifest application. Keep proposal/quorum semantics and 2PC decisions unchanged. Snapshot orchestration must include every active extension at the same index, but it must call the existing 2PC capture/restore contract rather than move or rewrite its decision store. |
| Membership | `RaftShardManager` initializes groups from configured `replica_ids`; safe dynamic membership is not provided by this path | E2E v1 is explicitly static-membership. Publish records the sorted voter set and its digest from group configuration; replicas validate that identity before reconciliation/receipt admission and on startup when recovering published state. Membership changes, new-voter activation and joiner promotion are out of scope until the Raft group has a committed membership contract. A restart of an existing voter remains in scope. |
| Request serving | `ScopedRequestLoRA` / `LlamaWrapper` request binding; current `InferenceRequest::lora_adapter_id` | Resolve alias → immutable digest immediately before binding and pin the resolved runtime slot through request completion. Audit every caller and batch path for required-adapter failure; never report base-only inference as satisfying a requested adapter. |

This is a constrained E2E scope decision, not a claim that the existing
Raft or storage APIs already provide the missing functionality. In particular,
the sharding API contract says safe membership and complete application-state
snapshot activation are still open; this plan must not silently close either
boundary.

---

## 3. Target architecture

### 3.1 Canonical flow (the only flow)

Domain-owner model (human decisions Q7/Q8/Q10, normative details in §18): every adapter alias
belongs to exactly one `DomainKey = (tenant_id, domain, base_model.gguf_sha256)`. Exactly one
**owner shard** per `DomainKey` trains and publishes; compatible **consumer shards** follow the
owner's ACTIVE versions. Training context never leaves the owner shard; only adapter weight
matrices are distributed.

```text
REST POST /api/v1/llm/lora/adapters            (tenant principal + admin scope; any node)
  └─ resolve DomainKey → owner shard (static domain config); a node that is not an owner voter
     answers 421 wrong_domain_owner + owner hint (no forwarding of training data)
  └─ LoRAOrchestrator job on an owner-shard voter (trainer role)
       1. pin MVCC snapshot of the owner shard's local lora_ds:<tenant>:<dataset_id>:*
          → frozen JSONL (trainer-local, deleted after the job) + Merkle fingerprint (pkg H);
          lineage index (record keys/subject hashes) written owner-locally (§18.3)
       2. ILoRATrainingBackend::train()  engine = "peft" | "native" (explicit, no fallback)
       3. Existing verifyPackage()/storePackage(): validate PEFT safetensors and stage artifacts
       4. Existing finalizeProvenance(): verify the pinned snapshot, sign safetensors metadata,
          verify the signature, regenerate GGUF through the configured PEFT converter
       5. Existing finalizeArtifact(): validate final metadata and compute final file digests
       6. AdapterBlobStore.putFile(finalized artifact path) → streaming digest + chunk Merkle roots
       7. RaftAdapterPublisher → ProposeLoRAManifestCommand(publish{owner_epoch}) → owner leader
  └─ owner shard Raft group: commit "themisdb.lora.manifest.v1:{publish}" (apply checks
     shard == owner and owner_epoch; opens round 1; stores static voter set + config digests)
       └─ every owner member: AdapterManifestStateMachine.apply()   (durable, deterministic)
            └─ AdapterReconciler (async, per node)
                 a. TransferBlob pull (chunked, Merkle-verified, resumable) from group members
                    that hold the digest (the trainer is one of them)
                 b. verify sha256 + signature + base model → AdapterRuntime.stage()
                    (slot key = serving digest + base-model generation; not yet routable)
                 c. ProposeLoRAManifestCommand(receipt{node, incarnation, seq, round, digest,
                    stored|loaded|failed})
  └─ owner leader: all voters of the version's committed voter snapshot loaded for the round
     → commit {activate}; local watchdog timeout or fatal receipt → commit {abort_activation}
       └─ every member applies activate → desired alias (tenant, adapter_id) → digest
  └─ each compatible consumer shard: leader-only DomainFollower polls GetLoRAManifestState of
     the owner (gossip announcement only triggers an early poll) and proposes
     follow{owner_shard, owner_epoch, owner_version, publish payload} in its own group
       └─ same apply → reconcile (TransferBlob from own members, else from owner members)
          → receipts → activate cycle, scoped to the consumer's voters
ActiveAdapterResolver serves only when the local runtime holds the exact desired digest.
Rollback / re-activate = begin_activation(version) on the owner → consumers mirror it
Retire / purge = Raft commands on the owner → consumers mirror retire → drain → unload + GC
Erasure = GDPR erase target on the owner → erasure_hold → automatic retrain → retire (§18.3)
```

### 3.2 Cluster state (Raft state machine, per shard group)

`VersionState`: `PUBLISHED → ACTIVE → SUPERSEDED → RETIRED → PURGED`. Other transitions:

- `PUBLISHED → ABORTED` on activation timeout or a fatal receipt.
- `SUPERSEDED → ACTIVATING → ACTIVE` on rollback (`begin_activation`, then `activate`).
- `ACTIVATING → SUPERSEDED` on `abort_activation` of a rollback round.

An invalid transition is applied as a **recorded rejection** (it does not throw), so all replicas
stay deterministic.

Replicated per `(tenant_id, shard_id, adapter_id)`:

| Field | Meaning |
|-------|---------|
| `publication_high_water` | Highest version ever assigned. It never decreases, including on rollback and purge, so versions are never reused |
| `alias_generation` | Incremented on every alias change. Alias-changing commands carry `expected_alias_generation` (CAS) |
| `active_version`, `active_digest` | Desired alias target |
| `open_round{version, round_id, opened_index}` | At most one open activation round per alias; timeout is driven by a leader watchdog, not a replicated clock |
| `role`, `domain_key`, `owner_epoch` | `owner` or `consumer` for this alias on this shard, the bound `DomainKey`, and the highest committed owner epoch (fencing, §18.2) |
| `last_followed{owner_version, owner_committed_index}` | Consumer only: monotonic follow cursor; a `follow` with an older or equal owner version is a recorded rejection |
| `erasure_holds[]` | Versions blocked by an erasure ticket; `begin_activation` of a held version is rejected `erasure_blocked` (§18.3) |

Replicated per published version: sorted `voters[]` and `group_config_sha256`, captured from the
static group configuration at publish time. The state machine uses this committed snapshot for
receipt validation and activation; it never consults mutable node-local membership during replay.
The bounded dedup table is described in §3.3.

Node-local state (not in Raft; reported through receipts):
`ABSENT → FETCHING → STORED → LOADED(staged) → SERVING`, plus `FAILED(code)`.

**Desired state vs runtime state.** A committed `activate` changes only the **desired** alias.
Receipts are a pre-staging barrier that keeps unready windows short. They do not guarantee
that a runtime stays available, because a node can restart, evict or fail afterwards. Serving
correctness therefore comes from local, exact-digest gating (WP-S2):

- A node serves alias `(shard, adapter_id)` only when its runtime holds `active_digest` on the
  current base-model generation.
- Otherwise it answers 503 `adapter_not_ready`, and its readiness and gossip capabilities are
  withdrawn.

Runtime failures never reject or stall Raft apply.

**Runtime identity.** Runtime slots are keyed by `sha256:<serving_digest>@<base_model_generation>`
and never by alias or by shard-local version. Versions are scoped per shard, so equal version
numbers on two shards are unrelated. A digest that is used by several local shards is loaded
once and reference-counted per `(shard, adapter_id, version)`.

### 3.3 Raft command `themisdb.lora.manifest.v1:<canonical-json>`

Common fields:

| Field | Meaning |
|-------|---------|
| `schema` | `"themisdb.lora.manifest.v1"` |
| `op` | Command type (see below) |
| `request_id` | UUIDv4, idempotency key |
| `tenant_id` | Mandatory (Q7); no default tenant; empty or unknown tenant is a recorded rejection `tenant_required` |
| `shard_id` | Target shard |
| `adapter_id` | Adapter alias, bound 1:1 to a `DomainKey` by the static domain configuration |
| `proposer_node_id` | Proposing node |

`op` values and their payloads:

- `publish` (owner shard only; opens activation round 1):
  - `expected_prev_version` (CAS against `publication_high_water`; the state machine assigns
    `version = publication_high_water + 1`)
  - `domain{name, owner_epoch, domain_config_sha256}`; apply rejects `not_domain_owner` unless
    this shard is the configured owner and `owner_epoch` equals the configured epoch
  - `base_model{name, gguf_sha256, architecture}`
  - `method` (`adalora` \| `lora`)
  - `engine` (`peft` \| `native`)
  - `scope` (e.g. `attn+mlp` \| `output.weight`)
  - `rank_pattern_sha256`, `final_rank`
  - `metrics{eval_loss, baseline_eval_loss}`
  - `training_snapshot{merkle_root, hlc_ts, record_count, classification}` (hashes and counts only;
    never record keys, subject ids or text, §18.3)
  - `voters[]` (sorted static voter ids) and `group_config_sha256`
  - `artifacts[{role: serving|portable, format: gguf|safetensors, sha256, size, chunk_size, chunk_count, chunk_merkle_root}]`,
    ordered as serving GGUF then portable safetensors
  - `provenance{canonical_sha256, signature, key_id, alg}`
  - `activation{policy: all_voters, deadline_ms}`
- `follow` (consumer shard only; opens activation round 1 on the consumer): `owner_shard`,
  `owner_epoch`, `owner_version`, `owner_committed_index`, the owner's `publish` payload fields
  except `voters[]`/`group_config_sha256` (replaced by the consumer's own static voter snapshot),
  `expected_alias_generation`. Apply checks: this shard is a configured consumer of the
  `DomainKey`, its served base model equals `base_model.gguf_sha256`, `owner_epoch` ≥ stored
  epoch, `owner_version` > `last_followed.owner_version`. The local version number equals
  `owner_version`, so `adapter_id@<owner_shard>:<version>` identifies the same digest everywhere.
- `erasure_hold`: `versions[]`, `erasure_ticket_sha256`, `deadline_unix_s` (data, not an
  apply-time clock input). Owner-proposed; consumer mirroring is deferred to WP-F3
  until the command carries verifiable owner-origin authority.
- `begin_activation`: `version`, `expected_alias_generation`, `deadline_ms`. Opens a new round
  for a SUPERSEDED version (rollback). Rejected while another round is open.
- `receipt`: `version`, `round_id`, `node_id`, `node_incarnation` (random 128-bit id per
  process start, encoded as 32 lowercase hex characters), `seq` (monotonic per incarnation),
  `node_state` (`stored` \| `loaded` \|
  `failed`), `error_code`, `serving_sha256`
- `activate`: `version`, `round_id`, `expected_alias_generation`
- `abort_activation`: `version`, `round_id`, `reason` (`timeout` \| `fatal_receipt` \| `operator`)
- `retire`: either a positive `version` or `all: true`; include
  `expected_alias_generation` when the active version is retired
- `purge`: `version`

Deterministic apply rules (all checks use only replicated state and command bytes):

- **Receipt validation at apply time**, not only at RPC admission:
  - `node_id` ∈ the committed `voters[]` snapshot for this version;
  - `serving_sha256` equals the manifest's serving digest;
  - `round_id` equals the open round;
  - `(node_incarnation, seq)` is newer than the stored receipt of that node for that round.
    A new incarnation replaces the node's previous receipt, so a restarted node must report
    again.
- **Activation:** `activate` is accepted only if every voter in the version's committed
  `voters[]` snapshot has a latest `loaded` receipt for this round. It also requires `round_id`
  to equal the open round and `alias_generation == expected_alias_generation`. Success closes
  the round and sets `alias_generation += 1`.
- **Abort:** the leader watchdog proposes `abort_activation{timeout}` after its local monotonic
  timer expires; apply checks only that the round is still open. `abort_activation{fatal_receipt}`
  requires a committed `failed` receipt from a voter in the version's voter snapshot.
  The first committed terminal command wins; no wall-clock value is interpreted during apply.
- **Precedence:** whichever of `activate` / `abort_activation` commits first closes the round.
  The other one is a recorded rejection (`round_closed`).
- **Deduplication:** persist `request_id → {payload_sha256, result, committed_index}` in the
  same `WriteBatch` as the state, capped at 100 k entries and evicted by lowest
  `committed_index`. A retained ID with the same payload returns its recorded result; a
  retained ID with a different payload is rejected as
  `request_id_conflict`. After eviction, ordinary transition guards still make retries safe:
  publish uses `expected_prev_version`, alias changes use `expected_alias_generation`, receipts
  use `(node_incarnation, seq)`, and terminal commands require the round to remain open.

Limits:

- A command is ≤ 64 KiB and is rejected before `propose`.
- Unknown fields are rejected, and so is any other `schema`.
- Non-prefixed log entries are ignored. This is the same pattern as
  `raft_two_phase_commit_decision_store.cpp:88-100`.

### 3.4 RPC surface (`proto/sharding/shard_rpc.proto`, ShardService)

- `ProposeLoRAManifestCommand(LoRAManifestCommandProto) returns (LoRAManifestCommandAck)`:
  - Leader only. Returns `NOT_LEADER` with a leader hint otherwise.
  - The ack carries `{committed_index, applied_version, rejected_reason}`.
  - Add the typed method to the existing `ShardRPCClient` transport, which already implements
    `getLoRAManifestState`. Resolve endpoints with a publisher-specific, verified mTLS
    configuration; `RaftShardManager::raft_peer_config_resolver` creates member clients for
    AppendEntries/vote callbacks and is not an implicit publisher route or authorization.
  - Authorization at RPC admission (a cheap pre-check; the authoritative checks run at apply,
    see §3.3):
    - `publish` requires an exact mTLS publisher binding to principal, tenant, domain,
      base-model digest, and configured owner shard; every command field must match that
      binding. A generic trainer allowlist is insufficient.
    - `follow` is not a publisher RPC operation; reject it on the network write endpoint. The
      leader-only `DomainFollower` on each configured consumer group reads the owner's
      authenticated projection, verifies that the referenced owner version is ACTIVE, matches
      the alias's active version, and has the exact manifest payload, digest and response cursor,
      then calls the local `RaftShardManager` proposal/apply-proof method.
      Define `owner_committed_index` as that verified projection's `cursor_index`: the current
      version record does not retain a stable per-version publish index. Do not trust caller-
      supplied owner fields or add a network lookup to deterministic state-machine apply.
    - `begin_activation` / `activate` / `abort_activation` / `retire` / `purge` require an
      exact tenant/domain/adapter authorization binding. The leader's own activation driver
      bypasses the network.
    - `receipt` requires `node_id == mTLS peer id`.
- `GetLoRAManifestState(shard_id)`:
  - **Current source differs:** the request contains only `shard_id`; the response contains
    `{shard_id, cursor_index, cursor_term, canonical_projection, projection_sha256}`. The
    server binds an exact X.509 identity to a shard, requires a READY projection, and checks its
    cursor against the local Raft commit boundary and term.
  - The response is the full shard projection, not a tenant/domain-filtered record. Grant read
    access only to dedicated service identities that are permitted to see that shard's complete
    manifest state; do not treat it as a user-scoped API.
  - A local committed-prefix response is not a leader/linearizability guarantee. Job aggregation
    and consumer `DomainFollower`s must validate the shard, projection digest, cursor, and exact
    owner version/payload they rely on; the consumer follow cursor uses the verified
    `cursor_index`.
- `TransferBlob(BlobTransferRequest) returns (stream BlobChunk)`: the existing, unimplemented
  declaration is **reshaped** into a content-addressed pull.
  - Request: `{tenant_id, shard_id, sha256, start_chunk, max_chunks, correlation_id}`.
  - Chunk: `{sha256, chunk_index, data, chunk_sha256, merkle_siblings[]}`.
  - A node serves a digest to a peer if **either** condition holds:
    1. **Group source:** the serving node applied a manifest of `shard_id` that references the
       digest, and the peer is a voter of `shard_id` in the serving node's applied
       configuration. The trainer is an owner voter, so the first fetch inside the owner group
       is a group-source fetch.
    2. **Owner source:** the serving node is a voter of the owner shard, it applied a non-purged
       owner manifest that references the digest, and the peer is a voter of a consumer shard
       configured for that `DomainKey` in the static domain and shard configuration (both are
       local config with digests; no remote lookup).
  - Only weight artifacts (serving GGUF, portable safetensors) are servable; training snapshots,
    JSONL and lineage data have no transfer path (§18.3).
  - The compression/target-shard fields and `VerifyBlob` are deleted. Clients verify locally,
    and the proto is not released yet, so no compatibility shim is needed.

### 3.5 REST surface (`/api/v1/llm/lora`, handled only by `LoRAApiHandler`)

| Method | Path | Semantics |
|--------|------|-----------|
| POST | `/adapters` | Train job (`dataset_id`+`limit` or inline `samples`, `engine`, `target_shards`, AdaLoRA params). Returns 202 with `job_id` |
| GET | `/jobs/{id}` | Phases `queued, running, trained, admitted, published{index,version}, active, failed{reason}` + per-node receipts |
| GET | `/adapters`, `/adapters/{id}` | Locally applied state machine view, including `applied_index` |
| POST | `/adapters/{id}/versions/{v}/activate` | Promote / rollback: `begin_activation` (body carries `expected_alias_generation`), then the activation driver |
| DELETE | `/adapters/{id}/versions/{v}`, `/adapters/{id}` | Retire (purge after grace) |
| POST | `/query`; `/api/v1/llm/inference` with `lora` (+ optional `lora_shard`) | Resolve alias → active digest → local runtime handle. 503 `adapter_not_ready` + `Retry-After` if not SERVING locally; 409 `ambiguous_adapter_alias` if local shards map the alias to different digests and no `lora_shard` is given |
| GET | `/adapters/{id}/provenance`, `/audit`, `/snapshots`, `/verify` | Unchanged read/verification endpoints |

Alias resolution has **one** enforcement point: `LlamaWrapper`'s request-LoRA bind
(`src/llm/llama_wrapper.cpp:3045-3047,3315-3317`) calls the injected `ActiveAdapterResolver`.
Every ingress path (HTTP, RAG, gRPC, AQL, `AIOrchestrator`, ingestion bridge, mode specs) passes
the alias unchanged, and none of them loads adapters itself. The response reports
`lora_used = <adapter_id>@<version>#<digest>`.

Removed endpoints: see §5.

### 3.6 Configuration (server YAML; fail-closed validation at startup)

`llm.lora.enabled` must be `true`. The remaining keys:

| Key group | Keys |
|-----------|------|
| `llm.lora.training.engines.peft` | `python`, `script`, `hf_base_model` |
| `llm.lora.training.engines.native` | `enabled`, `base_model_gguf` |
| `llm.lora.training` | `strategy_file` (`config/lora/adalora_optimization_strategy.yaml` via `adalora_strategy_config.h`) |
| `llm.lora.artifacts` | `root`, `max_bytes` (default 2 GiB) |
| `llm.lora.blobs` | `root`, `max_parallel_fetches` (2), `max_serve_streams` (4), `serve_mbps_limit` |
| `llm.lora.signing` | `key_id`, `private_key_path` |
| `llm.lora.verification` | `trusted_keys[]` |
| `llm.lora.distribution` | `activation_policy` (`all_voters`), `activation_deadline_s` (300), `retain_loaded_previous` (1), `purge_grace_s` (3600), `max_active_adapters_per_node`, `source_retention_s` (86400), `drain_timeout_s` (30) |
| `llm.lora.runtime` | `max_adapter_backend_bytes` (retained llama.cpp adapter allocations per base-model generation; triggers generation recycling, D13) |

If LoRA is enabled and either the signer or the verifier is missing, startup aborts. Policy P
stays fail-closed.

---

## 4. Decisions (autopilot assumptions; revisit in Phase 1 review)

| ID | Decision | Rationale | Rejected alternative |
|----|----------|-----------|----------------------|
| D1 | Reuse the existing provider/backend/admission interfaces only if native optimizer state and output satisfy the canonical signed Safetensors-to-GGUF path. Keep the current `output.weight` AdaLoRA pipeline and the patched llama.cpp Attention/MLP trainer distinct until their optimizer/checkpoint mapping is validated. Select engine and device explicitly per job; no fallback. | Reuse established contracts without claiming an adapter-only bridge across incompatible training and artifact formats; GPU training remains a separate qualification target, not evidence supplied by CPU tests | A parallel native pipeline, direct-GGUF admission bypass, second serializer/signature, or silent engine/device fallback |
| D2 | Native AdaLoRA becomes P·Λ·Q (Λ = per-triplet vector):<br>• sensitivity `|w·∇w|` with EMA Ī/Ū;<br>• triplet score;<br>• cubic budget schedule;<br>• **masking** of λ during training (paper), compaction to an active prefix only at export;<br>• orthogonality regulariser.<br>Checkpoint format **v3**; v1/v2 are rejected (no reader, no converter). | Paper conformance (arXiv:2303.10512). Same fold formula as `themis_lora_train.py:404-445` | Keeping B·A with physical pruning (not paper-conformant; prevents reactivation) |
| D3 | Distribution is scoped to the **shard Raft groups** of `RaftShardManager`, with explicit `target_shards`. Each group commits independently; this does not establish a unique domain owner across groups. Select and verify a single quorum-committed ownership authority before implementing owner transitions. Static voter configuration remains subject to mismatch checks. | Reuses existing shard boundaries without assuming independent commits establish global ownership | Uncommitted local lease or independent configuration rollout as the ownership authority |
| D4 | Keep the orchestrator's pinned MVCC snapshot as the canonical **publishable** training source, using the existing `TrainingSnapshotReader` and provider contracts. Keep existing AQL/docs.db providers for supported local training workflows; do not let an unpinned result publish through the Raft path. | Provenance and Merkle fingerprint must cover all data used by a cluster-published artifact | Removing established providers or adding a parallel sample reader |
| D5 | Raft carries **manifests and receipts only**; blobs move by **pull** (`TransferBlob`) with 1 MiB chunks, a per-chunk Merkle proof and resume from the last verified chunk. Sources are group members holding the digest, or the trainer **seed** under a persisted `PublicationGrant` (§3.4). | 1 MiB command limit; resumable and verifiable; no push storms. The seed grant solves the first fetch when the trainer is outside the group | Blob bytes in the log; HTTPS whole-payload push (`SecureTransportClient`); forcing the trainer into every target group (Q4) |
| D6 | Reuse the optional DB committed-prefix callback where appropriate and add only the dispatch needed by the LoRA manifest store: ordered replay on every replica and durable `last_applied` atomically with LoRA state. Extend the existing snapshot extension flow to capture/restore LoRA at the same Raft index; retain the 2PC store's existing capture/restore contract. | The callback exists but does not itself implement LoRA state-machine delivery or recovery | Leader-only scan; moving or redesigning the 2PC store |
| D7 | Durable cluster truth = `AdapterManifestStateMachine` (RocksDB). `AdapterRegistry` stays a **node-local runtime index**, rebuilt by the reconciler and updated through existing hot-load APIs. | One cluster source of truth; reuse the current inference registry | A second durable adapter registry |
| D8 | Activation requires every voter in the version's committed static voter snapshot to report `loaded` for the current round. A committed activation sets the **desired** alias only. Each node serves an alias only while its runtime holds the exact active digest; `/api/v1/llm/ready` remains false until every desired alias is SERVING locally. A leader-local watchdog proposes timeout abort; apply itself does not depend on wall-clock time. | Deterministic apply; no partial serving guarantee; runtime failures cannot stall Raft apply | Dynamic/joint-consensus membership; quorum activation with redirect; treating receipts as permanent serving guarantees |
| D9 | Package format per user requirement 2026-11-10:<br>• serving GGUF is distributed to every member;<br>• portable safetensors is distributed to every member as well;<br>• both carry the verified provenance metadata/signature;<br>• GGUF is produced once on the trainer node (no per-node Python). | Preserves the explicit format decision while reusing the existing signer/converter | Per-node conversion |
| D10 | Remove only superseded publication/serving paths that conflict with the Raft authority (§5). Keep unrelated storage, checkpoint, provider and local-training consumers working through their existing contracts; no new compatibility shims or dual cluster authorities. Record actual breaking changes in module roadmaps and `CHANGELOG.md`. | Avoid turning a Raft distribution feature into an unrelated removal of supported module APIs | Global deletion of services merely because one caller overlaps |
| D11 | Do not add a Raft group-configuration state machine or dynamic-membership workflow. V1 requires externally provisioned identical static voter lists; each publish records the sorted list and digest, and a node with a mismatch fails closed before staging or reporting receipts. | The current shard path does not provide safe replicated membership changes; this keeps the E2E within the existing boundary | A cross-cutting membership rewrite bundled into LoRA distribution |
| D12 | **Runtime identity = digest.** `MultiLoRAManager` slot id = `sha256:<serving_digest>@<base_model_generation>`. Aliases are qualified by shard. `loadLoRA` rejects an existing id whose path or digest differs (fixes the silent cache hit at `multi_lora_manager.cpp:539-572`). | Prevents serving stale weights under a reused id; shards assign versions independently | Alias or shard-local version as `lora_id` |
| D13 | **Adapter memory reclamation by base-model generation recycling.** b7974 frees adapters only with the model (`llama-adapter.cpp:474-476`). When retained backend bytes exceed `max_adapter_backend_bytes`, the runtime: (1) loads generation g+1 of the base model, (2) stages every desired digest on it, (3) switches new requests to g+1, (4) drains g, (5) frees g. Capacity admission counts retained bytes, not live slots. | Repeated immutable versions would otherwise exhaust memory despite bounded live slots | Patch llama.cpp to free single adapters (Q5); ignore retained memory |
| D14 | **Leader-watchdog timeout.** The activation driver starts a local monotonic timer when it observes an open round and proposes `abort_activation{timeout}` on expiry. Apply accepts it only while that same round is open; the first committed activate/abort closes it. A leader change restarts the watchdog from observation, so v1 promises bounded retries and deterministic terminal ordering, not a replicated absolute deadline. | Raft log entries do not carry a trusted publication clock (`raft_log.cpp:837` passes the default 0); no new clock subsystem is justified here | Treating local wall-clock timestamps or snapshot HLC as consensus time |

---

## 5. Path retirement and rewrite list (= breaking changes, no shims)

| Retire / rewrite | Location | Target behavior |
|--------|----------|-------------|
| `AdapterSyncManager` (newest-wins push) + tests | `include/llm/lora_framework/adapter_sync_manager.h`, `src/llm/lora_framework/adapter_sync_manager.cpp`, `cmake/LLMIntegration.cmake:107`, `tests/test_adapter_sync.cpp`, `tests/legacy/adapter/test_adapter_sync.cpp`, `tests/CMakeLists.txt:600,923` | Raft manifest + reconciler |
| `POST /api/v1/lora/receive`, `handleReceiveAdapter` | `src/server/lora_api_handler.cpp:151,234,1517-~1720`, `include/server/lora_api_handler.h` | `TransferBlob` pull |
| Node-local `POST …/adapters/{id}/load`, `…/unload`, `PUT …/adapters/{id}`, `/api/v1/llm/loras/load`, `/api/v1/llm/loras/unload` | `src/server/lora_api_handler.cpp:208,215-217`, `src/server/llm_api_handler.cpp:202-203` | `activate`/`retire` commands (versions are immutable) |
| Inline fabricated LoRA training response | `src/server/http_server.cpp:6392-6438` | `LoRAApiHandler` routing |
| `lora_artifact_distribution` (in-memory store, push receipts) + test | `include/sharding/lora_artifact_distribution.h`, `src/sharding/lora_artifact_distribution.cpp`, `cmake/CMakeLists.txt:3042`, `cmake/ModularBuild.cmake:1234`, `tests/sharding/test_sharding_phase5_lora_distribution.cpp` | `AdapterManifestStateMachine` (the Raft log is the ordered audit trail) |
| Push-sync-specific tests and assertions | The exact `AdapterSyncManager` / `lora_artifact_distribution` cases identified by the Phase 1 symbol-reference inventory; do not delete broad LoRA framework tests or their docs wholesale | Focused Raft publish/fetch/activate/retire tests in §9; retain unrelated local-storage and training coverage |
| Synchronous node-local adapter loading via `LoRAOrchestrator::loadAdapter` / `isLoaded` | `src/query/functions/lora_functions.cpp:283-284`, `src/llm/applications/themis_help_lora.cpp:228,495,584,676`, `src/server/lora_api_handler.cpp:957` | Reconciler loads; `ActiveAdapterResolver` serves or returns `adapter_not_ready` |
| Per-ingress raw adapter-id binding (no resolution) | `src/server/http_server.cpp:6103-6104` (RAG), `src/server/llm_api_handler.cpp:396,724`, `src/server/llm_grpc_service.cpp:143,230`, `src/aql/llm_aql_handler.cpp:932,1133,1380`, `src/llm/ai_orchestrator.cpp:1078-1079,1673`, `src/llm/llm_ingestion_bridge.cpp:49` | Ingress passes the alias unchanged; the single resolution point is the `LlamaWrapper` bind (§3.5). These lines stay, but their semantics become "alias" (documented, tested) |
| `AdapterRegistrar` callback | `include/llm/lora_framework/lora_orchestrator.h:122,229` | `IAdapterPublisher` |
| `AdaLoRATrainingConfig::load_for_inference` and direct `model.loadLoRA` side effect | Removed in #8652 on 2026-12-02 | Finalized training artifacts flow to the separate orchestrator admission/publish path; provider-based and AQL/docs.db source contracts remain |
| Checkpoint v2 reader | `src/training/ada_lora_adapter.cpp:899,1104-1225` | v3 only |
| Legacy `llama_lora_adapter_*` shim + shim tests (retired 2026-12-07) | `src/llm/llama_lora_adapter.cpp`, shim-only cases in `tests/llm/test_gpu_lora_integration.cpp` | `MultiLoRAManager` is the canonical runtime API; no fallback or migration shim |
| `RaftConsensusAdapter::onCommit` no-op storage | `src/sharding/raft_consensus_adapter.cpp:743-753` | Wired to the apply dispatcher (or deleted if there is no caller; decided in Phase 1) |
| `LLMPluginManager` gossip announce on node-local load/unload | `src/llm/llm_plugin_manager.cpp:688-762,884` | Announce on applied `activate`/`retire` |
| Docs describing push sync | `docs/en/lora/LORA_CROSS_SHARD_SYNC.md`, `docs/en/lora/LORA_CROSS_SHARD_TRANSFER.md`, `docs/de/implementation/IMPLEMENTATION_SUMMARY_LORA_TRANSFER.md` | One rewritten `docs/en/lora/LORA_RAFT_DISTRIBUTION.md`; the old files are deleted (no semantic duplicates) |

Gate: `test_no_removed_lora_symbols` fails if explicitly retired push-sync symbols, removed
node-local publication routes, or the fabricated training handler remain in executable source.
It must not ban retained storage/provider symbols, test documentation, or unrelated local workflows.

The table above is the inventory known on 2026-11-26. Phase 1 must produce the **complete**
caller and build-target inventory (C++ symbol references, not text search) as
`ai_working/E2E_ADALORA_REMOVAL_INVENTORY.md`. Each entry is marked "rewrite for Raft-published
adapters", "remove superseded distribution path", or "retain existing non-cluster consumer".
No entry may introduce a compatibility or migration shim.

**Explicit retention boundary:** Do not delete `LoRAStorageService`, its RocksDB/blob
implementations, or unrelated checkpoint, training, help-app and benchmark consumers as a
blanket cleanup. Keep those existing contracts where they serve local workflows. For a
Raft-published adapter, `AdapterManifestStateMachine` owns version/activation truth and the
publisher/resolver is the only distributed path; retained storage APIs may not independently
publish or activate that same adapter. Phase 1 inventories any actual serving bypass and changes
only those call sites.

---

## 6. Work packages and critical path

| WP | Scope | Depends on | Size |
|----|-------|-----------|------|
| WP-R1 | Minimal committed-entry dispatch for LoRA + same-index LoRA snapshot extension using existing Raft snapshot and 2PC capture/restore contracts | – | M |
| WP-R2 | `AdapterManifestStateMachine` + command codec + snapshot extension (rounds, alias CAS, static voter snapshot, monotonic-index dedup) | R1 | L |
| WP-D1 | `AdapterBlobStore` (CAS, staging, Merkle, publication grants, GC) + `TransferBlob` server/client + `GetLoRAManifestState` | R2 (authz lookup) | L |
| WP-D2 | `AdapterReconciler`, `IAdapterRuntime` / `MultiLoRAAdapterRuntime` (digest-keyed slots, generation recycling, drain), receipts, `ProposeLoRAManifestCommand`, activation driver | R2, D1 | L |
| WP-T1 | Native AdaLoRA paper math (P·Λ·Q, EMA, schedule, orth reg, masking, v3 checkpoint) | – | M |
| WP-T2 | Native backend adapter over `AdaLoRATrainingPipeline::trainFromProvider()` (snapshot provider, existing package finalization, no direct load) | T1 | M |
| WP-T3 | Orchestrator: engine selection, two-stage `ArtifactAdmission`, signing order, `IAdapterPublisher` / `RaftAdapterPublisher`, publication grants, job phases | R2, D1 | M |
| WP-S1 | Server wiring: `LoRAApiHandler` routing, config, signer/verifier, `RaftShardManager` bootstrap, state machine registration per shard, lifecycle | R1, T3, DIS-05 | L |
| WP-S2 | Routing: `ActiveAdapterResolver` injected into the `LlamaWrapper` bind (single enforcement point), readiness gate, gossip announce from local SERVING state | D2, S1 | M |
| WP-S3 | Inference cache key includes the active adapter digest + scale (finding E.7, 2026-11-10) | – | S |
| WP-X | Removals (§5) driven by the Phase 1 inventory; rewrite or delete every caller; grep gate | after replacements land | L |
| WP-Q | Tests (§9) | per WP | L |
| WP-P | Performance/hardening (§10) | Q | M |
| WP-Doc | Docs/wiki sync (§12) | all | M |

Critical path: **R1 → R2 → D1 → D2 → T3 → S1 (DIS-05) → 3-node E2E**. T1 → T2 run in
parallel where interfaces permit.

---

## 7. Implementation phases

### Phase 1: Design / API contract (Target: 2026-12)

- [ ] ADR `docs/en/architecture/ADR_LORA_RAFT_DISTRIBUTION.md` covering D1-D14, the state diagrams from §3.2, static membership constraints and activation/failure semantics (Target: 2026-12)
- [ ] API contract `ai_context/api_contracts/LORA_DISTRIBUTION_CONTRACT.md`. It covers the command schema from §3.3 (JSON Schema), the proto changes from §3.4, the REST changes from §3.5 and the error codes (Target: 2026-12)
- [ ] Extend the existing Raft committed-entry and snapshot seams for LoRA (Target: 2026-12). Keep the public surface minimal: ordered committed-entry delivery, durable LoRA `last_applied`, and a named LoRA snapshot extension. Do not introduce group-configuration APIs or move the 2PC decision store.
- [ ] Headers under `include/llm/lora_framework/` (Target: 2026-12):
  - `adapter_manifest_command.h` (codec, limits);
  - `adapter_manifest_state_machine.h` (read API, observers);
  - `adapter_blob_store.h`;
  - `adapter_runtime.h` (`IAdapterRuntime`);
  - `adapter_reconciler.h`;
  - `adapter_publisher.h` (`IAdapterPublisher`, `RaftAdapterPublisher`);
  - `artifact_admission.h`.
- [ ] Phase 1 verification checks (Target: 2026-12):
  - `RaftConsensusAdapter::onCommit` callers (wire or delete);
  - `DistributedGateway`'s standalone `RaftConsensus` (`src/server/distributed_gateway.cpp:231-234`): does it conflict with S1?
  - `ITrainingSampleProvider` availability for T2;
  - the `llama_lora_adapter.cpp` shim callers.
- [x] Complete impact inventory `ai_working/E2E_ADALORA_REMOVAL_INVENTORY.md` for `LoRAStorageService`, `AdapterSyncManager`, `LoRAOrchestrator::loadAdapter`/`isLoaded`, `AdapterRegistrar`, `lora_artifact_distribution`, removed routes, build targets, benchmarks, tests and docs. Semantic index tools were unavailable; the inventory records the limitation and uses direct source/call-chain inspection and repository-wide symbol/reference searches as fallback (2026-12-02).
- [ ] Update `ROADMAP.md`, `src/llm/ROADMAP.md`, `src/training/ROADMAP.md` and `src/sharding/ROADMAP.md`: add Phase 1-6 checkbox items that reference this plan, plus "Breaking Changes" entries (Target: 2026-12)

### Phase 2: Core implementation (Target: Q1 2027)

**WP-R1: LoRA committed-entry apply + snapshot integration** (`src/sharding/raft_consensus.cpp`, `raft_shard_manager.cpp`, existing snapshot extension integration)

- [ ] Register the LoRA manifest applier with the existing commit lifecycle before group start; reject duplicate registration and commands with an invalid schema/prefix (Target: Q1 2027)
- [ ] Ordered LoRA apply (Target: Q1 2027):
  - waits on a condition variable that is signalled on commit-index advance;
  - replays committed entries in `(lastApplied, commitIndex]` in order; non-LoRA entries advance the LoRA cursor without changing manifest state;
  - takes no Raft mutex while calling `apply`.
- [ ] Snapshot integration (Target: Q1 2027):
  - capture the LoRA extension at the same Raft index as the existing snapshot;
  - restore LoRA state before replay resumes at K+1;
  - preserve the existing 2PC decision-store capture/restore owner and contract; do not make LoRA work conditional on a 2PC refactor.
- [ ] Compaction handling: if a machine's durable `lastApplied < snapshot_index` at startup, restore from the snapshot first (Target: Q1 2027)

**WP-R2: Manifest state machine** (`src/llm/lora_framework/adapter_manifest_*.cpp`)

- [x] Codec (Target: Q1 2027): `AdapterManifestCommand` now enforces canonical
  sorted-key JSON, prefix `themisdb.lora.manifest.v1:`, a 64 KiB command cap,
  strict operation/nested-field validation, lowercase-hex digests, UUIDv4
  request IDs and duplicate-key rejection. Object-scoped duplicate tracking
  permits identical field names in distinct nested/sibling objects.
- [x] Deterministic transitions from §3.2: publish/follow, alias-generation
  CAS, activation rounds, retire/purge, owner-side erasure holds, and request-ID
  dedup/conflict behavior are persisted with the consumer cursor. Consumer
  mirroring of an owner hold remains open under WP-F3 pending verifiable
  owner-origin authority.
- [x] Apply-time validation as in §3.3:
  - receipts are checked for membership in the manifest's committed static voter snapshot, digest, round, and `(incarnation, seq)` ordering;
  - `activate` requires a latest `loaded` receipt for this round from every voter in that snapshot, plus the alias CAS;
  - otherwise the command is a recorded rejection.
- [x] No wall-clock reads in apply: the leader watchdog represents timeout as
  a committed abort command and terminal ordering follows log order.
  Bootstrap owner epoch is fixed at 1; owner transfer and WP-F1 fencing remain
  open.
- [x] Persistence: the per-shard manifest projection and durable
  index/term/command digest cursor are committed atomically in one durable
  RocksDB transaction. Version state remains scoped by
  `(tenant_id, shard_id, adapter_id)` within the projection; the physical
  storage layout differs from the individual-key sketch above.
- [ ] Observers: `onVersionStateChanged`, `onAliasChanged`, `onReceipt`. They are invoked after the durable write and outside locks, on an executor, never on the applier thread (Target: Q1 2027)
- [x] Snapshot extension `themisdb.lora.manifest-state.v1`: checksummed
  complete consumer projection, pinned config/shard identity, and exact
  index/term validation; restore atomically replaces only this consumer's
  projection and is idempotent.

**WP-D1: Blob store + transfer**

- [~] File-backed `AdapterBlobStore` local primitives (Target: Q1 2027):
  - implemented CAS streaming, Merkle chunk receive/fetch, persisted publication grants,
    version references, and explicit purge-deadline GC; consumer integration and
    focused test execution remain open.
  - layout `<root>/sha256/<aa>/<digest>.<ext>`, `<root>/staging/<digest>.part` + `.progress` (last verified chunk);
  - fsync of file and directory, atomic rename;
  - streaming `putFile()` and chunk-sink `fetch()` APIs; digest/Merkle computation and transfer are bounded-memory;
  - single-flight per digest;
  - quota and size cap;
  - reference counts per `(shard, adapter_id, version)` across all local groups;
  - persisted `PublicationGrant{shard_id, digests, request_id, created_at_unix_s}` records that pin seed blobs until release (§3.4); this local retention timestamp is not Raft state or an apply-time input;
  - GC after `purge` + grace.
- [ ] Chunk Merkle helper: 1 MiB chunks, SHA-256 binary tree (duplicate last node on odd levels), proof generation and verification. Used by the trainer `put()` and by the client (Target: Q1 2027)
- [ ] `TransferBlob` server in `src/sharding/shard_rpc_server.cpp` (Target: Q1 2027):
  - authorization as in §3.4: **group source** (an applied manifest references the digest and the peer is a voter in the applied configuration) **or seed source** (an unexpired local `PublicationGrant`, and the peer is a voter per `GetLoRAManifestState` of that group, cached ≤ 30 s);
  - reads only from the CAS;
  - `max_serve_streams` semaphore plus a token bucket;
  - deadline 5 min per call, `max_chunks` ≤ 256.
- [ ] `ShardRPCClient::fetchBlobChunks(peer, shard_id, sha256, start_chunk, max_chunks, sink)` (Target: Q1 2027):
  - verifies each chunk against its Merkle proof before the sink writes it;
  - rejects stream mixing (digest/correlation mismatch);
  - no internal retry (the reconciler owns retries).
- [ ] Proto (Target: Q1 2027): reshape `BlobTransferRequest`/`BlobChunk`, delete `VerifyBlob`, add the `ProposeLoRAManifestCommand` and `GetLoRAManifestState` messages, regenerate.
- [ ] Seed-grant release task on the trainer (Target: Q1 2027):
  - polls `GetLoRAManifestState` per target shard;
  - releases a grant when every voter of the open round reports `stored|loaded`, or on abort/retire, or after `source_retention_s`.

**WP-D2: Reconciler, runtime, receipts, activation**

- [ ] `AdapterReconciler` (one per node, all local shard groups) (Target: Q1 2027):
  - inputs: state machine observers plus a full scan at startup;
  - computes desired vs actual;
  - bounded worker pool (`max_parallel_fetches`);
  - source selection: group voters with a committed `stored|loaded` receipt, then `seed_nodes`; skip sources that failed recently;
  - jittered exponential backoff;
  - cancellation on retire.
- [ ] After download (Target: Q1 2027): verify whole-file sha256, the provenance signature (`AdapterProvenanceVerifier`, `require_signed_hot_load=true`) and the base model identity. Then `IAdapterRuntime::stage()`, then a `loaded` receipt; on failure a `failed(code)` receipt.
- [ ] `MultiLoRAAdapterRuntime` (production `IAdapterRuntime`) (Target: Q1 2027):
  - slot id `sha256:<serving_digest>@<base_model_generation>` (D12);
  - `MultiLoRAManager::loadLoRA` rejects an existing id whose path or digest differs instead of returning a cache hit (fixes `multi_lora_manager.cpp:539-572`);
  - uses `MultiLoRAManager::loadLoRA` + `initializeLoRAWithModel(lora_id, model, BaseModelIdentity)`;
  - updates the `AdapterRegistry::hotLoad` runtime index;
  - staged adapters are pinned (not LRU-evictable) up to `max_active_adapters_per_node`; beyond that, `failed(capacity)`;
  - capacity admission counts retained backend bytes per base-model generation, not only live slots.
- [ ] Base-model generation recycling (D13) (Target: Q1 2027):
  - triggered when retained adapter bytes exceed `max_adapter_backend_bytes`;
  - loads generation g+1, stages every desired digest on it, then switches new requests to g+1;
  - drains g (awaits completion; cancels after `drain_timeout_s` and still awaits), then frees g;
  - readiness stays true only if g+1 holds every desired digest; the transition is visible in metrics.
- [ ] Receipt reporting (Target: Q1 2027):
  - `ProposeLoRAManifestCommand(receipt)` goes to the leader (leader hint / DIS-05 routing);
  - every receipt carries `node_incarnation` (new per process start), a monotonic `seq` and the open `round_id`;
  - the node re-reports until the receipt appears in the applied state;
  - after a restart, the node reports from scratch under its new incarnation.
- [ ] Activation driver, leader only, restartable after failover (Target: Q1 2027):
  - watches the applied rounds and receipts;
  - proposes `activate{round_id, expected_alias_generation}` when every voter of the current configuration has a latest `loaded` receipt;
  - starts a local monotonic timer when it observes the open round and proposes `abort_activation{timeout}` on expiry; on leadership change, the new leader restarts the watchdog from its observation;
  - proposes `abort_activation{fatal_receipt}` on a fatal receipt from a voter in the committed voter snapshot;
  - a new leader resumes purely from the state machine state.
- [ ] Rollback flow: `begin_activation(version)` opens a new round. Reconcilers re-stage the SUPERSEDED version (it may have been unloaded) and send fresh receipts for that round before `activate` (Target: Q1 2027)
- [ ] Desired state → runtime (generation-fenced, asynchronous; never blocks apply) (Target: Q1 2027):
  - on an applied alias change, the reconciler stages the desired digest if it is missing, then atomically swaps the local alias → handle mapping;
  - each swap carries the applied `alias_generation`, and a swap with an older generation is discarded;
  - on local load failure or eviction, the alias is withdrawn locally (503, readiness false, gossip capability withdrawn) and reconciliation retries.
- [ ] Draining (Target: Q1 2027):
  - runtime handles are immutable and reference-counted per request, held until the request completes;
  - supersession, retire and purge first stop new admission for that digest, then wait for in-flight requests;
  - after `drain_timeout_s`, in-flight requests are cancelled and **awaited**; an adapter is never detached while references remain;
  - `superseded`: the version stays loaded if it is within `retain_loaded_previous`, otherwise it is drained and unloaded;
  - `purge`: CAS GC after drain and grace.

**WP-T1: Native AdaLoRA math** (`include/training/ada_lora_adapter.h`, `src/training/ada_lora_adapter.cpp`)

- [x] Layer state: `P (out×r)`, `Λ (r)`, `Q (r×in)`, scale `alpha/(r_init+1e-5)` (same as `themis_lora_train.py:75,427`), mask, `Ī/Ū` for P, Λ and Q, and the step counter. (Verified 2026-12-07.)
- [x] Define every declared method:
  - `updateImportanceFromGradients` (sensitivity `I=|w·g|`, EMA `Ī=β1Ī+(1−β1)I`, `Ū=β2Ū+(1−β2)|I−Ī|`, score `S_i = s(λ_i) + mean_j s(P_ji) + mean_j s(Q_ij)`, `s=Ī·Ū`);
  - `setSensitivityBetas` ([0,1));
  - `getTripletScores`;
  - `setBudgetSchedule` / `budgetAt` (cubic; the edge rules from `E2E_LORA_BLOCKED_ITEMS.md` §B.6);
  - `orthogonalityPenalty` (`‖PᵀP−I‖²_F + ‖QQᵀ−I‖²_F`) and its gradients (`4P(PᵀP−I)`, `4(QQᵀ−I)Q`).
- [x] Every `deltaT` steps inside the budget phase, `reallocateRanks(budget)` **masks** λ for low scores (a global top-b across layers with a deterministic tie-break; each layer keeps ≥ 1). P and Q keep training, so triplets can be reactivated. `finalize()` compacts to the active prefix and fixes `rank_pattern`. (Verified 2026-12-07.)
- [x] Export fold `ΔW = c·P·diag(Λ_masked)·Q` → plain LoRA `lora_a/lora_b` with `alpha = target_alpha`, identical to `adalora_to_lora_lists`. (Verified 2026-12-07.)
- [x] Checkpoint v3:
  - contents: P, Λ, Q, mask, EMA state, schedule, step, betas, `orth_reg_weight`, `delta_t`, alpha;
  - `loadFromFile` parses into a fresh `Impl` and swaps only on success;
  - every other version is rejected;
  - remove the header warning (`ada_lora_adapter.h:62`).

**WP-T2: Native backend adapter** (existing `AdaLoRATrainingPipeline` and backend interface)

**Blocking contract gap (source-traced 2026-12-05):** the native llama.cpp
trainer saves a fixed-rank Attention/MLP adapter directly as GGUF, while the
canonical orchestrator requires a Safetensors package that is verified and
signed before the existing converter produces serving GGUF. The current
`AdaLoRATrainingPipeline` instead optimizes `output.weight` and owns a separate
AdaLoRA checkpoint/export state. These paths do not compose through a backend
adapter alone. Do not report native training as admitted by wrapping the direct
GGUF saver, bypass Safetensors admission, or add a parallel serializer/signing
path. Resolve one canonical artifact and optimizer-state contract before
implementing WP-T2.

**Source recheck (2026-12-11):** the native pipeline still writes only GGUF;
its `AdaLoRATrainingConfig` does not expose all backend schedule fields
(`tinit`, `tfinal`, `beta1`, `beta2`, `orth_reg_weight`) and it returns no
holdout or baseline evaluation. `SafetensorsPackageValidator` is read-only;
the existing PEFT producer uses the Python `safetensors` library and emits
`adapter_model.safetensors` plus `adapter_config.json`. The orchestrator
validates that package, signs/re-writes its metadata when configured, and
regenerates GGUF through the existing converter. A backend wrapper alone
cannot bridge these differences; no direct-GGUF or checkpoint-as-package
fallback is acceptable. Keep WP-T2 blocked until the shared artifact-writer
and optimizer/checkpoint ownership contract is explicitly settled.

- [?] Adapt the existing native pipeline to `ILoRATrainingBackend::train(request, progress, cancel)` (Target: Q1 2027):
  - consumes the orchestrator's existing bounded snapshot/provider input;
  - reuses the established native model/training lifecycle and verifies the configured base-model fingerprint;
  - applies `AdaLoRAScheduleParams` (init_r, target_r, tinit, tfinal, deltaT, β1, β2, orth_reg_weight);
  - runs a holdout eval and a baseline eval loss.
- [x] Remove `load_for_inference` and the direct `loadLoRA` side effect; native training now produces an artifact without changing serving state (Target: Q1 2027)
- [?] Adapt the native pipeline to the existing backend seam and return its
  artifact and metrics to the same admission path as PEFT. Keep provider,
  AQL/docs.db source contracts; the Raft publish entry point requires the
  orchestrator's pinned snapshot (Target: Q1 2027; removal completed for
  #8652 on 2026-12-02).
- [?] Use the existing safetensors package and PEFT converter/finalization path. Add native training metadata (`themis.training.engine=native`, actual target names/shapes and backend/device profile, `themis.adapter.rank_pattern`, `themis.training.adalora.*`) through the existing canonical metadata interface; do not add a parallel `AdapterPackageWriter` or signature format (Target: Q1 2027)

**WP-T3: Orchestrator** (`src/llm/lora_framework/lora_orchestrator.cpp`)

- [ ] Engine registry `setTrainingBackend(engine_name, backend)`. A job with an unknown or unconfigured engine fails with 503 `engine_unavailable`; there is no fallback (Target: Q1 2027)
- [ ] Existing artifact finalization sequence plus Raft admission (Target: Q1 2027):
  1. Reuse `verifyPackage()` / `checkStructure()` for package shape, base model, finite metrics and configured size/evaluation limits.
  2. Reuse `finalizeProvenance()`: verify the pinned snapshot, sign canonical safetensors metadata, verify the signature, then regenerate GGUF through the existing converter so signed `themis.*` metadata is preserved.
  3. Reuse `finalizeArtifact()` to validate the final GGUF and compute final file digests.
     Its current parser checks GGUF metadata and tensor descriptors only; the
     convenience-manifest file hash is not part of the provenance signature and
     does not prove tensor-byte equivalence with the signed safetensors package.
     Before Raft publication, define and test the converter-output integrity
     contract separately from the manifest's transfer-digest check.
  4. Stream the finalized file into `AdapterBlobStore.putFile()` to compute chunk Merkle roots and persist CAS bytes with bounded memory.

  Do not sign a separately-authored GGUF metadata schema or run a second admission implementation.
  Any ordering change must preserve the existing invariant: **safetensors metadata is signed
  before GGUF conversion; the generated GGUF is verified against that provenance.**

**Source recheck (2026-12-11 — Raft publisher boundary):** the canonical
`AdapterManifestCommand`, durable `AdapterManifestStateMachine`, and
`RaftShardManager::proposeAndVerifyAdapterManifest()` local proposal/apply
proof exist. That manager method requires local leadership, quorum, and a
registered local consumer; it does not route to a remote leader, authorize a
publisher, transfer blobs, or prove cross-shard membership. The shard RPC
surface and `ShardRPCClient` already provide an authenticated
`GetLoRAManifestState` read, but no manifest proposal RPC or client method.
`RaftShardManager::raft_peer_config_resolver` creates mTLS clients for its
AppendEntries/vote callbacks, keyed to `local_node_id` and
`expected_peer_node_id`; it is not exposed as a publisher route and must not be
implicitly reused with Raft-member credentials. No `IAdapterPublisher` or
`RaftAdapterPublisher` implementation exists. `AdapterBlobStore::PublicationGrant`
retains verified CAS content but explicitly is not request authorization.
Therefore direct invocation from the training host is not a safe substitute
for the planned publisher. The missing write path must bind authenticated
publisher identity to tenant/domain authority, verify the local grant and CAS
digests, route idempotently to the group leader through a publisher-authorized
transport, then return a locally applied commit proof. A pre-commit failure may
release the grant; after owner commit,
retain it until the owner/consumer receipt barrier, committed abort/retire, or
bounded retention policy permits release. Keep these as distinct gates rather
than claiming the local state-machine tests establish distribution.

- [ ] `RaftAdapterPublisher : IAdapterPublisher` (Target: Q1 2027):
  - creates the `PublicationGrant` before proposing;
  - proposes `publish` once to the configured owner shard's leader and returns its verified
    `{committed_index, version}`;
  - preserve the owner publish `request_id` across leader-routing retries; consumer follow is
    WP-F2, not a publisher call. Each consumer leader's `DomainFollower` verifies and locally
    proposes the owner's ACTIVE version; there is no publisher-to-consumer follow RPC;
  - a dedicated internal job-aggregator identity reports owner and consumer outcomes
    independently via `GetLoRAManifestState`; each local follow preserves its own `request_id`
    across retries;
  - releases the grant after a pre-commit failure, after every required owner/consumer voter
    reports `stored|loaded` for its open round, or after committed abort/retire or the bounded
    source-retention policy permits release. Once owner `publish` commits, a consumer `follow`
    failure is resumable partial progress and must not discard the source grant or report a clean
    rollback.
  - This replaces `registered=false`; it does not claim that owner publication alone means
    consumer distribution or activation succeeded.
- [ ] Job phases from §3.5 plus aggregation of per-shard and per-node receipts via `GetLoRAManifestState` (the trainer may not be a group member). `adalora_strategy_config.h` supplies the defaults (Target: Q1 2027)

**WP-S1: Server wiring** (`src/main_server.cpp`, `src/server/http_server.cpp`, `include/server/http_server.h`)

- [ ] Parse and validate the config from §3.6; fail-closed (Target: Q1 2027)
- [ ] Construct, in this order (Target: Q1 2027):
  1. signer/verifier;
  2. `AdapterBlobStore`;
  3. `RaftShardManager` with peer resolver + snapshot manager resolver;
  4. state machine factory registration per shard;
  5. `ShardRPCServer` services (Raft, `TransferBlob`, `ProposeLoRAManifestCommand`, `GetLoRAManifestState`);
  6. `MultiLoRAAdapterRuntime`;
  7. `AdapterReconciler`;
  8. `LoRAOrchestrator` (engines, publisher, admission);
  9. `LoRAApiHandler` (authorizer = server authorizer);
  10. `/api/v1/llm/lora/*` routing in `HttpServer`.
  Shutdown runs in reverse order.
- [ ] Delete the inline handler (`http_server.cpp:6392-6438`) and the node-local load/unload routes (Target: Q1 2027)

**WP-S2 / WP-S3: Routing**

- [ ] `ActiveAdapterResolver` (Target: Q1 2027):
  - maps `adapter_id[@version]` (+ optional shard) → applied desired digest → local runtime handle on the current generation;
  - returns 503 `adapter_not_ready` (with `Retry-After`) unless the local runtime holds exactly that digest;
  - returns 409 `ambiguous_adapter_alias` if the node's shards map the alias to different digests and no shard is given;
  - the returned handle is reference-counted until the request completes.
- [ ] Inject the resolver into `LlamaWrapper`'s request-LoRA bind (`llama_wrapper.cpp:3045-3047,3315-3317`) as the single enforcement point. Rewrite every ingress listed in §5 so that it passes the alias unchanged and no longer loads adapters itself. AQL `LORA_*` functions and the help app use the same path (Target: Q1 2027)
- [ ] Readiness gate in `/api/v1/llm/ready` and gossip capability announce, both derived from the **local SERVING state** (exact digest present), not from applied `activate` alone. Capabilities are withdrawn on local failure (Target: Q1 2027)
- [ ] Response-cache key = `prompt | model_id | adapter_digest | scale`, including `InferenceEngineEnhanced`'s own key (`inference_engine_enhanced.cpp:2026-2035`). Verify and fix if needed (Target: Q1 2027)

### Phase 3: Error handling and edge cases (Target: Q1 2027)

- [ ] Implement every row of §8 with explicit error codes, mapped to REST/RPC status codes (Target: Q1 2027)
- [ ] Startup recovery (Target: Q1 2027):
  - the state machine is loaded from RocksDB;
  - the reconciler rescans the CAS, resumes staging and reloads ACTIVE plus retained SUPERSEDED versions;
  - readiness stays false until done.
- [ ] Static-membership guard (Target: Q1 2027): compare the local sorted voter set and digest with the set embedded in each published version; a mismatch fails closed and leaves the node not ready. No joiner promotion, voter removal or joint-consensus transition is performed by this feature.
- [ ] Node restart after activation: the new incarnation reconciles the desired alias; the node stays not ready until it serves the exact digest. No Raft command is needed (Target: Q1 2027)
- [ ] Term changes during `propose`: the result is "unknown" and is resolved by an idempotent retry with the same `request_id` (Target: Q1 2027)

### Phase 4: Tests (Target: Q1 2027)

See §9. Every listed target is registered in CTest with labels.

### Phase 5: Performance and hardening (Target: Q2 2027)

- [ ] Benchmarks `benchmarks/lora/bench_adapter_blob_transfer.cpp`, `bench_raft_apply_dispatch.cpp` and `bench_adapter_hot_load.cpp` against the targets in §10 (Target: Q2 2027)
- [ ] Sanitizers (ASan/UBSan/TSan) on the R1, R2, D1 and D2 focused tests. Fuzz the command codec and the `TransferBlob` frame parser (Target: Q2 2027)
- [ ] Chaos runs (Target: Q2 2027):
  - kill a follower during fetch;
  - kill the leader during activation;
  - partition one node;
  - corrupt one source chunk;
  - fill the disk during staging.
- [ ] Metrics (Prometheus) (Target: Q2 2027):
  - `themis_lora_manifest_apply_total{op,result}`
  - `themis_lora_blob_fetch_bytes_total`
  - `themis_lora_blob_fetch_seconds`
  - `themis_lora_activation_seconds`
  - `themis_lora_node_state{state}`
  - `themis_raft_sm_last_applied{shard,sm}`
  - `themis_raft_sm_lag`

### Phase 6: Documentation and acceptance (Target: Q2 2027)

- [ ] Docs/wiki sync from §12 (Target: Q2 2027)
- [ ] Execute the removals in §5 plus the grep gate; record the breaking changes in `CHANGELOG.md` (Target: Q2 2027)
- [ ] Multi-process 3-node evidence run, stored as DIS-05 evidence (Target: Q2 2027)
- [ ] Sign-off against §11 (Target: Q2 2027)

---

## 8. Error and edge-case matrix

| Stage | Case | Behaviour |
|-------|------|-----------|
| Train | Empty or oversized dataset, invalid samples | 400 before job start |
| Train | Engine not configured, Python/peft missing | 503 `engine_unavailable`; checked at startup and at submit |
| Train | NaN/Inf loss, cancel, timeout, disk full in `work_root` | Job `failed{code}`; work dir removed; no publish |
| Train | No improvement (`require_improvement`) | `failed{no_improvement}` |
| Admit | Bad GGUF, `adapter.type≠lora`, shape/arch mismatch, missing `themis.*`, base sha mismatch, size > cap; signature missing/invalid during provenance finalization | `failed{admission:<reason>}`; artifact not stored in CAS |
| Publish | Trainer restarts before every voter fetched the seed | The persisted `PublicationGrant` survives; the trainer serves again after restart |
| Publish | Seed released or expired, and no voter holds the blob yet | `failed{no_source}` receipts → `abort_activation{fatal_receipt}`; the job is `failed{seed_lost}` |
| Publish | Not leader / leader unknown | Follow the leader hint; bounded retry (same `request_id`); then `failed{no_leader}` |
| Publish | Term change during propose | Retry with the same `request_id`; the state machine deduplicates |
| Publish | CAS version conflict | Recorded rejection → job `failed{version_conflict}` |
| Apply | Unknown `schema` / invalid transition | Recorded rejection; deterministic on all replicas |
| Apply | Receipt from a non-voter, wrong digest, stale round or older `(incarnation, seq)` | Recorded rejection at apply time (not only at RPC admission) |
| Apply | Stale `activate` (alias generation moved on, round closed) | Recorded rejection `alias_generation_mismatch` / `round_closed`; a newer active version is never overwritten |
| Apply | Repeated request ID with changed payload while retained | Recorded rejection `request_id_conflict` |
| Startup | Local static voter set differs from a published manifest's voter snapshot | `[AUDIT]` log; node not ready |
| Apply | RocksDB I/O error | State machine `unhealthy`, cursor halted, retry with backoff; node not ready |
| Fetch | No source reachable | Backoff; a `failed{no_source}` receipt after the deadline |
| Fetch | Chunk proof mismatch | Discard the chunk, mark the source bad, switch source |
| Fetch | Whole-file sha mismatch | Discard staging, refetch from another source; after 3 sources, `failed{integrity}` |
| Fetch | Crash mid-transfer | Resume from the `.progress` last verified chunk (≤ 1 chunk re-transfer) |
| Fetch | Unauthorized peer / unreferenced digest | `PERMISSION_DENIED`, logged as `[AUDIT]` |
| Fetch | Disk quota | `failed{no_space}` receipt |
| Load | Base model not loaded / mismatch | `failed{base_model_mismatch}` |
| Load | Signature invalid | `failed{signature}`; blob quarantined |
| Load | VRAM / adapter capacity | `failed{capacity}` → activation aborts |
| Load | Retained backend bytes > `max_adapter_backend_bytes` | Base-model generation recycling (D13); readiness false only if g+1 cannot hold every desired digest |
| Load | Existing slot id with a different path or digest | `loadLoRA` rejects it (D12); reconciler reports `failed{runtime_identity}` |
| Activate | Leader watchdog timeout / fatal receipt | Leader commits `abort_activation`; the previous alias stays active |
| Activate | Leader failover | The new leader's activation driver resumes from state machine state |
| Activate | Membership changes during v1 | Not supported; the node fails closed on a voter-set mismatch. Membership lifecycle is a separate sharding capability |
| Activate | Node restarts after its `loaded` receipt but before `activate` | Its new incarnation replaces the old receipt; activation waits for a fresh `loaded` |
| Activate | Node evicts or fails after `activate` was committed | Local withdrawal (503, not ready, capabilities withdrawn); the reconciler restages; Raft apply is unaffected |
| Serve | Alias not SERVING locally | 503 `adapter_not_ready` + `Retry-After` |
| Serve | Alias maps to different digests on the node's shards, no shard given | 409 `ambiguous_adapter_alias` |
| Retire / supersede / purge | In-flight requests | Stop new admission, await completion; after `drain_timeout_s`, cancel and await; never detach while referenced |
| Snapshot | Follower behind compaction | Install snapshot → restore the LoRA extension at the captured index → reconcile |
| Snapshot | Crash between capture and compaction | Existing snapshot/compaction ordering is preserved; LoRA resumes from its durable cursor and replays committed entries |

---

## 9. Test strategy

Unit and focused tests (gtest, focused CTest targets, labels in brackets):

| Target | Content | Labels |
|--------|---------|--------|
| `test_adalora_paper_math_focused` (`tests/training/`) | Hand-computed cases from `E2E_LORA_BLOCKED_ITEMS.md` §B. Λ masking/reactivation; fold parity with the Python formula (fixed vectors); v3 round-trip; v1/v2 rejected | `training;focused` |
| `test_native_adalora_backend_focused` (`tests/training/`) | Config validation, cancel, progress, package metadata schema equality with PEFT, no direct load | `training;focused` |
| `test_raft_state_machine_apply_focused` (`tests/sharding/`) | Ordering, at-least-once + durable LoRA index, restart resume, prefix isolation, compaction → restore, I/O failure halts without skipping. Snapshot integration: LoRA extension capture/restore matches the existing Raft snapshot index; existing 2PC snapshot behavior remains unchanged. Harness pattern from `tests/sharding/test_raft_proposal_recovery_focused.cpp` | `sharding;raft;focused` |
| `test_adapter_manifest_state_machine_focused` (`tests/llm/`) | Codec limits and strictness, the full transition table, version and alias CAS, rounds, rollback via `begin_activation`, receipt validation (non-voter, digest, stale round, incarnation/seq), static voter-snapshot activation rule, activate/abort committed-order precedence, bounded dedup eviction and request-id payload conflict, snapshot capture/restore equality. **Replay determinism:** the same log applied to two fresh instances yields byte-identical snapshots | `llm;lora;focused` |
| `test_adapter_blob_store_focused` (`tests/llm/`) | CAS put/get, Merkle proofs (odd counts, 1 chunk, 0 bytes rejected), resume, quota, refcount GC, single-flight, persisted publication grants | `llm;lora;focused` |
| `test_adapter_blob_transfer_rpc_focused` (`tests/sharding/`) | In-process gRPC with test mTLS certs: authz (non-member, unreferenced digest, seed grant from a non-member trainer, expired grant), proof failure, stream mixing, deadline, `max_chunks` | `sharding;rpc;focused` |
| `test_adapter_reconciler_focused` (`tests/llm/`) | With a test-only `IAdapterRuntime` double in `tests/`: source failover, seed fallback, receipts with incarnation/seq, generation-fenced alias swap, local withdrawal on failure, drain (no detach while referenced), capacity, restart rescan | `llm;lora;focused` |
| `test_multi_lora_runtime_identity_focused` (`tests/llm/`) | `loadLoRA` rejects a reused id with a different path/digest; retained-bytes accounting; generation recycling switches, drains and frees | `llm;lora;focused` |
| `test_lora_raft_distribution_3node_focused` (`tests/sharding/`) | 3 in-process static voters (callback transport) plus a 4th **non-member trainer** node. Covers: publish → seed fetch → loaded receipts → activate → alias switch; leader kill during activation; follower kill mid-fetch; follower restart after `loaded` before `activate`; corrupted source; config-digest mismatch fails closed; rollback via `begin_activation`; stale activate after a newer version; retire + purge with in-flight requests | `sharding;lora;integration` |
| `test_lora_api_routes_focused` (`tests/server/`) | New routes, removed routes return 404, authz scopes, job phases, alias resolution via every rewritten ingress (HTTP, RAG, gRPC, AQL) reaches the single resolver | `server;lora;focused` |
| `test_no_removed_lora_symbols` | Grep gate from §5 | `governance` |
| `tests/python/test_themis_lora_train.py` | Existing Python unit tests stay green | `python` |

Gated end-to-end:

- `test_lora_e2e_train_distribute_serve_gated` (`tests/llm/`, labels `llm;lora;e2e;gated`).
  - Requires `THEMIS_TEST_MODEL_PATH` (TinyLlama GGUF); PEFT scenario additionally requires `THEMIS_LORA_PEFT_PYTHON` and `THEMIS_LORA_HF_BASE`.
  - Flow: REST train (inline samples, both engines) → `active` on 3 in-process nodes → inference with the adapter yields logits different from the base → rollback → retire.
  - The test skips with an explicit reason when the gates are missing. It never passes silently.
- `scripts/test/lora_raft_3node_e2e.ps1` / `.sh`: 3 real server processes with gRPC mTLS plus a non-member trainer process, the same scenario plus process kills. This is the DIS-05 evidence artifact.

Registration follows existing test-directory conventions: `tests/llm/CMakeLists.txt` and
`tests/training/CMakeLists.txt` auto-discover matching test sources; `tests/sharding/CMakeLists.txt`
and `tests/server/CMakeLists.txt` use explicit registration. Targets that link `MultiLoRAManager`
link `themis_llm` explicitly.

---

## 10. Performance targets (3-node LAN, 10 GbE, NVMe; measured, not estimated)

| Metric | Target |
|--------|--------|
| Manifest commit latency (≤ 16 KiB command) | p99 ≤ 200 ms |
| Apply dispatch overhead (non-matching entries) | ≥ 50 k entries/s per group |
| `TransferBlob` throughput per stream | ≥ 200 MB/s; ≥ 400 MB/s with 4 parallel fetches |
| Resume after interruption | ≤ 1 chunk (1 MiB) re-transferred |
| Publish → ACTIVE, 100 MB adapter, 3 replicas | ≤ 10 s |
| Hot-load (`stage`) of a 50 MB adapter | p95 ≤ 500 ms |
| Rollback with a retained loaded version | ≤ 2 s cluster-wide |
| Inference tokens/s with an active adapter vs the current `applyLoRA` path | ≥ 95 % |
| Native trainer (TinyLlama, CPU) | Baseline recorded; regression gate ±10 % |

---

## 11. Production readiness checklist / acceptance (Definition of Done)

- [ ] One REST call trains AdaLoRA (PEFT engine) on TinyLlama from a pinned snapshot. On 3 nodes the job reaches `active`; all replicas serve the same `serving_sha256`; the signature is verified on every node.
- [ ] The native engine passes the hand-computed paper-math tests and reduces holdout loss on the gated TinyLlama run.
- [ ] Follower kill mid-fetch → resume with ≤ 1 chunk re-transfer. Leader kill during activation → deterministic activate or abort. Follower restart between `loaded` and `activate` → activation waits for its fresh receipt.
- [ ] A trainer outside every target group publishes successfully via its seed grant.
- [ ] Replaying the same log on fresh replicas yields byte-identical LoRA state snapshots. Existing 2PC snapshot behavior remains covered by its own tests and is unchanged by this feature.
- [ ] No request ever runs on a detached adapter during supersession, retire or generation recycling (verified under TSan).
- [ ] Rollback ≤ 2 s; retire → unload and GC on all replicas after grace.
- [ ] Every §5 row is addressed: retired paths are absent, rewritten paths pass their focused tests, and retained consumers remain functional. No compatibility shim, migration path, stub or simulation is introduced.
- [ ] Sanitizer runs are clean; the fuzzers ran ≥ 1 h without findings.
- [ ] The performance targets in §10 are met or deviations are documented with an owner.
- [ ] Docs and wiki are synchronized (§12). Breaking changes are recorded in `CHANGELOG.md` and the module roadmaps.
- [ ] DIS-05 multi-node evidence is attached.

---

## 12. Documentation and wiki sync obligations

The following must stay in sync:

- **Module docs:** `src/llm/{ROADMAP,ARCHITECTURE,API}.md`, `src/training/{ROADMAP,ARCHITECTURE}.md` (AdaLoRA rank allocation, v3 format, engine scopes) and `src/sharding/{ROADMAP,ARCHITECTURE,API}.md` (apply hook, `TransferBlob`, `ProposeLoRAManifestCommand`).
- **Server and LoRA docs:** the server API docs and OpenAPI. Rewrite `docs/en/lora/LORA_RAFT_DISTRIBUTION.md` and delete `LORA_CROSS_SHARD_SYNC.md`, `LORA_CROSS_SHARD_TRANSFER.md` and `docs/de/implementation/IMPLEMENTATION_SUMMARY_LORA_TRANSFER.md`.
- **Root SOT:** `ROADMAP.md`, `FUTURE_ENHANCEMENTS.md` (native full-layer training via `llama_opt`; Q1) and `CHANGELOG.md` (breaking).
- **AI context:** `ai_context/developer_llm_wiki/MODULES_AND_APIS.md` and `ai_context/api_contracts/LORA_DISTRIBUTION_CONTRACT.md`.
- **Wiki gap:** `ai_context/developer_llm_wiki/MODULES_AND_APIS.md` currently has no AdaLoRA/Raft-manifest source-backed entry. Synchronize it after the write and follow-proof contracts are finalized; do not treat this plan as implemented behavior.
- **Doxygen** on all new public headers: ownership, thread safety and failure semantics.
- **Generated docs:** regenerate `DOXYGEN.md` and `MODULE_GAPS.md` after the removals.

---

## 13. Dependencies, blockers, risks

| Item | Type | Mitigation |
|------|------|-----------|
| DIS-05 (leader routing, multi-node evidence) — `src/sharding/ROADMAP.md:485-489` | Blocker for S1 / 3-process E2E | `ProposeLoRAManifestCommand` carries leader hints; the in-process 3-node test is not blocked |
| LoRA snapshot extension not wired into the existing group restore lifecycle | Blocker for restart/recovery correctness | Part of R1; no voter joiner or membership change is claimed by this plan |
| Signer/verifier keys and KMS config (policy P) | Blocker for any publish | WP-S1 config; fail-closed |
| Multiple platform/build configurations | Verification risk | Use the workspace CMake presets/CI; report the exact focused commands and results |
| VRAM per replica (every member loads every active adapter of its shards) | Capacity risk | `max_active_adapters_per_node`, activation abort on capacity, placement by `target_shards` |
| Raft log growth from receipts (nodes × versions) | Operational risk | Snapshot extension + compaction; receipts are small (< 1 KiB) |
| Static voter configuration must remain identical across replicas for v1 | Operational constraint | Embed voter ids and digest in every publish; fail closed on local mismatch; require a separate membership change before adding/removing voters |
| Generation recycling (D13) temporarily doubles base-model memory | Capacity risk | Trigger threshold below free memory; Q5 (llama.cpp single-adapter free) would remove the need |
| Seed availability (trainer outside the groups) | Liveness risk | Persisted grants, `source_retention_s`, release only after every voter holds the blob |
| Python/peft footprint on trainer nodes | Ops risk | Engine availability is checked at startup; native engine as an explicit alternative |

---

## 14. Open questions (need a human decision before Phase 2 closes)

The previously listed questions about shard-group scope (D3), activation policy (D8) and package
replication (D9) are resolved for this plan; they are not implementation blockers.

1. **Q1:** Patch vendored llama.cpp `opt_init` to train LoRA tensors natively on attention/MLP, as a future enhancement? (Recommended by §16; full-parameter cluster training rejected.)
2. **Q2:** How should `POST /adapters/{id}/provenance` (attach after publish) and `src/retrieval` `LoRAManifestStore` relate to immutable, Raft-versioned adapters? Should they reference the digest only?
3. **Q3:** `DistributedGateway`'s standalone `RaftConsensus` (no transport): remove, or rebuild on `RaftShardManager`?
4. **Q4:** Trainer placement: any node, or a GPU trainer role with job scheduling?
5. **Q5:** Patch vendored llama.cpp to free single adapters (removing the need for generation recycling, D13), or keep recycling?
6. **Q6:** Seed retention: is `source_retention_s` = 24 h acceptable, or should the trainer stay pinned until the version is retired?
7. **Q7-Q10:** Tenant scoping, erasure-driven retirement, external import and cross-shard version consistency; see §17.4.

---

## 15. Review findings and their resolution (2026-11-26)

| ID | Finding | Resolution in this plan |
|----|---------|-------------------------|
| RV-1 | The first fetch fails when the trainer is outside the shard group | Seed source with persisted `PublicationGrant` + `GetLoRAManifestState` voter lookup (§3.1, §3.4, D5, WP-D1, WP-T3) |
| RV-2 | "Voters at the apply index" had no implementation; membership is node-local | V1 pins the static voter set and digest into each committed manifest; membership changes are out of scope (D3, D8; §2 evidence `raft_shard_manager.cpp:539`) |
| RV-3 | Snapshot state needed an exact index; 2PC snapshots its own extension | LoRA captures/restores its named extension at the existing snapshot index while preserving the 2PC store contract (D6, WP-R1) |
| RV-4 | Receipts stayed valid after restart/removal; rollback reused old receipts | Receipts bound to round, incarnation and seq; apply-time validation; departed nodes ignored; `begin_activation` for rollback (§3.3, WP-D2) |
| RV-5 | Committed activation was conflated with runtime availability | Desired vs runtime state, generation-fenced swap, exact-digest gating, local withdrawal (§3.2, D8, WP-D2, WP-S2) |
| RV-6 | Runtime ids were unspecified; `loadLoRA` cache-hits by id | Digest-keyed slots, shard-qualified aliases, `loadLoRA` identity check, 409 on ambiguity (§3.2, D12, WP-D2) |
| RV-7 | Publish CAS did not protect alias activation | `alias_generation` CAS, rounds, `publication_high_water` (§3.2, §3.3, WP-R2) |
| RV-8 | No replicated time source for deadlines | Removed time from apply semantics; leader-local monotonic watchdog proposes timeout and committed log order selects the terminal command (D14, §3.3) |
| RV-9 | Bounded dedup needed deterministic eviction | Eviction by `committed_index`; transition CAS and receipt sequence fences keep retries safe after eviction (§3.3, WP-R2) |
| RV-10 | Admission required a signature before signing | Two-stage admission: structure → sign → verify → digest/Merkle → store (§3.1, WP-T3) |
| RV-11 | The removal inventory missed dependents and ingress bypasses | Expanded §5, Phase 1 symbol-based inventory, single resolver in `LlamaWrapper` (§3.5, WP-S2, WP-X) |
| RV-12 | Unload does not free adapter memory in b7974 | Generation recycling + retained-bytes accounting (D13, WP-D2, Q5) |
| RV-13 | Supersession/retire could detach adapters from running requests | Immutable per-request handles; stop admission → await; cancel-and-await after timeout (WP-D2, §8) |
---

## 16. Feasibility: Tensor-Train data, llama.cpp full-layer training, distributed reasoning (verified 2026-11-26)

### 16.1 Evidence

| Building block | Verified state | Evidence |
|----------------|----------------|----------|
| llama.cpp training API | `llama_opt_init`/`llama_opt_epoch` with AdamW/SGD exist in b7974 | `llama.cpp/include/llama.h:1536-1562`, `llama.cpp/ggml/include/ggml-opt.h:77-88` |
| Trainable tensors | Only **F32** base tensors; all per-layer tensors (attention/MLP/norms) and `output`; `tok_embd` excluded (FIXME); LoRA adapter tensors are never registered | `llama.cpp/src/llama-context.cpp:2734-2785` |
| Upstream maturity | Upstream calls finetuning "WIP", FP32 only; 1B model needs about 24 GB; K/V cache forced to F32 (no F16 `OUT_PROD`) | `llama.cpp/examples/training/README.md`, `llama.cpp/examples/training/finetune.cpp:29-35` |
| Data-parallel training | `ggml_opt` has no gradient all-reduce; one process, one dataset | `llama.cpp/include/llama.h:1553-1562` |
| ThemisDB llama.cpp trainer | `LlamaCppTrainingBackend` is a header-only contract; the `.cpp` is a 23-line stub | `include/llm/llamacpp_training_backend.h`, `src/llm/llamacpp_training_backend.cpp:10` |
| Distributed llama.cpp inference | ggml RPC backend exists but is documented as PoC, "fragile and insecure", not for open networks | `llama.cpp/tools/rpc/README.md` |
| TT decomposition | CPU TT-SVD/rounding (in-house Golub-Reinsch, double) on dense tensors | `src/storage/tensor_train_decomposer.cpp:259-353,654-766` |
| AdaLoRA↔TT bridge | Post-training export/import/rounding/similarity; GGML mapping and training-loop hooks are injection stubs (#271) | `include/training/adalora_tt_bridge.h` |
| Distributed tensor training | `TensorTrainingCoordinator` averages float vectors from in-process workers; no transport, no model graph; gates historical/not revalidated | `src/distributed_tensor/tensor_training_coordinator.cc:200-222`, `src/distributed_tensor/PRODUCTION_ENABLE_GATES.md:4-38` |
| Training sample providers | Only `DocsDbTrainingSampleProvider` and `AqlTrainingSampleProvider` (text/token samples); no tensor/TT provider | `include/training/docs_db_training_sample_provider.h:18`, `src/training/adalora_training_pipeline.cpp:95` |

### 16.2 Assessment

| Question | Verdict | Reason |
|----------|---------|--------|
| TT as **training data** | **No** for LLM training | `llama_opt_epoch` consumes token-id datasets; text samples are discrete and do not benefit from TT. TT helps only for dense numeric tensors (embeddings, sensor/feature cubes), which require a different model, not llama.cpp finetuning. |
| TT for **adapter/delta storage** | **Yes, already partly present** | `AdaLoraTTBridge` gives dedup, similarity (adapter routing candidate) and globally optimal rank cut (`roundAndReallocate`). For rank-2 LoRA trains TT ≈ SVD; storage gains over AdaLoRA are small (AdaLoRA is already low-rank). Benefit is mainly dedup/similarity, not bytes. |
| Full-layer training via llama.cpp | **Technically yes, operationally no** for the cluster path | Requires F32 GGUF (4 B/param) plus gradients and two AdamW moments: ~16 B/param + F32 activations/KV → 1B ≈ 16-24 GB, 7B ≈ 112 GB+, 70B infeasible. No multi-node gradient sync, upstream WIP. Output is a full model (7B F32 ≈ 28 GB; ≈ 4 GB after re-quantization) instead of a 10-200 MB adapter. Re-quantizing after training discards part of the update. |
| Full-layer **LoRA** (attention/MLP adapters) via llama.cpp | **Yes, after a scoped vendored patch** (Q1) | Register LoRA adapter tensors as params in `opt_init`; keep the base quantized. This is the best-fit path: same artefact format, same Raft/CAS distribution, same `MultiLoRAManager`. |
| Distribute full models via Themis network | Possible with the §3 CAS stream path, but **poor fit** | 100-1000× more bytes per version than adapters; every serving node must hold a separate base copy per variant (no shared base → Multi-LoRA advantage lost); activation becomes a model switch, not an adapter swap. |
| Distributed "thinking" via split model (ggml RPC, pipeline/tensor parallel) | **No** for production | Insecure PoC transport, per-token network round trips; only useful when one model does not fit one node. Throughput/latency are worse than single-node. |
| Distributed "thinking" via **adapter ensemble** across nodes | **Yes, best fit** | Each node serves the shared base with Raft-committed adapters; a coordinator fans out one query to k specialist adapters (or k samples) and aggregates (self-consistency vote, judge, or debate). Reuses `MultiLoRAManager`, the Raft manifest (§3), `JudgeEnsemble` (`include/rag/rag_judge.h:468`) and `EthicsInitializeDebateFunction` (`include/query/functions/ethics_functions.h:61`). |

### 16.3 Expected benefit (literature-based; not measured in ThemisDB)

- **Adapter ensemble/self-consistency:** published reasoning gains of several to >10 accuracy points
  on math/multi-step benchmarks for k = 5-40 samples, at k× compute. Wall-clock latency stays close to
  one generation when k nodes run in parallel. Specialist routing typically outperforms one generalist
  adapter on in-domain tasks.
- **Full fine-tuning vs (Ada)LoRA:** on instruction/domain adaptation the gap is usually small
  (about 0-2 points); full fine-tuning helps mainly for large knowledge injection or continued pretraining.
  This does not justify 16 B/param training memory, full-model distribution, or the loss of a shared base.
- **TT:** adapter dedup/similarity routing and globally optimal rank cuts; low byte savings on top of AdaLoRA.

All benefit numbers must be re-measured on ThemisDB workloads before any roadmap commitment
(Phase 5 benchmarks, §10).

### 16.4 Recommendation (best fit to the existing code)

1. Keep the canonical path: AdaLoRA adapters → Raft manifest → CAS → `MultiLoRAManager` (§3).
2. Q1 becomes the single llama.cpp change: register LoRA adapter tensors in `opt_init` so native
   attention/MLP **LoRA** training is possible; implement `LlamaCppTrainingBackend` behind
   `ILoRATrainingBackend` instead of keeping the stub. No full-parameter cluster training.
3. Use TT only post-training (dedup, similarity-based adapter selection), not as training data.
4. Add distributed reasoning as a separate follow-up: fan-out/aggregate coordinator over committed
   adapters, reusing `JudgeEnsemble`; no ggml RPC model splitting.
5. Full-parameter fine-tuning stays an offline/single-node research option (F32, ≤ ~3B models) and is
   out of scope for this plan.

---

## 17. Completeness review: E2E, CRUD, distributed knowledge (2026-11-26)

### 17.1 Coverage verdict

| Area | Verdict | Notes |
|------|---------|-------|
| Distribution core (Raft manifest, receipts, CAS fetch, activation, drain, snapshot) | **Mostly complete** | Within one healthy shard group, §3.2-§3.4 and §8 cover ordering, idempotency, crash/restart, leader failover and integrity. Not yet in §8: multi-shard partial publish, quorum loss at publish and during an open activation round, and key revocation after activation (§17.2, G3, G9) |
| CRUD: Create (train → publish) | Mostly complete | Missing: job cancel endpoint, per-alias job serialization, import of an externally trained adapter (G7) |
| CRUD: Read | Partial | Local applied view only; no read-consistency contract (G8) |
| CRUD: Update | **Undefined** | Versions are immutable, but mutable metadata (description, tags, owner, ACL) has no defined path (G6) |
| CRUD: Delete | Partial | Retire/purge exist; deletion driven by source-data erasure, key revocation or base-model retirement is missing (G2, G3, G4) |
| Tenancy | **Gap** | `MultiLoRAManager` already isolates tenants (`include/llm/multi_lora_manager.h:274,657`); the manifest, alias key, REST authz and resolver ignore tenant (G1) |
| Distributed knowledge semantics | **Gap** | No rules for freshness, adapter vs. RAG precedence, cross-shard alias consistency, data classification/leakage, quality/safety gates (G5, G9-G12) |

### 17.2 Missing edge cases (to add to §8 once decided)

| Stage | Case | Required behaviour |
|-------|------|--------------------|
| Train | Two jobs for the same `(tenant, shard, adapter_id)` | Second job is queued or rejected `409 job_in_progress` at submit, not after training (avoids wasted compute plus late `version_conflict`) |
| Train | `DELETE /jobs/{id}` while running / after publish | Running → cancel and clean up; after publish → 409, use retire |
| Train | Snapshot source records deleted/erased after pin | Training continues on the pin; lineage records `dataset_id + merkle_root` so G2 can find the adapter later |
| Publish | Multi-shard `target_shards`: shard A commits, shard B fails | Job `partially_published{per_shard}`; no implicit compensation; operator retires or retries B (G9) |
| Publish | Shard group without quorum | Propose times out → `failed{no_quorum}`; current alias keeps serving |
| Activate | Quorum lost during an open round | Round stays open; watchdog cannot commit abort; previous alias keeps serving; resumes after quorum returns |
| Load | Signing key revoked after activation | Revocation is a Raft command; every node withdraws affected digests locally (503) and the alias falls back to the newest version with a valid key, else unset (G3) |
| Load | Base model GGUF changes on a node | All adapters bound to the old `gguf_sha256` become `failed{base_model_mismatch}`; base-model rollout must be coordinated with adapter retraining (G4) |
| Serve | Request tenant ≠ adapter tenant | 404 (not 403, to avoid alias enumeration); resolver checks tenant before digest |
| Serve | Same digest published by two tenants | One runtime slot, two tenant-scoped aliases; refcount per `(tenant, shard, adapter_id, version)` |
| Serve | Query routed to a shard whose alias version differs from another shard | Response reports `lora_used`; no cross-shard version promise unless G9 is chosen |
| Serve | Adapter answer contradicts retrieved RAG context | Defined precedence (G10); response carries both provenance markers |
| Purge | Digest referenced by another tenant/shard | GC only at refcount 0 across all local aliases |

### 17.3 Guidelines that need an explicit decision

| ID | Guideline | Recommended default (best fit) |
|----|-----------|--------------------------------|
| G1 | **Tenant scoping** | Add `tenant_id` to every manifest command and alias key `(tenant, shard, adapter_id)`; REST/gRPC authz from the request principal; reuse `MultiLoRAManager::setLoRATenant` |
| G2 | **Data lineage and erasure** | Persist `dataset_id → [adapter versions]` from `training_snapshot`; an erasure on a lineage dataset marks dependent versions `retire_required`; operator/automation retires and retrains. Adapters are derived data, not anonymized |
| G3 | **Signing key lifecycle** | `trusted_keys` changes and revocations are Raft-committed config commands, not only local YAML; revocation triggers local withdrawal; rotation re-signs only new versions |
| G4 | **Base-model lifecycle** | Adapters are bound to `gguf_sha256`; a base-model change is a planned rollout: publish retrained adapters for the new base first, switch base generation, then retire old ones. No automatic rebasing |
| G5 | **Data classification and leakage** | An adapter inherits the highest classification of its training snapshot; `target_shards` must satisfy residency rules of that classification; no cross-tenant training data. Add a memorization/canary-string check to the admission gate |
| G6 | **Immutability** | Versions and artifacts are immutable; only descriptive metadata (description, tags) is updatable via a separate Raft command with `alias_generation`-independent CAS; never weights, scope, or base binding |
| G7 | **External adapter import** | Either out of scope (only trained-in-cluster adapters) or an admin-only import that runs the same admission (signature, shape, base sha) and records `training_snapshot = external` |
| G8 | **Read consistency** | Default local applied view with `applied_index`; optional `?consistency=leader` uses a ReadIndex round for admin UIs and job polling |
| G9 | **Cross-shard knowledge consistency** | Default: per-shard independent versions (D3). Same global version on all shards would need 2PC across groups; only adopt if a use case requires identical answers across shards |
| G10 | **Adapter vs. RAG precedence** | Retrieved, citable context wins for facts; adapters provide style/domain skill. Prompt template and response provenance state both; conflicts are surfaced, not silently merged |
| G11 | **Quality and safety gate** | Beyond `eval_loss < baseline`: held-out task eval, toxicity/safety eval, regression set; thresholds in `adalora_optimization_strategy.yaml`; failing gate = `failed{quality_gate}` before publish |
| G12 | **Knowledge freshness** | Record `training_snapshot.hlc_ts`; expose adapter age; retrain trigger policy (data drift, record delta %, max age) belongs to the orchestrator, not the Raft path |
| G13 | **Progressive delivery** | v1 is all-voters activation without traffic split. Canary/A-B is a later serving-layer feature (resolver weights), not a Raft activation mode |
| G14 | **Observability** | Metrics per stage (train duration, publish→active latency, fetch bytes/s, receipt failures by code, resolver 503/409 rates, retained adapter bytes); `[AUDIT]` for publish/activate/retire/revoke/purge with tenant and principal |
| G15 | **Resource quotas** | Per-tenant limits on concurrent jobs, adapter count, total bytes, and active adapters per node; enforced at submit and at publish admission |

### 17.4 New open questions

- **Q7 (decided):** Tenant is mandatory in v1 (§3.3, §18.1).
- **Q8 (decided):** Automatic owner-local erasure hold, retrain and retire; only adapter weights (optionally TT-compressed) are distributed, never training context (§18.3).
- **Q9:** Is external adapter import (G7) in scope?
- **Q10 (decided):** One owner shard trains per `DomainKey`; consumer shards load only adapters for base models they serve and follow the owner's ACTIVE version (§18.1-§18.2).

---

## 18. Knowledge-LoRA federation (authority scenario; decisions Q7, Q8, Q10)

### 18.1 Target picture

An authority's knowledge base (processes, files, decisions, guidance) grows continuously and stays
on the shard that owns it. The ThemisDB network distributes **knowledge adapters only**: LoRA weight
matrices trained against a small, cluster-wide **base-model catalog** (3-4 GGUF models, pinned by
`gguf_sha256`). Documents, JSONL training sets, lineage indexes and embeddings never leave the owner
shard; there is no transfer path for them (§3.4).

| Concept | Rule |
|---------|------|
| `DomainKey` | `(tenant_id, domain, base_model.gguf_sha256)`; one alias per key |
| Owner shard (Q10) | Exactly one shard trains and publishes per `DomainKey` (single writer, like a Raft leader for the domain). Its Raft group gives HA for the owner role; the owner itself is static configuration |
| Consumer shard (Q10) | Loads only adapters whose `base_model.gguf_sha256` it serves; follows the owner's ACTIVE version via `follow` commands; never trains this domain |
| Tenant (Q7) | Mandatory in every command, alias key, REST/gRPC authz and resolver lookup; no default tenant |
| Distributed artefact (Q8) | Signed GGUF/safetensors adapter, optionally TT-compressed (§16, `AdaLoraTTBridge`) for transfer/dedup; never training context |

### 18.2 Ownership and fencing

- Static configuration is keyed by `(tenant_id, domain, base_model_digest)` and
  identifies the owner and eligible consumers. The domain configuration digest
  is carried in every `publish`/`follow`; matching digests are necessary but do
  not replace a committed ownership authority.
- Owner move requires a single authoritative quorum-committed transition, not just
  incrementing `owner_epoch` and redeploying independent node configurations.
  The old owner must be fenced at training and publication before the new owner
  can publish. Consumers reject stale `follow` commands. Select and verify the
  authority and transition protocol before implementing this step; separate
  shard groups alone do not prove exclusive ownership. The new owner starts
  with an empty lineage and performs a full retrain on its own data.
- One running training job per `DomainKey` (submit-time `409 job_in_progress`, §17.2).
- A shard can be owner for some domains and consumer for others. Training on a consumer is rejected
  with `421 wrong_domain_owner`; training data is never forwarded.

#### Authority implementation gate (2026-12-02)

The following is a proposed implementation contract, not an implemented
authority or a claim that independently configured nodes agree:

1. Provision one stable authority Raft group for a cluster, with a pinned
   cluster identity, group identity and authenticated voter configuration.
   Missing, divergent or unverified bootstrap configuration blocks owner
   operations. A local configuration digest alone cannot detect another
   partition using a different authority. Online authority replacement and
   membership reconfiguration require a separately specified, quorum-safe
   protocol and are outside this first implementation.
2. The authority's durable state maps each `DomainKey` to one owner and a
   monotonic epoch. All owner transitions and job reservations go through that
   same state machine; a node must not choose an authority per request. Owner
   creation, expected-owner/epoch CAS, duplicate requests, stale transitions,
   replay and snapshots must be deterministic and explicitly validated.
3. Keep the existing HTTP training routes unavailable until a trusted
   authorization decision supplies the tenant and until snapshot keys,
   fingerprints, jobs and adapter lookups all enforce that tenant. A request
   header, adapter name or unscoped collection is not a trusted tenant source.
4. A quorum read followed by a local check is **not** fencing: ownership can
   change between the read and the side effect. Admission must bind the job to
   an authority-committed reservation, and publication must atomically validate
   the reservation/epoch at the authority's serialization point. If manifests
   are committed in another Raft group, specify and test how in-flight
   publications and activations are ordered against owner transitions; do not
   rely on an earlier owner read or a signed token alone.
5. To promise at most one executing trainer, an owner transition must also
   prove old execution has stopped or enforce revocation at every protected
   data/training use site. A cancellation request or timeout without an
   enforceable fence is insufficient. If that proof cannot be established
   under partition, the transition must remain unavailable rather than start
   another trainer. The exact enforcement and crash-recovery mechanism remains
   a prerequisite, not an implemented guarantee.

Acceptance requires conflicting bootstrap/authority configurations, unknown
tenants, missing quorum, concurrent owner transitions, stale jobs, delayed
publication across a transition, stopped and partitioned trainers, replay and
snapshot recovery to be exercised. The current group-local barrier and
in-process tests do not satisfy these cluster-wide gates.

### 18.3 Lineage and erasure (Q8: automatic, owner-local)

Best fit for ThemisDB and the authority's legal duties: the adapter is **derived personal data** when
its training snapshot contained personal data. Distributing only weights does not anonymize it.

1. Training writes an owner-local lineage index: `dataset_id + merkle_root → [record keys,
   subject hashes]` and `version → dataset_id`. Raft commands carry only `dataset_id` and
   `merkle_root`.
2. A GDPR erase on the owner that hits a lineage record proposes `erasure_hold{versions[]}`:
   - held versions cannot be (re)activated (`erasure_blocked`)
   - the orchestrator automatically starts a retrain on a snapshot taken after the erasure
   - after the retrained version is ACTIVE on owner and consumers, the held versions are retired
     and purged. Consumer-side hold mirroring remains gated on a verifiable owner-origin
     authority contract; consumers mirror retire and purge through `follow`
3. `deadline_unix_s` is data for operators and audit (legal deadline), not an apply-time clock.
   Missed deadline → alert and optional operator `retire` without replacement (alias unset → 503).
4. Prevention beats erasure: pseudonymize or exclude direct identifiers before the snapshot
   (existing PII pipeline), so most erasures do not touch adapters.

### 18.4 Continuous knowledge growth

| Topic | Guideline |
|-------|-----------|
| Training mode | Each version is trained from the **cumulative** pinned snapshot (full retrain) or warm-started from the previous ACTIVE version with a replay sample of older data. Pure incremental training on deltas only is forbidden (catastrophic forgetting) |
| Cadence | Orchestrator policy per domain: record-delta threshold, max adapter age, or manual; never per write. Raft is not involved until `publish` |
| Version size | One version per successful training run; no in-place updates (G6) |
| Quality gate | Fixed regression set per domain plus held-out new data; a new version must not regress the regression set beyond the configured tolerance (G11) |
| Freshness | Adapter age and `training_snapshot` HLC are exposed in the alias state and response provenance (G12) |

### 18.5 Base-model catalog

- 3-4 catalog entries at most, ideally one model family in sizes (e.g. 3B/8B) plus one specialist.
- Each domain trains one adapter **per catalog model that has consumers**; adapters are not
  portable between base models (different shapes/representations).
- Cost: `domains × catalog models` training runs per cadence. Keep the catalog small; a base-model
  upgrade is a planned rollout (G4): retrain all domains for the new base, activate, then retire.
- Adapter size example (Llama-3-8B shape, attention+MLP, rank 16): ~42 M parameters,
  ~84 MB F16 per version, compared with gigabytes of source documents.

### 18.6 What a knowledge LoRA can and cannot carry

| Fits well | Fits poorly |
|-----------|-------------|
| Terminology, writing style, form/process structure, routing of cases, typical reasoning patterns | Exact facts, figures, deadlines, case numbers, current legal status |
| Stable domain competence | Content that changes faster than the training cadence |

Authorities must justify decisions with sources. Guideline G10 therefore stays binding: citable
facts come from retrieval on the owner shard. Consumers may send a **remote retrieval query** to the
owner and receive answer passages with source references under the caller's authorization. This is
a query over owner data, not a document transfer, and it is a follow-up feature outside this plan.

### 18.7 Leakage and classification (critical)

LoRA weights can memorize and reproduce training text (membership inference, verbatim extraction).
Distributing an adapter is therefore distributing compressed knowledge, including any personal or
classified content in its training set.

- The adapter inherits the highest classification of its snapshot; `consumers[]` must be cleared for
  that classification (G5). Apply rejects `follow` on a shard without clearance.
- Admission gate: canary-string and extraction probes (prompt with prefixes of training records,
  measure verbatim continuation) before `publish`; failure → `failed{memorization}`.
- Optional differentially private training for sensitive domains, at an accuracy cost; decision per
  domain, not global.

### 18.8 Serving on consumers

- Query routing selects **one** domain adapter (classifier or explicit domain parameter). Stacking
  several knowledge adapters on one request is not supported in v1 (interference, unclear provenance).
- Cross-domain questions use the ensemble pattern from §16 (parallel per-domain answers + judge).
- Per-node limits on resident adapters per base model; eviction follows §3.2 runtime rules.

### 18.9 Edge cases specific to the federation

| Case | Required behaviour |
|------|--------------------|
| Consumer does not serve the adapter's base model | `follow` is not proposed; capability report shows `base_model_unavailable` |
| Owner shard group down | Consumers keep serving their last followed ACTIVE version; no new versions; freshness ages visibly |
| Two shards configured as owner for one `DomainKey` | Startup validation fails closed (`domain_config_conflict`) |
| Owner epoch increased while a job runs | The job's `publish` is rejected `not_domain_owner`; the artefact is discarded |
| Erasure hits the only ACTIVE version and retrain fails the quality gate | Alias stays held; operator decides retire without replacement before the legal deadline |
| Consumer lacks classification clearance | `follow` rejected `classification_denied`; audit event |
| Base model removed from the catalog | All dependent aliases retire after the replacement base is active (G4) |

### 18.10 Expected benefit for the authority

- No document replication between sites: data stays where it is legally owned; the network moves
  ~10-200 MB adapters per version instead of document stores.
- Every site serves the shared domain competence of all authorized domains on the same 3-4 base models.
- Clear accountability: one owner per domain, signed and Raft-versioned adapters, auditable lineage
  and erasure.
- Limits: facts still need owner-side retrieval; adapter quality depends on the cadence and
  quality gate; leakage controls are mandatory, not optional.

---

## 19. Implementation order: replace every stub and seam on the E2E path (2026-11-26)

### 19.1 Inventory of stubs and seams on the canonical path

| # | Seam / stub | Evidence | Production replacement | Step |
|---|-------------|----------|------------------------|------|
| S-1 | Planning baseline: trainable-LoRA patch existed only in an ignored local clone; CI fetched upstream b7974 | Baseline `.gitignore:262`, `cmake/Dependencies.cmake:1736-1754`; original three-file patch +290 | Tested fork submodule; integration PR #8410 | 0.1 |
| S-2 | `LlamaCppTrainingBackend` is a 23-line stub | `src/llm/llamacpp_training_backend.cpp:10` | Real `llama_opt_*` LoRA trainer behind `ILoRATrainingBackend` | 2.1 |
| S-3 | AdaLoRA paper math (historical gap; resolved 2026-12-07) | `src/training/ada_lora_adapter.cpp:1119-1222,1566`; focused adapter and edge tests | WP-T1 complete | 2.2 |
| S-4 | `AdaLoraTTBridge::TrainingStepFn` static injection (STUB #271, Phase 4) | `include/training/adalora_tt_bridge.h:304-312,407-428` | Direct call from the native trainer's rank-reallocation step; delete the injection hook | 2.3 |
| S-5 | `AdaLoraTTBridge::MapAdapterFn` / `mapAdapter()` (STUB #271, Phase 3) | `include/training/adalora_tt_bridge.h:365-405` | Delete. Serving uses signed GGUF + `MultiLoRAManager`; TT is a storage/transfer/dedup format only (§16, §18.1) | 2.3 |
| S-6 | No committed-entry apply in `RaftConsensus` (only transport callbacks) | `include/sharding/raft_consensus.h:89-98,207-247` | WP-R1 committed-prefix dispatcher | 1.1 |
| S-7 | No LoRA state machine, codec, snapshot extension | – | WP-R2 | 1.2 |
| S-8 | Adapter bytes have no streaming CAS/transfer | §2, `ShardArtifactFragmentStore` limits | WP-D1 | 3.1 |
| S-9 | No reconciler/runtime/receipts | – | WP-D2 | 3.2 |
| S-10 | Orchestrator loads directly into `MultiLoRAManager` (`unloadLoRA`/`loadLoRA`) | `src/llm/lora_framework/lora_orchestrator.cpp:1091-1114` | `IAdapterPublisher`/`RaftAdapterPublisher`; delete the direct-load hook | 4.1 |
| S-11 | `LoRAApiHandler` is never constructed by the server; only `LLMApiHandler::setLoRAHandler` exists | `src/server/llm_api_handler.cpp:127`, `src/server/lora_api_handler.cpp:35` | WP-S1 bootstrap | 5.1 |
| S-12 | `LoRATrainingService` `ModelPathProvider` bridge (stub #289, fail-closed) | `include/llm/lora_framework/lora_training_service.h:326`, `src/llm/lora_framework/lora_training_service.cpp:54,2153` | Bind to the base-model catalog (§18.5) if the Phase 1 inventory keeps the service on the path; otherwise remove with WP-X | 0.3 / 5.1 |
| S-13 | Owner/consumer federation, erasure hold, classification gate | §18 | WP-F (new) | 6.x |

Explicitly **not** on the canonical path (no change in this plan; must not be called by it, enforced
by the WP-X grep gate): `InlineTrainingEngine` gradient stub #37 (`src/llm/inline_training_engine.cpp:341,902`),
`MultiTaskLoRA` MTL-S01/S02 (`src/training/multi_task_lora.cpp:94,142`), GPU dtype-cast bridges
(`include/llm/lora_framework/gpu_tensor.h:216`), Vulkan/DirectX fallbacks, `LoRAFeedbackStorage`
stub #304, OCR placeholder samples.

### 19.2 Ordering principles

1. Build foundation first: the llama.cpp submodule and the Raft apply path have no upstream
   dependencies and block everything else.
2. Two independent tracks run in parallel after step 0: **Training** (steps 2.x) and **Cluster**
   (steps 1.x → 3.x). They meet in step 4 (publish).
3. Every step replaces a seam **and deletes** the stub/hook it replaces in the same change (no
   dual path, no feature flag, no compatibility alias).
4. A step is done only with focused tests green and its §12 docs updated.

```text
0 Foundation ──┬─► 1 Raft apply + state machine ──► 3 CAS/transfer + reconciler ─┐
               └─► 2 Native llama.cpp AdaLoRA trainer (+ TT rank cut) ────────────┤
                                                                                  ▼
                                    4 Orchestrator publish (remove direct load)
                                                  ▼
                                    5 Server wiring + resolver + cache key
                                                  ▼
                                    6 Domain federation (owner/consumer, erasure, classification)
                                                  ▼
                                    7 Removals (WP-X) ► 8 Hardening/perf ► 9 Docs/acceptance
```

### 19.3 Steps

#### Step 0: Foundation (Target: 2026-12)

- [P] **0.1 llama.cpp fork as submodule** (S-1; integration PR #8410)
  - Fork upstream llama.cpp to `makr-code/llama.cpp`; branch `themisdb` from tag `b7974`.
  - Isolate the original three-file patch (+290), then review/fix and test it.
    Real Attention K/V gradients also require cache-free full-sequence graph changes
    in context/graph headers and `src/models/llama.cpp`; include those focused changes
    and native tests/API documentation, not unrelated local modifications.
    Preserve other local modifications in a separate backup; do not discard them.
  - Patch commit message lists purpose, API (`train_lora_only`, `llama_lora_target_filter_attn_mlp`,
    `llama_adapter_lora_init_trainable`, `llama_adapter_lora_save`), and the upstream base tag.
  - Add the submodule at the existing `llama.cpp` root path with the pinned commit SHA.
    Remove its ignore entry and preserve the loose clone outside this path.
  - `cmake/Dependencies.cmake:1736-1754`: replace both FetchContent branches with
    `add_subdirectory(llama.cpp)`; both CMake entry points fail closed when the submodule is missing
    or `LLAMA_THEMIS_TRAINABLE_LORA` is not defined. `THEMIS_LLAMA_CPP_EXPECTED_COMMIT`
    becomes the verified gitlink SHA rather than another independently maintained pin.
  - All workflows that build LLM targets check out this submodule (11 workflows already use
    `submodules:`; add it where missing, keep `actions/checkout@v5`).
  - Upgrade policy: the fork prepares/tests upstream-integrated updates as draft PRs
    to `themisdb`. After human merge, weekly Dependabot opens a ThemisDB pin PR
    to `develop`; no automatic merge or remote-HEAD checkout in builds.
  - Tests: build + a C test in the fork (`tests/test-lora-train.cpp`) that trains a tiny model for a
    few steps, checks base weights unchanged, adapter B ≠ 0, loss decreasing, save→load roundtrip
    preserving inference results; repeated deterministic exports are checked separately.
  - Verified implementation evidence: Windows MSVC and Linux GCC tests exercise
    all 14 Attention/MLP A/B pairs on generated F32/Q4_0 dense Llama models.
    Native training is CPU-only, requires full-context batches and
    `GGML_CPU_REPACK=OFF`; this does not complete steps 2.x or cluster serving.
    The previously recorded dirty-clone backup under `build/` is no longer
    present; its uncommitted contents are not available for verification.
- [ ] **0.2 Static configuration contracts**: voter lists, domain config (§18.2), base-model catalog
  (§18.5) with fail-closed startup validation and digests.
- [ ] **0.3 Phase 1 symbol inventory** (§5, WP-X): every caller of the direct-load path,
  `LoRAStorageService` cluster publish/push sync, `LoRATrainingService` (decides S-12).

#### Step 1: Raft foundation (Target: Q1 2027, parallel with step 2)

- [ ] **1.1 WP-R1** committed-prefix dispatcher in `RaftConsensus`/`RaftShardManager`: per shard,
  apply each committed entry exactly once in index order to registered named state machines;
  persisted `last_applied`; snapshot extension capture/restore at the same index; 2PC contract
  unchanged (S-6).
- [ ] **1.2 WP-R2** `AdapterManifestStateMachine` + canonical JSON codec + extension (S-7),
  including `tenant_id` (Q7), `domain`/`owner_epoch`, `follow`, `erasure_hold` command shapes from §3.3.
- Gate: `tests/sharding` focused tests for replay determinism, restart, snapshot install, recorded
  rejections; explicit registration per sharding convention.

#### Step 2: Native training on the patched llama.cpp (Target: Q1 2027, parallel with step 1)

- [ ] **2.1 `LlamaCppTrainingBackend`** (S-2): load quantized base GGUF; create adapter with
  `llama_adapter_lora_init_trainable(rank_max, alpha, seed, llama_lora_target_filter_attn_mlp)`;
  `llama_opt_init{train_lora_only=true, AdamW}`; dataset from the pinned snapshot JSONL via
  `ITrainingSampleProvider`; `llama_opt_epoch` with cancel/progress callbacks; save with
  `llama_adapter_lora_save`. Deterministic seed. Delete the old header-only stub API
  (`trainingStep`/`computeGradients`/`applyOptimizerStep`) and implement `ILoRATrainingBackend`.
- [x] **2.2 WP-T1 AdaLoRA math** (S-3): standalone `AdaLoRAAdapter` implements sensitivity EMA,
  cubic budget scheduling, mask/re-activation and orthogonality-regularized optimizer steps;
  focused adapter and edge suites passed 62/62 and 13/13 on 2026-12-07. This does not implement
  the separate `LlamaCppTrainingBackend` Attention/MLP integration (S-2, step 2.1 / WP-T2).
- [ ] **2.3 TT bridge into the trainer** (S-4, S-5): between epochs the trainer calls
  `AdaLoraTTBridge::roundAndReallocate()` directly for the globally optimal rank cut; after the final
  epoch it exports TT for dedup/similarity at admission. Delete `TrainingStepFn`,
  `setTrainingStepFn`, `clearTrainingStepFn`, `MapAdapterFn`, `setMapAdapterFn`,
  `clearMapAdapterFn`, `mapAdapter()` and the STUB #271 notes.
- [ ] **2.4 Engine selection** (D1): job spec `engine = "peft" | "native"`; no fallback.
- [ ] **2.5 Native GPU training** (Target: Q2 2027 proposal): after the real CPU
  graph is stable, qualify Vulkan Attention/MLP forward/backward and LoRA
  optimizer execution on an explicitly selected device. Reuse 2.1/2.2,
  providers and artifact admission; no parallel GPU trainer or silent CPU
  fallback. Bind tenant/domain owner fencing, capability/dtype profile,
  bounded VRAM and checkpoint/optimizer/RNG state.
  CUDA follows Vulkan qualification with the same backend-specific gates;
  neither backend may silently fall back to the other or to CPU.
  - Gate: actual device traces, all-target updates, frozen base, finite
    gradients/loss decrease, F32 CPU/GPU parity (`atol=1e-5`, `rtol=1e-4`),
    GGUF export/load/inference, rank changes, resume/cancel/OOM/device loss
    and concurrent inference admission. Cross-device byte identity is not
    required; missing GPU hardware is reported as not run.
  - Benchmark equal-workload time-to-target-loss, tokens/s, peak VRAM and
    inference/DB p95/p99; require admitted memory bounds and the canonical
    same-profile regression gate. No unmeasured speedup claim.
  - Canonical acceptance context:
    `src/training/ROADMAP.md` and `src/training/FUTURE_ENHANCEMENTS.md`;
    distribute validated adapters only, never training documents.
- Gate: `tests/llm` and `tests/training` (glob-registered) with a tiny GGUF model: loss decrease,
  base frozen, rank budget reached, deterministic output digest for a fixed seed, cancel cleanup.

#### Step 3: Transfer and runtime (Target: Q1 2027, after 1.2)

- [~] **3.1 WP-D1** `AdapterBlobStore` (file streaming, Merkle chunks, grants,
  GC) + `GetLoRAManifestState` RPC (S-8). The state-query implementation and
  focused tests are present, but host wiring and Linux gRPC test execution
  remain open. `TransferBlob` remains unimplemented: current caller-supplied
  initial membership and projection voter snapshots pinned to static federation
  do not prove actual committed membership, and no committed cross-shard
  source/destination grant exists. No seed-grant or compatibility path is
  allowed. Implement transport only after the committed voter authority and
  cross-shard grant/owner-fencing models are represented and validated; also
  provide a range-proof read that avoids full-blob verification per chunk.
  No document/JSONL/lineage RPC exists.
- [ ] **3.2 WP-D2** `AdapterReconciler`, `MultiLoRAAdapterRuntime`, receipts, activation driver
  (S-9).
- Gate: 3-node in-process cluster tests: fetch resume, corrupt chunk, receipt fencing, drain.

#### Step 4: Publish (Target: Q1 2027, after 2.4 and 3.2)

- [ ] **4.1 WP-T3** two-stage admission (structure → sign → verify → digest/Merkle → TT dedup →
  memorization probe → store), `RaftAdapterPublisher`. Delete `setMultiLoRAManager` direct-load
  lambda (`lora_orchestrator.cpp:1091-1114`) and its callers (S-10).
- Gate: first full E2E test: train (native, tiny model) → publish → 3-node activate → serve.

#### Step 5: Server (Target: Q1 2027)

- [ ] **5.1 WP-S1** construct `LoRAApiHandler`, orchestrator, signer/verifier, `RaftShardManager`
  state-machine registration and lifecycle in server bootstrap; bind `ModelPathProvider` to the
  catalog or remove the service (S-11, S-12).
- [ ] **5.2 WP-S2** `ActiveAdapterResolver` as the only bind point in `LlamaWrapper`, tenant check
  before digest (404 on mismatch), readiness gate.
- [ ] **5.3 WP-S3** inference cache key includes adapter digest + scale.

#### Step 6: Domain federation (Target: Q2 2027)

- [ ] **6.1 WP-F1** owner fencing (`owner_epoch`, `not_domain_owner`, `421 wrong_domain_owner`),
  one job per `DomainKey`.
- [ ] **6.2 WP-F2** leader-only `DomainFollower` on consumers (poll + gossip trigger), base-model
  compatibility filter, classification clearance.
- [ ] **6.3 WP-F3** owner-local lineage index and `erasure_hold`; define and verify
  owner-origin authority before consumer hold mirroring; automatic retrain and retire/purge mirror.
- Gate: multi-group tests: owner down, epoch change mid-job, consumer without base model or
  clearance, erasure on the only ACTIVE version (§18.9).

#### Step 7-9: Removal, hardening, acceptance (Target: Q2 2027)

- [ ] **7 WP-X** delete every path listed in §5 and the 0.3 inventory; CI grep gate for removed
  symbols and for calls from the canonical path into the out-of-path stubs in §19.1.
- [ ] **8 WP-P** §10 targets, soak, chaos (leader kill during round, network partition during fetch).
- [ ] **9 WP-Doc** §12 sync; update `src/llm`, `src/training`, `src/sharding` ROADMAP/ARCHITECTURE,
  root `ROADMAP.md`, `FUTURE_ENHANCEMENTS.md`, `CHANGELOG.md` (breaking), wiki.

### 19.4 Critical path and effort

Critical path: 0.1 → 1.1 → 1.2 → 3.1 → 3.2 → 4.1 → 5.1 → 6.x → 7.
The training track (2.x) has slack as long as it lands before 4.1. The largest risks are 1.1
(touches consensus) and 2.2 (AdaLoRA quality on llama.cpp; validate against the PEFT engine on the
same snapshot before 4.1).

### Bounded WP-T3 preparation block (2026-12-07)

Stream the two finalized files through the existing CAS using caller-supplied
expected digests and derive the ordered manifest artifact descriptors from the
returned blob metadata. Test real CAS success, digest mismatch, missing files
and command-codec integration. This is preparation only: no signature or
converter-output verification, retention grant, membership, authorization,
Raft proposal or activation. A failed second write may leave the first blob
unreferenced; concurrent GC can remove prepared blobs.

Implemented as `prepareAdapterArtifacts`, registered in both LLM build
source lists and covered by real local CAS/codec tests. Isolated Windows MSVC
Debug compilation of the helper, CAS, Merkle, codec and test sources succeeded;
15/15 GoogleTests passed (four preparation, eleven codec). The first link
attempt failed because the available GoogleTest import library did not supply
`main`; linking the repository's `tests/test_gtest_main.cpp` succeeded.
`vcvars64.bat` returned an environment-initialization error, so the successful
compile used explicit MSVC/SDK paths. VS Code CMake Tools and C++ semantic
tools were unavailable to this agent; the active shared Debug/Release builds
were not disturbed, and no CMake/CTest or distributed qualification is claimed.
The helper is not wired into the orchestrator and WP-T3 remains open.

### Bounded WP-T3 signed-portable preparation plan (2026-12-07)

- [x] Before calling the existing two-file CAS helper, require the existing
  safetensors provenance verifier to validate its supported structural subset,
  signature and signed tensor-data digest; return its verified fields alongside
  the CAS-derived descriptors. Require callers to keep both source files stable
  throughout verification and CAS writes, and configure their own trusted keys.
- [x] Exercise real Ed25519 signatures, unsigned/untrusted/tampered input,
  malformed tensors, expected whole-file digest mismatch and successful CAS
  preparation. Do not equate signed metadata with a signed whole file or a
  GGUF payload, valid LoRA pairing, authorization, retention or publication.
- [x] Build and run focused tests without disturbing shared builds; record
  exact evidence and any unavailable CMake/semantic tools.

At that earlier stage, the existing parser permitted duplicate JSON object keys and the signature covered
`themis.*` metadata and tensor data, not the complete header, names or shapes.
This block is therefore not a complete safetensors or LoRA admission validator.
The GGUF reader does not verify tensor payload bytes. No claim is made that
the two files represent equivalent weights or share a verified conversion.

Implementation adds `prepareArtifactsWithSignedPortable` and real-Ed25519
focused test source registered with the LLM test target. Isolated Windows MSVC
Debug compilation of the helper, verifier, safetensors parser, CAS, Merkle,
snapshot and test sources passed. The isolated executable did not link:
`training_snapshot.cpp`, needed by the verifier's SHA-256 helper, also
references dataset and MVCC/RocksDB symbols not present in the isolated link.
An optimized snapshot/LLVM-link retry also failed on those dependencies. No
test execution or CMake/CTest pass is claimed. Shared Debug and Release builds
were already running and were not touched. CMake Tools and C++ semantic
service tools were not available to this agent; use the registered focused
target and CTest when an independent configured build is available.

Follow-up isolated Windows run: compiled the real
`lora_dataset_loader.cpp` and linked it and the existing Debug
`themis_storage.lib` with the previously compiled production sources,
OpenSSL and GoogleTest using `lld-link`. Six of six focused tests passed,
including an explicit valid-header rewrite demonstrating that changed tensor
name and shape still verify; an independently trusted original whole-file
digest detects that rewrite. The existing storage DLL/import library were
unchanged during this run. Link-time dead-section elimination removed the
unused storage imports; the resulting executable does not load the storage DLL.
Snapshot was compiled optimized with `/MDd`, the other local objects with Debug
`/MDd`; this is an isolated component run, not
a CMake/CTest or full current-worktree build. Shared builds were not touched.
That earlier signature did not bind tensor names, shapes, dtypes, offsets or
the entire header; the structural subset checks did not change that scope.

### WP-T3 portable binding v1 plan (2026-12-07)

- [x] Specify and implement a domain-separated canonical manifest digest
  covering validated tensor descriptors, complete tensor data and non-signature
  metadata, signed via the existing provenance signer. Require v1 in the
  preparation path; do not alter existing signer/verifier consumers or permit
  an unbound fallback.
- [x] Reject duplicate keys, unknown tensor fields and out-of-bounds inputs;
  test actual signing, header/data mutations, invalid bounds and untrusted keys.
- [x] Document exact scope, source immutability and remaining admission gates;
  run isolated focused tests with real dependencies without touching shared builds.

The v1 helper signs the canonical tensor descriptions, complete data-region
SHA-256 and all non-provenance metadata through the existing provenance signer.
The preparation path independently recomputes the binding and requires it
without fallback. Existing general provenance consumers remain unchanged.
JSON formatting and provenance fields themselves are not bound by the v1
manifest. GGUF bytes, converter equivalence, LoRA semantics, authority and
retention remain separate gates. The caller must preserve source immutability
through verification and CAS writes.

Isolated Windows MSVC/LLVM-link run passed 28/28 GoogleTests: 13 v1 cases,
four existing CAS preparation cases and eleven manifest-codec cases. The v1
suite includes a separately computed canonical SHA-256 vector, real Ed25519
sign/rewrite/verify, valid semantic rewrites, malformed/duplicate headers,
unbound signatures, key rejection, shape overflow, header/rank bounds and
the 4,097-tensor rejection. The initial proposed 65,536-tensor limit made its
Debug negative test exceed five minutes; only that agent-owned test was
stopped. The v1 profile now caps at 4,096 tensors and rejects excess while
parsing. This is a deliberate supported-profile limit, not qualification of
all model architectures. The 4 GiB file-size boundary was not exercised.
The existing isolated setup links real production sources and the existing
storage import library; the unused storage DLL is eliminated at link time.
The run is not CMake/CTest, distributed admission or full-model evidence.
Shared builds were not stopped; CMake Tools and C++ semantic services were
unavailable through this agent's tools.

### WP-T3 job-private portable handoff (2026-12-07)

`finalizeTrainingPortableBindingV1()` is an attachable helper for a successful
PEFT `TrainingJobResult`, not an orchestrator or native AdaLoRA integration.
It stages the portable file in a caller-protected job directory, signs and
self-verifies binding v1, and returns its whole-file digest. Its signer runs
twice; the host must establish signer, tenant and snapshot authority and
protect the source, stage and temporary sibling against concurrent access.
The native AdaLoRA export remains GGUF-only. Conversion equivalence,
retention, publication and activation remain open WP-T3 gates.

The flat module test is registered as
`module_llm_test_training_portable_binding_focused` with OpenSSL and the
existing LLM implementation dependencies; the helper is header-only. The
underlying preparation, CAS, provenance, safetensors, dataset and snapshot
sources are present in both existing LLM build source lists. An isolated
MSVC/LLVM-link run using real production sources and OpenSSL passed 6/6
component tests with constructed job results; it did not run PEFT training
or establish production host wiring.

A separate Windows Debug CMake configure succeeded with the flat test source;
`ctest -N` lists `test_training_portable_binding_LlmFocusedTests`, and the
production preparation object compiled via that build tree. The test source
also compiled using its generated CMake compiler command, without the cache
wrapper. The full focused target and CTest execution were not run: a fresh
build requires 1,464 commands, while another shared build is active. The
isolated 6/6 run is not evidence that the CMake target linked or that the
model-backed path ran.

### WP-T3 PEFT package-sidecar containment (2026-12-07)

Do not wire v1 signing into the host yet: the snapshot reader's tenant is not
an authorization, backend metadata is not an authoritative tenant/snapshot
claim, and current job-directory handling does not establish exclusive control
over reopened files. The existing orchestrator also registers GGUF without the
planned owner/publication authority. These gaps cannot be solved by an opt-in
flag or a trusted-looking signature.

As a bounded, actually consumed preparation step, require the PEFT backend's
reported package sidecar `adapter_config.json` to be a regular file whose
resolved path remains inside that job's output directory, like the reported
weights and GGUF. The orchestrator resolves and reads that sidecar. Reject a
missing or escaping sidecar before reporting backend success; do not claim
this path check prevents concurrent mutation, establishes authority, validates
the package or signs it. Exercise the real backend subprocess path with the
existing protocol fixture, including missing and escaping sidecars.

The backend source was only listed in its focused test, not either production
LLM source list, and no server construction/injection call was found. Add the
real backend to both production lists without enabling it or changing server
wiring. Fix its existing POSIX bounded-drain fallthrough so this newly built
implementation has a defined result after hitting its per-poll read limit.
Host injection and tenant authority remain open.

The existing focused CTest registration includes the new cases. An isolated
Windows MSVC/LLVM-link run passed 17 tests and skipped the escaping-symlink
case because Windows did not grant symlink creation. A separate WSL g++ run
passed all 25 cases, including the escaping symlink, cancellation and chatty
subprocess tests. Both use the real backend and a protocol-only test
subprocess, not PEFT model training. An independent Windows CMake build
compiled the newly listed production backend object and `ctest -N` confirmed
the existing focused registration. CTest execution and a full production
build were not run.

### WP-T3 PEFT process-containment prerequisite (2026-12-07)

Do not treat canonical paths, CAS staging files or the portable signing
helper as an ownership-safe transfer. Existing operations reopen pathnames,
may remove staging entries by pathname, and cannot rule out existing hard
links, writers, replacement or cross-file mutation. A portable transfer needs
an explicitly protected directory/handle and lifetime contract on each OS,
including race-safe cleanup; no such integration is established here.
The existing trainer also calls `remove_all` on the `input` path before
creating it, so a pre-existing unowned entry is an additional unresolved
ownership risk. This block does not change or rely on that behavior.

Harden the existing Windows PEFT subprocess prerequisite instead: create and
configure a kill-on-close Job, assign the still-suspended child, and resume it
only after assignment succeeds. Any failure must abort without executing an
uncontained trainer; never fall back to killing just the parent. Test real
child/grandchild cancellation and natural-exit cleanup, plus an actual Windows
process-limit failure where the OS permits creating a restricted parent job.
This is process-lifecycle hardening, not immutable staging or admission.

An isolated MSVC/LLVM-link run passed 22 tests; the Windows file-symlink case
was skipped for lack of privilege and the child-only harness case is skipped
when run directly (it runs under the process-limit parent test). The real
Windows tests cover descendant exit after cancellation, timeout and parent
exit, a missing executable, and a process-limit rejection without executing
the child. Direct fault injection for job creation/configuration/assignment
and resume errors was not performed. The POSIX regression run passed 25/25.
An independent Windows CMake build compiled the production backend object;
`ctest -N -V` confirmed the focused test and its Python environment. Full
target linking, CTest execution and model-backed PEFT training remain open.
