---
Author: "ThemisDB Contributors"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "implemented"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "./BATCH_B7_MCP_VECTOR_INDEX_LIST_PLAN.md"
  - "../src/index/ARCHITECTURE.md"
  - "../src/index/ROADMAP.md"
  - "../include/server/scoped_vector_writer_registry.h"
---

Exact model backend not verifiable from final document text alone.

# Batch B8: explicitly authorized global vector-index inventory

## Purpose

Prepare a separate administrative system-wide inventory only when there is a
reviewed operational use case and a real registry/provider capable of defining
completeness. This is not part of Batch B7 and does not change
`vector_index_list`.

## Required architecture

- Add a distinct administrative capability, `vector:index:inventory`.
- Obtain inventory only from a canonical real provider; do not infer entries
  from secondary-index metadata, legacy manager identity, ANN backends or scan
  of process memory.
- Define an immutable source generation and a complete/partial snapshot
  contract. Every response must state whether the captured generation is
  complete; partial provider state must be an explicit typed result.
- Require an explicit global authorization decision before any cross-tenant
  provider enumeration. Tenant-local B7 visibility is not evidence of this
  grant.
- Preserve exact tenant, collection and logical index identity for every entry.
  A binding whose manager identity differs from registry identity is a typed
  inconsistency, not omitted success.
- Hold applicable policy and credential-currentness fences through publication.
- Audit scope, principal, source generation and result completeness without
  publishing cross-tenant details to unauthorized callers.

## Proposed production shape

- A new index-owned administrative operation and endpoint, separate from
  `vector_index_list`.
- A provider snapshot API over the host-owned scoped registry that is distinct
  from B7's `listForTenant()` and is enabled only for the administrative
  operation.
- Typed `complete`, `partial` and `unavailable` source outcomes.
- Exact manager metadata read order: authorize the administrative capability,
  obtain the generation-bound inventory snapshot, verify every binding and
  publish only a complete/explicitly-partial response.

## Verification

- Denied/no-scope cross-tenant non-disclosure before registry access.
- Missing/stale credential and stale policy generation.
- Multiple tenants and collections with exact identity checks.
- Missing manager, mismatched binding, inconsistent count and source-generation
  mismatch.
- Provider returns incomplete data: explicit partial result, never empty
  success.
- Real HTTP and WebSocket administrative discovery/call tests.

## ANN separation

ANN backend selection, fallback and partial search results are retrieval
execution concerns. B8 inventory must not probe an ANN backend, report
retrieval readiness or adopt an ANN completeness label. Any future fallback
contract belongs to retrieval APIs and must separately define backend,
completeness and failure semantics.

## Stop conditions

- No reviewed operational use case.
- No canonical registry/provider with source generation and completeness.
- Any design that exposes cross-tenant data from the ordinary
  `vector_index_list` scope.
- Any fallback to the legacy/global `VectorIndexManager`.

## Implemented B8 contract

- `ScopedVectorWriterRegistry` exposes immutable copied inventory snapshots
  with a monotonic generation. Register, successful unregister and clear
  advance the generation; missing/inconsistent bindings make the snapshot
  partial.
- `VectorIndexInventoryOperation` is the only global enumeration consumer. It
  first fences the exact `vector:index:inventory` credential scope, obtains a
  host-registry snapshot, validates exact manager identity/metadata and detects
  mutation by source-generation comparison.
- `vector_index_inventory` is a distinct index-owned MCP tool. Existing HTTP
  and WebSocket MCP admission still requires `admin`; the operation supplies
  the dedicated global capability fence before provider access.
- Successful pages publish `complete` or `partial`, generation, exact entries
  and explicit issues. Provider/generation/cursor failures publish `failed`
  with no entries. One opaque, expiring in-memory cursor is bound to
  principal, tenant, credential revision, generation and fixed page limit;
  offsets and limit replacement are rejected.
- There is no policy/secondary-index/legacy-manager/ANN-readiness fallback.
  `vector_index_list` remains tenant-scoped and unchanged.

## Verification evidence

- 2026-12-26 isolated F: Debug configure and initial focused production build
  compiled the new operation/endpoint/registry and linked `themis_server`.
- All eight
  `test_vector_index_inventory_operation_IndexFocusedTests` cases,
  `test_scoped_vector_writer_registry_server_FocusedTests` and
  `test_mcp_vector_index_list_endpoint_server_FocusedTests` passed (3/3).
- `test_mcp_network_server_FocusedTests` passed after the discovery contract
  was updated for both vector tools; its HTTP/WebSocket inventory case uses
  the same opaque cursor across transports and the complete suite passed.
- Doxygen smoke generation completed with exit code 0 on the F: output path;
  B8 public-header warnings were remediated. The repository still emits
  unrelated pre-existing documentation warnings.

An unrelated dirty CDC/websocket change later made a repeated
`themis_network` rebuild fail at `HttpServer::Session::processRequest()` and
`SslSession::processRequest()` references to a nonexistent member `config_`.
Those unrelated files were not edited by B8.
