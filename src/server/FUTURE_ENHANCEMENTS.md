---
Author: "ThemisDB Contributors"
Created: "2026-05-31"
Last Updated: "2026-12-20"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

> **Hinweis:** Vage Eintraege ohne messbares Ziel, Interface-Spezifikation oder Teststrategie mit `<!-- TODO: add measurable target, interface spec, test strategy -->` markieren.

<!-- Status: current | validated: 2026-05-31 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

# Server Module - Future Enhancements

## Scope
- Protocol and API runtime hardening for HTTP/1.1, HTTP/2, HTTP/3, WebSocket, MQTT, gRPC, and GraphQL.
- Routing, auth, validation, and gateway resilience improvements for production clusters.
- Operational hardening for long-running server processes under mixed workloads.

## Design Constraints
- [x] All new endpoint paths must pass routing-layer authorization before handler dispatch — enforced via `AuthMiddleware::authorize(...)` gate in all privileged route registrations; validated by SCH-01..SCH-20 in `tests/server/test_server_contract_hardening_focused.cpp` (Target: Q2 2026 → Completed Q3 2026)
- [ ] OpenAPI and JSON-schema validation must remain source-driven from handler contracts (Target: Q4 2026)
- [ ] gRPC and REST compatibility rules must remain additive in active major versions (Target: ongoing)
- [ ] Protocol fallback logic must remain deterministic under transient dependency failures (Target: Q4 2026)
- [ ] Security and observability defaults must remain fail-closed in production mode (Target: ongoing)

## Required Interfaces

| Interface | Consumer | Notes |
|---|---|---|
| `HttpServer::routeRequest(...)` | HTTP endpoint flows owned by `HttpServer` | request dispatch and route-local authorization/validation sequencing |
| `AuthMiddleware::authorize(...)` | privileged endpoint routes | policy and scope checks must be explicit |
| `TokenBucketRateLimiter::tryAcquire(...)` | callers using `rate_limiter_v2.h` | local and optional Redis-backed limit decisions; Redis failures reject the triggering request |
| `RequestValidationMiddleware` | request intake path | JSON/schema checks before business logic |
| `DistributedGateway` | cluster routing | failover, quorum, and config propagation correctness |
| `WASMHandlerRegistry` | serverless endpoint path | bounded execution policy and safe failure behavior |

## Implementation Notes

### Security and Access Control Hardening
**Priority:** High
**Target:** Q2-Q4 2026
**Status:** Partially Complete

