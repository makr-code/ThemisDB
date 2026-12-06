---
Author: "ThemisDB Team"
Created: "2026-02-24"
Last Updated: "2026-12-06"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Architecture - Cache Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot Coding Agent | Human_Review: false | Human_Author: ThemisDB Team
Exact model backend not verifiable from final document text alone. -->

## Overview

The cache module supplies separate query, response and embedding reuse
implementations, with optional tiering, isolation, warmup and coordination.
Their ownership, admission, invalidation and observability differ by path;
these capabilities do not imply universal bounds or freshness.

## Main Execution Planes

1. Multi-tier cache plane
- adaptive query cache through L1/L2/L3 style layers
- embedding and semantic cache execution paths

2. Isolation and policy plane
- tenant-aware keying and quota-aware runtime checks
- invalidation, circuit behavior, and bounded failure semantics

3. Coordination and replication plane
- in-process and remote coordination support
- replication event distribution and consistency hooks

4. Operations and observability plane
- warmup and predictive prefetch paths
- SLO monitoring and runtime metrics surfaces

## Core Contracts

| Contract | Behavior |
|---|---|
| cache facade interfaces | provide get/put/invalidate style cache semantics |
| tenant-aware interfaces | apply tenant context and quotas where supported and configured; isolation is not universal across cache classes |
| coordination interfaces | publish entries and invalidation events through the selected coordinator; remote delivery can be asynchronous or partial |
| observability interfaces | expose health/SLO and operational counters |

## Failure Semantics

- `cache_contract.h` defines canonical failure classes and fail-closed classification. Individual cache APIs still expose different result forms (`optional`, `bool`, counts, or diagnostic structures); do not assume every API returns a shared error envelope.
- Coordinator diagnostics expose connection and delivery state. A successful local cache operation is not proof of remote delivery.
- Warmup reports loaded, skipped, and failed records through `WarmupResult`; callers must inspect that result rather than treating invocation as complete success.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| utils | `include/utils/` (hashing, time, concurrency helpers) | Cache key hashing, TTL computation, and internal locking primitives |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| `server` | `include/cache/semantic_cache.h`, `include/cache/adaptive_query_cache.h`, `include/cache/cache_hit_rate_slo_monitor.h` | Semantic result reuse and SLO monitoring for HTTP query responses |
| `query` | `include/cache/adaptive_query_cache.h` (used via `include/query/query_cache_manager.h`; workload strategy is declared in `include/query/workload_cache_strategy.h`) | Query result reuse and workload-adaptive strategy integration |
| `llm` | `include/cache/embedding_cache.h` | `LLMPrefixCache` uses `EmbeddingCache` for prefix-vector similarity lookup; embedding generation remains outside this cache module |
| `sharding` | `include/cache/bounded_lru_cache.h` | Bounded LRU shard-routing metadata cache for consistent-hash ring lookups |
| `content` | `include/cache/bounded_lru_cache.h` | `deduplication_checker` uses bounded LRU for fingerprint deduplication (`include/content/deduplication_checker.h:20`) |

## Runtime Data Flow and Boundaries

### Provider / consumer boundary

**Provides:** [`AdaptiveQueryCache`](../../include/cache/adaptive_query_cache.h)
and other cache implementations expose get/put/invalidation operations.
[`QueryCacheManager`](../query/query_cache_manager.cpp) can compose a basic or
adaptive cache when enabled, but the inspected production source has no
construction or query-execution call site for the manager. Its test fixture is
not production-consumer evidence. [`HttpServer`](../server/http_server.cpp)
owns a separate adaptive instance for `CacheAdminApiHandler`; those admin
operations do not control query results or establish that query-result caching
is active.

**Consumes:** Cache implementations use selected storage/index and optional
coordinator dependencies; their result, lifetime and tenant guarantees differ.
Authorization and write/invalidation ordering remain caller responsibilities.
The host constructs the admin handler before assigning its auth pointer, so
direct handler calls with that null pointer are allowed. The HTTP dispatcher
separately calls `requireRegisteredAccess()` before dispatch, and all twelve
cache-admin routes have `admin:cache:read` or `admin:cache:write` policies;
therefore constructor ordering alone does not establish an auth-enabled HTTP
bypass. The built-in `THEMIS_TOKEN_ADMIN` lacks these granular scopes, and no
cache-specific live HTTP authorization test was found. See the
[server architecture](../server/ARCHITECTURE.md) and
[roadmap](ROADMAP.md) for the ingress contract and remaining evidence.

**Target:** Decide whether cache administration is intentionally limited to
its admin-owned instance or must share the live query-result cache. If sharing
is required, establish one production owner and inject the exact instance
directly; preserve tenant and failure semantics and do not add an accessor-only
wrapper or cache-wide service locator.

