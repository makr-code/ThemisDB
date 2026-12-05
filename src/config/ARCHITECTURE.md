---
Author: "ThemisDB Contributors"
Created: "2026-05-31"
Last Updated: "2026-12-05"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Architecture — Config Module

## Purpose and boundaries

This is the implementation architecture for `src/config`. Public declarations
are in `include/config/`; focused tests are under `tests/config/`. The module
offers independent support components, not an end-to-end settings transaction:
consumer services decide when to reload, validate, authorize and apply settings.

## Provider / consumer boundary

**Current:** [`ConfigPathResolver`](../../include/config/config_path_resolver.h)
provides path lookup to consumers including
[`main_server.cpp`](../main_server.cpp) and server auth/HTTP code; resolution
consumes filesystem and environment state. Watcher callbacks invalidate the
cache, not live service configuration. The consumer owns apply/reload and
failure decisions; serialized encrypted-store snapshots include key material.
[`tests/config`](../../tests/config/) records test sources, not a current pass.

**Target:** Each host validates and applies its own trust/configuration inputs
explicitly; path resolution alone cannot authorize a plugin or prove safe
reload. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Components and data flow

```mermaid
flowchart TD
  Caller --> Resolver[ConfigPathResolver]
  Resolver --> Map[Legacy mapping and environment candidate paths]
  Map --> Cache[Shared LRU cache with TTL]
  Cache --> Filesystem[Filesystem probes]
  Filesystem -->|resolved path| Caller
  Filesystem -->|successful resolution| Audit[Optional in-memory audit log]
  Resolver --> Metrics[Resolver counters]
  Metrics --> Exporter[ConfigMetricsExporter]
  Directory --> Watcher[ConfigFileWatcher]
  Watcher -->|debounced event| Resolver
  Resolver -->|clear cache only| Cache
  Caller --> Validator[ConfigSchemaValidator]
  Validator -->|parse + schema diagnostics| Caller
  Caller --> Store[ConfigEncryptedStore]
  Store -->|AES-256-GCM encrypted values| Memory[In-memory map]
```

### Resolution

`ConfigPathResolver::tryResolve()` normalizes and validates a requested path,
consults the process-wide cache and tries candidate paths produced from the
legacy mapping and selected environment. The production environment has no
overlay; development and staging use their corresponding overlay candidates.
Successful paths are cached and can be added to the optional audit log.
`resolve()` wraps absence in `ConfigNotFoundException`.

### Parsing and validation

`ConfigSchemaValidator` converts JSON or YAML input to `nlohmann::json` and
walks the provided schema. File extension selects YAML for `.yaml` and `.yml`;
other file suffixes use JSON. `validateWithSchemaFile()` resolves the schema
path if the resolver finds it; the config path is loaded directly. The
validator supports only implemented schema keywords and local `#` references;
do not infer full Draft 7 support from the contract header.

### Watch and observability

`ConfigFileWatcher` uses platform-specific event APIs (Linux inotify, Apple
kqueue, Windows directory notifications) and a debounced callback. It filters
for `.yaml`, `.yml`, and `.json` file events. The resolver's callback invalidates
the path cache; settings are not automatically parsed or applied.
`ConfigMetricsExporter` renders resolver/cache counters in Prometheus text or
registers collectors. `ConfigAuditLog` is an optional bounded in-memory log of
successful path resolutions, not durable compliance evidence.

### Encrypted store

`ConfigEncryptedStore` owns a process-local generated 32-byte key and a map of
encrypted blobs. AES-256-GCM uses 12-byte IVs and 16-byte tags in the current
implementation. `rotateKey()` re-encrypts entries before replacing the key and
store while holding the exclusive lock. `serialize()` includes the current key
bytes; it is not safe to treat the snapshot as ciphertext-only backup.

## Effective configuration: representative consumer chains

