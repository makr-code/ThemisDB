---
Author: "ThemisDB Team"
Created: "2026-09-09"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/timeseries/tsstore.h; include/timeseries/ts_auto_buffer.h; include/timeseries/continuous_agg.h; include/timeseries/downsampling.h; include/timeseries/retention.h; include/storage/rocksdb_wrapper.h; src/timeseries/tsstore.cpp; src/timeseries/ts_auto_buffer.cpp; src/timeseries/continuous_agg.cpp; src/timeseries/downsampling.cpp; src/timeseries/retention.cpp; src/storage/rocksdb_wrapper.cpp; src/server/http_server.cpp; src/server/timeseries_api_handler.cpp"
---

> Exact model backend not verifiable from final document text alone.

# Architecture - Timeseries Module

<!-- Selected runtime chains source-checked: 2026-12-02; this is not build or runtime evidence -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · PHASE_6_ACCEPTANCE_CHECKLIST.md · PERFORMANCE_BASELINE.md · OPERATOR_GUIDE.md -->

## Overview

The timeseries module composes high-frequency ingest and storage behavior, compression and adaptive flush behavior, aggregation and query optimization behavior, and retention/encryption/remote-write lifecycle behavior into a bounded subsystem.

## Main Execution Planes

1. Ingest and storage plane
- timeseries API, TSStore, hypertable, and chunk storage behavior

2. Compression and query plane
- Gorilla codec, adaptive flush, query optimization, and range/downsampling behavior

3. Lifecycle and integration plane
- retention, aggregation scheduling, encryption, metrics, and remote-write behavior

## Contract areas

| Contract area | Source of contract |
|---|---|
| ingest and storage | `include/timeseries/tsstore.h`, `ts_auto_buffer.h` |
| query and aggregation | `query_optimizer.h`, `continuous_agg.h`, `downsampling.h` |
| retention and encryption | `retention.h`, `encrypted_chunk_store.h`, `ts_encrypted_key_rotation.h` |
| integrations and diagnostics | `prometheus_remote_write.h`, `timeseries_metrics.h`, `timeseries_incident_taxonomy.h` |

## Failure semantics

Error types and failure handling are component-specific. Check the return type,
documented error cases, and implementation of the operation being changed;
this architecture overview makes no blanket guarantee that every failure is
reported, retried, or recoverable.

## Source inventory checked

The following verification list is a partial inventory from the earlier
2026-09-09 review, not evidence that tests or builds passed:

- Verified files:
  - src/timeseries/timeseries.cpp
  - src/timeseries/tsstore.cpp
  - src/timeseries/gorilla.cpp
  - src/timeseries/ts_auto_buffer.cpp
  - src/timeseries/ts_auto_buffer_adaptive.cpp
  - src/timeseries/continuous_agg.cpp
  - src/timeseries/downsampling.cpp
  - src/timeseries/query_optimizer.cpp
  - src/timeseries/retention.cpp
  - src/timeseries/encrypted_chunk_store.cpp
  - src/timeseries/prometheus_remote_write.cpp
- Verified architecture claims:
  - ingest/storage + compression/query + lifecycle/integration plane split
  - explicit failure boundaries for flush, query, retention, and remote-write faults
  - module-local ownership of timeseries behavior

## Data and dependency boundaries

### Provider / consumer boundary

**Provides:** [`TSStore`](../../include/timeseries/tsstore.h) provides
point writes and range queries. When `feature_timeseries` is enabled,
[`HttpServer`](../server/http_server.cpp) creates the store and aggregate
manager and, when its dependencies are available, injects them into
[`TimeSeriesApiHandler`](../server/timeseries_api_handler.cpp). Separate
buffer handlers construct `TSAutoBuffer` instances; their existence does not
prove that every store write uses buffering.

**Consumes:** `TSStore` borrows the RocksDB and column-family handles;
`TSAutoBuffer` and an attached store have non-owning references. The owner
must order teardown around background work. Buffer acceptance is not by
itself proof of durable flush, and encryption is optional. The server passes
an `AuthMiddleware` pointer to the handler, but the inspected timeseries
handler methods do not establish per-operation caller or tenant authorization;
`TSStore` and the payload parser make no access decision.
[Tests](../../tests/timeseries/) describe cases, not a current pass.

**Target:** Specify and verify flush acknowledgment, shutdown ownership and
trusted ingress policy against actual host wiring in the
[roadmap](ROADMAP.md).

### Write, read, and identity contract

