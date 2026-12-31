# SVR-SAGA-AUDIT-01 plan

- Define a stable public plugin/provider HTTP contract for SAGA audit batches.
  `HttpServer` may consume only that registered identity; it must not construct
  or own a concrete logger/handler.
- Remove the direct server-owned SAGA handler and all corresponding in-tree
  route implementation. Preserve the existing canonical routes and
  `audit:read` / `admin` gates, returning 503 when no external provider is
  registered and otherwise publishing the provider's exact status/body.
- Add one focused live HTTP route test using a test double under `tests/**` for
  the boundary outcomes: allowed/denied access, provider absence, empty and
  unavailable history, missing batch, malformed metadata, tampering, and
  empty/failed/successful flush publication.
- Build and run the exact focused target, then update the server API and roadmap
  with executed evidence and the explicit external-repository dependency.
  Preserve unrelated dirty worktree edits. Do not invent an external plugin.

Symbol-note: the repository-required C++ language-service tools are not
available in this agent session; authoritative symbol references will therefore
be cross-checked with compiler/linker results and supplemental repository search.

Execution note: the provider-boundary target built in the isolated Windows Debug
profile with the unrelated scraper plugin disabled; the exact registered CTest
passed 5/5, including 1xx/204/304, status/body mismatch, and provider-exception
cases. The external SAGA plugin remains unprovisioned and the roadmap item is
therefore blocked rather than falsely closed.