These are separate owners and lifetimes, not one global ConfigManager or one
merge algorithm. Resolver precedence chooses **one file**, not a field merge:
for a mapped path the non-production `dev`/`staging` overlay is tried first,
then the mapped path, then the original path; unmapped paths do not get that
overlay. `THEMIS_CONFIG_ENV` selects the process-wide environment at
initialization, absent/unknown means `prod`, and `setEnvironment` clears the
shared path cache. A cache hit returns a previously resolved path, not its
contents. [Resolver source](config_path_resolver.cpp#L1303).

The `themis_server` host additionally resolves effective startup values at a
separate consumer layer:

- listen settings use CLI > environment > `server.*`/`storage.rocksdb_path` in
  the loaded file > built-in default;
- the server activation profile uses CLI > config (`server.profile`, then
  `profile.server`) > `THEMIS_SERVER_PROFILE` > build default;
- the explicit config path uses CLI `--config` > `THEMIS_CONFIG` > host-default
  search, and an explicitly requested unreadable file is an error rather than
  a silent fallback;
- build capabilities and edition gates are compile-time facts, not values
  supplied by the config file; runtime feature requests are validated against
  those capabilities and HSM/degraded-build policy.

This precedence model does not merge fields across lower-priority sources.
An effective `listen` or `profile` result must preserve its winning source for
startup diagnostics and tests. Resolver cache hits remain path results, not
live configuration adoption. Do not infer that an edition/config profile has
enabled a feature merely because a YAML key or CLI value names it.

`loadAsJson` chooses YAML by extension, JSON otherwise. Its YAML conversion
maps null to JSON null and tries scalar booleans, signed integer, double, then
string, without checking scalar tags; even quoted scalar text can therefore
be retyped. Parsing is not schema validation.
[Conversion](config_schema_validator.cpp#L38),
[file and schema reads](config_schema_validator.cpp#L113).
Versions, defaults and acceptance below are consumer-specific.

### CDC retention: startup file, live API and RocksDB

With `feature_cdc` enabled, [HttpServer](../server/http_server.cpp#L632)
resolves `config/data_management/cdc_retention.yaml` (then tries that path
as-is), reads YAML directly, and constructs `Changefeed` over the server's
RocksDB transaction DB and default column family. There is no field merge
with a second file or schema call here. A missing file or `retention` section
leaves the typed defaults: disabled, 168 hours, 1,000,000 events,
100 GiB, 60 minutes and no compaction
([type](../../include/cdc/changefeed.h#L89)). YAML fields use yaml-cpp
`as<T>(fallback)` and presence checks, not the JSON converter described above.
An exception is caught after individual assignments: despite the log saying
“using defaults”, earlier assignments can survive. No file-version check or
the PUT's bounds validation is visible in this startup path.

The registered [PUT `/changefeed/retention`](../server/http_server.cpp#L4169)
reads a copy of the active policy, overlays present JSON fields, checks age
1–87600 hours, count >= 1, size >= 1048576 bytes and interval 1–10080 minutes,
then updates; missing fields keep the copied value and null/wrong types raise a
JSON error. This handler has no persisted write or version/CAS, and concurrent
partial PUTs may overwrite each other's fields. The policy copy is mutex
protected, but publication and cleanup-thread transitions are separate steps.
[Handler](../server/changefeed_api_handler.cpp#L1139),
[update and worker](../cdc/changefeed.cpp#L1149).
The enabled worker applies age/count/size retention to the changefeed; GET
reports the in-memory policy and thread-running flag, not file origin or a
durable revision ([status](../cdc/cdc_admin.cpp#L519)). An enabled-to-enabled
notify does not guarantee immediate interval adoption: the wait predicate
only accepts stop. A successful PUT changes active memory, not the file;
restart reconstructs from the resolved file/defaults. Resolver watching alone
does not reread or update this consumer. File races, worker lifecycle and
restart outcomes are source-based risks, not executed tests.

### LLM Wiki: validated policy candidate and on-access reload

The [plugin](../llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp#L206) takes JSON
`process_policy_path` and boolean `process_policy_hot_reload` (default false);
an empty path clears policy. The loader requires the requested path to exist
before resolver selection. Schema search order is nonempty
`THEMIS_LLM_WIKI_PROCESS_POLICY_SCHEMA` if resolvable, near-policy schema,
repository-relative schema, then source-relative schema
([loader](../llm_wiki/process_policy_manager.cpp#L25)).
It parses a typed candidate: for example integer `version` defaults to 1,
`interactive_timeout_ms` to 1500 ms, null/missing/conversion failure in
`safeJsonAs` uses its fallback. Semantic checks include version >= 1 and
timeout >= 100 ms; the [schema](../llm_wiki/schema/llm_wiki_process_policy.schema.json)
also requires fields and their types, so fallback is not a promise that an
omitted required field is accepted. No upper supported version is established.
The loader semantically checks its first parse, but schema validation reopens
the file; a concurrent replacement can validate different bytes before the
first candidate is published.

The plugin stores the candidate and original-path mtime under its exclusive
shared-mutex lock. On ingest/query, optional polling reloads when no prior
mtime was captured or the mtime increases; failed reload restores old
policy/mtime but rejects that operation,
and stat failure also rejects it. A replaced file with unchanged/older mtime
can be missed; the original watched path can differ from the resolved path.
In the inspected plugin source the stored `process_policy_` is assigned/reset
but its fields are not read by ingest/query: a successful load is not evidence
that stage schedules, budgets or mode govern execution.
[Reload](../llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp#L371),
[ingest/query](../llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp#L276).
No durable active snapshot or last-known-good restart recovery is shown.
The module is registered as `themis_llm_wiki` in
[CMake](../llm_wiki/CMakeLists.txt#L8); edition gating applies at initialize,
and registration is not proof of a configured build or deployed host wiring.

### Async ingestion: explicit loader and partial application

The [worker loader](../content/async_ingestion_worker.cpp#L1129) accepts an
existing absolute path directly, otherwise resolves it; it parses through
`loadAsJson` without a schema, then mutates its owned `AsyncIngestionConfig`
and submits sources independently. Missing, null, or mismatched settings leave
the previous value; no config version is checked. `worker_threads`,
`queue_depth` and `batch_size` require unsigned JSON numbers while
`retry_attempts` accepts an integer. The YAML converter produces signed
integers from ordinary integer scalars, so those unsigned checks can skip YAML
values. JSON and YAML therefore need parity verification; quoted numerics
are also retyped by the converter. Defaults include two workers, queue depth
1000, hard queue size 1000, batch size 64 and three retries
([type](../../include/content/async_ingestion_worker.h#L85)).

`start()` creates threads from the then-current count; loading later does not
resize them. The loader writes `config_` without a config lock while submission
reads queue depth under the queue lock, so concurrent load/read is an unverified
data-race risk. Zero depth is not rejected and can prevent the stream
backpressure predicate from becoming true until shutdown. Source parse/submit
failures are logged per entry and earlier settings/jobs are not rolled back.
There is no watcher, persisted active state, or automatic reapply shown.
Scoped source search found the loader's callers in tests, not a production call
site; `async_ingestion_worker.cpp` is conditional on
`THEMIS_ENABLE_CONTENT` in [CMake](../../cmake/CMakeLists.txt#L2537).

### Design and performance boundary

Consumers should own the typed candidate, validate the exact input they will
adopt before side effects, and expose active versus persisted/rejected state
and restart semantics where required. Explicit lifetime/locking and
consumer-specific policies are preferable to a universal provider base or
global envelope. The plugin holds its exclusive lock during filesystem/schema
reads (including a second policy read), while ingestion can enqueue work as it
parses; these are source-based latency/partial-work risks, not measured
performance claims. Any proposed limits or observation budgets should be
configurable and observable by the owning consumer. Minimal proposed fixes and
fault/concurrency/restart acceptance are in [Wave 4](ROADMAP.md#v300-waves).

## Failure and known gaps

- Path lookup may return no result; `resolve()` throws, while `tryResolve()`
  returns an empty optional.
- File parse errors become validation diagnostics; `loadAsJson()` throws
  `SchemaValidationException`.
- `ConfigEncryptedStore::get()` reports missing keys and crypto failures by
  exceptions; `tryGet()` returns `std::nullopt` only for an absent key and
  propagates decryption failures as `ConfigEncryptionException`.
- The contract header declares limits and behaviors that are not all enforced
  or established by focused tests. See [`MODULE_GAPS.md`](MODULE_GAPS.md) for
  the contract-to-code audit; do not treat policy targets as runtime guarantees.

## Source references

- `src/config/config_path_resolver.cpp`
- `src/config/config_schema_validator.cpp`
- `src/config/config_file_watcher.cpp`
- `src/config/config_metrics_exporter.cpp`
- `src/config/config_audit_log.cpp`
- `src/config/config_encrypted_store.cpp`
- `include/config/config_contract.h`

The callers above are representative; a complete downstream-consumer inventory
has not been re-audited.
