**Author:** ThemisDB Contributors
**Created:** 2026-10-31
**Last Updated:** 2026-12-03
**Status:** active
**Source level:** Level 1 — `src/content/`
**SOT domain:** `module-behavior`
**Canonical source references:** [manager API](../../include/content/content_manager.h), [manager implementation](content_manager.cpp), [server manager setup](../server/http_server.cpp), [PKI key provider](../security/pki_key_provider.cpp), [field encryption](../security/field_encryption.cpp), [HKDF cache](../../include/utils/hkdf_cache.h), [processor-chain config](../../include/content/processor_chain_config.h), [streaming tests](../../tests/content/test_content_streaming_ingestion.cpp), [content test registration](../../tests/content/CMakeLists.txt)
**Related milestone:** DOC-WEEKLY-2026-49
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot
**Human_Review:** false
**Human_Author:** ThemisDB Contributors
**Provenance note:** Exact model backend not verifiable from final document text alone.

# Architecture - Content Module

## Kontext

The content module exposes raw-blob and stream ingestion, format processors, optional
enrichment, and storage/index integration through `ContentManager`. Exact behavior depends
on the registered processor, configured stages, and optional build/runtime dependencies.
The flow below describes the current manager implementation; it is not a guarantee that
every optional stage runs for every input.

## Komponenten

`ContentManager` coordinates ingestion, persistence, and retrieval through supplied
storage and index dependencies. `AsyncIngestionWorker` is a separate optional wrapper
that owns its worker threads and queue; registered processors are owned by the manager.

## Datenfluss

1. Intake and routing
- `ingestRawBlob()` validates a supplied filename; when MIME is omitted, it attempts
  content-type detection and then filename-extension lookup.
- `ingestStream()` validates the detected/header MIME. Line-oriented text formats use the
  streaming path; other formats are buffered up to `max_buffered_bytes` (default 256 MiB)
  before using the raw-blob path.
- The raw-blob manager path does not dispatch every category through the registered
  `IContentProcessor` map. In the current implementation it has direct HTML/XHTML and
  Markdown paths, an opt-in OCR path, and a special archive path that consults a
  registered `ArchiveProcessor`. If no archive processor is registered, the archive is
  stored with metadata instead of extracted.
- The server setup currently registers a `TextProcessor`, but this is not evidence that
  the raw-blob path invokes that processor for all text MIME types.
- Other public processor classes are not, by their presence alone, evidence of a direct
  `ContentManager::ingestRawBlob()` route. TODO: map any caller/server/plugin dispatch for
  the remaining format processors before claiming end-to-end manager extraction support.

2. Processing and persistence
- Processing builds content metadata and chunk specifications, then uses
  `importContent()` for persistence.
- The manager writes content/blob and chunk records through the supplied storage manager;
  it also writes full-text/vector data when those interfaces and corresponding data are
  available. Graph relations are added for chunk/parent-child relationships where the
  relevant path applies.
- Validation, security, deduplication, and enrichment are capability/configuration
  dependent. Do not infer that every control or optional enrichment is enabled by default.

3. Retrieval paths
- `searchContent()` uses the vector-index manager.
- `searchContentHybrid()` combines the available vector and full-text results using
  reciprocal-rank fusion; `searchWithExpansion()` traverses graph-index neighbors.
- These are separate API paths and require the corresponding index dependencies/data.

4. Asynchronous intake
- `AsyncIngestionWorker` owns worker threads and a bounded queue. It is an optional
  wrapper around manager calls, not an ingestion thread pool owned by `ContentManager`.
- A submitted stream is non-owning and must remain alive while the job processes it.

## Schnittstellen

### Provider / consumer boundary

**Provides:** [`ContentManager`](../../include/content/content_manager.h)
exposes ingest, import and search operations. The
[`ContentApiHandler`](../server/content_api_handler.cpp) consumes a
shared manager; [`HttpServer`](../server/http_server.cpp) constructs it only
when required storage and secondary-index dependencies are present.
Processor registration alone does not prove a format is dispatched.

**Consumes:** The manager retains shared storage, index and optional encryption
dependencies and takes ownership of registered processors. Optional stages
and per-stage outcomes vary; `AsyncIngestionWorker` uses non-owning streams
whose lifetime is the caller's responsibility. The host must enforce
authorization independently of MIME or content validation.

**Target:** Trace required format routes, truthful capability outcomes and
bounded retries through real host/plugin integrations as tracked in the
[roadmap](ROADMAP.md); [content tests](../../tests/content/) are sources,
not evidence of a current pass.

