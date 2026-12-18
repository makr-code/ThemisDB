---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "themisdb-doc-orchestrator; GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "security"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/security/key_provider.h"
  - "../../include/security/pki_key_provider.h"
  - "../../include/utils/pki_client.h"
  - "../../include/security/vcc_pki_client.h"
  - "../../include/security/encryption.h"
  - "../../include/security/rbac.h"
  - "../../include/security/aql_injection_detector.h"
  - "../../include/security/row_level_security.h"
  - "../../include/query/aql_parser.h"
  - "../../include/security/query_masking_policy.h"
  - "../../include/security/security_evidence_collector.h"
  - "pki_key_provider.cpp"
  - "../utils/pki_client.cpp"
  - "field_encryption.cpp"
  - "../content/content_manager.cpp"
  - "../server/http_server.cpp"
  - "../../include/utils/hkdf_cache.h"
  - "../../src/utils/hkdf_cache.cpp"
  - "rbac.cpp"
  - "aql_injection_detector.cpp"
  - "../../tests/security/test_pki_key_provider.cpp"
  - "../../tests/security/CMakeLists.txt"
  - "../utils/audit_logger.cpp"
  - "../server/audit_api_handler.cpp"
  - "../../include/server/keys_api_handler.h"
  - "../server/keys_api_handler.cpp"
  - "../../include/server/route_auth_policy.inc"
  - "../../include/server/route_version_router.h"
  - "../../tests/server/test_server_integration_complete.cpp"
  - "../main_server.cpp"
  - "../core/security_initialization.cpp"
  - "../../include/core/security_initialization.h"
  - "../../include/server/http_server.h"
  - "PRODUCTION_REQUIREMENTS.md"
Related_Issue: "#7167 (closes #7091), #7379"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Security Module Architecture

## Kontext

`src/security/` owns security-specific primitives and policy surfaces: key-provider integration, encryption, authorization and row-level controls, query/payload checks, masking/redaction, and security evidence. It supplies these controls to callers; the server owns transport admission, while storage and query own their respective data and execution paths.

## Schnittstellen

**Current:** Security APIs provide key, encryption, policy and AI-operation
decisions to callers; `AQLInjectionDetector` consumes query parser types and
field encryption consumes a configured key provider. Consumers must apply
returned decisions; a declaration is not evidence that a protocol or plugin
path invokes it. Key lifetimes, unavailable providers and denied decisions
remain distinct failures; see below and
[`tests/security`](../../tests/security/) for test sources.

**Target:** The host applies artifact trust and caller/resource authorization
as separate decisions; plugin-provided operations receive only the approved
context and capabilities. Native in-process plugins are not isolated by these
interfaces. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#extension-and-trust-boundaries--proposed).

## Komponenten

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Key and encryption | [`KeyProvider`](../../include/security/key_provider.h), [`encryption.h`](../../include/security/encryption.h) | Key metadata/provider access and field encryption/decryption operations. |
| Authorization and policy | [`RBAC`](../../include/security/rbac.h), [`AccessControlManager`](../../include/security/access_control_manager.h), [`ZeroTrustPolicyEnforcer`](../../include/security/zero_trust_policy_enforcer.h), [`RLSManager`](../../include/security/row_level_security.h) | Role/permission decisions and request/row policy checks. |
| Query and data protection | [`AQLInjectionDetector`](../../include/security/aql_injection_detector.h), [`QueryMaskingPolicy`](../../include/security/query_masking_policy.h), [`PIIRedactionPolicy`](../../include/security/pii_redaction_policy.h) | Parameterized-query validation, result masking, and redaction policies. |
| Evidence and specialized controls | [`SecurityEvidenceCollector`](../../include/security/security_evidence_collector.h), [`MalwareScanner`](../../include/security/malware_scanner.h), [`AiOperationGuard`](../../include/security/ai_operation_guard.h) | Evidence export, scanning, and AI-operation guard decisions. |

This table names representative contracts; TLS, PKI, HSM, timestamping, and other security helpers have their own narrower headers.

## Datenfluss

Security components are invoked at their owning boundaries rather than forming one mandatory global pipeline:

1. A request-side caller supplies identity/context to an access-control or policy interface.
2. Query callers may validate AQL parameters and apply result masking/redaction.
3. Data callers may invoke field encryption with a configured key provider.
4. Audit/evidence callers collect security records and export structured evidence.

