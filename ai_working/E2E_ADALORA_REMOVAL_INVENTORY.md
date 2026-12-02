---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# AdaLoRA E2E removal inventory — bounded push-distribution block

Scope is the §5/§7 removal batch in
[`E2E_ADALORA_RAFT_SHARD_PLAN.md`](E2E_ADALORA_RAFT_SHARD_PLAN.md): retire the
standalone HTTP push sender and the separate in-memory shard distribution path,
including their registrations and push-only tests. This is removal only.
Raft manifest/reconciliation, replacement routes, compatibility shims, and
migration behavior are not part of this block. Adapter distribution is not
implemented by this change.

## Inventory method and limits

The requested C++ semantic index/call-hierarchy tools (`clangd`,
`clang-query`, `clang-refactor`, and `clangd-indexer`) were not available on
PATH. Compilation databases found under prior `build-*` directories did not
belong to a clean isolated configuration and were not used for semantic claims.
The inventory therefore uses repository-wide identifier/reference searches,
target and CMake inspection, and direct source/test call-chain reads as a
fallback. This is a textual call/reference inventory, not AST proof; compiler
validation is still required.

## Components and callers

| Symbol/path | Call/reference chain and registrations | Disposition |
|---|---|---|
| `AdapterSyncManager`, `AdapterSyncStatus`, `SyncJobResult` (`include/llm/lora_framework/adapter_sync_manager.h`; `src/llm/lora_framework/adapter_sync_manager.cpp`) | Public `start`/worker loop → `syncAllAdapters` → `syncAdapter` → `LoRAStorageService::listAdapters/loadAdapter/loadMetadata` + `AdapterConsistencyChecker` + `ShardTopology` peer selection → `syncToPeer` → `SecureTransportClient::transfer(..., "/api/v1/lora/receive", ...)`. No production construction was found. Callers were the example and the push tests listed below. | **Remove superseded distribution path.** Delete public API and implementation; no consumer rewrite is needed because no production caller exists. Do not retain a non-functional sender or shim. |
| `cmake/LLMIntegration.cmake` sender source | Adds `adapter_sync_manager.cpp`; independently adds `adapter_consistency_checker.cpp`. | **Remove superseded distribution path.** Remove only the sender source entry; retain checker compilation. |
| `tests/test_adapter_sync.cpp` | Root duplicate contains both 10 `AdapterConsistencyChecker` unit cases and push-manager cases (`DiscoverPeers`, lifecycle/stats, missing adapter/status, callback, no-transport, RAID, failure). Root test source exclusion lists name this file in both inclusion/exclusion policy blocks; it was not a supported generic-storage test. | **Remove superseded distribution path.** Preserve and move the checker cases into a focused checker test target; remove push-only assertions. |
| `tests/legacy/adapter/test_adapter_sync.cpp`; `tests/legacy/adapter/CMakeLists.txt` | Duplicate push/checker suite; conditional source registration adds sender, checker, storage and topology for `test_adapter_sync`. | **Remove superseded distribution path.** Delete duplicate push suite and its sender-only conditional registration. |
| `tests/adapter/test_sync_transport.cpp`; `tests/adapter/CMakeLists.txt` | Parameterized assertion that the removed sender cannot sync to localhost endpoints; directly compiles the sender and checker/storage/topology sources. | **Remove superseded distribution path.** Replace with focused checker coverage and register only the checker source. |
| `tests/test_cross_shard_distribution.cpp` and `tests/legacy/cross/test_cross_shard_distribution.cpp` | Duplicate disabled (`#if 0`) mock/network-simulation LoRA distribution suites. The root source was discovered by the monolithic test source glob but supplied no active test cases; legacy sources are excluded from that glob. No dedicated CMake registration was found. | **Remove superseded distribution path.** Delete dead simulation-only suites; do not treat them as transfer evidence. |
| `examples/lora_sync/example_lora_sync.cpp` | Standalone construction/use of the removed sender API. | **Remove superseded distribution path.** Delete obsolete example, not replace it with a fake Raft example. |
| `SecureTransportClient` | Generic sharding transport abstraction. `WALShipper` remains its independent consumer. Unit tests in `tests/test_secure_transport_client.cpp` and its legacy duplicate exercise generic transport behavior; their route sample happened to use the dead LoRA path. | **Retain existing non-cluster consumer.** Keep client, callers and tests; make test/comment examples route-neutral. |
| `AdapterConsistencyChecker` | Independent public helper/source (`adapter_consistency_checker.h/.cpp`), retained by LLM integration build. Its in-repo functional tests were embedded in the sender tests; no other direct runtime caller was found by this search. | **Retain existing non-cluster consumer.** Keep API/source/build registration and add focused tests. No claim is made that its checksum-based signature fallback is production signing. |
| `LoRAStorageService` (filesystem and ThemisDB backends) | Used by `LoRAOrchestrator`, training/checkpoint services, help app, query functions, LLM framework benchmarks, PKI example and existing local-storage tests. Sender was one additional dependency. | **Retain existing non-cluster consumer.** Keep both implementations and all unrelated consumers/tests/benchmarks. Its local version API is not Raft publication authority. |
| `LoRAOrchestrator::loadAdapter` / `isLoaded`; `AdapterRegistrar` | Local orchestrator registrar/runtime APIs are used by server handler, query LoRA functions, `ThemisHelpLoRA`, decision tests, snapshot/training tests, and orchestrator lifecycle. No sender/distribution implementation reference requires changing these symbols. | **Retain existing non-cluster consumer** for local workflows. For future Raft-published adapters, §5 separately plans resolver/publisher rewrites; not performed in this removal block. |
| `lora_artifact_distribution` (`include/sharding/lora_artifact_distribution.h`; `src/sharding/lora_artifact_distribution.cpp`) | Registered in both `cmake/CMakeLists.txt` and `cmake/ModularBuild.cmake`. Its only C++ include/use is `tests/sharding/test_sharding_phase5_lora_distribution.cpp`, directly registered in `tests/sharding/CMakeLists.txt`; no benchmark or external source consumer was found. The implementation is an independent in-memory distribution/receipt path. | **Remove superseded distribution path.** Delete source/header/test and both source registrations plus its focused test registration. Do not replace it with a Raft stub. |
| `POST /api/v1/lora/receive` and `handleReceiveAdapter` | Server handler removal is already recorded in root and server changelogs. The route appears in route-absence tests as the expected 404 and in old transport examples/docs. | **Retain removal verification; remove stale guidance.** Keep server 404 assertions. Remove old transport examples; keep generic transport tests with neutral paths. Do not restore or shim the endpoint. |
| `lora_artifact_distribution` source docs | `include/sharding/README.md`, `include/sharding/ROADMAP.md`, and generated `src/sharding/DOXYGEN.md` refer to the component. | **Remove superseded distribution path** from current docs/roadmap. Generated Doxygen inventory is noted for regeneration; no claim that its generated references prove a current runtime. |
| Push-sync docs | `docs/en/lora/LORA_CROSS_SHARD_SYNC.md`, `docs/en/lora/LORA_CROSS_SHARD_TRANSFER.md`, `docs/de/implementation/IMPLEMENTATION_SUMMARY_LORA_TRANSFER.md`, and `docs/de/security/SECURITY_SUMMARY_LORA_TRANSFER.md` described the retired sender/route or former security contract. `src/llm/ARCHITECTURE.md`, `src/llm/ROADMAP.md`, `include/sharding/secure_transport_client.h`, and generated `src/llm/DOXYGEN.md` also named the old sender/route. | **Remove superseded distribution path** from user guidance; state accurately that distribution is unavailable. Keep generic secure-transport tests, removing only the LoRA-specific route example. |

