---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# Chimera security boundaries

**Purpose / audience:** identify security-relevant boundaries for maintainers. This is not a security audit or assurance that controls are complete.

## Boundaries requiring configuration-specific review

- External connections, credentials, TLS, authentication, and authorization depend on the selected adapter and its compiled driver path. Do not infer these controls from the common adapter interface.
- `MongoDBAdapter` masks credentials in its stored connection string; that alone is not a comprehensive secret-handling review. Neo4j and Qdrant have separate connection implementations and compile-time guards.
- `THEMISDB_ENGINE_AVAILABLE` controls engine-specific dispatch code. The checked-in in-process benchmark behavior is not external-database security evidence or a production engine path.
- Retry policies can amplify load if incorrectly configured. `RetryExecutor` classifies concrete error codes, defaults category retries off, rejects invalid backoff settings, and requires callers to assert idempotency before a retry. Attempts and per-delay backoff are bounded, but the callable has no enforced deadline; do not use retries as a substitute for operation timeouts.
- Older external capability enums alias `PREPARED_STATEMENTS` to `SHARDING` and `CONNECTION_POOLING` to `REPLICATION`. Those aliases are not reported as distinct capabilities to avoid implying support for unrelated operations. Vendor adapters likewise omit connection-pooling capability because the local code does not establish a provider-backed pool.
- `THEMIS_BUILD_CHIMERA` defaults to `OFF`; enabling the option does not establish a secure deployment configuration.

## Review boundary

CHIMERA is not deployed as a ThemisDB product module. For live-backend benchmark runs, review the exact external dependency versions, connection/authentication settings, secret redaction, error/log output, resource/time limits, and adapter-specific failure behavior. This is benchmark-environment hygiene, not product security sign-off. Report vulnerabilities through the project-level [`SECURITY.md`](../../SECURITY.md).

## Evidence

`include/chimera/{mongodb_adapter,neo4j_adapter,qdrant_adapter,retry_executor,themisdb_adapter}.hpp`, corresponding `src/chimera/*.cpp`, `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`.

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