The central HTTP path is conditional, not an always-on module service:
[`HttpServer`](../server/http_server.cpp) constructs `TSStore` only when
`feature_timeseries` is enabled, then constructs
[`TimeSeriesApiHandler`](../server/timeseries_api_handler.cpp) after the auth
middleware exists. The handler's `handlePut` converts JSON `value` to
`double`, accepts `timestamp_ms` or defaults it to current Unix epoch
milliseconds, and carries optional JSON `tags` and `metadata` to
`TSStore::putDataPoint`. A successful return maps to HTTP 201; a store error
maps to HTTP 500. `handleQuery` calls `TSStore::query`, and `handleAggregate`
calls `TSStore::aggregate` directly; this HTTP aggregate endpoint is not a
refresh or registration call for a continuous aggregate.

On the standard unbuffered write path, `TSStore::putDataPoint()` creates a
fresh `rocksdb::WriteOptions` and calls `TransactionDB::Put` through its
borrowed raw database handle; batch writes similarly call `TransactionDB::Write`
with locally-created options. They do not use `RocksDBWrapper`'s shared
`write_options_` or apply `force_sync_on_write`. The handler's 201 therefore
means the selected direct write succeeded under those per-call options, not
that every acknowledged point was synchronously flushed for power-loss
durability. If a buffer is explicitly attached, success instead means queue
acceptance; see the buffer contract below. DB-level WAL policy such as
`wal_bytes_per_sync` must be configured when opening the database, and its
bootstrap gap is tracked in the [storage architecture](../storage/ARCHITECTURE.md)
and [storage roadmap](../storage/ROADMAP.md).

`DataPoint` requires non-empty `metric` and `entity`; its timestamp is signed
Unix epoch milliseconds and its only typed sample value is `double`. There is
no dedicated unit or sample-kind field, and `tags`/`metadata` are unvalidated
JSON, so unit, counter/gauge, and per-sample metadata meaning are not enforced
by the storage contract. A raw point's logical identity is
`(metric, entity, timestamp_ms)` and `putDataPoint` writes JSON at
`ts:{metric}:{entity}:{timestamp_ms}`, with the signed timestamp formatted
zero-filled to width 20 by `TSStore::makeKey`. When
`late_arrival_window_ms > 0`, `putDataPoint` updates an in-memory high
watermark keyed by `metric + ":" + entity` before buffering or RocksDB write;
a later write failure does not roll that watermark back, and restart discards
it. The default window is zero, which disables this check. Rewriting the same
raw key replaces that record. Metric
and entity are joined with literal colons in raw keys, series-watermark keys,
buffer group keys, and compressed-chunk keys; current validation rejects only
empty values, not delimiter-bearing values. The encoding is therefore not
injective for arbitrary accepted names.

`putDataPoints` with Gorilla groups by the string `metric + ":" + entity`,
sorts timestamps, and commits one `tsc:{metric}:{entity}:{first_ts}:{last_ts}`
chunk per group in a RocksDB `WriteBatch`. The chunk contains encoded
timestamps/values, decimal (unpadded) first/last timestamp strings, `count`,
and only the first point's `tags` and
`metadata`; query reconstruction assigns that metadata to every decoded point.
Queries scan `ts:` records and then `tsc:` chunks and append both result sets
before sorting by timestamp. They do not deduplicate equal logical identities
across the two encodings. Thus raw and compressed records are storage
representations, not a declared authority hierarchy, and mixed-format writes
can expose duplicates or metadata loss. The default query limit is 1,000;
HTTP accepts a caller-supplied `limit` without a visible upper-bound check;
the HTTP aggregate handler defaults to 1,000,000 and also lacks a visible
upper-bound check.

### Buffer path and publication boundary

The optional buffer route is a separate composition:
[`BufferAPIHandler`](../server/buffer_api_handler.cpp) creates and owns its
own `TSAutoBuffer`, starts it only when its `start()` is called, and its
buffered handler calls `add()`. `BufferBinaryProtocolHandler` also creates and
starts a separate buffer in its `start()` method. Source search found no
construction/registration of either handler in `HttpServer`, and no call to
`TSStore::setAutoBuffer` in `src/`; their presence does not establish that the
standard HTTP writer uses buffered compression. In the standard HTTP path,
`TSStore` therefore takes its direct raw-write branch unless another host
explicitly attaches a buffer.

`TSAutoBuffer` owns an in-memory map keyed by `metric + ":" + entity`, but
borrows `TSStore`; the store also borrows the attached buffer. `push()` or
`add()` returning success means the point was accepted into this queue, not
that the point is durably stored. A threshold flush is attempted inline but
its failure does not change `push()`/`add()`'s success result.
`flushBuffer()` keeps the points when `putDataPoints()` fails, but `push()`
does not return that flush failure to its caller. `stop()` returns `void` and
logs the count from a final flush. WAL persistence is an explicit
`persistToWAL()` call; no automatic persist/restore call was found in the
server paths examined. A failed final flush followed by destruction can
therefore discard the only queued copy. Per-buffer memory/point thresholds and
flush interval are configurable; the non-blocking `push()` memory threshold
defaults to disabled, and its current total-byte check walks all series
buffers.