For example, `AQLInjectionDetector` accepts query text and parameters; `FieldEncryption` uses the security key-provider/encryption APIs; `RBAC` implements permission matching. See [`field_encryption.cpp`](field_encryption.cpp), [`rbac.cpp`](rbac.cpp), and [`aql_injection_detector.cpp`](aql_injection_detector.cpp).

`PKIKeyProvider::getGroupDEK(group_name)` accepts no caller identity and is not
an authorization check. It remains the explicit load-or-create operation for
write/provisioning callers. `getExistingGroupDEK(group_name)` is the separate
read-only operation used by the entity and query decryption paths. It returns
`std::nullopt` only when both group metadata and key state are confirmed absent;
storage failures, malformed metadata or key records, missing keys referenced by
metadata, and authenticated-decryption failures throw. It never writes key or
metadata records. Consumers must still authorize group membership before
requesting either operation; the provider itself is not an authorization
boundary. The server entity and query readers now perform that preflight
against verified principal groups, persisted `<field>_group`, and schema
`allowed_groups`, and complete all result preflights before the first existing
group-key lookup. See the [security roadmap](ROADMAP.md) and the
[server read-decryption task](../server/ROADMAP.md).

## Sequenz (kritischer Ablauf)

```mermaid
flowchart LR
  subgraph server["src/server — HTTP host"]
    host["HttpServer"]
  end
  subgraph security["src/security"]
    provider["PKIKeyProvider"]
    encryption["FieldEncryption"]
  end
  subgraph content["src/content"]
    manager["ContentManager"]
  end
  host -->|"constructs with RocksDB and empty PKIConfig utils client"| provider
  provider -->|"local key operations"| store["RocksDB: IKM and wrapped DEKs"]
  host -->|"constructs using provider"| encryption
  provider -->|"provides key access to"| encryption
  host -->|"passes shared instance"| manager
  host -->|"separately configures utils client"| audit["AuditLogger"]
```

Kurzinterpretation: This is the source-traced HTTP-host composition and dependency
injection path; it does not assert that a content operation invokes encryption or succeeds.

### Field-encryption provider and consumer contract