### Content-to-storage and retrieval boundary (source review 2026-11-30)

The HTTP server constructs the manager when storage and secondary index are
present, supplies its vector, graph and encryption dependencies, registers a
`TextProcessor`, and injects the manager into the content handler
([setup](../server/http_server.cpp#L1028),
[handler construction](../server/http_server.cpp#L1458)). The routed
`/content/import` handler passes structured JSON and an optional blob to
`importContent`; it is not the raw-blob extraction route. The handler returns
the supplied ID only if present, although import can generate one internally
([route](../server/http_server.cpp#L9069),
[handler](../server/content_api_handler.cpp#L111),
[import](content_manager.cpp#L911)). HTTP metadata, blob and chunk handlers
read via the same manager. The optional async worker calls raw or stream intake
([worker](async_ingestion_worker.cpp#L851)); its existence does not establish
server activation. The manager directly composes typed dependencies: it owns
registered processors, retains shared manager dependencies, and does not own
the caller's submitted stream.

| Producer / record owner | Input, persisted identity and consumers |
|---|---|
| `ContentManager::importContent` | Generates missing content and chunk IDs; accepts supplied chunk IDs and non-empty `content_id` without checking parent agreement. Stores `content_blob:<content-id>`, JSON `chunk:<chunk-id>`, `content:<content-id>`, `content_chunks:<content-id>` containing IDs, and, when provided, `content_hash:<sha256>` mapping to an ID. A supplied ID therefore also acts as an overwrite key, not a versioned update protocol. ([import](content_manager.cpp#L954), [chunks](content_manager.cpp#L1162), [metadata and list](content_manager.cpp#L1352)) |
| Content / index managers | Chunk JSON contains text and optional embedding. Import optionally indexes full text under table `chunk`; it sends a `BaseEntity` with PK `chunks:<chunk-id>`, source key `chunk:<chunk-id>` and embedding to `VectorIndexManager`, which owns its vector representation and in-memory publication. Import also writes the first nonempty chunk embedding as JSON at `emb:<content-id>` when the vector manager is present; this is not an aggregate embedding. Graph edges are separate graph-manager mutations. ([import](content_manager.cpp#L1200), [vector add](../index/vector_index.cpp#L1263), [graph](content_manager.cpp#L1378)) |
| Materialization | `getContentChunks` resolves the ID list with one RocksDB read per chunk and sorts by sequence; absent or malformed list/chunks yield empty or partial output. `assembleContent` concatenates chunk text, not the original blob and not necessarily an overlap-free reconstruction. HTTP chunk output strips embeddings. ([reads](content_manager.cpp#L1580), [assembly](content_manager.cpp#L1660), [handler](../server/content_api_handler.cpp#L267)) |

**Source-derived risks, not guarantees:**

1. Import writes blob, chunks, indexes, metadata, hash and list in separate
   operations. A checked failure can leave earlier effects, while list/hash
   writes and several index results are unchecked or only logged. Storage
   retries repeat that non-atomic operation; archive member/edge failures can
   also leave partial results while the archive returns success. The manager's
   vector writes use its direct add/remove APIs, not a shared content commit;
   the index roadmap notes that external batch/transaction vector mutations
   currently fail closed. Restart and cross-component visibility have not been
   demonstrated ([import](content_manager.cpp#L1192),
   [retry](content_manager.cpp#L3041), [archive](content_manager.cpp#L2610),
   [index roadmap](../index/ROADMAP.md#core-to-client-vector-boundary-source-review-2026-11-30)).
2. Re-importing an ID replaces the list without removing old chunks/index
   entries; `deleteContent` enumerates only the currently readable list,
   ignores delete/vector errors and does not remove `emb:<id>`, hash mappings,
   or graph relations. A stale hash mapping can subsequently make raw ingestion
   return a deleted ID as a duplicate. Missing list records also hide chunks
   from both retrieval and cleanup ([delete](content_manager.cpp#L2162),
   [dedup](content_manager.cpp#L854), [dedup use](content_manager.cpp#L2738)).
3. Optional ingestion embeddings come from an attached `EmbeddingPipeline`,
   but query embeddings come from the registered text processor; default server
   setup shown above does not attach a pipeline or inject a text embedding
   callback. The text processor's no-backend path is a 768-dimensional
   deterministic hash, not a semantic model. Model-name configuration gates
   the pipeline but does not select the model in the shared LLM embed call;
   its remembered/configured dimension is not compared with later outputs.
   Import skips wrong-dimension vector adds and logs add failures, yet can
   retain an embedding and return success. Equal dimensions do not establish
   model/version compatibility. `created_at` uses a steady clock and is not a
   durable model or content version; raw and streaming paths also populate
   `source_ref_collection` differently ([pipeline](embedding_pipeline.cpp#L58),
   [query](content_manager.cpp#L1816), [text processor](text_processor.cpp#L220),
   [stream vector](content_manager.cpp#L3350)).
4. Large line-oriented streams take a distinct direct-write path: unlike raw
   import it does not persist the original blob or `emb:<id>`, ignores chunk,
   list and index write outcomes, and on metadata-write failure deletes chunk
   keys but not already published indexes. The read loop does not distinguish
   a non-EOF read failure before final success. Per-chunk embedding waits on
   `std::async`; the future destructor can block after the timeout, and the
   batch method loops serially. These are potential resource/latency risks,
   not measured performance results
   ([stream](content_manager.cpp#L3230),
   [finalize](content_manager.cpp#L3430),
   [embedding](embedding_pipeline.cpp#L58)).

Target work is scoped in [Wave 1](ROADMAP.md#v250-plan): define identity,
publication/recovery and read completeness with direct typed composition, not
an additional pass-through wrapper. Model/generation and cache publication must
coordinate with the existing index roadmap rather than invent a content-only
guarantee. Actual ownership across concurrent writers, authorization/tenant
scope of shared IDs and hashes, and runtime crash/fault behavior remain open.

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
  host -->|"constructs with storage and VCCPKIClient"| provider
  host -->|"constructs using provider"| encryption
  provider -->|"provides key access to"| encryption
  host -->|"passes shared instance"| manager
```

Kurzinterpretation: The traced HTTP-host construction/injection edges are shown;
the diagram does not establish that encryption succeeds at runtime.

### Field-encryption boundary (source review 2026-12-03)

The production host constructs `PKIKeyProvider` with the shared storage, a
`VCCPKIClient`, and namespace `"themisdb"`, constructs `FieldEncryption`, and
passes that shared encryption instance to `ContentManager`
([host setup](../server/http_server.cpp#L1048)). This is the traced content
composition path; `SecurityLayerBuilder` in
[`security_initialization.cpp`](../core/security_initialization.cpp#L138) is
not the `ContentManager` host setup. This source review establishes wiring,
not successful runtime encryption or decryption.

Content encryption is optional and blob-only in the traced import path. With
`config:content_encryption_schema` enabled and a provider present, the manager
encrypts the blob and marks metadata encrypted only after that operation
succeeds. If encryption throws, it logs a warning and continues to persist the
original bytes; if no provider is present, it also stores the blob unchanged.
Thus configured encryption is not fail-closed at this caller boundary,
notwithstanding the security module's general error-handling contract.
([blob write](content_manager.cpp#L1066), [security failure contract](../security/ARCHITECTURE.md#failure-domains-and-edge-cases))

The encryption does not cover the related content copies: chunk JSON stores
chunk text, the optional secondary full-text index stores text, vector entities
include chunk text, and `content_chunks:<id>` stores the chunk-ID list. Their
corresponding reads parse/return these records without field decryption.
([chunk/index writes](content_manager.cpp#L1162),
[chunk-list write](content_manager.cpp#L1352),
[chunk reads](content_manager.cpp#L1580))

Metadata encryption is also not a demonstrated round trip. The writer places
encrypted fields under `extracted_metadata.__enc_meta`, while the reader looks
for a top-level `_encrypted_meta`; its per-field exception handling can leave
the original field and allow import to continue. Source therefore does not
establish that those fields are consistently encrypted or restored.
([metadata write](content_manager.cpp#L1310),
[metadata read](content_manager.cpp#L1424))

The default blob key ID `content_blob` is a derived field key: the PKI provider
ignores requested versions for non-DEK key IDs and reports version 1 for that
key, while the content writer records that metadata version. DEK rotation
changes the derived field key, but version 1 does not identify a retrievable
old derived key; the lazy-rotation comparison consequently does not detect an
older blob version. Metadata decryption separately requests the latest DEK
rather than the version recorded with the ciphertext. Source-level failure
paths can return the stored encrypted JSON text instead of plaintext; this
review did not execute those paths. The process/thread-local HKDF cache has a
TTL and is not durably purged by DEK rotation. See the [security lifecycle
contract](../security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract)
and [security roadmap](../security/ROADMAP.md).

**Evidence boundary:** Source inspection only; no runtime tests were run for
this trace. The blob encryption test source is not a test result.
Its lazy-rotation case performs no actual key rotation and asserts the version
stays unchanged; the metadata edge-case file is a disabled stub. Registration
does not establish execution or successful coverage
([HTTP content tests](../../tests/network/test_http_content.cpp#L255),
[metadata stub](../../tests/test_vector_metadata_encryption_edge_cases.cpp#L1)).
The concrete data-copy and fail-closed work is tracked in the
[content roadmap](ROADMAP.md#v250-plan); provider/version/revocation work is
owned by the [security roadmap](../security/ROADMAP.md).

| Contract | Behavior |
|---|---|
| ingestion interfaces | manager methods and registered processor routing |
| stage configuration | exact MIME configuration, then category configuration, then global defaults |
| result reporting | `IngestResult` reports required-stage success and any populated stage outcomes |
| retrieval interfaces | vector, hybrid full-text/vector, and graph-expanded search paths |

## Fehlerpfade und Resilienz

- `IngestResult` reports success/failure and an error string; callers should inspect
  per-stage outcomes where populated. A returned content ID alone does not prove that
  optional enrichment completed.
- `ContentValidator` checks empty input, a supplied filename, MIME, size, optional
  magic-byte format, and an attached `ContentPolicy`. Its serialized malware, PII, abuse,
  schema, and timeout settings do not cause those checks to run in `validate()`.
- Archive input without a registered `ArchiveProcessor` is stored with metadata instead
  of extracted; this fallback is not an explicit degraded job status.
- `ProcessorChainConfig` ignores some invalid JSON entries/fields and sets no retry
  ceiling. Manager stage retries are configured by caller integers; the async worker's
  `retry_attempts` setting is unused, and the worker has no degraded status or recovery
  loop. Do not describe those paths as universally bounded or fail-closed.

## Nicht-Ziele

This architecture does not claim that every registered processor is dispatched,
optional controls are enabled, or the traced host wiring proves successful runtime
encryption. These limits and source-backed gaps are described above and tracked in the
module roadmaps.

## Sourcecode Verification (Module: content/architecture)

- Verified files:
  - src/content/content_manager.cpp
  - src/content/content_validator.cpp
  - src/content/content_policy.cpp
  - src/content/content_security.cpp
  - src/content/mime_detector.cpp
  - src/content/pdf_processor.cpp
  - src/content/office_processor.cpp
  - src/content/ocr_processor.cpp
  - src/content/embedding_pipeline.cpp
  - src/content/deduplication_checker.cpp
- Verified architecture claims:
  - explicit ingestion/routing, validation/security, and enrichment planes
  - selected invalid inputs have structured failure results
  - module-local orchestration for the documented manager routes; other public format
    processors are not thereby proven to be end-to-end manager integrations

## Module Dependencies

### Direct manager dependencies
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| storage | `RocksDBWrapper` | Content metadata, blobs, and chunks |
| index | `VectorIndexManager`, `GraphIndexManager`, `SecondaryIndexManager` | Vector, graph, and full-text operations |
| security | optional `FieldEncryption` and malware-filter interfaces | Optional integrations passed to or attached to the manager |

`ContentManager`'s constructor takes the storage and three index managers; field encryption
is optional. Async processing is provided separately by `AsyncIngestionWorker`.

## Integration Points

### Storage and indexes
**Sources:** `content_manager.cpp`, `ContentManager` declaration
**Observed behavior:** `importContent()` writes content/chunk data through the supplied
storage manager and interacts with the supplied vector, secondary, and graph indexes for
the corresponding paths. This page makes no claim about independent storage sessions or
write serialization.

### Processor and stage configuration
`registerProcessor()` stores a non-null processor under its first supported category;
the current raw-blob manager implementation consults this map in its archive branch.
`ProcessorChainConfig::getEffectiveConfig()` selects an exact MIME entry, otherwise a
category entry, otherwise `default_config`; it does not merge entries. Stage defaults and
JSON forms are defined by the public configuration header.

### Threading boundary
`AsyncIngestionWorker` has worker threads and queue synchronization. The public
`ContentManager` declaration does not promise that all manager methods are thread-safe;
callers must not infer a module-wide locking guarantee from the asynchronous wrapper.

## Verweise

- [Manager contract and caveats](API.md)
- [Processor-chain contract](../../include/content/processor_chain_config.h)
- [Streaming ingestion tests](../../tests/content/test_content_streaming_ingestion.cpp)
- [Focused test registration](../../tests/content/CMakeLists.txt)