### Aggregate, downsampling, and retention ownership

`HttpServer` injects a `ContinuousAggregateManager` into
`TimeSeriesApiHandler`, but the visible HTTP aggregate method computes from
`TSStore::aggregate`; the manager is used for aggregate-name reporting.
`AggregateScheduler` can call `ContinuousAggregateManager::refreshIncremental`
when a host constructs, registers, and starts it, but no production
construction/registration of that scheduler was found in `src/`. Likewise,
`DownsamplingPipeline` and the timeseries `RetentionManager` are available
components, not evidence of scheduled production work: no production caller
or registration for them was found in `src/`. Hosts may still instantiate
these APIs directly.

For an explicitly invoked continuous aggregate, the output metric is
`{source_metric}__agg_{window_ms}ms`, the output value is the window average,
and `metadata` carries `min`, `max`, `sum`, `count`, `from_ms`, and `to_ms`;
the output timestamp is the window end and the source entity is retained.
`AggConfig::entity == nullopt` produces no output in the current manager.
`ContinuousAggWatermarkStore` stores the decimal millisecond boundary under
`sys:wm:cagg:{agg_id}`. However, `refresh()` ignores each aggregate
`putDataPoint` result and treats a failed source query like an empty window.
On the initial scan, `refreshIncremental()` also advances the watermark to
`to_ms` when the query fails or returns no points. On later scans it advances
the watermark after the void `refresh()` call, and `setWatermark()` ignores
`putSystemMeta` failure. The watermark can consequently claim a range
processed without a durable materialization. It is not a transaction spanning
source scan, derived writes, and progress.

`DownsamplingPipeline` reads raw input for its first tier, then the prior
derived metric; it uses the same derived-name form. Its policy and
`metric:tier` watermarks live only in instance memory. `refreshTier()` reports
a positive sentinel for any non-empty time interval even though the delegated
`refresh()` exposes neither query nor write outcomes, so the in-memory
watermark can advance without verified output and is lost on restart. Tier
retention fields are declarations; this pipeline does not apply them.

`RetentionManager::apply()` delegates each configured metric to
`TSStore::deleteOldDataForMetric()`. That function scans only the `ts:` raw
prefix and writes deletions in one `WriteBatch`; it does not scan or remove
`tsc:` Gorilla chunks. Retention can therefore leave compressed source data
behind, while deleting raw source data can also remove the input needed to
rebuild a derived aggregate. There is no source-backed coordination between
raw retention, aggregate retention, refresh watermarks, and readers. A
retention policy is not active merely because the HTTP handler can report
configuration; `RetentionManager::startAsync()` or `apply()` must be invoked
by an owner.

These are source-derived contract gaps, not claims of measured data loss or
production exposure. Large raw scans, decoding entire Gorilla chunks without a
work meter, per-series buffer-map walks, and one unbounded retention
`WriteBatch` are source-level performance/resource risks. `QueryOptions`
supports a work meter, but the inspected HTTP query path does not set one;
request cancellation and cross-stage resource budgets are not established by
these paths.

- `TSStore` receives a non-owning RocksDB `TransactionDB` pointer and an
  optional column-family handle. Its individual-point and Gorilla batch
  formats are implemented in `tsstore.cpp`.
- With Gorilla configured, an attached `TSAutoBuffer` can accept and batch
  single-point writes. The buffer holds a non-owning pointer to `TSStore`, and
  the store keeps a non-owning pointer to the buffer. Callers must manage
  lifetimes and stop background work before destroying dependencies.
- Encryption is optional and is attached to `TSStore` through
  `EncryptedChunkStore`; key providers and audit callbacks are supplied by the
  caller.
- The module includes a payload parser for Prometheus remote-write.
  `TimeSeriesApiHandler::handlePrometheusRemoteWrite` consumes it on the
  server route; the parser itself does not establish authorization or
  transport policy.
- The server integrations above do not establish module-wide concurrency
  guarantees, MVCC behavior, or a specific locking strategy. Consult each
  component's public header and implementation for those contracts.

## Related documentation

- [Public-header architecture](../../include/timeseries/ARCHITECTURE.md)
- [Implementation guide](IMPLEMENTATION.md)
- [Operations](OPERATIONS.md) and [trust boundaries](TRUST.md)