- **Adaptive query cache:** callers create a fingerprint and pass it with query parameters and tenant context to `get()` / `put()`. Reads search the available L1/L2/L3 paths; L3 is absent when its path is empty or initialization fails. `enable_write_through` is opt-in. When a coordinator is configured, entry and invalidation events are published separately from local cache operations.
  - **Tenant-key boundary (reviewed 2026-12-02):** L1 and the tenant-aware
    map helpers use `tenant:<tenant_id>:<fingerprint>`. The inspected L3
    RocksDB read/write helpers instead use `query_cache:<fingerprint>` and do
    not apply `makeTenantKey()` at that storage boundary. Unless callers pass
    an already tenant-qualified fingerprint, L3 entries are not an explicit
    tenant isolation mechanism. Tenant invalidation and cross-instance cache
    reuse must therefore be classified and tested before assuming
    isolation across enabled tenant configurations.
- **Semantic cache:** `query(prompt, params)` and `put(prompt, params, response, metadata, ttl)` use a key derived from SHA-256 of the prompt concatenated with serialized parameters and access the caller-supplied RocksDB `TransactionDB` and optional column family. This is an exact prompt/parameter key, not embedding-similarity lookup; the database and column-family handles are borrowed.
- **Embedding cache:** callers supply the embedding vector. A configured vector index searches one nearest item and applies the configured similarity threshold; if no index is active, lookup scans the in-memory entries. The cache does not generate embeddings or establish application-level semantic equivalence.
- **SLO monitor:** `evaluate(CacheMetrics)` evaluates supplied metrics; `recordLatency()` and `recordTenantEvictionRate()` are separate reporting calls. The monitor is not an implicit hook on every cache operation.

The cache owns reuse, expiry, tier placement, and cache-specific diagnostics. Callers and data-owning modules remain responsible for authorization, freshness, and ordering invalidations with writes.

### Functional cache paths and publication boundaries (source review 2026-11-30)

This is a scoped source review, not runtime or benchmark evidence. These
implementations have independent owners and are not a single coherent cache:

