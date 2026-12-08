---
Author: "ThemisDB Team"
Created: "2026-12-05"
Last Updated: "2026-12-06"
Status: "blocked — remaining operation/provider and exposure gates"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Production Gap Issue Packet: MCP Authorization, Approval, and Commit Fencing

## Issue metadata

- **Priority:** P0 — production activation blocker
- **Target:** Q1 2027
- **Labels:** `security`, `server`, `mcp`, `authorization`, `transactions`, `production-blocker`
- **Title:** Establish tenant/collection authorization and revocation-safe approval commit fencing before enabling network MCP mutations
- **Disposition:** Do not enable network MCP data handlers or REST approval execution as part of this gap-closing task until every acceptance gate below is met.
- **Scope:** Contract and implementation for tenant-aware entity CRUD over HTTP/HTTPS and WebSocket/WSS, including immediate writes and delayed approvals. Index DDL/listing, query, graph, search, RAG, LLM, prompts, resources, and operational tools remain separately gated.

## Problem statement

Update 2026-12-06: tenant-mapped PUT/DELETE compose local policy,
static-bearer/non-expiring API-key credential, and tenant-directory leases
through commit. Expiring API keys and providers without a commit-participating
generation remain fail-closed. The
internal approved-entity path additionally revalidates requester and approver
grants, credential revisions, and tenant state under commit-covering fences.
The focused auth and approval targets were rebuilt and each passed 1/1 CTests on
2026-12-06 in the incremental Windows Debug build. The approval target required
a short mapped build path after the normal long-path invocation failed with
MSVC `C1083` (generated-file empty path / invalid argument). Neither result is
clean-build or production-profile evidence.
Other providers, tenant reads, side-effect parity, and end-to-end network
mutations remain outside this implementation. The service is not sufficient by
itself to enable network dispatch or REST approval; those gates remain closed.

Update 2026-12-06: the HTTP tenant PUT/DELETE route now rejects enabled
Geo/CDC/replication/RAID feature flags before staging, including incomplete
optional-service wiring; PUT also rejects a non-default write concern.
Configured field encryption fails closed for tenant PUT when its schema,
provider, key, or encryption step fails. This prevents a plaintext fallback,
but does not implement side-effect parity: only tenant entity and secondary
index writes participate in the MVCC transaction. External acknowledgement,
Geo, and CDC effects remain unavailable to tenant writes.

The current network MCP route authenticates a caller and checks the `admin`
scope plus the `mcp.request` route policy. That decision authorizes transport
admission; it does not authorize a tool's data operation. Tenant-scoped
identities are rejected. Network tool/resource/prompt discovery is empty and
dispatch rejects every registered handler, including replacements. This
fail-closed gate is the safe current behavior and must remain.

The entity service binds exact tenant/collection grants to its transaction,
but that is not yet a verified end-to-end network operation contract.
Approval request context and static-credential revision handles alone are not
live authorization or commit fencing. Restoring exposure or REST approval
based on request-time checks would introduce a check-to-commit race.

## Verified evidence and existing boundaries

- `HttpServer::authorizeMcpRequest()` authenticates, applies the route-level
  `admin`/`mcp.request` gate, and rejects tenant-scoped identities. HTTP and
  WebSocket dispatch pass identity from that decision; WebSocket reauthorizes
  each message.
- `McpServer` denies network tool/resource/prompt listing and dispatch for all
  network identities. The gate is registration-independent and also denies
  handlers registered or replaced after startup.
- MCP entity PUT/DELETE call the shared tenant-aware service only with a
  network identity; entity GET is disabled. The network registry removes
  these built-ins and denies all handlers, including replacements.
- `PolicyEngine::authorizeWithEmptyPolicyDefault(..., false, true)` can enforce
  an exact resource for existing HTTP entity operations. `EntityApiHandler`
  uses operation scopes and collection actions, but its resource is the
  collection name without a tenant component; its existing authenticated
  `admin` behavior bypasses the collection rule. This is not a tenant-plus-
  collection grant API for MCP.
- `TransactionManager` has typed tenant transactions and canonical
  `putEntity`/`eraseEntity`/`readEntityJson` operations. Its transaction
  fenced commit holds acquired leases through commit. The HTTP entity handler
  also owns encryption, CDC, index, Geo, RAID, replication and write-concern
  behavior; the tenant transaction API is not a drop-in replacement for those
  side effects. Server-owned MCP attaches the entity service when available.
