---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-04"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level2"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../src/utils/audit_logger.cpp"
  - "../../src/server/http_server.cpp"
  - "../../src/server/entity_api_handler.cpp"
  - "../../src/cdc/changefeed.cpp"
  - "../../include/cdc/cdc_ws_handler.h"
  - "../../src/cdc/cdc_ws_handler.cpp"
  - "../../include/cdc/consumer_group.h"
  - "../../src/cdc/consumer_group.cpp"
  - "../../tests/cdc/test_cdc_ws_handler.cpp"
  - "../../tests/network/test_ws_handler.cpp"
  - "../../include/cdc/cdc_materialized_view.h"
  - "../../src/cdc/cdc_materialized_view.cpp"
  - "../../include/cdc/outbox.h"
  - "../../src/cdc/outbox.cpp"
  - "../../tests/cdc/test_cdc_outbox.cpp"
  - "../../tests/cdc/test_cdc_materialized_view.cpp"
  - "../../src/cdc/ARCHITECTURE.md"
  - "../../src/cdc/ROADMAP.md"
  - "../../src/cdc/PERFORMANCE_EXPECTATIONS.md"
  - "../../src/transaction/transaction_manager.cpp"
  - "../../src/transaction/ROADMAP.md"
  - "../../include/analytics/incremental_view.h"
  - "../../src/analytics/incremental_view.cpp"
  - "../../src/analytics/ROADMAP.md"
  - "../../benchmarks/cdc/bench_changefeed_throughput.cpp"
  - "../../src/server/audit_api_handler.cpp"
  - "../../config/compliance/audit/audit.yaml"
  - "../../tests/audit/CMakeLists.txt"
  - "../../include/server/keys_api_handler.h"
  - "../../src/server/keys_api_handler.cpp"
  - "../../include/server/route_auth_policy.inc"
  - "../../include/server/route_version_router.h"
  - "../../tests/security/CMakeLists.txt"
  - "../../tests/security/test_pki_key_provider.cpp"
  - "../../include/security/key_provider.h"
  - "../../src/security/API.md"
  - "../../src/security/ARCHITECTURE.md"
  - "../../src/security/ROADMAP.md"
  - "../../src/main_server.cpp"
  - "../../src/server/auth_middleware.cpp"
  - "../../include/server/api_gateway.h"
  - "../../src/server/api_gateway.cpp"
  - "../../src/server/distributed_gateway.cpp"
  - "../../include/server/distributed_gateway.h"
  - "../../src/server/http_server.cpp"
  - "../../include/server/http_server.h"
  - "../../cmake/CMakeLists.txt"
  - "../../cmake/ModularBuild.cmake"
  - "../../examples/api_gateway_example.cpp"
  - "../../tests/server/test_api_gateway.cpp"
  - "../../tests/server/test_api_integration.cpp"
  - "../../tests/test_distributed_gateway.cpp"
  - "../../src/server/http2_session.cpp"
  - "../../src/server/http3_session.cpp"
  - "../../src/server/rate_limiting_middleware.cpp"
  - "../../src/server/http_server.cpp"
  - "../../include/server/rate_limiting_middleware.h"
  - "../../include/server/rate_limiter.h"
  - "../../include/server/rate_limiter_v2.h"
  - "../../include/server/http_server.h"
  - "../../src/server/rate_limiter_v2.cpp"
  - "../../src/main_server.cpp"
  - "../../tests/test_rate_limiting_middleware.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../include/server/http2_session.h"
  - "../../include/server/http3_session.h"
  - "../../tests/chaos/test_chaos_network.cpp"
  - "../../tests/network/test_http2_protocol.cpp"
  - "../../tests/network/test_http3_protocol.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../cmake/features/NetworkFeatures.cmake"
  - "../../cmake/EditionMatrix.cmake"
  - "../../vcpkg_installed/x64-windows/include/boost/beast/http/basic_parser.hpp"
  - "../../include/server/policy_engine.h"
  - "../../include/server/opa_adapter.h"
  - "../../src/server/policy_engine.cpp"
  - "../../src/server/opa_adapter.cpp"
  - "../../src/server/policy_api_handler.cpp"
  - "../../src/governance/policy_file_watcher.cpp"
  - "../../include/auth/mtls_authenticator.h"
  - "../../src/auth/mtls_authenticator.cpp"
  - "../../src/core/security_initialization.cpp"
  - "../../include/core/security_initialization.h"
  - "../../include/server/http_server.h"
  - "../../src/security/PRODUCTION_REQUIREMENTS.md"
  - "../../config/config.yaml"
  - "../../config/core/security.yaml"
  - "../../config/editions/military.yaml"
  - "../../config/gateway/nginx-gateway.conf"
  - "../../docker/nginx/nginx.conf"
  - "../../docs/api/AUTHENTICATION_AND_RATE_LIMITING.md"
  - "../../tests/server/test_mcp_server_startup.py"
  - "../../tests/server/test_api_gateway.cpp"
  - "../../tests/server/test_rag_collection_policy.cpp"
  - "../../tests/network/test_http_server_network.cpp"
  - "../../tests/server/test_mcp_network.cpp"
  - "../../tests/auth/test_auth_middleware.cpp"
  - "../../tests/auth/CMakeLists.txt"
  - "../../tests/security/test_mtls_authenticator.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../tests/server/CMakeLists.txt"
  - "../../cmake/features/NetworkFeatures.cmake"
  - "../../src/server/chunked_response_writer.cpp"
  - "../../src/server/llm_api_handler.cpp"
  - "../../src/server/query_api_handler.cpp"
  - "../../src/server/continuous_query_api_handler.cpp"
  - "../../src/server/changefeed_api_handler.cpp"
  - "../../tests/legacy/chunked/test_chunked_response_writer.cpp"
  - "../../docs/api/REST_API_REFERENCE.md"
  - "../../docs/operability/RUNBOOK_LLM_STREAMING.md"
  - "../../include/server/route_auth_policy.h"
  - "../../include/server/websocket_session.h"
  - "../../include/network/wire_protocol_websocket.h"
  - "../../src/server/http_server.cpp"
  - "../../src/api/ws_handler.cpp"
  - "../../src/server/websocket_session.cpp"
  - "../../src/network/wire_protocol_server_ws.cpp"
  - "../../cmake/CMakeLists.txt"
  - "../../cmake/EditionMatrix.cmake"
  - "../../src/network/ROADMAP.md"
  - "../../tests/CMakeLists.txt"
  - "../../tests/network/test_ws_handler.cpp"
  - "../../tests/network/test_wire_protocol_websocket.cpp"
  - "../../src/network/ARCHITECTURE.md"
  - "../../src/network/API.md"
  - "../../src/network/ROADMAP.md"
  - "../../include/network/wire_protocol_server.h"
  - "../../src/network/wire_protocol_server.cpp"
  - "../../include/themis/network/wire_protocol_server.hpp"
  - "../../src/themis/wire_protocol_server.cpp"
  - "../../src/main_server.cpp"
  - "../../cmake/CMakeLists.txt"
  - "../../tests/themis/test_themis_wire_protocol_server.cpp"
  - "../../tests/themis/CMakeLists.txt"
  - "../../include/analytics/streaming_join.h"
  - "../../src/analytics/streaming_join.cpp"
  - "../../tests/analytics/test_streaming_join.cpp"
  - "../../tests/analytics/CMakeLists.txt"
  - "../../src/analytics/README.md"
  - "../../src/analytics/API.md"
  - "../../src/analytics/ARCHITECTURE.md"
  - "../../src/analytics/ROADMAP.md"
  - "../../src/analytics/PERFORMANCE_EXPECTATIONS.md"
  - "../../benchmarks/analytics/"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Modules and APIs

Datum: 2026-12-04
Status: Active

### Standalone API gateway removal target (2026-12-04)