## Registration, benchmark, and test conclusions

- Production CMake registered `adapter_sync_manager.cpp` only through
  `cmake/LLMIntegration.cmake`; the generic checker source is a separate entry.
- Test registrations found: root duplicate name exclusions in
  `tests/CMakeLists.txt`; module adapter explicit target
  `module_adapter_sync_transport_focused`; legacy adapter prefix target's
  sender-specific extra sources; sharding test target
  `test_sharding_phase5_lora_distribution`.
- The two disabled mock distribution sources had no dedicated registration;
  root test source discovery saw an empty (`#if 0`) translation unit.
- No benchmark references the sender or `lora_artifact_distribution`.
  `benchmarks/llm/bench_lora_framework.cpp` exercises retained local
  `LoRAStorageService` behavior and must remain.
- Root and legacy general LoRA framework/storage/training tests are retained;
  no broad LoRA test suite is being removed.
- Server route-absence tests remain because they assert the already-removed
  API's 404 behavior. Generic `SecureTransportClient` tests remain.

## Verification gate

After removal, repository source/build searches must find no sender type,
implementation, example, sender target, `lora_artifact_distribution` C++
component/target, or push-only test. Allowed textual occurrences include this
inventory, historical changelog/archived records, the route-absence tests and
the plan's future design. `LoRAStorageService`, `AdapterConsistencyChecker`,
`SecureTransportClient`, and local training/storage workflows must remain.