1. **Explicit HTTP response cache → RocksDB.** With
   `feature_semantic_cache` enabled at construction,
   [`HttpServer`](../server/http_server.cpp#L590) borrows its primary
   `TransactionDB` and passes a null column-family handle to `SemanticCache`;
   the default background expiry interval is 300 seconds
   ([declaration](../../include/cache/semantic_cache.h#L64)). The routed
   [`CacheApiHandler`](../server/http_server.cpp#L7742) explicitly reads and
   writes caller-provided prompt, JSON parameters, response and metadata
   ([lookup](../server/cache_api_handler.cpp#L36),
   [put](../server/cache_api_handler.cpp#L101)); this does not demonstrate
   automatic query or inference result caching. The key is SHA-256 of
   `prompt + params.dump()` with no namespace, delimiter or automatic tenant,
   model, generation settings or data revision
   ([key](semantic_cache.cpp#L102)). Metadata is not part of identity. Zero
   TTL selects the one-hour server default; negative effective TTL never
   expires ([put and expiry](semantic_cache.cpp#L116)). TTL does not
   invalidate after a source mutation. `query` maps RocksDB errors, malformed
   records and expiry to the same miss; callers supply arbitrary response text
   without a success/completeness marker. Cache ownership and caller-selected
   scope are therefore not evidence of fresh or complete responses.

   **Critical storage boundary:** [`clearExpired()`](semantic_cache.cpp#L252)
   iterates the *entire* chosen column family and batches deletes for expired
   semantic-looking records and malformed JSON; in the server's default CF,
   unrelated malformed/non-JSON primary data can meet that condition.
   [`clear()`](semantic_cache.cpp#L340) deletes every iterated key.
   `clearExpired` does not check the iterator or batch-write status before
   returning its count. A scan followed by an unconditional batch delete can
   also delete a same-key replacement written after the iterator observed the
   old value. The background thread is joined on destruction, but DB/CF
   lifetime remains borrowed; atomics cover counters, not scan/write
   serialization. These are source-derived risks, not an observed incident.
   See [CACHE-FUNC-01–02](ROADMAP.md#functional-cache-contracts).

2. **Enhanced inference → prefix cache → optional embedding cache.** When
   context caching and per-request `allow_caching` are enabled,
   [`processBatch`](../llm/inference_engine_enhanced.cpp#L1445) checks before
   selecting the actual model, and publishes nonempty response text after a
   cancellation recheck ([fill](../llm/inference_engine_enhanced.cpp#L1895)).
   `makeAdapterCacheKey` uses prompt, *requested* model ID and adapter ID/scale,
   but not tenant, generation settings, selected model or model/adapter
   revision ([key and hit](../llm/inference_engine_enhanced.cpp#L2024);
   [request fields](../../include/llm/llm_plugin_interface.h#L150)).
   The hit reconstructs only text, prompt token count and cache-hit flag;
   richer response fields are not restored, and `success` remains its default
   `false` ([response](../../include/llm/llm_plugin_interface.h#L252)).
   The fill gate checks nonempty text,
   not an explicit success/completeness outcome. A cancel after the recheck can
   race publication. Model registration, removal and swap change the plugin
   without a corresponding prefix-cache generation fence
   ([model lifecycle](../llm/inference_engine_enhanced.cpp#L440)).

   [`LLMPrefixCache`](../llm/llm_prefix_cache.cpp#L24) owns a mutex-protected
   map keyed by prefix; its TTL is sliding from `last_used`. For non-adapter
   requests, similarity may return a *different* key from the embedding index
   or linear scan, without model or tenant filtering
   ([lookup](../llm/llm_prefix_cache.cpp#L111)). Adapter requests suppress
   the query vector. Embeddings are stored with prefix text as metadata;
   `EmbeddingCache` is configured with dimension 1536 despite the auto-adjust
   comment, and a failed `store` is ignored
   ([construction and fill](../llm/llm_prefix_cache.cpp#L37)).
   Pattern invalidation and LRU removal erase the prefix map but do not remove
   matching embedding entries; a candidate must still exist in the prefix map,
   and stale nearest candidates can mask usable candidates. The prefix map's
   entry limit is not a byte budget. `clear()` clears both maps but does not
   fence an in-flight inference fill. `LlamaWrapper` separately constructs a
   prefix cache under its own option; construction alone does not demonstrate
   a generation-path lookup ([constructor](../llm/llama_wrapper.cpp#L501)).
   See [CACHE-FUNC-03](ROADMAP.md#functional-cache-contracts).

3. **Async job snapshots → dedicated adaptive instance, registry → status
   consumer.** [`HttpServer`](../server/http_server.cpp#L1956) constructs
   `AsyncJobApiHandler` with a query-handler executor and no supplied cache;
   the [handler](../server/async_job_api_handler.cpp#L312) accepts a shared
   cache or creates a separate instance with a process-unique L3 path and
   one-hour tier TTLs. Default tenant isolation is disabled, so the tenant
   argument alone does not namespace this instance
   ([keying](adaptive_query_cache.cpp#L652)). The worker captures shared ownership and
   writes completed, cancelled or failed snapshots keyed by job ID with
   `"async_jobs"` as the tenant argument, ignoring `put`'s outcome
   ([publication](../server/async_job_api_handler.cpp#L517)).
   The status endpoint reads the in-memory registry, not that cache
   ([status](../server/async_job_api_handler.cpp#L725)); the inspected
   handler has no cache read/recovery path. A cancelled snapshot is a terminal
   job status, not a successful query result. Registry pruning and the
   process-unique cache path do not establish restart recovery. Other hosts
   may supply a different instance; deployment activation remains unverified.

**Concurrency and admission:** `EmbeddingCache` owns an in-memory map and an
optional index/DB. `query` takes a shared lock yet writes entries and shared
statistics; `getStats()` reads the latter without that lock
([query](embedding_cache.cpp#L105),
[stats](../../include/cache/embedding_cache.h#L91)). Concurrent direct
readers can race; prefix-cache calls happen under its own mutex and do not
prove other users are safe. Indexed lookup asks for one neighbor and does not
fall back to the in-memory scan when an active index returns no usable
candidate; initialization failure does fall back. The in-memory map is not
restored from the persisted index on construction. Index insertion failure
disables the index and may follow eviction
([store](embedding_cache.cpp#L243)). No measured latency or bounded
byte-allocation claim follows from entry-count limits. See
[CACHE-FUNC-04](ROADMAP.md#functional-cache-contracts).

**Other distinct paths:** `QueryCacheManager` creates basic or adaptive caches,
but a scoped C++ reference search found only test construction, not a
production owner; the server comment is not proof of query-engine wiring. Its
adaptive path uses an empty tenant, drops supplied dependencies and calculated
TTL, and dependency invalidation is basic-only
([manager](../query/query_cache_manager.cpp#L127),
[invalidation](../query/query_cache_manager.cpp#L259),
[fill](../query/query_cache_manager.cpp#L612)). Treat it as a conditional
integration contract until an actual host is established. The optional content
deduplicator instead uses an in-memory `BoundedLRUCache` keyed by MinHash band
and first observed content ID, not the semantic or query cache
([checker](../content/deduplication_checker.cpp#L161)); its consumer checks
before ingest and registers only after storage succeeds
([check](../content/content_manager.cpp#L2750),
[registration](../content/content_manager.cpp#L3075)). Only test injection
was found in the scoped source search; eviction, TTL, delete and restart are
not proof that a duplicate decision remains current. Content identity and
deletion ownership remain in the [content roadmap](../content/ROADMAP.md).



- Verified files:
  - src/cache/adaptive_query_cache.cpp
  - src/cache/embedding_cache.cpp
  - src/cache/semantic_cache.cpp
  - src/cache/cache_replication.cpp
  - src/cache/distributed_cache_coordinator.cpp
  - src/cache/redis_cache_coordinator.cpp
  - src/cache/warmup.cpp
  - src/cache/cache_hit_rate_slo_monitor.cpp
- Verified architecture claims:
  - explicit multi-tier, isolation, coordination, and observability planes
  - bounded error behavior around distributed and warmup paths
  - dedicated cache-layer composition for query/embedding reuse