In the production HTTP host, `PKIKeyProvider` is constructed with
`themis::utils::VCCPKIClient(the...PKIConfig{})`, RocksDB, and namespace
`"themisdb"`; this is an empty PKI config, not a configured remote key service
([composition](../server/http_server.cpp#L1049-L1054)). The provider stores this
client in `pki_`, but its key operations do not call or dereference it
([constructor and local key operations](pki_key_provider.cpp#L58-L79)).
For this traced host path, key authority is local: random IKM is persisted in
RocksDB, the KEK is HKDF-derived from that IKM, locally generated DEKs are
AES-256-GCM-wrapped and stored in RocksDB, and field keys are HKDF-derived from
the current DEK ([IKM/KEK](pki_key_provider.cpp#L174),
[DEK load/create](pki_key_provider.cpp#L231),
[field derivation](pki_key_provider.cpp#L363)). External PKI, Vault, or HSM is
not the source of these `PKIKeyProvider` keys.

There are two distinct `VCCPKIClient` types: the provider header includes
`themis::utils::VCCPKIClient` ([provider constructor](../../include/security/pki_key_provider.h#L10)),
whereas the certificate-service type is `themis::VCCPKIClient`
([certificate-service client](../../include/security/vcc_pki_client.h#L103)).
The HTTP host separately configures the `themis::utils` client from
`THEMIS_PKI_ENDPOINT`, `THEMIS_PKI_CERT`, `THEMIS_PKI_KEY`,
`THEMIS_PKI_KEY_PASSPHRASE`, and `THEMIS_PKI_SIG_ALG`, then passes that client
to `AuditLogger` and `AuditApiHandler`, not to `PKIKeyProvider`
([audit setup](../server/http_server.cpp#L1151)). Its `/sign` request uses a
fixed five-second timeout; source accepts signature JSON without checking the
HTTP status, and a CURL failure falls through to local RSA signing when a local
key is available ([signing path](../utils/pki_client.cpp#L669)). These are
source observations only; no runtime TLS/transport test was performed.
The separate `themis::VCCPKIClient` declares HTTPS/mTLS/CA-verification
controls, but it is not the client passed to `PKIKeyProvider`.

### Keys API exposure and routing

The HTTP host creates a shared `PKIKeyProvider` with local RocksDB and an
empty-config `themis::utils::VCCPKIClient`, then injects that provider into
`KeysApiHandler` ([host construction](../server/http_server.cpp)). The handler
has no tenant identity and exposes only list and rotate operations; the route
classifier registers `GET /keys` and `POST /keys/rotate`, both requiring
`admin:all` ([handler](../server/keys_api_handler.cpp),
[route policy](../../include/server/route_auth_policy.inc)). Other methods in
the `KeyProvider` interface are not thereby remotely exposed. The shared
provider has no per-tenant ownership/filtering on these handler operations.
This is a contract gap and a deployment constraint where tenant separation is
required, not by itself proof of a vulnerability. `/api/keys` is a separate
API-token/account CRUD surface.

There is a source-level routing inconsistency: the classifier recognizes the
unversioned paths, while the version router redirects `/keys` to `/v1/keys`
and the classifier has no `/v1/keys` route. The runtime redirect/final
response was not executed, so route availability remains unresolved. Handler
error JSON may carry 404/503/500 status codes, but the host emits HTTP 200 for
list/rotate handler responses; missing `key_id` is an HTTP 400, while malformed
JSON silently falls through. Rotation exceptions are included in response
messages. The handler emits generic logs/spans but no dedicated lifecycle
audit event; the configured global rate limit is not key-specific. No dedicated
`KeysApiHandler` test was found; a broad live-server integration contains a
`/keys` check only. Provider tests cover in-process behavior, not the HTTP
handler or restart contract. These are source/test-inventory findings, not
executed runtime results ([route/version sources](../server/http_server.cpp),
[version router](../../include/server/route_version_router.h),
[provider test registration](../../tests/security/CMakeLists.txt)).

For audit records, encryption is selected by the HTTP build feature. In
encrypted mode the signature input is SHA-256 of `iv || ciphertext || tag`;
it does not cover timestamp, category, chain or signature metadata. In
plaintext mode the signature covers serialized JSON. A PKI signing failure
still persists the record with `signature.ok=false` and is not retried. A
chain-integrity failure is logged but does not stop host startup
([audit write/signing](../utils/audit_logger.cpp),
[integrity check](../utils/audit_logger.cpp),
[build-gated host setup](../server/http_server.cpp)). This is source
behavior, not evidence that these failure paths were exercised at runtime.

`current_dek_version_` starts at 1 in memory and is not restored from persistent
state on construction. Rotation stores the newly wrapped DEK in RocksDB, but
does not persist/restore the active-version pointer
([initial version](../../include/security/pki_key_provider.h#L171),
[constructor/load](pki_key_provider.cpp#L231),
[rotation](pki_key_provider.cpp#L541)). Therefore durable availability of a
rotated active version across restart is not established; see the focused
[roadmap task](ROADMAP.md#in-progress).

The focused test source exists and the security CMake glob routes
`test_*.cpp` sources through focused CTest registration
([test source](../../tests/security/test_pki_key_provider.cpp),
[CMake registration](../../tests/security/CMakeLists.txt#L3)). The inspected
test covers lookup and in-process rotation, not reopen/restore. No runtime
execution or pass evidence was established in this trace. This source review
does not claim the test is unregistered.

The host also constructs `FieldEncryption` and passes the shared instance to
`ContentManager` ([composition](../server/http_server.cpp#L1052)); this
documents injection only, not successful use by a content operation.
`SecurityLayerBuilder` is a separate initialization path. The content
consumer's exact write/read and persistence behavior is documented in the
[content architecture](../content/ARCHITECTURE.md#field-encryption-boundary-source-review-2026-12-03).

### Production HTTP startup composition (source trace 2026-12-04)

The executable's startup path constructs `HttpServer` directly and calls
`start()`; its constructors accept no `SecurityLayer`
([composition root](../main_server.cpp#L2463),
[start](../main_server.cpp#L3303),
[constructors](../server/http_server.cpp#L458)). In this path, `HttpServer`
separately initializes environment-backed `AuthMiddleware`/JWT, its own
`PKIKeyProvider` and `FieldEncryption`, `PolicyEngine`, audit components, and
TLS from server configuration
([host setup](../server/http_server.cpp),
[owned members](../../include/server/http_server.h#L1732)). The builder's
returned layer contains field encryption, RBAC, and JWT and retains its key
provider internally; it does not compose the host middleware, `PolicyEngine`,
audit logger, or TLS. No production caller of the builder was found under
`src/`; its compilation into `themis_core` is not evidence of startup use
([builder contract](../../include/core/security_initialization.h#L34),
[implementation](../core/security_initialization.cpp),
[CMake source list](../../cmake/CMakeLists.txt#L2206)).

These are not yet demonstrated equivalent production configurations.
`SecurityLayerBuilder` applies production-mode provider/JWT and HSM gates and
throws on validation failure, allowing constructed objects to unwind through
RAII. The traced host path does not apply those builder gates: audit and
content initialization have warning-only continuation paths, and missing or
unloaded policy can leave the `PolicyEngine` empty/default-allow; TLS setup
and key-provider construction failures are fatal. The security
[production requirements](PRODUCTION_REQUIREMENTS.md) prescribe controls, but
the trace does not establish that the host satisfies them through an
equivalent wrapper. The one authoritative startup composition, configuration
ownership, control activation and shutdown contract remain a decision and
verification task in the [security roadmap](ROADMAP.md#in-progress), aligned
with root [Wave-C security evidence](../../ROADMAP.md#wave-c-security-production-validation-q4-2026).
These statements are source inspection only; no runtime test was executed.

For the traced `PKIKeyProvider`, `getKey(key_id, version)` uses the requested
version for DEK IDs, but non-DEK IDs are derived from the current DEK and ignore
the requested version. Non-DEK metadata is reported as version 1 and
`KeyStatus::ACTIVE`; deleting a non-DEK key only clears the in-memory derived
key cache, so the key can be derived again. These methods do not provide
version-specific retention or durable revocation for derived field keys.
Rotating a DEK changes the derived key, but callers that store a non-DEK key's
reported version cannot use that version to retrieve the previous derived key.
([provider methods](pki_key_provider.cpp#L397),
[metadata/deletion](pki_key_provider.cpp#L467))

The HKDF cache used by the content path is thread-local/process-local with a
configured TTL; a DEK rotation is not a durable cache purge or revocation
protocol ([cache declaration](../../include/utils/hkdf_cache.h#L104),
[derivation/cache behavior](../../src/utils/hkdf_cache.cpp#L238)). Also,
`FieldEncryption::encryptWithKey()` and `decryptWithKey()` call the internal
crypto routines directly; unlike the higher-level `encrypt()`/`decrypt()`
entry points, these helpers do not pass through the in-class runtime-license
gate or update its operation metrics. Successful internal encryption emits an
INFO log per operation. This source trace makes no measured performance claim
([direct helpers](field_encryption.cpp#L623),
[higher-level gate](field_encryption.cpp#L513),
[operation log](field_encryption.cpp#L719)).

Provider behavior above is source-derived, not runtime-verified here.
Registration/presence of tests does not establish execution. The security-owned
version, revocation, and direct-helper contract work is tracked in the
[security roadmap](ROADMAP.md); content persistence copies and fail-closed
behavior remain tracked by the [content roadmap](../content/ROADMAP.md).

## Fehlerpfade und Resilienz

- Missing, revoked, or unavailable keys can block key-dependent operations; encryption errors must not be interpreted as plaintext success by a consumer. This is the security-helper contract, not evidence that every caller (notably `ContentManager`) obeys it; see the content integration above.
- Invalid policy or identity context can yield denial/rejection; callers remain responsible for honoring the returned decision.
- Invalid query parameters or detector failures are separate from parser/executor failures in the query module.
- Security evidence export depends on its configured audit/evidence inputs and output path; it is not itself proof that every caller emitted an event.

## Nicht-Ziele

- Owning the HTTP/gRPC listener, transport routing, or the complete authentication session lifecycle.
- Owning database persistence, query execution, or application business rules.
- Claiming all security controls are enabled in every deployment or that module-level presence establishes production sign-off.

## Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| Query | [`aql_injection_detector.h`](../../include/security/aql_injection_detector.h) directly includes `query/aql_parser.h` and consumes parser types; `aql_runner.cpp` includes security policy interfaces. See [query architecture](../query/ARCHITECTURE.md). |
| Storage | Storage has its own signature and encrypted-blob components; no direct `FieldEncryption` hand-off from storage was confirmed in the inspected source. See [storage architecture](../storage/ARCHITECTURE.md). |
| API/server | `AccessControlManager` includes server authentication/policy interfaces; `api/ws_handler.cpp` uses server `AuthMiddleware`. See [API architecture](../api/ARCHITECTURE.md). |
| Audit utilities | Security evidence code uses the utility audit logger; this page does not claim an observability-module dependency. |

## Verweise

- [Module README](README.md) · [API reference](API.md) · [module roadmap](ROADMAP.md) · [module gaps](MODULE_GAPS.md)
- [`security_api_contract.h`](../../include/security/security_api_contract.h) · [`key_provider.h`](../../include/security/key_provider.h) · [`security_evidence_collector.h`](../../include/security/security_evidence_collector.h)