The source trace found no production construction of standalone
`APIGateway`/`DistributedGateway` under `src/`. Active HTTP ingress is owned by
`HttpServer`; build inclusion does not establish host wiring. The standalone
gateway implementation has incomplete auth, proxy, rate, size, cache and
configuration semantics and must not be presented as a production service or
compatibility API; its backing is a single-process global string registry,
not a distributed service. A bounded external consumer/API-impact check is required
before deleting the public header; if it finds no contract/consumer, remove the
path rather than retaining or recreating it. One task owns the check, removal,
and example/test/docs cleanup:
[`SVR-APIGATEWAY-REMOVE-01`](../../src/server/ROADMAP.md#in-progress).
See the canonical [server API contract](../../src/server/API.md#standalone-apigateway-distributedgateway-removal-target)
and [architecture](../../src/server/ARCHITECTURE.md).

### HTTP outgoing response and SSE trace (2026-12-04)

The current HTTP/1 plain/TLS path returns a complete `string_body` response,
uses one `async_write`, and reads the next request only after write completion.
The disconnect check is a checkpoint, not producer cancellation; timeouts
close connections and do not bound generation or response size. Collection
query “stream” encodes materialized results into a complete body. HTTP/2
copies the complete response into a per-stream buffer before callback slicing;
its write scheduling concern needs protocol tests and is not a reproduced
output-loss bug.

HTTP/3 submits the complete response and forwards headers including
`Transfer-Encoding`. The DATA reader expects a payload pointer through
`stream_user_data`, but the visible submission path does not establish the
owner/lifetime; this blocks source-level confidence and requires owner-chain
review and runtime tests, not a claim of confirmed dangling memory. Chunked
framing compliance and UDP send/cwnd behavior were not verified or measured.

LLM SSE has a 1 MiB assembled-body limit; query and continuous-query SSE also
return completed bodies. Changefeed queue overflow may drop oldest events, and
its fallback writes into an `ostringstream`; queue tracking is not network
acknowledgement or proof of at-least-once delivery. The `src/llm_streaming/`
directory is documentation-only. Registered tests do not establish
first-byte, slow-reader, disconnect-cancellation, body-bound, H2/H3 lifetime
or framing behavior; this trace ran none. Current source evidence and the
single owning P1 acceptance task are in the canonical
[server API](../../src/server/API.md#http-response-delivery-and-stream-shaped-endpoints),
[architecture](../../src/server/ARCHITECTURE.md), and
[roadmap](../../src/server/ROADMAP.md#in-progress). REST protocol availability
is build/edition-gated, not proof of streaming support:
[REST API reference](../../docs/api/REST_API_REFERENCE.md#protocol-support).

## HTTP entity commit-to-CDC path (2026-12-04)

`HttpServer` constructs the `Changefeed` over its RocksDB `TransactionDB` and
passes it to `EntityApiHandler`. Entity PUT/DELETE and executable batch
mutations commit their primary/index writes before best-effort `recordEvent`.
Batch operations now use one `TransactionManager` transaction; only executable
operations from a successful commit are published, while preparation errors
remain per-item. Batch preimages use `Transaction::readEntityJson` before each
mutation; the optional result carries no reason for an unavailable snapshot,
and event capture remains non-atomic with the entity write. Single and batch
PUT events use the post-encryption entity JSON; single before images are read
before the transaction, while batch snapshots use the transaction read.
Single and batch PUT geo hooks also use the post-encryption representation.
Both capture a transaction preimage and attempt to remove its prior sidecar
after commit before inserting the new representation; this remains
best-effort, and the statusless optional preimage cannot distinguish absence
from read failure. Single DELETE uses the same transaction JSON preimage for
post-commit cleanup. Protected geometry/location fields are unavailable to
new spatial-index updates. Untouched historical sidecars and WAL entries are
not retroactively sanitized, and remote replica delivery is not proven.
Focused regressions were added but runtime execution remains unverified.
`OutboxWriter` and `OutboxRelay` have no production host call site in `src/`;
standalone tests do not establish transaction integration or relay lifecycle.
`recordEvent` allocates its sequence separately from the event write and
invokes matching subscribers inline on the caller thread. A post-commit
capture error can leave the mutation successful without a CDC event, while a
slow callback can delay the response after commit.
`BM_RecordEventLatency` has no subscribers and does not measure that callback
cost. The [CDC architecture](../../src/cdc/ARCHITECTURE.md),
[roadmap](../../src/cdc/ROADMAP.md) and
[performance map](../../src/cdc/PERFORMANCE_EXPECTATIONS.md) own the detailed
capture, replay and measurement contracts; the [transaction roadmap](../../src/transaction/ROADMAP.md)
owns the transaction-capture decision, and the server trace is in
[server architecture](../../src/server/ARCHITECTURE.md).

## Transactional gRPC `BatchWrite` (2026-12-04)

With `transaction_id`, `BatchWrite` now stops at the first failed item and
requests whole-transaction rollback. Confirmed rollback returns zero counts;
successful counts mean operations staged in the caller-owned transaction, not
committed writes. Without a transaction ID, direct per-item writes and partial
success remain unchanged. The proto exposes no transaction lifecycle RPCs, so
the embedding host owns commit/rollback. The enabled-gRPC regression target
`test_api_grpc_batch_transaction` covers commit, explicit rollback, and a
unique-index conflict between valid items, checking entity and index state
after reopen; execution remains unverified until the target is built and run.
See the [API contract](../../src/api/API.md#transactional-grpc-batchwrite),
[architecture](../../src/api/ARCHITECTURE.md) and
[roadmap](../../src/api/ROADMAP.md).

### CDC-to-analytics incremental-view consumer

`CDCMaterializedViewMaintainer` accepts `ChangeEvent` values through
`applyEvent(s)` but owns no `Changefeed` subscription or RocksDB persistence;
the semantic reference search found only its implementation and tests, not a
production caller. It contains an in-memory `IncrementalViewManager` and counts
nonempty input records rather than successful per-view updates. It therefore
does not provide automatic capture, durable view state, delivery acknowledgement
or restart-safe replay. The CDC and
[analytics incremental-view roadmap](../../src/analytics/ROADMAP.md#in-progress)
own the missing wiring, status, persistence and recovery contracts.

## Curated module contexts

### Analytics streaming join boundary (2026-12-04)

`IStreamingJoin`, `HashJoin`, and `IntervalJoin` are in-memory
`ColumnBatch` components, but no production caller of these exact classes was
found under `src/` or `include/`; focused direct-source tests do not establish
host/query wiring. `HashJoin` has only an optional row cap (`0` is unbounded),
may retain rows accepted before a batch returns `false`, and materializes all
probe fan-out. `IntervalJoin` has no configured build cap, prunes only after
probes using the batch's minimum timestamp, and materializes its complete
output; late probes, signed timestamp overflow, and invalid interval inputs
lack a defined contract. The existing [Wave 2.5-B roadmap](../../src/analytics/ROADMAP.md#in-progress)
owns the bounded consumer/API decision, or removal after a public consumer
check, plus correctness and direct benchmark evidence. See the canonical
[analytics API](../../src/analytics/API.md#streaming-join-bounds-and-event-time-contract)
and [architecture](../../src/analytics/ARCHITECTURE.md#streaming-join-provider-and-consumer-boundary).

### Core-to-client readiness reconciliation (2026-12-02)

The [root hardening queue](../../ROADMAP.md#core-to-client-hardening-priorities-source-reconciliation-2026-12-02)
prioritizes single-node transaction/storage/server contracts, index and CDC
publication, trusted ingress and cache isolation, query semantics, then
distributed failure evidence. Current source includes outcome-aware
transaction finalization and HTTP rollback mappings; older transaction and
server roadmap descriptions need reconciliation, and test/GA acceptance is
not established by source presence. AQL DML remains a prototype. Module
roadmaps retain detailed tasks, subject to current source verification.

### HTTP listener TLS source and identity boundary (2026-12-04)

`HttpServer` receives listener TLS values from the selected `server` object:
TLS is disabled by default, credential/CA/cipher paths are empty, and the
minimum defaults to `TLSv1.3`. The sample `config/config.yaml` matches;
`config/core/security.yaml` (`tls.*`) and edition YAML (`security.*`) use
different names/shapes and this parser does not translate them. No
HTTP-listener TLS environment override was found; `THEMIS_WAL_GRPC_*` applies
to a separate RPC TLS path. Listener mTLS validates a peer certificate and
logs its subject, but does not feed an application principal or tenant into
bearer-based HTTP authorization; no production composition calls
`AuthMiddleware::enableMTLS()`. The separately callable middleware path is
dormant: if enabled manually, it accepts certificate PEM/DER as a token
fallback, returns a principal with an empty tenant, and currently has no scope
enforcement or populated certificate-role mapping. Protected HTTP routes
extract `Authorization: Bearer` credentials, which are not bound to the TLS
peer. The middleware test named `mTLSCertificateValidation` uses a
certificate-looking static token; direct authenticator tests do not establish
end-to-end listener → AuthMiddleware → PolicyEngine behavior.
The [existing module identity task](../../src/server/ROADMAP.md#in-progress)
links to root Issue #2370 and sets mapping, default-deny and end-to-end test
acceptance. See [server API](../../src/server/API.md),
[architecture](../../src/server/ARCHITECTURE.md), and the detailed
[listener source and evidence task](../../src/server/ROADMAP.md#in-progress).
The current trace ran no tests and does not qualify deployed TLS settings,
deployment-specific TLS 1.3 cipher negotiation, certificate revocation, or
current-release runtime behavior.

### HTTP PolicyEngine composition and defaults (2026-12-04)

The host always constructs a native `PolicyEngine`. It loads
`THEMIS_POLICIES_PATH`, or tries `config/policies.yaml`, `.yml`, then `.json`
relative to the process working directory. Startup load errors warn and leave
the new engine empty; malformed entries may be skipped, and JSON scalar/object
input without `policies` can publish an empty set. Failed file reloads preserve
the previous set. Outcomes depend on the caller: legacy `authorize()` allows
an empty set, strict `authorizeWithEmptyPolicyDefault(..., false)` denies,
nonempty no-match denies, and the first matching rule decides.
`requireRegisteredAccess()` applies the static route scope only; handler
`requireAccess()` calls add policy evaluation selectively. Auth-disabled
policy is advisory, authenticated `admin` bypasses ordinary policies, and
maintenance requires explicit policy. OPA is opt-in via
`THEMIS_OPA_ENDPOINT_URL`; unavailable results fall back to native evaluation,
not directly to deny. OPA/native HTTP policy input has no tenant. Ordinary
HTTP client IP policy accepts forwarded headers without in-code trusted-proxy
validation; deployment sanitation remains unverified, while MCP uses the
accepted peer. Protocol provenance differs: HTTP/1 clears and stamps the
internal socket-peer header, but HTTP/2 and HTTP/3 request reconstruction
copies headers without stamping or clearing it; HTTP/3 retains its QUIC
endpoint separately without injecting it into policy context. No runtime
HTTP/2/3 verification was performed. The ordinary client-address extractor
prefers forwarded headers to the stamped peer and does not centrally enforce a
trusted-proxy boundary or normalize the address, affecting IP-based
rate-limit, logging, loopback and task-context decisions as well as policy.
`APIGateway::Config` declares a proxy-header switch (default off) and
allowlist, but its standalone extractor does not apply the allowlist; no
production gateway construction/configuration path was established. Nginx
header examples rely on backend isolation and trusted
ingress sanitization, not an application-enforced allowlist. These are source
trace findings, not evidence of deployed exposure or completed remediation.
The existing security composition acceptance task now requires one enforced
policy across the three HTTP protocols, normalized address extraction and
executed per-protocol tests. `reloadIfChanged()` has no traced `HttpServer` caller; the
governance watcher uses a separate engine, and Ranger import is an explicit
handler action rather than a watcher. Tests are registered and source fixtures
cover empty-policy and OPA-fallback cases, but no tests were run in this trace.
See the [server API](../../src/server/API.md),
[architecture](../../src/server/ARCHITECTURE.md), and existing
[security composition acceptance task](../../src/security/ROADMAP.md#in-progress).

**Removal target (open, not current behavior):** remove legacy
`PolicyEngine::authorize()` default-allow semantics without a compatibility
alias/fallback, and migrate/audit every production caller and protected route
to strict fail-closed authorization. Missing, invalid, malformed or empty
required policy input must fail startup or deny protected production access.
OPA outage fallback must remain strict: only an explicit matching policy may
allow, while empty/no-match policy denies. Regressions must cover these cases
through production callers/routes; any non-security/test-only exception needs
source evidence and explicit separation. Implementation and executed test
evidence remain open in the [security roadmap](../../src/security/ROADMAP.md).

### HTTP rate-limiter behavior and coverage (2026-12-04)

`HttpServer` constructs both limiter types, but the middleware is selected
first and the legacy `RateLimiter` is only a fallback. The active key is one
value: extracted JWT user ID when available, otherwise extracted client IP.
The whitelist compares that final key exactly, so an IP entry does not exempt
a request keyed by user ID. Forwarded-IP provenance inherits the caveat in the
policy/proxy section above.

The active default capacity is 100 with configured refill 100/60 per second;
conversion to whole tokens/second truncates fractional values with a minimum
of one. Thus the effective default is about 60/minute, the half-rate bulk
overrides are also 60/minute, and `/index` is about 9,960/minute. These values
describe source configuration, not measured request throughput. A server
mutex serializes middleware checks; no performance benchmark was run.
`HttpServer::Config` exposes the separate audit rate only. Main-server startup
reads `THEMIS_RATE_LIMIT_PER_MINUTE`, `THEMIS_RATE_LIMIT_WHITELIST`, and the
separate `THEMIS_AUDIT_RATE_LIMIT`; the YAML `rate_limiting.*` sample block is
not loaded into the HTTP server configuration.

Generic HTTP admission runs after the body is read and body/path/version checks,
before authentication and handler JSON parsing. It does not protect body-read
or ingress bandwidth. HTTP/1 generic routes and generic HTTP/2/3 requests use
the common route hook; WebSocket upgrades and HTTP/2 CDC's direct subscription
path bypass that hook. Native MCP dispatch is direct, while HTTP `POST /mcp`
uses the regular HTTP route path. These are source coverage boundaries, not
deployed exposure claims. Middleware rejection returns 429 with retry/limit/
remaining headers and JSON retry seconds; success headers are not returned,
and retry timing is an estimate. Audit routes have a separate fixed-window,
fail-open limiter and fixed 60-second retry header.

`tests/test_rate_limiting_middleware.cpp` exists, but the bounded CMake search
did not find it registered. This trace did not run tests. The bounded follow-up
to remove the dead legacy fallback, align settings, preserve fractional refill,
define protocol coverage and register/execute focused tests is tracked in
[`SVR-RATE-LIMIT-01`](../../src/server/ROADMAP.md#in-progress). The
cluster-wide rate-limit state item remains separate.

### HTTP request-body buffering and limit evidence (2026-12-04)

The application request cap defaults to 10 MiB and is overridden by
`THEMIS_MAX_BODY_BYTES`; zero disables the application route check, not the
HTTP/1 parser's own lower default. HTTP/1 reads the complete Beast
`request<string_body>` before the application header/body checks. The parser
defaults are about 1 MiB body and 8192 header bytes; parser failures log and
close without the route's mapped 413/431. The application header cap is 8192
bytes and is checked post-read.

HTTP/2 and HTTP/3 accumulate DATA in per-stream strings and copy the complete
body for dispatch, without an intake-time application cap or aggregate body
budget. The HTTP/2 socket read buffer, concurrent-stream setting and QUIC flow
credit do not establish an aggregate application memory bound. The generic
route check follows complete body intake; HTTP/2 CDC has a direct dispatch
path. HTTP/1 timeout sends 408 and closes at its 30-second default; HTTP/2
read timeout closes the connection; HTTP/3 expiry outcome remains unverified.
nghttp2 automatic window updates are disabled and no consume/window-update
call was found, but stream-stall behavior was not verified. HTTP/2/3 options
default OFF; HTTP/3 is forbidden for Minimal and Military editions.
The YAML sample's body/header/timeout/connection fields are not loaded by the
main-server parser, even where sample values happen to match defaults.

The available chaos tests check arithmetic/defaults, while HTTP/2/3 protocol
tests exercise constants or stubs. No live parser, slow-client, oversize
transport or multiplexed-stream memory test was run; these findings are not
performance or deployment claims. Parser/route alignment, aggregate byte
budget, protocol error semantics and end-to-end acceptance belong to
[`SVR-HTTP-BODY-LIMITS-01`](../../src/server/ROADMAP.md#in-progress), separate
from [`SVR-RATE-LIMIT-01`](../../src/server/ROADMAP.md#in-progress). See the
canonical [server API](../../src/server/API.md),
[architecture](../../src/server/ARCHITECTURE.md) and
[operational limits](../../docs/api/OPERATIONAL_LIMITS_AND_TIMEOUTS.md).

### HTTP and wire WebSocket boundary trace (2026-12-04)

HTTP/1 plain/TLS upgrades are intercepted before the ordinary route pipeline:
the exact registered path scope is checked, but normal HTTP rate limiting and
body checks do not run. Generic `/v1/ws` and `/v2/ws` upgrades validate a token
when auth is enabled, yet their CDC subscription dispatch has no
subscription-time `cdc:subscribe`, collection-visibility, or tenant-isolation
check. Dedicated `/v2/changes` and `/v2/cdc/stream` upgrades require
`cdc:subscribe` after the outer `cdc:read` check; their current denial branches
schedule an HTTP response. The dedicated decision does not propagate validated
principal/tenant context into `/v2/cdc/stream` frame dispatch. Generic query
dispatch calls `QueryApiHandler` directly; upgrade credentials are not
automatically forwarded. `/mcp/ws` separately validates Origin and
reauthorizes each message against the original request identity. The CDC stream
handler also accepts any increasing client ACK sequence without checking it
against the last event sent; it releases pending in-memory state before the
RocksDB offset write. `commitOffset` checks only monotonicity, and the write
uses default `WriteOptions` without an explicit sync request. Existing tests
cover the path validator and handler/manager behavior separately, not
authenticated HTTP/TLS dispatch with tenant-bound or out-of-range ACK checks.
See the CDC module's [architecture](../../src/cdc/ARCHITECTURE.md) and
[roadmap](../../src/cdc/ROADMAP.md).

The configured assembled-message limit applies only to MCP WebSocket; generic
HTTP WebSocket relies on Beast defaults. The HTTP session queue is capped at
1000 entries, not bytes, and closes on overflow, while the separate
wire-WebSocket queue has no observed bound. HTTP CDC progress after enqueue is
not network acknowledgement or
confirmed delivery. Disconnected HTTP sessions remain manager-owned until
`closeAll()`; no production `removeSession()` caller or independent upgraded
connection cap was found. Shutdown dispatches Beast close on the session
executor, but latency is unmeasured.

The wire-protocol WebSocket server is a separate network ingress and does not
inherit HTTP authentication or route scopes. Its explicit identity/resource
authorization belongs to the existing
[network P0 task](../../src/network/ROADMAP.md), not the HTTP CDC
task. Source references and test limitations are recorded in the canonical
[server API](../../src/server/API.md),
[server architecture](../../src/server/ARCHITECTURE.md), and
[server roadmap](../../src/server/ROADMAP.md). Focused test sources
are registered conditionally, but no runtime tests were run for this trace.
`WIKI_STATUS.json` still describes a full-sync inventory generated on
2026-12-02; this curated note is manual and that generated status file was not
regenerated or edited.

### Wire-protocol host-composition trace (2026-12-04)

The inspected production startup constructs and starts `HttpServer`; no
production constructor was found for either `themis::network::WireProtocolServer`
(legacy JSON/TCP) or `themis::wire::WireProtocolServer` (Protobuf-oriented).
Both sources are compiled in listed build configurations, but source inclusion
and registered component tests do not establish a product listener, runtime
configuration, or deployment support.

The legacy implementation accepts TLS configuration but its accepted path uses
plain TCP sockets; this is a source-level configuration mismatch, not evidence
of deployed exposure. Its shared-token/client-username session does not provide
provider-based principal, tenant, or resource authorization; storage handlers
access RocksDB directly. Its rate limiter is connection-level, worker/response
queues have no observed bounds, and shutdown lacks an explicit tracked-session
close/drain before owner teardown. The newer implementation has request-context,
authentication/authorization, and transport-TLS mechanisms in source, but no
production host caller and no storage ownership; its GET path returns an error
directing callers to the legacy JSON port or HTTP, rather than forwarding
storage internally. Neither is presented as production-safe.

The product requirement remains unproven. The canonical network roadmap's
existing P0/P1 tasks require either migrating required storage dispatch into
one canonical `themis::wire` implementation and then removing the legacy class
and dependent artifacts, or removing both wire integrations and documentation
if no supported requirement exists. No compatibility façade or duplicate old
fallback is a target. Focused component tests are not evidence of production
startup; no tests were run for this trace. See the canonical [network
architecture](../../src/network/ARCHITECTURE.md),
[API](../../src/network/API.md), and
[roadmap](../../src/network/ROADMAP.md). `WIKI_STATUS.json` was not edited or
regenerated.

### Audit diagnostic path contract (SEC-04)

Audit persistence and verification errors identify the affected backend with a
constant path-free label. Configured primary-log, chain-state, archive, and
hash-chain-writer paths are not included in externally visible diagnostics.
Focused regressions cover failure output and platform-independent separator
forms; release-signoff evidence remains represented by the PR test gate.

### LLM Vision and LoRA API/test context (2026-12-02)

`VisionEncoder(path)` now selects the default-configuration overload
unambiguously; explicit configuration requires
`VisionEncoder(path, config, monitor, verbosity)`. Both missing-model paths are
covered in the root and module-local LLM vision tests. LoRA registration,
snapshot, unload, and same-adapter lifecycle tests exercise concurrency; the
module-local suite is part of the nightly TSan lane.

### Server authorization ingress (#7543)

The explicit dispatcher and WebSocket policy inventories now guard the shared
HTTP route ingress and both upgrade adapters; missing policies deny access.
Authenticated maintenance has no implicit admin/empty-policy bypass. Typed
JWKS outages fail closed as 503 with a sanitized event/separate counter rather
than an invalid-token 401. The generated inventory includes every tracked proto
RPC declaration, but is static evidence, not native-service authorization or
enabled-transport qualification. Scope provisioning, public exceptions and
remaining boundaries: [server authorization matrix](../../src/server/AUTHORIZATION_MATRIX.md).
Measured 70/60 coverage and runtime CI acceptance remain unverified until run.

### Content server ingress and processor wiring (2026-12-03)

Content HTTP `data:read`/`data:write` route scopes authorize the operation, not
per-document or tenant visibility. The traced `ContentManager` retrieval uses
global `content:<id>` keys and receives no tenant/document policy, leaving trusted
retrieval at this boundary unresolved. Server composition registers only
`TextProcessor`; the separate `ContentApiHandler` processor argument is `nullptr`.
Processor inventory/API availability is not evidence of production wiring for
optional embedding, malware, or dedup processing. See the
[content API contract](../../src/content/API.md#server-route-authorization-is-not-document-authorization),
[server route policy](../../include/server/route_auth_policy.inc),
[server setup](../../src/server/http_server.cpp), and
[content roadmap](../../src/content/ROADMAP.md). This curated note does not claim
generated wiki synchronization or release/GA acceptance.

### Content field-encryption trace (2026-12-03)

The production HTTP host injects a shared `FieldEncryption` into `ContentManager`,
but content blob encryption remains configuration-dependent and source-level
encryption failure falls through to writing original bytes. The option does not
cover chunk JSON/text, full-text/vector-index copies, or chunk-ID lists. Metadata
writer/reader key shapes differ; default `content_blob` key versioning does not
establish DEK-rotation readability, and non-DEK delete is cache-only rather than
durable revocation. These are source findings, not executed reproductions or an
algorithm flaw. No runtime tests were run in this trace: the lazy-rotation test
does not rotate keys and the metadata edge-case file is a disabled stub.
See the canonical [content architecture](../../src/content/ARCHITECTURE.md#field-encryption-boundary-source-review-2026-12-03),
[content API contract](../../src/content/API.md#content-encryption-is-optional-and-does-not-cover-all-persisted-copies),
[security architecture](../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract),
and [security roadmap](../../src/security/ROADMAP.md). This is curated
`ai_context` content only; generated wiki artifacts were not synchronized.

### Security PKI key authority and rotation trace (2026-12-03)

The production HTTP host passes `PKIKeyProvider` an empty-config
`themis::utils::VCCPKIClient`; the provider stores but does not call it. Its
traced key authority is local RocksDB/OpenSSL handling: persisted random IKM,
wrapped local DEKs, and field keys derived from the current DEK. The separately
configured audit-signing client reads `THEMIS_PKI_ENDPOINT/CERT/KEY/
KEY_PASSPHRASE/SIG_ALG` and feeds `AuditLogger`, not the key provider. Active
DEK version restoration after restart is not implemented by the traced
constructor. Source review is not runtime TLS/test-pass evidence. See the
[security architecture](../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract),
[security roadmap](../../src/security/ROADMAP.md#in-progress), and
[PKI signing implementation](../../src/utils/pki_client.cpp). This is curated
`ai_context` content only; generated wiki artifacts were not synchronized.

### SecurityLayerBuilder vs production HTTP startup (2026-12-04)

`main_server.cpp` constructs and starts `HttpServer` directly; its constructor
does not accept the `SecurityLayer` returned by `SecurityLayerBuilder`. The
host independently sets up Auth/JWT, key provider/field encryption,
`PolicyEngine`, audit, and TLS. Builder production-mode validation and
throw/unwind semantics therefore are not evidence of equivalent host gates:
host audit/content initialization can continue after warnings, an absent or
unloaded policy can leave an empty/default-allow engine, while TLS and key
provider construction failures are fatal. `PRODUCTION_REQUIREMENTS.md`
describes controls but this source trace does not establish that host startup
meets them through an equivalent wrapper. No runtime tests were run. The
decision and acceptance criteria are tracked in the
[security roadmap](../../src/security/ROADMAP.md#in-progress); broader evidence
remains under the existing [root Wave-C task](../../ROADMAP.md#wave-c-security-production-validation-q4-2026).
This is curated `ai_context` only; generated wiki artifacts and
`WIKI_STATUS.json` were not synchronized. See the canonical
[security architecture trace](../../src/security/ARCHITECTURE.md#production-http-startup-composition-source-trace-2026-12-04).

### Keys HTTP surface trace (2026-12-04)

The host injects its shared local `PKIKeyProvider` into `KeysApiHandler`, which
publishes only list and rotate: `GET /keys` and `POST /keys/rotate`, each under
`admin:all`. The handler has no tenant identity or owner filter; this is a
deployment/contract gap where tenant isolation is required, not by itself proof
of a vulnerability. Other `KeyProvider` methods are not HTTP endpoints, and
`/api/keys` is API-token/account CRUD.

Source inspection found a route/dispatch mismatch: the version router redirects
unversioned `/keys` toward `/v1/keys`, while the classifier registers the
unversioned path only. The runtime response/availability was not tested.
Handler JSON status fields for errors are sent as HTTP 200; missing `key_id`
is HTTP 400. There is no dedicated handler test or lifecycle audit event in the
inspected path; the broad live-server check found covers `/keys` only. Provider
registration/coverage is not runtime test evidence.
See the [security API boundary](../../src/security/API.md),
[security architecture](../../src/security/ARCHITECTURE.md#keys-api-exposure-and-routing),
and [security roadmap](../../src/security/ROADMAP.md#in-progress). This is
curated `ai_context` only; generated wiki artifacts and `WIKI_STATUS.json`
were not synchronized.

### Observability HTTP metrics scrape (2026-12-03)

The production `/metrics` handler composes provider snapshots rather than
serving one registry. Source review found the four config cache metric families
(`themis_config_cache_hit_ratio`, `themis_config_cache_size`,
`themis_config_cache_capacity`, `themis_config_cache_ttl_seconds`) emitted
both by `ConfigMetricsExporter::collect()` and by the central
`MetricsCollector` snapshot appended to the same response. The production
handler does not receive `ShardingMetricsHandler`; its separately registered
sharding metrics are outside this scrape. The same registry receives the API
gRPC service's `grpc_requests_total{method,status}` counters, which the HTTP
config exporter serializes; the traced wiring does not establish a separate
gRPC scrape endpoint. The ownership/test gap is tracked in
[OBS-CONTRACT-01](../../src/observability/ROADMAP.md), with the
source-backed provider map in
[observability architecture](../../src/observability/ARCHITECTURE.md).
The same source review found no production query-execution producer for the
observability `QueryProfiler` ([OBS-CONTRACT-02](../../src/observability/ROADMAP.md)),
and the standalone OpenTelemetry/OTLP exporter is not connected to the HTTP
server tracer ([OBS-CONTRACT-03](../../src/observability/ROADMAP.md)); tracing
is also build/edition gated. The root roadmap
therefore tracks production observability closure as in progress rather than
claiming module-wide production readiness. These are source-wiring findings,
not executed release evidence or measured performance bottlenecks. The
Developer Wiki has no dedicated Observability page; module source docs remain
the detailed contract.

Alerting has a separate production boundary: `HttpServer` constructs
`DefaultAlertmanager` for monitoring, cache-SLO, and scheduler consumers, but
does not construct or run `AlertingEngine`'s periodic rule evaluation. Generic
webhook/Slack channels are not the production delivery path. Failure behavior
also differs: rule-engine state can advance before channel delivery succeeds,
missing rule metrics are skipped, cache-SLO transitions are not retried after
delivery failure, and disabled `DefaultAlertmanager` logs then returns success.
The host-composition, state, retry, and CTest-inventory gap is tracked in
`OBS-ALERT-01` in the [observability roadmap](../../src/observability/ROADMAP.md).

Alerting has a separate production boundary: `HttpServer` constructs
`DefaultAlertmanager` for monitoring, cache-SLO, and scheduler consumers, but
does not construct or run `AlertingEngine`'s periodic rule evaluation. Generic
webhook/Slack channels are not the production delivery path. Failure behavior
also differs: rule-engine state can advance before channel delivery succeeds,
missing rule metrics are skipped, cache-SLO transitions are not retried after
delivery failure, and disabled `DefaultAlertmanager` logs then returns success.
The host-composition, state, retry, and CTest-inventory gap is tracked in
`OBS-ALERT-01` in the [observability roadmap](../../src/observability/ROADMAP.md).

The module roadmap's benchmark checkmarks were also reconciled against their
evidence. The current ORG benchmark source uses local/mock operations and labels
thresholds but does not enforce them as release assertions; no current result
artifact or matched release baseline was found. The checked-in
`phase5_baselines.txt` is a Linux/GCC Debug run dated 2026-08-15 with 5/6
reported passes and a recommendation for Release revalidation. Those historical
results are not production-path or release-baseline evidence, so Phase 5 stays
open pending a representative-hardware run with retained output. No latency or
throughput conclusion is inferred from benchmark names or source presence.

### Scheduler benchmark attribution (2026-12-03)

The root benchmark table's `SchedulerBenchmark` and its historical 19 ns
`getStats()` value refer to the LLM `ContinuousBatchScheduler` in
`tests/llm/bench_continuous_batch_scheduler.cpp`, not
`src/scheduler::TaskScheduler`. That LLM test averages 10,000 calls and checks
a `<10 µs/call` limit; it does not calculate p95/p99 for `getStats()` or
establish a release threshold for the scheduler module. The module's production
`TaskScheduler` benchmark is registered as a smoke test with informational
timing only. See its [benchmark map](../../src/scheduler/PERFORMANCE_EXPECTATIONS.md)
and [lifecycle roadmap](../../src/scheduler/ROADMAP.md). No performance
bottleneck is inferred from this attribution correction.

The scheduler lifecycle review also found that synchronous manual
`executeTaskNow()` calls are outside `stop()`'s scheduled/CDC worker ownership.
Its timeout budget is cumulative across retries and backoff but checked only
after a callback returns, so it is advisory rather than cancellation. These
caller-lifetime and retry-boundary contracts are tracked in the scheduler
roadmap; no new dispatch abstraction is implied.

### Execution host-composition boundary (2026-12-03)

`HttpServer` constructs and tears down `QueryScheduler` and
`WorkStealingThreadPool`, but production request paths do not submit work or
connect scheduler admission to pool dispatch; AQL invokes `QueryApiHandler`
directly. Some server member comments still imply executor/backpressure use,
and an integration-test name implies work stealing although the implementation
uses the central queue. These documentation mismatches and any future
host-owned wiring are tracked in the [execution roadmap](../../src/execution/ROADMAP.md)
and [architecture](../../src/execution/ARCHITECTURE.md). Benchmark and
stress-model results do not establish production runtime performance.

### Distributed knowledge host-composition boundary (2026-12-03)

`QueryFederation`, `FeedbackCollector`, and `LLMPluginManager` have guarded
calls through injected merger, feedback-sync, and gossip-publisher interfaces,
but no production injection sites were found. The coordinator/trainer setters
on `ContinuousLearningOrchestrator` are likewise not production-wired;
`FederationAdminHandler` has no production route registration found, and the
distillation coordinator has no production consumer found. The dedicated
`themis_distributed_knowledge` target is registered inside
`THEMIS_BUILD_ENTERPRISE_PLUGINS`; the four other module sources also enter
the LLM source list when `THEMIS_ENABLE_LLM` is enabled, so component
availability is not uniform across editions. The tests directory is
auto-discovered and its module CMake file registers focused targets, but a
direct-source fallback is not evidence that tests link the production
library. Root and module roadmaps track host composition, edition boundaries,
and production-linked integration evidence as open; no production readiness
or performance result is inferred.

### CHIMERA benchmark boundary (2026-12-03)

CHIMERA is a database benchmark and focused-test harness, not a ThemisDB
runtime/product module. `THEMIS_BUILD_CHIMERA` now supplies selected sources
only to focused tests; the source list is not appended to `THEMIS_CORE_SOURCES`
or modular product targets. Benchmark executables are separately registered
under `THEMIS_BUILD_BENCHMARKS`, which standard release presets disable.
The focused-test source list uses the canonical inventory only; five missing
local paths and duplicate local Qdrant/Neo4j sources were removed.
`ChimeraSourcePaths` validates the canonical list. Alternative local vendor
implementations are not exercised by these targets.
In-process adapter and stub benchmarks are not live database measurements or
product release evidence.

The separate `adapters/chimera/themisdb_adapter.hpp` declares a different
legacy type. The Windows (MSVC) C++ Tools configuration points to an absent
`build-msvc-windows-release/compile_commands.json` and has a recursive
`${workspaceFolder}/**` fallback, making that legacy file indexable. C++ Tools
resolves `ThemisDBAdapter` there, but this does not establish that any product
binary consumes it. Generate a focused-test compile database, verify IDE
resolution, and inventory downstream consumers before any retirement
decision. See the [CHIMERA architecture](../../src/chimera/ARCHITECTURE.md),
[gaps](../../src/chimera/MODULE_GAPS.md), and
[roadmap](../../src/chimera/ROADMAP.md).

### Plugins extension contract (2026-12-01)

Manifest-backed discovery rejects malformed type, visibility, dependency,
edition, capability, hash, ABI, and version-range state before registry
insertion. The native v2 contract uses `plugin-abi-v2`; compatibility metadata
is optional for unchanged pre-v3 manifests. Capability escalation checks all
seven public flags, including VRAM and shard policy grants. Health recovery has
a finite manual/automatic attempt budget and explicit degraded outcomes, but
its synchronous callbacks do not yet enforce configured timeout fields.
Explicit-path and OCI activation remain separate from manifest policy. Sources:
`include/plugins/plugin_interface.h`, `include/plugins/plugins_api_contract.h`,
`src/plugins/plugin_manager.cpp`, `src/plugins/plugin_health_monitor.cpp`,
`tests/plugins/`, and `src/plugins/ROADMAP.md`.

- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts.
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [LLM-L-Wiki context](LLM_L_WIKI.md) — documentation-only path, absent runtime contract, and approval gates.
- [Excerpt module context](EXCERPT.md) — product-side knowledge entities, Developer Wiki separation, implementation limits, and host boundary.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits.
- [Storage module context](STORAGE.md) — component boundaries, contract-vs-evidence gaps, and focused test/benchmark limits.
- [Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md) — runtime architecture, configuration, build/test boundaries, and scanner/Doxygen evidence limits.
- [Maintenance module context](MAINTENANCE.md) — runtime API boundaries, schedule CRUD churn enforcement, persistence behavior, and benchmark evidence status.
- [ai_working module context](AI_WORKING.md) — no runtime API; artifact lifecycle, structural checks, compactor failure behavior, test limits, and workflow evidence.
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.
- [Metadata module context](METADATA.md) — schema override lifecycle, failure outcomes, and evidence limits.
- [Voice module context](VOICE.md) — runtime/provider boundaries, host integration, and evidence limits.

### Server composition and startup unwind

The server composition root acquires storage and process-level providers before
all later startup phases have completed. A late construction/configuration
failure must unwind every acquired worker and service in reverse dependency
order before returning from `main`; this is separate from normal shutdown
ordering in `SVR-LIFE-01`. The focused acceptance task is in the
[server process lifecycle roadmap](../../src/server/ROADMAP.md#process-worker-and-storage-shutdown).
This manual note postdates the full-sync inventory; see `WIKI_STATUS.json` for
the last generated source snapshot.

### MCP runtime and interoperability

- HTTP and custom WebSocket reject JSON numbers outside the parser's range
  with JSON-RPC parse errors; process probes verify SDK error decoding and
  subsequent requests over HTTP/HTTPS and WS/WSS.
- The custom `/mcp/ws` transport rejects binary frames with an asynchronous
  WebSocket close code 1003 and a five-second accept/close handshake timeout.
  The configured assembled-message cap defaults to 1 MiB; the process probe
  verifies oversized messages close with code 1009. Process tests verify
  HTTP/HTTPS health remains responsive while two clients leave the close
  handshake unanswered and that stalled peers are disconnected; focused
  WebSocket authorization and shutdown tests also pass.
- In the develop-based Windows worktree, subscription shutdown before stream
  start now waits for the HTTP header and acknowledgment before writing
  completion, subject to the existing deadline. Focused TCP lifecycle tests
  and the MCP network and pinned SDK HTTP/TLS startup tests passed in an
  incremental Release build with strict dependency checks, but with settings
  differing from the full `windows-release` preset. See `src/server/API.md`.
- On 2026-11-27, the current Windows Release worktree passed all four pinned
  SDK/process CTests: HTTP/TLS interoperability and HTTP/TLS server startup.
  The process probes use the minimal profile and development HSM override;
  broader SDK coverage and production-preset interoperability remain open.
- A separate 2026-11-27 process smoke started the Release binary with the
  `standard` server profile and no development overrides; `/health` returned
  200 and authenticated HTTP `server/discover` succeeded. The build was
  test-enabled, not the `windows-release-production` preset; standard-profile
  TLS/SDK matrix, sustained load, and release sign-off remain open.
- On 2026-11-28, the Windows Debug modular build passed all four pinned SDK
  interoperability and server-startup CTests over HTTP and TLS using the
  configured `mcp==2.3.0` and `websockets==15.0.1` environment. The probes use
  the minimal profile and development HSM override; they are not production-
  profile or release-sign-off evidence.
- A separate `windows-release`-based server build and SDK process probes over
  HTTP and TLS passed with MCP and Office enabled. Process probes also exercised
  custom WebSocket discovery, tool calls, notification response suppression,
  authentication and Origin rejection over WS/WSS, and WSS certificate and
  hostname rejection using a separate WebSocket client.
  Local dependencies and
  compiler caches were reused, the encrypted user-storage plugin was disabled,
  and the probes used a minimal profile, development HSM override and
  `--allow-degraded-build`; this is not unmodified-preset or production-startup
  evidence.
- `EntityApiHandler` now requires authenticated entity CRUD to carry a
  verified tenant matching the database's configured sole tenant and an exact
  `PolicyEngine` grant for `collection:<table>` plus `read`, `write`, or
  `delete`; empty native policies fail closed unless the configured OPA
  evaluator returns an explicit allow, and admin has no implicit bypass.
  Unauthenticated CRUD requires explicit trusted single-tenant mode.
  The developer Compose service opts in while publishing only on loopback.
  Authenticated `/v2/documents` remains denied because raw import keys do not
  identify a canonical collection. This is one tenant per database, not
  per-record multi-tenant isolation; existing unscoped rows are owned by the
  configured database tenant, and other query, MCP, RPC, and direct-storage
  paths require separate review before claiming database-wide isolation.
- The `HttpServer`-owned network MCP registry removes raw
  `put_entity`/`get_entity`/`delete_entity` and `create_index`/`drop_index` at
  startup because they lack trusted tenant/collection authorization. Keep them
  disabled on network transports until canonical operations and delayed
  approval execution enforce trusted caller context; standalone MCP use is
  unchanged.
- Idle MCP SSE subscriptions recheck token and policy state every five seconds
  on a bounded eight-worker pool, off socket I/O threads. Authorizer dependencies
  must support concurrent calls. Callback execution is not preemptible, so the
  interval is not a strict revocation deadline.
- MCP network authorization retains the normal scope/policy decision and
  security-event audit while skipping `requireAccess()`'s separate diagnostic
  token-validation audit record. The 64-slot TCP capacity/disconnect-reuse test
  starts clients in batches of eight, checks capacity rejection and slot reuse,
  and verifies active-stream token revocation within ten seconds. It passed
  with eight authorization workers; the serialized-worker baseline exceeded
  the revocation bound by 4,243 ms. A separate simultaneous
  64-client admission test passed all acknowledgments and capacity rejection
  for client 65. A 64-stream TCP shutdown test passed with all completion
  events and server stop under five seconds. The complete MCP TCP/TLS network
  fixture CTest `test_mcp_network_server_FocusedTests` passed twice in the
  current Windows Release worktree (212.26 s and 141.77 s). These fixture
  results are not production-profile or sustained-load evidence. On
  2026-11-28 the Debug modular CTest passed 33 cases with strict evidence;
  its two disabled SDK probe fixtures did not run in that CTest.
- Windows stdio output cancellation now retries `CancelSynchronousIo` within
  the 250-ms stop-wait window to cover the race before `WriteFile` begins. The
  focused network target rebuilt successfully; all four stdio frame/EOF CTests
  passed, and the full-pipe stop/restart CTest passed ten consecutive runs.
  This bounds `stop()` but does not guarantee cancellation of the synchronous
  write: the process-wide worker can remain blocked until stdout is writable or
  closed. ThemisDB's Logger and GPU diagnostic console sinks use stderr; stdio
  startup also reroutes stdout sinks on the active default spdlog logger while
  retaining non-console sinks. Direct stdout writes and previously held custom
  logger instances remain outside this isolation boundary. On 2026-11-28,
  all four stdio frame cases and the backpressure CTest passed in the Windows
  Debug modular build.
- HTTP and custom WebSocket MCP dispatch pass the principal returned by the
  successful network authorization decision into delayed operation approvals.
  Pending approvals, approval/denial responses and configured audit events
  distinguish the verified requester from the operator; MCP arguments cannot
  supply that identity. This adds attribution, not tenant isolation or proof
  that requester and approver are different humans.
- Built-in operational authentication logs redact raw credential/scope values
  and provider exception details. Authorization audit records use generic
  resource labels and sanitized outcomes, not raw credential/scope values.
  On 2026-11-28 the Windows Debug modular AuthMiddleware (70 cases), auth
  audit logger (43 cases), and MCP HTTP approval (2 cases) CTests passed with
  strict evidence enabled. Direct handler logging coverage remains open.
- `HttpServer` constructs the shared `AuditLogger` and `AuditApiHandler` with
  hardcoded settings; `config/compliance/audit/audit.yaml` is not loaded by
  this production path. The file's buffer, async-forwarding, retry, and
  rate-limit settings are not effective host policy. Logger construction
  failure is warning-only, so the server can continue without an audit logger.
- Audit producers synchronously serialize, optionally encrypt, sign, extend
  the hash chain and append the primary JSONL record before optional SIEM
  forwarding. There is no queue or async batching; `max_queued_events` caps
  lifetime `entry_count`, not queue depth. `logEvent` does not return
  persistence status. PKI signing failure is not retried and the record is
  still persisted with `signature.ok=false`. Encrypted-mode signatures cover
  SHA-256 of `iv || ciphertext || tag`, not timestamp/category/chain/signature
  metadata; plaintext mode signs serialized JSON.
- `ofstream::flush()` is not stable-storage durability; production fsync is
  disabled, and the enabled sync result is ignored. Chain-state and secondary
  stream errors are not reliably propagated. Optional SIEM delivery is
  synchronous best effort without a durable retry queue. The primary append
  and chain-state update are not one atomic crash transaction.
- The HTTP audit reader reads primary JSONL directly and does not verify chain
  state or signatures; a missing file is empty success and decryption failure
  produces a placeholder. Plaintext writes use `payload.data_b64`, while the
  reader handles encrypted `ciphertext_b64` or a legacy string, so plaintext
  mode is incompatible with that reader. `audit:read` authorization is
  conditional on auth/policy configuration and is not a filesystem boundary.
- Modular builds register focused and `soak` audit CTests, including
  concurrent/high-volume cases; registration is not execution evidence. No
  runtime tests were run in this source trace. See the [utils API contract](../../src/utils/API.md),
  [utils architecture](../../src/utils/ARCHITECTURE.md),
  [security architecture](../../src/security/ARCHITECTURE.md), and
  [audit test registration](../../tests/audit/CMakeLists.txt). This remains
  curated `ai_context` content; generated wiki artifacts were not synchronized.

#### MCP tool-group implementation status (2026-12-01)

- Group 1 registers `kg_neighbours`, `kg_shortest_path` and
  `kg_node_properties`, but not the planned `kg_subgraph`. `max_nodes` is
  applied after the full query result returns; `max_hops` does not bound
  shortest-path execution. Focused graph-tool tests lack successful mapped
  results and positive work-limit coverage. See
  [SVR-MCP-GRAPH-01](../../src/server/ROADMAP.md#short-term-3-6-months);
  raw-key access in `kg_node_properties` remains a separate P0.
- Group 2 tools are registered but have no successful default retrieval path:
  semantic search passes bindings rejected by `toolQuery` (or fails without
  LLM support), so hybrid and RAG fail through their semantic dependency.
  Hybrid uses `CONTAINS` with a constant score rather than BM25; RAG does not
  call a reranker, and vector-index status is hardcoded `ready`. The 19 search
  unit cases are local calculations/JSON fixtures, not handler tests. See
  [SVR-MCP-VECTOR-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Cross-cutting dispatch currently advertises each `inputSchema` but does not
  validate tool arguments against it: only the top-level object shape is
  checked before calling the handler. Tests verify that shape and schema
  advertisement, not required/type/range constraints. See
  [SVR-MCP-TOOL-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Prompt argument schemas are transport-inconsistent: stdio/SSE/standalone
  WebSocket use `handleRequest`, while HTTP and HTTP-hosted WebSocket convert
  registered JSON-Schema objects into prompt descriptors. `prompts/get` does
  not validate declarations; `simple_query.limit` is integer-typed internally
  although prompt arguments are strings, and two other default prompts ignore
  their declared arguments. See
  [SVR-MCP-PROMPT-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Default MCP resource metadata lists raw operations removed from network MCP;
  resource reads wrap error-shaped schema output as successful content, and
  documented schema/stats URIs differ from registered URIs. The schema
  resource must share the HTTP metadata-authorization contract. See
  [SVR-MCP-RES-01](../../src/server/ROADMAP.md#short-term-3-6-months) and the
  server schema-authorization P0.
- MCP handshake capabilities differ across adapters: legacy `initialize`
  hardcodes protocol version `2024-11-05` and disables list-change flags;
  stateless dispatch rejects `initialize`; HTTP discovery advertises three
  list-change capabilities not present in the base discovery response. Tests
  do not pin cross-transport behavior, and the API specification describes
  initialize without this distinction. See
  [SVR-MCP-CAP-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- MCP `tools/list`, `resources/list` and `prompts/list` ignore cursor params,
  return whole registries without `nextCursor`, and construct responses under
  the shared registry mutex. There is no configured registration ceiling, so
  response allocation and registration blocking scale with registry growth.
  See [SVR-MCP-PAGE-01](../../src/server/ROADMAP.md#short-term-3-6-months) and
  the [MCP pagination contract](https://modelcontextprotocol.io/specification/2026-07-28/server/utilities/pagination).
- The base MCP `query` handler invokes `executeAql()` without request
  cancellation or `QueryResourceLimits`, returns full results, and the common
  tool dispatcher serializes them into text before outer JSON encoding. The
  query-limit helper checks after execution returns, so it alone does not bound
  backend work or peak result memory. See
  [SVR-MCP-QUERY-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Production MCP constructs separate storage/index/schema/query providers
  rather than using the host HTTP provider identities, supplies no
  transaction/mutation context, and does not attach its supported audit
  logger. Keep the network tool query-only with explicit DML rejection until
  canonical mutation wiring exists; audit-dependent operations must report
  provider absence rather than silently dropping events. See the MCP
  composition, DML, and audit tasks in
  [`src/server/ROADMAP.md`](../../src/server/ROADMAP.md). This manual note
  postdates the full-sync inventory in `WIKI_STATUS.json`.
- Group 3 plugin/model management tools are absent from default registration.
  `attachOrchestrator` adds only `llm_orchestrate` and `llm_list_modes`, has no
  inspected host call site, and the proposed MCP test file is absent. See
  [SVR-MCP-EXT-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 4 operations/monitoring tools are absent. HTTP monitoring, health and
  shard-repair surfaces are not MCP providers; proposed generic scopes do not
  match shard-repair scopes, and the planned test file is absent. See
  [SVR-MCP-OPS-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 5 update and backup tools are absent. `UpdateApiHandler` serves
  `UpdateChecker` status/check/configuration, not migration apply/rollback;
  storage and sharding restore-safety gates remain open. See
  [SVR-MCP-UPD-01 and SVR-MCP-BKP-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 6 audit/security tools are absent. The HTTP audit route does not bind
  request filters to caller identity, returns sensitive fields and reads the
  full log before paging; MCP handlers receive JSON, not trusted caller
  context. The proposed MCP audit test file and a `security_scan_status`
  provider are absent. See
  [SVR-MCP-SEC-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 7 schema tools are registered but partial: schema diff returns empty
  deltas, validation checks required/null fields only, and explain returns an
  empty zero-cost plan. The separate schema-version/diff and AQL explain APIs
  are not connected. See
  [SVR-MCP-SCHEMA-01](../../src/server/ROADMAP.md#short-term-3-6-months).


## include/acceleration/ai_hardware_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9ded277956ff475c`
- Titel: (binary or unreadable)

## include/acceleration/batch_validator.h
- Kategorie: modules_and_api
- Hash: `c5acdfb907f27ed0`
- Titel: (binary or unreadable)

## include/acceleration/break_even_validator.h
- Kategorie: modules_and_api
- Hash: `b9cfca072b47a842`
- Titel: (binary or unreadable)

## include/acceleration/compute_backend.h
- Kategorie: modules_and_api
- Hash: `3d2015eecd4b6cf6`
- Titel: (binary or unreadable)

## include/acceleration/compute_future.h
- Kategorie: modules_and_api
- Hash: `bf0a8d611a6da167`
- Titel: (binary or unreadable)

## include/acceleration/compute_graph.h
- Kategorie: modules_and_api
- Hash: `f790afc3b77f058d`
- Titel: (binary or unreadable)

## include/acceleration/cpu_backend.h
- Kategorie: modules_and_api
- Hash: `b862b4b7d05faa81`
- Titel: (binary or unreadable)

## include/acceleration/cuda_backend.h
- Kategorie: modules_and_api
- Hash: `a2e219e7f4790fc5`
- Titel: (binary or unreadable)

## include/acceleration/device_manager.h
- Kategorie: modules_and_api
- Hash: `09ff17cb8fa48e05`
- Titel: (binary or unreadable)

## include/acceleration/error_codes.h
- Kategorie: modules_and_api
- Hash: `8e9f401a9bd61216`
- Titel: (binary or unreadable)

## include/acceleration/error_context.h
- Kategorie: modules_and_api
- Hash: `b51c0f986b3c38bd`
- Titel: (binary or unreadable)

## include/acceleration/faiss_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `68b037b67ecd9946`
- Titel: (binary or unreadable)

## include/acceleration/fp16_vector_kernels.h
- Kategorie: modules_and_api
- Hash: `d967fab8304c8466`
- Titel: (binary or unreadable)

## include/acceleration/geo_acceleration_bridge.h
- Kategorie: modules_and_api
- Hash: `f9d309c844153744`
- Titel: (binary or unreadable)

## include/acceleration/graph_kernel_classification.h
- Kategorie: modules_and_api
- Hash: `004baf5766ec8eda`
- Titel: (binary or unreadable)

## include/acceleration/graphics_backends.h
- Kategorie: modules_and_api
- Hash: `dc29daf9e967a577`
- Titel: (binary or unreadable)

## include/acceleration/hip_backend.h
- Kategorie: modules_and_api
- Hash: `f450cfb7a8f77e9f`
- Titel: (binary or unreadable)

## include/acceleration/kernel_fallback_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9eb8d9563271b956`
- Titel: (binary or unreadable)

## include/acceleration/kernel_invocation.h
- Kategorie: modules_and_api
- Hash: `e6f0c563429353e5`
- Titel: (binary or unreadable)

## include/acceleration/kernel_registry.h
- Kategorie: modules_and_api
- Hash: `addaf447abf1581b`
- Titel: (binary or unreadable)

## include/acceleration/metrics/backend_metrics.h
- Kategorie: modules_and_api
- Hash: `d4cb5774193a7833`
- Titel: (binary or unreadable)

## include/acceleration/metrics/metrics_collector.h
- Kategorie: modules_and_api
- Hash: `4983ccefff0c28b8`
- Titel: (binary or unreadable)

## include/acceleration/multi_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `79bbd889ea4fc42d`
- Titel: (binary or unreadable)

## include/acceleration/nccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `b5f0a349f28550d3`
- Titel: (binary or unreadable)

## include/acceleration/opencl_backend.h
- Kategorie: modules_and_api
- Hash: `75013ffd8fb584af`
- Titel: (binary or unreadable)

## include/acceleration/plugin_loader.h
- Kategorie: modules_and_api
- Hash: `8d21c5b6d7d0baa2`
- Titel: (binary or unreadable)

## include/acceleration/plugin_security.h
- Kategorie: modules_and_api
- Hash: `4d826abe959e5ef4`
- Titel: (binary or unreadable)

## include/acceleration/quantized_backend.h
- Kategorie: modules_and_api
- Hash: `27add24a15f75b3e`
- Titel: (binary or unreadable)

## include/acceleration/raii/cuda_raii.h
- Kategorie: modules_and_api
- Hash: `aeb6eb52140c845b`
- Titel: (binary or unreadable)

## include/acceleration/raii/hip_raii.h
- Kategorie: modules_and_api
- Hash: `cf0c721b1563be9a`
- Titel: (binary or unreadable)

## include/acceleration/raii/opencl_raii.h
- Kategorie: modules_and_api
- Hash: `030f0ba838c178dc`
- Titel: (binary or unreadable)

## include/acceleration/raii/vulkan_raii.h
- Kategorie: modules_and_api
- Hash: `c69316917e378897`
- Titel: (binary or unreadable)

## include/acceleration/rccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `e26bc97cdb5c33a0`
- Titel: (binary or unreadable)

## include/acceleration/shader_integrity.h
- Kategorie: modules_and_api
- Hash: `2b551446cd8a622f`
- Titel: (binary or unreadable)

## include/acceleration/tensor_core_matmul.h
- Kategorie: modules_and_api
- Hash: `cb373064a51b6e73`
- Titel: (binary or unreadable)

## include/acceleration/vec_knn.h
- Kategorie: modules_and_api
- Hash: `f883a9f705f215f3`
- Titel: (binary or unreadable)

## include/acceleration/vllm_resource_manager.h
- Kategorie: modules_and_api
- Hash: `d263fca11564dccc`
- Titel: (binary or unreadable)

## include/acceleration/vulkan_backend.h
- Kategorie: modules_and_api
- Hash: `225aa9d1b6a1df23`
- Titel: (binary or unreadable)

## include/acceleration/zluda_backend.h
- Kategorie: modules_and_api
- Hash: `87f78bd45bceb0c8`
- Titel: (binary or unreadable)

## include/access_model/access_coordinator.h
- Kategorie: modules_and_api
- Hash: `c54a9132104d28ec`
- Titel: (binary or unreadable)

## include/access_model/access_metrics.h
- Kategorie: modules_and_api
- Hash: `1826165720ef8612`
- Titel: (binary or unreadable)

## include/access_model/access_model_logging.h
- Kategorie: modules_and_api
- Hash: `bb64851d41e1ce5e`
- Titel: (binary or unreadable)

## include/access_model/access_model_trace.h
- Kategorie: modules_and_api
- Hash: `2ea837b9839f0ba0`
- Titel: (binary or unreadable)

## include/access_model/access_tier_interface.h
- Kategorie: modules_and_api
- Hash: `b9926ccd1179b1ce`
- Titel: (binary or unreadable)

## include/access_model/age_based_policy.h
- Kategorie: modules_and_api
- Hash: `7713f39670d962ee`
- Titel: (binary or unreadable)

## include/access_model/promotion_demotion.h
- Kategorie: modules_and_api
- Hash: `8e9e412e779eac35`
- Titel: (binary or unreadable)

## include/agent_skills/skill_registry.h
- Kategorie: modules_and_api
- Hash: `b84d0565e4a1bf68`
- Titel: (binary or unreadable)

## include/ai/ai_plugin_generator.h
- Kategorie: modules_and_api
- Hash: `cd95bd6407ce8f0c`
- Titel: (binary or unreadable)

## include/ai/cai_ethics_integration.h
- Kategorie: modules_and_api
- Hash: `0230d714a1fdf7a4`
- Titel: (binary or unreadable)

## include/analytics/aggregation.h
- Kategorie: modules_and_api
- Hash: `849a2e1ad977cd5e`
- Titel: (binary or unreadable)

## include/analytics/analytics_api_contract.h
- Kategorie: modules_and_api
- Hash: `c482d11eba0cc2ac`
- Titel: (binary or unreadable)

## include/analytics/analytics_engine.h
- Kategorie: modules_and_api
- Hash: `87210f3a17291a86`
- Titel: (binary or unreadable)

## include/analytics/analytics_export.h
- Kategorie: modules_and_api
- Hash: `06195b731a43f68b`
- Titel: (binary or unreadable)

## include/analytics/anomaly_detection.h
- Kategorie: modules_and_api
- Hash: `df30ab9f72cfe3f2`
- Titel: (binary or unreadable)

## include/analytics/arrow_export.h
- Kategorie: modules_and_api
- Hash: `6388988c127d80c9`
- Titel: (binary or unreadable)

## include/analytics/arrow_flight.h
- Kategorie: modules_and_api
- Hash: `3aca4b0d04e35ce6`
- Titel: (binary or unreadable)

## include/analytics/automl.h
- Kategorie: modules_and_api
- Hash: `ea5f0719344e9337`
- Titel: (binary or unreadable)

## include/analytics/cep_engine.h
- Kategorie: modules_and_api
- Hash: `f6bd2b0a2e239e4d`
- Titel: (binary or unreadable)

## include/analytics/columnar_execution.h
- Kategorie: modules_and_api
- Hash: `03fde147aeac6c39`
- Titel: (binary or unreadable)

## include/analytics/connection_guard.h
- Kategorie: modules_and_api
- Hash: `08cec65cc24f0d3f`
- Titel: (binary or unreadable)

## include/analytics/detail/lru_cache.h
- Kategorie: modules_and_api
- Hash: `fa20c9fdc1cb6a30`
- Titel: (binary or unreadable)

## include/analytics/detail/memory_pool.h
- Kategorie: modules_and_api
- Hash: `a337162b10884d52`
- Titel: (binary or unreadable)

## include/analytics/detail/ring_buffer.h
- Kategorie: modules_and_api
- Hash: `23447572ceeabdba`
- Titel: (binary or unreadable)

## include/analytics/detail/stats.h
- Kategorie: modules_and_api
- Hash: `61120425903874a6`
- Titel: (binary or unreadable)

## include/analytics/diff_engine.h
- Kategorie: modules_and_api
- Hash: `87ac07d7fb7425a6`
- Titel: (binary or unreadable)

## include/analytics/distributed_analytics.h
- Kategorie: modules_and_api
- Hash: `55dd7a3067ba7a7b`
- Titel: (binary or unreadable)

## include/analytics/expert_system_engine.h
- Kategorie: modules_and_api
- Hash: `78121c564dd71def`
- Titel: (binary or unreadable)

## include/analytics/forecasting.h
- Kategorie: modules_and_api
- Hash: `839be65d1e032360`
- Titel: (binary or unreadable)

## include/analytics/incremental_view.h
- Kategorie: modules_and_api
- Hash: `d2a9d078af8a1270`
- Titel: (binary or unreadable)

## include/analytics/jit_aggregation.h
- Kategorie: modules_and_api
- Hash: `44e0ab6c6374258a`
- Titel: (binary or unreadable)

## include/analytics/knowledge_base.h
- Kategorie: modules_and_api
- Hash: `3175752c4f7a0b6e`
- Titel: (binary or unreadable)

## include/analytics/llm_process_analyzer.h
- Kategorie: modules_and_api
- Hash: `ef291e9bb46be66f`
- Titel: (binary or unreadable)

## include/analytics/lora_pattern_classifier.h
- Kategorie: modules_and_api
- Hash: `b745144de43a1310`
- Titel: (binary or unreadable)

## include/analytics/ml_serving.h
- Kategorie: modules_and_api
- Hash: `9c3f5abc96a99b08`
- Titel: (binary or unreadable)

## include/analytics/model_serving.h
- Kategorie: modules_and_api
- Hash: `02d10ddb16ead356`
- Titel: (binary or unreadable)

## include/analytics/nlp_text_analyzer.h
- Kategorie: modules_and_api
- Hash: `7cf645626f75630c`
- Titel: (binary or unreadable)

## include/analytics/olap.h
- Kategorie: modules_and_api
- Hash: `73b84887e37722c1`
- Titel: (binary or unreadable)

## include/analytics/process_mining.h
- Kategorie: modules_and_api
- Hash: `eaa1f7ecbcb09b3e`
- Titel: (binary or unreadable)

## include/analytics/process_pattern_matcher.h
- Kategorie: modules_and_api
- Hash: `6f1474086e2a0fde`
- Titel: (binary or unreadable)

## include/analytics/result_aggregator.h
- Kategorie: modules_and_api
- Hash: `8bd94b35c43aaafb`
- Titel: (binary or unreadable)
