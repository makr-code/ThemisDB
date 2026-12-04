---
Author: "ThemisDB Contributors"
Created: "2026-10-21"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/api/api_transport_contracts.h`, `include/api/api_transport_policy.h`, `include/api/grpc_server.h`, `include/api/ws_handler.h`, `include/api/api_error_taxonomy.h`
Related issues: #7093, #7167

# API transport contract

## Shared transport contract

`ITransportContract` exposes adapter capabilities, supported versions, failure classification, and an adapter name. The shared constants declare API versions v1/v2, a 10 MiB maximum payload, a 4096-byte path limit, and an 8192-byte header-value limit. The policy middleware may lower the payload/path limits, but normalization caps them at the shared maxima.

`TransportFailureClass` distinguishes malformed requests, oversized payloads, unsupported versions, content-type issues, unauthorized requests, rate limiting, unavailable capabilities, and internal errors. Keep these classes distinct when mapping responses.

## Adapter surfaces

- `TransportPolicyMiddleware` wraps an `IHttpHandler`; its `handle()` returns `Result<HttpResponse>`.
- `GrpcApiServer` exposes `initialize`, service registration, `start`, `stop`, and `isRunning`; initialization/start report success as `bool`.
- `WsChangeHandler::validate()` returns an `UpgradeDecision`; its fields include upgrade decision, rejection status/reason, and parsed subscription context.
- `GraphQLWsHandler` is a frame processor, not proof of a server route. Its
  literal-only CDC binding, callback lifetime and queued-frame delivery limits
  are described in [architecture](ARCHITECTURE.md) and [roadmap](ROADMAP.md).
- GraphQL and other protocol APIs are defined in their matching `include/api/` headers; confirm the declaration before relying on behavior not listed here.

## gRPC search cancellation

- `VectorSearch`, `FilteredVectorSearch`, and `HybridSearch` map the gRPC
  deadline to the query request context and poll `ServerContext::IsCancelled()`
  without creating a watcher thread.
- These RPCs use the cancellation-aware `IVectorIndex::search` overload.
  Existing implementations use its checkpoint-only default (before/after the
  legacy synchronous call); in-flight interruption requires an implementation
  that polls the request context. An observed stop returns gRPC `CANCELLED` or
  `DEADLINE_EXCEEDED`, with no partial hit list returned.
- `FullTextSearch` and the sparse AQL stage of `HybridSearch` call
  `IQueryEngine::execute(query, bind_vars_json, RequestContext, StopReason&)`.
  The default implementation is checkpoint-only (check before/after the legacy
  call, result discarded at the caller when a stop is observed); AQL engines that
  do not override it cannot be interrupted mid-call. Cooperative in-flight
  cancellation requires an override that polls `RequestContext::shouldStop()`.
  Any observed stop returns `CANCELLED`/`DEADLINE_EXCEEDED`, `success=false`
  and no hits; for `HybridSearch`, hits from the dense stage are cleared too.
- Unary `ExecuteAQL` and server-streaming `StreamAQL` build a request context
  from the gRPC `ServerContext` (polled synchronously, no worker thread) and call
  the same context-aware `IQueryEngine::execute`. Order: transaction/empty-query/
  engine-wired checks (unchanged), stop check before dispatch, execute, stop
  check, then polling after JSON parsing and between rows. Cancellation maps to
  `CANCELLED` and deadline to `DEADLINE_EXCEEDED`; `ExecuteAQL` additionally
  returns `success=false`, an error code 499/408 and no rows (rows cleared on any
  stop), `StreamAQL` stops emitting rows and returns the status. A failed
  `writer->Write` returns the observed cancellation/deadline status, or
  `CANCELLED` if no stop reason is observed. Legacy synchronous engines remain
  checkpoint-only: a running call is not interrupted, only its result is
  discarded when a stop is observed afterwards. Bind variables are still not
  forwarded (`"{}"`), as before.
- HTTP search routes and other gRPC search methods do not yet bind a request
  context; see the QRY-07 status in `src/search/ROADMAP.md`.

## Transactional gRPC `BatchWrite`

- With a non-empty `transaction_id`, the batch is all-or-nothing: the service
  stops on the first invalid or failed item and rolls back the transaction.
  A confirmed rollback returns `success=false` and zero upsert/delete counts;
  an unconfirmed rollback is reported as an unknown storage outcome and must
  not be treated as safe to commit.
- On a successful transactional request, the counts report operations staged
  in the caller-owned transaction, not committed writes. They become durable
  only after the transaction manager confirms commit.
- Without a `transaction_id`, writes remain independent direct storage
  operations and may partially succeed; the response counts those successful
  operations and reports partial failure.
- The current gRPC service has no transaction begin/commit/rollback RPCs.
  Transaction lifecycle remains owned by the embedding host/client integration;
  do not infer a committed result from a successful `BatchWrite` response.

## Integration obligations and edge cases

- Check payload/path bounds and API-version/content-type requirements before dispatch where the shared policy applies.
- Treat unsupported version, malformed input, missing credentials, and unavailable adapter capability as explicit failures.
- `ITransportContract::capabilities()` defaults to `None`, and its default `classifyFailure()` returns `None` without validating input. Callers must inspect a concrete adapter and use `TransportContractValidator` or an enforcing policy; the default classification is not evidence that a request is valid.
- `TransportPolicyMiddleware` is opt-in. It checks request method/path presence and bounds, body size, a present API-version header, and Content-Type presence for non-empty POST/PUT/PATCH bodies. It does not validate the Content-Type value, header-value length, authentication, or authorization. Missing API-version headers are accepted.
- Test boundary values against the shared implementation using `tests/api/test_api_phase4_concurrency.cpp` and the nearest protocol test; use `test_api_otlp_exporter_config.cpp` for exporter bounds. `test_api_transport_hardening.cpp` exercises a fixture adapter, not `TransportPolicyMiddleware`.

## OTLP exporter configuration and recovery

`OtlpExporter` is disabled by default; `enqueue()` is a no-op while disabled. When enabled and
started, it uses a bounded queue and background flush thread. A full queue drops the oldest span
and increments the dropped-span count. A running `stop()` drains queued spans and joins the worker; when the exporter was never started, no export
is attempted. The current final drain can exceed `batch_size`, and `stop()` waits for its export
and retry work. Coordinate producers before shutdown: concurrent `enqueue()` calls after stopping
begins are not covered by a production lifecycle test and must not be assumed to be exported.
At maximum configuration, one batch can occupy the worker for up to 16 minutes (11 × 60-second
requests plus ten 30-second retry waits); shutdown can take longer when it drains queued data.

Construction rejects a zero queue or batch size, non-positive flush interval, timeout outside
1–60000 ms, retry count outside 0–10, and initial back-off outside 1–30000 ms. Per batch there
are at most 11 send attempts, with exponential back-off capped at 30000 ms. Invalid endpoint or
collector failures are reported through dropped counts/logs and do not fail the database
operation. Monitor `droppedSpanCount()`; exporter delivery is not an audit or database durability
signal.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source navigation.
