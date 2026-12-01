---
Author: ThemisDB Contributors
Created: 2026-08-08
Last Updated: 2026-12-01
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
---

# Architecture - User Storage Encrypted Module

Exact model backend not verifiable from final document text alone.

## Runtime components

`MultiLevelEncryptedStorage` parses and validates level configuration, chooses
a key provider, constructs a `GocryptfsBackend`, and initializes/mounts each
configured encrypted level. Plain levels use their configured filesystem path.
User and group records are JSON files beneath the selected level's `users/` and
`groups/` directories.

The backend validates container/mount paths, manages gocryptfs lifecycle
commands, and sends key bytes to the child process through stdin on supported
POSIX builds. `Argon2idKeyDerivationService` can be supplied when directly
constructing a backend; the multi-level plugin currently constructs the
backend without a KDF service. Mount success is accepted only after host
mount state is observed; a failed command makes one cleanup attempt if it left
a partial mount and reports any cleanup error.

`KeyRotationScheduler` is a separate API with one automatic polling thread and
an optional rotation-state store. `triggerRotation()` is a manual callback
invocation on the caller's thread; it does not call
`MultiLevelEncryptedStorage::rotateKey()`. The orchestrator parses rotation
configuration but does not instantiate the scheduler or wire its callbacks.
Its `rotateKey(level)` method is a separate explicit provider/container
operation, and the implementation does not establish transactional rotation.
See [API contract comparison](API.md) for the frozen-header guarantees and
source-by-source discrepancies.

## Provider / consumer boundary

**Provides.** [`MultiLevelEncryptedStorage`](../../include/user_storage_encrypted/multi_level_storage.hpp)
offers user/group CRUD, level lifecycle and explicit rotation through the
implementation in [`multi_level_storage.cpp`](multi_level_storage.cpp).
[`EncryptedStorageApiHandler`](../server/encrypted_storage_api_handler.cpp)
calls it; [`HttpServer`](../server/http_server.cpp) constructs a shared storage
instance and dispatches matching routes behind the plugin build macro. This
direct construction is distinct from dynamic plugin loading: the server path
shown does not call `initialize()` on that instance. Route dispatch therefore
does not establish configured, usable storage.

**Consumes.** The orchestrator owns its implementation and shared backends and
key providers; it constructs gocryptfs and Vault, HSM or mock providers from
level configuration. Gocryptfs requires host support; the mock is not real
key-service evidence. The separately constructed backend can borrow a KDF
service, but the orchestrator does not inject one. Scheduler and optional
rotation store are separate APIs, not runtime wiring from parsed rotation
settings. See [`CMakeLists.txt`](CMakeLists.txt) for the plugin and Argon2
gates and [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) for HTTP
compilation. A built plugin with `auto_load: false` is not a loaded plugin.

**Contract.** Destruction calls `shutdown()`, which only unmounts after
successful initialization. A failed multi-level initialization now makes one
bounded cleanup pass before clearing runtime handles. `unmountAll()` continues
after per-level failures and returns an aggregate error; `shutdown()` logs that
degraded cleanup state. CRUD returns message-bearing results, and listing
returns an error if directory iteration or any selected JSON record read fails;
JSON writes remain outside any fsync/durability guarantee.
User/group IDs are concatenated into filesystem paths without an identifier
confinement check in the path helpers. The caller must enforce trusted IDs,
filesystem access and tenant/level authorization; a security level is not a
tenant identity. The HTTP server applies `requireAccess` before dispatch, but
the handler does not itself enforce per-tenant/level authorization; unknown
scope maps to `OFFEN`, and retrieve/delete/list use `OFFEN`. Direct handler
calls do not inherit the server check. Scheduler cancellation removes a
schedule, not a running callback; callbacks hold its mutex and must not
re-enter it, and shutdown joins the polling thread without preempting a
callback. Lifecycle/rotation require caller synchronization. See
[`key_rotation_scheduler.cpp`](key_rotation_scheduler.cpp) and
[`API.md`](API.md).
The POSIX child I/O paths in
[`gocryptfs_backend.cpp`](gocryptfs_backend.cpp) use bounded command waits with
graceful-then-forceful termination. Stale-mount fallback commands are likewise
bounded to one finite attempt per command.

**Target (proposed).** Harden identifier confinement and caller authorization,
and define initialization, list and failure semantics in the
[roadmap](ROADMAP.md#planned-features); no universal wrapper is implied.
[`tests/user_storage_encrypted/CMakeLists.txt`](../../tests/user_storage_encrypted/CMakeLists.txt)
registers conditional focused tests; the Vault E2E cases skip and the
high-cardinality fixture uses stubs. Registration is not execution or real
FUSE/provider evidence.

## Configuration and dataflow

The implemented configuration root is `multi_level_storage`, containing a
`levels` array. Plain levels require `name`, `encrypted: false`, and `path`.
Encrypted levels require `name`, `encrypted: true`, `encrypted_dir`,
`mount_point`, and `encryption.key_id`; provider settings are read from the
nested `encryption` object. The shipped example is
`plugins/user_storage_encrypted/config/storage_config.yaml.example`.

At startup the plugin parses and validates configuration, attempts stale-mount
reconciliation, then initializes configured levels. Encrypted level
initialization probes gocryptfs/FUSE, resolves a provider, creates a container
when its gocryptfs config file is absent, and mounts it. The startup
reconciliation code is Linux-specific; failed cleanup is non-fatal and does
not prove that the resulting mount state is healthy.

## Health, errors, and metrics

`checkLevelHealth()` verifies that an encrypted level has an initialized
backend and appears mounted; it does not re-check provider health, key
retrieval, or scheduler state. `getMetricsText()` emits mount, rotation, and
container-size metric families, but the current implementation does not update
the container-size gauge. The scheduler callback contract also does not
propagate callback exceptions as failures.

There are two distinct error surfaces: operational methods generally return
message-bearing `Result<T>` values, while
`user_storage_encrypted_api_contract.h` declares a separate error enum and
predicate in `themis::user_storage_encrypted`. Some guarantees in that
contract's comments are not demonstrated by current implementation behavior;
see [API.md](API.md).

## Build and optional integration

`THEMIS_PLUGIN_USER_STORAGE_ENCRYPTED` controls the shared-library target
`themis_user_storage_encrypted`; the option is enabled by default where the
edition does not disable it. The target installs its public headers and a
generated plugin manifest. The manifest declares `auto_load: false`; enabling
the build option alone does not establish that a host loads the plugin.
HTTP handler compilation/linking is conditional on the HTTP-server feature and
plugin target. The gated server source contains construction and route dispatch,
but this does not prove a running, initialized deployment.

Focused module tests are defined under `tests/user_storage_encrypted/`.
Benchmark targets are defined under `benchmarks/user_storage_encrypted/`;
their actual integration and limitations are documented in the corresponding
README files.
