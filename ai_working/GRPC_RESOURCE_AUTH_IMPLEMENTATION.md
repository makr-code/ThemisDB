---
Author: "ThemisDB Team"
Created: "2026-12-10"
Last Updated: "2026-12-10"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# gRPC Resource Authorization Implementation Plan

## Acceptance criteria

- Keep the verified bearer `data:read` check before all gRPC query/search work.
- Require an exact `read` grant for the verified principal, configured database
  tenant, and target collection before vector or full-text provider/storage work.
- Carry authorization as immutable per-request context through AQL execution;
  do not mutate a shared `QueryEngine` caller identity or checker between RPCs.
- Deny missing tenant, missing policy engine, malformed collection references,
  and absent/denied exact grants before backend access.
- Exercise authorized and denied requests at direct-service and production-
  listener boundaries, including concurrent callers with different grants.
- Keep tenant/collection authorization distinct from TLS/mTLS principal mapping.

## Affected areas

- `include/server/http_server.h`, `src/main_server.cpp`: expose the server-owned
  policy engine and configured entity tenant to the gRPC host composition.
- `include/api/themisdb_grpc_service.h`, `src/api/themisdb_grpc_service.cpp`:
  inject policy dependencies and enforce exact grants for explicit collection
  search methods.
- `include/query/request_context.h`, `include/query/query_engine.h`, and
  request-aware query execution/tests: preserve access decisions per request.
- `tests/api/` and `tests/server/`: verify denied operations do not reach
  providers and exercise the real listener.
- API/server/query contracts and roadmaps: state completed scope precisely and
  retain open TLS/mTLS and unsupported authorization-path gates.

## Non-goals

- Do not infer identity from gRPC TLS peer state or caller metadata.
- Do not claim TLS/mTLS certificate-to-principal mapping or complete RPC E2E.
- Do not add a compatibility bypass for absent tenant/policy configuration.