#### Completed
- [x] Voice API Bearer-Token JWT/OIDC Validation (#302)
  - Implements JWT signature validation using JWTValidator from JWKS
  - Validates token expiry, issuer, and audience claims
  - Supports token revocation via JTI blacklist
  - Fail-closed rejection semantics
  - Full test coverage with 12+ test cases covering all validation paths
  - Documentation with both code comments and test suite

#### Remaining
- [~] Enforce HTTP entity CRUD tenant and exact collection authorization for
  `POST /entities`, GET/PUT/DELETE, and `POST /entities/batch` (Target: Q1 2027).
  The current slice binds an authenticated database to one configured tenant
  (`THEMIS_ENTITY_TENANT_ID`), requires exact `PolicyEngine` resources
  `collection:<table>` with `read`/`write`/`delete`, denies empty native policy
  sets unless configured OPA returns an explicit allow, and has no implicit
  admin bypass. Unavailable OPA falls back to native fail-closed evaluation.
  Unauthenticated CRUD requires explicit
  trusted single-tenant mode. This does not provide per-record tenant
  namespaces, multi-tenant database sharing, or authorization for other
  transports and direct storage/query paths. Authenticated `/v2/documents`
  remains denied until its raw keys can be mapped to canonical collections.
- [ ] Before enabling MCP entity/index operations over network transports, route entity CRUD through canonical operations and enforce authenticated caller, tenant, and collection policy for immediate and delayed approval execution; keep unscoped index DDL disabled until it has the same policy context. Test cross-tenant and cross-collection denial, approval replay, and revocation (Target: Q1 2027).
- [x] Make the 64-slot MCP SSE capacity/disconnect-reuse regression repeatable and reduce its 84,199 ms runtime; investigate the unbounded parallel-establishment timeout at subscription 3; then test token/policy revocation and concurrent shutdown at full capacity. Assert stream closure, capacity release, off-I/O-thread authorization, and observed revocation within 10 seconds when callbacks complete normally (Target: Q1 2027 — completed 2026-11-27).
  - Evidence: the network fixture now uses a thread-safe in-memory audit logger instead of synchronous file output. The 64-slot revocation/slot-reuse, simultaneous 64-client admission, and full-capacity shutdown tests passed together in 11.543 s; the complete `test_mcp_network_server_FocusedTests` CTest passed twice in the current Windows Release worktree (212.26 s and 141.77 s). This is focused fixture evidence, not production-profile or sustained-load evidence.
- [ ] Complete route inventory for privileged endpoints and verify auth gate presence before handler dispatch.
- [ ] Add regression tests for all special-case routes (early-routing blocks, admin paths, metrics/reporting paths).
- [ ] Enforce a no-sensitive-data logging contract for token, scope, and auth failure diagnostics.
  - Built-in operational auth logs and authorization audit records redact raw credential/scope values and provider exception details; audit records retain generic resource labels and sanitized outcomes.
  - On 2026-11-28 the Windows Debug modular AuthMiddleware (70 cases), auth audit logger (43 cases), and MCP HTTP approval (2 cases) CTests passed with strict evidence enabled. The latter covers the Session API authorization audit's required scope. Remaining: add coverage for direct handler logs and validate audit persistence behavior before closing this item.
- [ ] Load server-owned audit logger settings from `config/audit.yaml` with schema validation and edition-aware defaults; test startup selection, persisted plaintext/encrypted payload shape, and audit API reads. Encryption failures must remain fail-closed, while plaintext mode in builds without field-encryption support must be explicit and operator-visible (Target: Q1 2027).

### Protocol Reliability Hardening
**Priority:** High
**Target:** Q4 2026

- Expand HTTP/3 production tests for migration, packet loss, handshake variability, and fallback behavior.
- Improve gRPC-web proxy resilience under upstream timeout and partial-failure conditions.
- Add mixed protocol soak scenarios to validate fairness and backpressure behavior.
- PostgreSQL/JDBC: retain the bounded binary OID allowlist and one-time
  RowDescription/portal maxRows contracts. Promote JDBC interoperability only
  after a pinned upstream driver run; do not treat the tiny BenchBase YCSB
  smoke as full PostgreSQL, SERIALIZABLE or performance compliance.

### Gateway and Routing Hardening
**Priority:** Medium
**Target:** Q4 2026

- Extend distributed gateway failover tests (leader churn, quorum loss, partition/rejoin).
- Expand smart-routing validation for skewed latency profiles and cache-hit prediction drift.
- Harden request-coalescing fairness and timeout fallback under high duplicate load.

### Serverless and Extensibility Hardening
**Priority:** Medium
**Target:** Q1 2027

- Introduce stricter CPU/memory/runtime policy envelopes for WASM handlers.
- Add governance and signing checks for future plugin-based adapter loading.
- Define deactivation and rollback semantics for failed dynamic extension updates.

## Test Strategy
- Route-level security regression suite for privileged and early-routing endpoints.
- Fault-injection tests for distributed rate limiting, gateway quorum loss, and upstream dependency timeouts.
- Protocol soak matrix (HTTP, HTTP/3, gRPC-web, WebSocket, MQTT) with sustained load and recovery validation.
- Contract drift checks for OpenAPI/gRPC compatibility against source handlers and proto schemas.

## Performance Targets
- Maintain p99 request latency envelopes under mixed-protocol workload profiles.
- Maintain throughput stability within agreed release regression budgets.
- Keep auth/validation middleware overhead bounded under high concurrency.

## Security / Reliability
- Fail closed on invalid auth context and malformed security-sensitive request state.
- Never process privileged operations before explicit access check completion.
- Keep auditability of routing and auth decisions while avoiding sensitive value leakage.

## Risk Backlog

### Risk 1: Privileged route drift
**Severity:** High
**Signal:** New or refactored routes bypass standardized auth gate sequencing.
**Mitigation:** Route inventory checks plus regression tests in CI.

### Risk 2: Distributed limiter consistency gaps
**Severity:** Medium
**Signal:** Cross-node state lag causes inconsistent deny/allow behavior.
**Mitigation:** deterministic fallback policies and fault-injection tests.

### Risk 3: HTTP/3 operational variance
**Severity:** Medium
**Signal:** Increased tail latency under migration/loss scenarios.
**Mitigation:** expanded transport soak and tuning profiles.

## Adoption Scenarios

### Scenario A: Security-hardening-first release lane
- Prioritize route-level auth verification and sensitive logging elimination.
- Block release if privileged route coverage is incomplete.

### Scenario B: Protocol-reliability-first release lane
- Prioritize HTTP/3/gRPC-web operational hardening and recovery behavior.
- Promote only after soak and fault-injection pass criteria are met.

### Scenario C: Extensibility-first release lane
- Prioritize plugin/WASM governance controls and rollback semantics.
- Promote only with signed-extension policy and runtime safety gates.