- Pending approvals retain request-time identity/context and an opaque
  revision for supported static bearer credentials and API keys. The internal
  approved-entity
  path now requires the requester's operation grant and the same-tenant
  approver's `ai.approvals.write` scope plus exact `approve` grant, and holds
  both policy grants, both credential revisions, and tenant generation
  through transaction completion. Focused source regressions cover
  approver/tenant mismatch, credential revocation, replay/concurrent claim,
  changed arguments/resource, and no mutation on rejection. API-key
  revocation/replacement/expiry/unavailable-provider rejection, approval
  replay, and revocation ordering against an acquired credential fence passed
  the focused approval target; static-token replacement ordering, JWT JTI
  blacklist validation and unsupported-provider fence rejection passed the
  focused auth target. These are incremental Windows Debug results via the
  short `P:\` drive, not a clean build or production-profile evidence. JWT
  blacklist/revoked-KID validation does not produce a commit-fence revision.
  Kerberos role mapping and mTLS certificate expiry/revocation are checked on
  authentication, but lack a supported revision/fence contract. Other provider
  commit coverage remains fail-closed.
- The REST approval route returns HTTP 503 after its route authentication and
  policy checks without inspecting, claiming, or consuming the operation.
  The internal authenticated approval overload snapshots the approver identity
  and only dispatches a bound tenant-entity operation; the shared service
  revalidates both principals and holds policy, credential, and tenant fences
  through commit/abort. Other identity-bearing handlers fail closed. Preserve
  the REST and network gates.
- Current regressions cover empty/rejected network dispatch, replacement and
  indirect handler denial, tenant and missing-principal rejection before
  approval queueing, REST approval not bypassing the network gate, and REST
  approval leaving a local pending operation untouched. Current-source auth
  and approval regression CTests each passed 1/1 in the incremental Windows
  Debug build; the approval target was built through a short mapped path to
  avoid the MSVC `C1083` long-path failure. Network denial tests are
  containment evidence, not proof of network tenant isolation or
  production-profile readiness.

## Required authorization and approval contract

1. **Identity source:** Build the request identity only from the successful
   `AuthMiddleware` decision for that HTTP request or WebSocket message.
   Principal, tenant, groups, and credential revision are server-owned.
   Evaluate operation scopes with server-selected scope names; do not accept
   caller-supplied scope grants. Ignore client-supplied identity/tenant fields;
   reject missing, malformed, or conflicting trusted context. Never persist
   bearer credentials.
2. **Operation grant:** In addition to route admission, check the operation's
   required scope and an exact grant for the operation's canonical resource.
   Preserve the established HTTP entity action mapping: GET uses
   `data:read`/`read`; PUT uses `data:write`/`write`; DELETE uses
   `data:write`/`delete`. Empty/unavailable policy state denies. `mcp.request`
   and MCP `admin` route admission alone are not data grants.
3. **Tenant plus collection binding:** The authorization resource must bind
   both the verified tenant and exact collection. The canonical encoding and
   admin semantics must be approved in the auth/API contract before code is
   written: the existing collection-only policy resource and its admin bypass
   cannot safely be assumed to provide this binding. No request parameter or
   fallback to global storage may select tenant scope.
4. **Canonical entity operations:** CRUD must use one shared operation
   service that takes the verified identity, canonical tenant/collection
   resource, operation, and validated entity key. It must preserve the
   established entity/index/CDC/encryption/Geo/replication/write-concern
   semantics and define transaction-visible failure behavior. Missing
   tenant-aware dependencies deny; no raw RocksDB or global-key fallback.
5. **Approval binding:** A pending approval binds immutable requester
   identity, tenant, operation, canonical resource, validated arguments,
   handler/service identity, expiry, and non-secret credential/authorization
   revision. Before execution, revalidate the requester's current operation
   grant and the authenticated approver's current approval authority for that
   operation. Authorization failure, revision change, tenant change, expiry,
   policy/provider failure, or resource mismatch consumes or invalidates the
   approval without mutation. Replay and concurrent claims execute at most
   once.
6. **Commit fence and revocation ordering:** Immediate and approved mutations
   acquire a revocation-aware authorization fence covering the verified
   credential, tenant binding, operation grant, and policy generation. Hold
   it through transaction commit/abort. Revocation and policy/tenant updates
   must coordinate with the same fence. The contract must guarantee:
   if revocation completes first, the old-generation mutation cannot commit;
   if an admitted transaction wins the fence, its commit completes before
   revocation reports completion. A check followed by commit, a credential
   revision check alone, or a data-row lock is not this fence. Providers or
   policy backends without a version/lease that participates in this ordering
   remain fail-closed.
7. **Exposure policy:** Keep REST approval execution at 503 without claim,
   keep all network MCP handler lists empty and calls denied, and keep index
   DDL/listing and all non-CRUD database-backed tools disabled until their
   own resource/isolation contracts pass. No compatibility fallback or
   simulated path is allowed.

## Prerequisites / decisions that block implementation

- Define and approve the canonical tenant-plus-collection policy resource
  format, escaping/validation rules, and grant administration/API.
- Approve whether and how the existing HTTP `admin` collection-policy bypass
  maps to MCP. The route-level `admin` scope must not silently become a
  collection grant.
- Deliver a shared tenant-aware entity operation service that reconciles
  `EntityApiHandler` side effects with `TransactionManager` MVCC and tenant
  mapping; inventory/migrate existing entity rows before any legacy path is
  considered. The service currently supports the gated single PUT/DELETE
  path; tenant reads, full side-effect parity, and migration evidence remain
  open.
- Define provider-by-provider credential and authorization revision/recheck
  behavior. Providers with no live revalidation or fence generation must deny
  protected operations.
- Establish fences for each credential provider to be enabled, and prove that
  local policy, credential and tenant-directory leases cover all relevant
  revocation domains through commit. Unsupported providers must deny.

## Implementation-ready activation gate — currently CLOSED

Implement a server-owned, fail-closed authorization predicate per operation,
not a name allowlist. Evaluate it for both discovery and dispatch; neither a
client-supplied tenant nor an `admin` scope constitutes an operation grant.
For each approved binding, all of the following must hold:

1. The HTTP request or each WS message has a freshly authenticated principal,
   tenant and supported non-secret credential revision; route policy and
   operation scope pass. Tenant, principal, groups, scope and revision come
   only from middleware; reject conflicting or malformed identity arguments.
2. The exact action and logical collection resolve to the canonical
   tenant/collection resource and a current explicit grant. Empty policy,
   missing dependencies, invalid key or provider uncertainty deny. No global
   storage fallback or admin bypass is permitted.
3. The registered handler is an immutable server-owned binding to the
   verified service and operation, including its transitive resources;
   replacement, unregister/re-register and concurrent dispatch cannot swap a
   checked handler for an unchecked one. Unknown handlers remain invisible and
   denied. List and call use the same binding policy.
4. For reads, first implement and verify a tenant-mapped read service with
   live credential, tenant and grant revalidation through the disclosure
   boundary, including revocation ordering. No such service exists today.
5. For immediate writes, guard/approval classification must run only after
   identity, resource and operation authorization; attach the verified
   service, deny unsupported side-effect configurations, and retain policy,
   credential and tenant leases in that lock order through commit/abort.
   Prove parity or fail closed for encryption, indexes, CDC, Geo, RAID,
   replication and write concern, including failures and migration. Existing
   tenant transactions atomically stage canonical entity/index rows; the HTTP
   route currently rejects enabled Geo/CDC/RAID/replication, non-default
   write concern, and tenant encryption failures before mutation. This is a
   fail-closed containment boundary, not evidence that external effects are
   reversible or tenant-isolated. Do not mark this gate complete until
   transactional Geo/CDC representation and an acknowledged, recoverable
   replication protocol are implemented or the effects are permanently
   disabled for tenant operations.
6. For delayed writes, bind immutable requester, resource, arguments, service
   identity and expiry; atomically claim at most once and revalidate both
   requester and approver authority, credential/provider revisions and tenant
   state under commit-covering fences. No request-time decision substitutes
   for this precommit check. REST approval stays 503 without inspecting or
   claiming until this gate passes.
7. Prove cancellation, bounded waits, lock ordering, concurrent replacement,
   revocation-before-commit and commit-before-revocation behavior, plus
   rollback/no external side effects. Verify grant isolation, spoofed fields,
   tenant and collection mismatches, replay and concurrent claims over actual
   HTTP/HTTPS/WS/WSS. Current network containment tests only prove denial,
   not successful tenant isolation or approved-operation replay protection.

Activation requires explicit contract/owner approval and passing evidence for
each enabled operation and provider. Do not remove tenant admission rejection,
network discovery/dispatch denial, or the REST 503 as an isolated change.

## Implementation phases and acceptance checks

- [ ] **Phase 1 — Contract:** Resolve the prerequisites above in canonical
  auth, transaction, and server API docs. Publish identity, grant, approval,
  revocation ordering, and migration contracts with named owners and failure
  behavior.
- [~] **Phase 2 — Core:** Shared tenant-aware PUT/DELETE operations and
  requester/approver precommit fencing are implemented for the internal
  approved-entity path. Static bearer and non-expiring API key revisions are
  fenced when managed by the same middleware instance; API-key expiry and
  unsupported-provider admission remain denied. The focused auth and approval
  targets rebuilt and passed their CTests via the mapped short path. JWT JTI
  revocation is verified at validation time only and is not commit-fenced;
  Kerberos and mTLS remain unsupported for the commit fence. Remaining
  operation/provider and end-to-end coverage is pending. Keep MCP registration
  and route exposure unchanged until their independent gates pass.
- [ ] **Phase 3 — Failure handling:** Fail closed on missing identity/grant,
  tenant or policy-store outage, unsupported provider, credential/policy
  generation change, transaction conflict, fence timeout, and commit failure.
  Focused source regressions now assert no entity mutation on tenant PUT/DELETE
  when Geo/CDC/replication/RAID is enabled, on non-default write concern, or
  when encryption is unavailable. A duplicate unique-index preparation and
  injected WAL commit failure also verify PUT/DELETE rollback. These tests do
  not establish cross-resource rollback: Geo/CDC and external replication
  acknowledgements remain disabled rather than participating in the
  transaction. An outstanding replica with `write_concern=ALL` also verifies
  tenant rejection occurs before the configured five-second acknowledgement
  wait; it does not exercise external acknowledgement delivery or rollback
  after a delayed acknowledgement. Commit/revocation ordering is covered by
  the transaction-fence tests, but these tests do not establish full external
  side-effect parity.
- [~] **Phase 4 — Tests:** Focused source regressions now cover exact
  tenant/collection grants, cross-tenant and cross-collection denial,
  forged identity fields, stale/revoked credentials and policies, provider
  failures, revocation racing commit, approval replay/concurrent claims,
  changed arguments/resource, and no-side-effect failures. New API-key
  regressions cover revocation, replacement, future/expired credential
  handling, unavailable provider denial, approval replay, and commit-fence
  ordering; a configured outstanding-replica case verifies tenant rejection
  preempts the `ALL` acknowledgement timeout. Current-source auth and approval
  CTests each passed 1/1 in the incremental Windows Debug build. Exercise
  HTTP, HTTPS, WebSocket, and WSS before enabling network exposure; keep
  direct/stdio tests separate from network authorization claims.
- [ ] **Phase 5 — Hardening:** Prove fence lock ordering, bounded waits,
  cancellation/abort cleanup, policy reload and tenant-disable behavior,
  audit redaction, and row/index migration recovery. Verify no deadlock or
  mutation can outlive a completed revocation.
- [ ] **Phase 6 — Documentation and exposure:** Update API, roadmap, auth,
  transaction and operator docs; add compatibility/migration notes. Only then
  selectively enable approved CRUD handlers and REST approval, with focused
  C++ build/tests and current-source process probes. Keep all other handlers
  closed.

## Test and evidence gates

Required focused targets include `test_mcp_network`,
`test_mcp_http_approval`, the shared entity-service tests, tenant transaction
tests, policy/auth revision tests, and the transaction commit-fence tests.
Process probes must verify HTTP/HTTPS and WebSocket/WSS. Release evidence must
come from the active checkout and production-relevant build profile; a
prebuilt snapshot or direct/stdio test does not satisfy this gate.

## Related canonical sources

- `src/server/ROADMAP.md`
- `src/server/FUTURE_ENHANCEMENTS.md`
- `src/server/API.md`
- `ai_context/api_contracts/auth.md` (review/update required: reconcile its
  provider/principal validity claims with the runtime `AuthMiddleware`
  credential-revision contract and unsupported providers)
- `ai_context/api_contracts/transaction.md` (review/update required: current
  generic commit guarantees do not establish an authorization commit fence)
- `ai_working/MCP_TENANT_COLLECTION_AUTH_IMPLEMENTATION_PLAN.md`

This packet is an evidence-backed production gap proposal, not a GitHub issue
already created, a canonical API contract, or permission to enable any
network/REST execution path.
