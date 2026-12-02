---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References:
  - ../../include/sharding/operational_metrics.h
  - ../../include/sharding/health_monitor.h
  - ../../include/core/production_mode.h
  - ../../src/sharding/shard_rpc_server.cpp
  - ../../tests/test_shard_mtls_enforcement.cpp
  - ../../tests/sharding/CMakeLists.txt
Related_Issue: "#7381, #7494, #8237"
Related_Milestone: DOC-WEEKLY-2026-W44
---

Exact model backend not verifiable from final document text alone.

# Sharding Operations Guide

> The checks below are operator recommendations, not guaranteed built-in commands or automatic
> remediation behavior. Signals and available actions depend on the selected components and
> deployment. **TODO:** attach deployment-specific metrics names, alert thresholds, and recovery
> procedures before using this as an operational runbook.

## Operational mission

The sharding module is responsible for safe routing, durable distributed coordination, and bounded recovery under topology churn. Operationally, it is the layer that decides whether a request is mapped to the right shard and whether the cluster remains correct while rebalancing or healing.

## Shard RPC transport security

The canonical production-mode parser is `themis::core::ProductionMode::isEnabled()`.
`THEMIS_PRODUCTION_MODE` accepts `1`, `true`, `yes`, `on`, or `production`;
`THEMIS_ENVIRONMENT` accepts `production` or `prod`. Matching is
case-insensitive. If either variable selects production, shard RPC startup
requires mTLS and client-certificate verification. Unknown values are rejected
and prevent startup rather than selecting development behavior.

For production shard RPC, configure `enable_mtls`, `tls_require_client_cert`,
`tls_cert_path`, `tls_key_path`, and `tls_ca_cert_path`. The certificate and
private key must be readable, non-empty, valid PEM credentials that match; the
CA file must contain valid certificate data. Missing or invalid credentials
make `ShardRPCServer::start()` fail. There is no plaintext fallback for an
mTLS credential error. Outside production mode, disabling mTLS remains a
development-only plaintext path.

## Raft snapshot catch-up operations

Configure `RaftShardManager::raft_snapshot_manager_resolver` only with the
durable snapshot store for the corresponding logical Raft group. The leader
streams a bounded snapshot when a follower's tracked `next_index` is at or
behind the compacted anchor, then resumes normal bounded AppendEntries from
the installed index. Configure the receiver's
`raft_snapshot_manager_resolver` and `raft_snapshot_install_handler` as a
pair. The installer must atomically restore application and 2PC state and
install the matching Raft journal boundary before returning `true`.

Keep `max_raft_snapshot_bytes`, `max_transfer_bytes`, and
`max_uncompressed_snapshot_bytes` explicit and aligned with available memory
and disk capacity. The RPC deadline must remain positive and at most five
minutes. The receiver rejects unauthenticated or unmapped peers, group/member
identity mismatches, stale terms, invalid versioned snapshot data, malformed or
out-of-order chunks, checksum failures, and size-limit violations without
acknowledging the boundary or advancing Raft progress. A failed or interrupted
stream must be retried; operators must not activate files merely because they
exist in the snapshot directory.

During recovery, select the snapshot at the durable journal's installed index
and term, not the newest file in the directory. The snapshot handler must fail
closed when application or decision-store restoration cannot complete. Do not
serve requests until journal, application, and live 2PC decision state all
agree on the same snapshot boundary.

## Multi-node release transport gate

The release build matrix requires `THEMIS_ENABLE_GRPC=ON` and
`THEMIS_REQUIRE_SHARD_GRPC=ON` for non-Minimal editions. After building, the
release lane verifies both cached settings and the generated
`proto_generated/shard_rpc.grpc.pb.h`; missing transport configuration or
stubs fail validation before packaging. The Minimal edition is excluded from
this multi-node gate.

At startup, `ShardRPCClient` rejects `inproc://` and `loopback://` endpoints in
production mode. Non-gRPC builds also fail closed for real remote endpoints;
they do not substitute the test-only in-process response path. A configured
gate is not release evidence by itself: keep DIS-04 open until a successful
release run and its artifact are reviewed.

## Primary operational signals

The most useful signals in this module are:

- routing and fallback decision counts,
- shard health transitions,
- quorum and coordinator state changes,
- 2PC terminal state transitions,
- migration progress and rollback outcomes,
- WAL replay and corruption events,
- per-shard latency, backlog, and repair activity.

The implementation surfaces these through `operational_metrics.cpp`, `prometheus_metrics.cpp`, and the health/rebalance state machinery.

## Daily operating checks

### Topology health

- verify that each shard remains mapped to its expected ownership range,
- check that node membership changes are reflected in routing state,
- confirm health transitions are consistent with failover and replacement logic.

### Quorum status

- verify the active coordinator quorum and replica set,
- confirm that lost quorum does not continue to accept writes,
- inspect any repeated failover or recovery loops for a misconfiguration.

### Transaction health

- inspect the number of in-doubt transactions,
- confirm that commit and abort outcomes are terminal and replayable,
- watch for coordinator or participant timeouts as early evidence of instability.

### 2PC participant WAL recovery

The participant reconstructs in-doubt transaction state from the complete WAL replay stream,
independently of the bounded in-memory range-serving cache. Terminal transaction state is retained
only within that bounded cache; PREPARED transactions remain tracked until their durable COMMIT or
ABORT record is replayed. Construction restores locks for recovered PREPARED transactions before
the participant can serve requests; handlers and health checks remain fail-closed if recovery is
incomplete. Recovery failure aborts construction, so the instance cannot report ready.

Participant statistics expose `recovery_complete` and `wal_recovery_status`. The latter preserves
the canonical WALStorage startup result as `complete` or `truncated_tail`; a truncated final record
is discarded only after the valid prefix has been replayed. Corruption, timeout, I/O, or replay
callback failure prevents WAL manager construction and must be treated as a startup failure, not as
an empty successful recovery.

The standalone 2PC coordinator throws from `recoverInDoubtTransactions()` when the durability check,
WAL reconstruction, or participant identity validation fails. It records `recovery_status=failed`
and `recovery_failed=true` in coordinator statistics, retains malformed non-final transactions in
the `FAILED` state, and rejects new commits until recovery is explicitly rerun successfully. A
completed pass with unresolved work reports `recovery_status=blocked` and also rejects new commits.
A returned resolved count of zero means only that no transaction completed in that pass; callers
must also inspect the unresolved transaction snapshot and handle exceptions as a readiness failure.
Commit attempts are rejected while recovery is running, blocked, or failed. The coordinator builds
its recovery state from the ordered WALStorage replay callback, before `WALManager` trims its bounded
range-serving cache. `wal_recovery_status` preserves the canonical startup scan result, including
`truncated_tail`; strict corruption, checksum/sequence errors, unsupported coordinator record types,
or replay failure prevent construction.

### CrossShard 2PC coordinator recovery

`CrossShardTransactionCoordinator` retains its public prepare/commit/abort lifecycle, but 2PC
participant dispatch, decision WAL, endpoint restoration, and phase-two replay belong to the
canonical `TwoPhaseCommitCoordinator`. When persistence is enabled, verify the canonical
`<data_dir>/2pc-coordinator-wal` path and require successful canonical recovery before enabling
the facade. A failed COMMIT acknowledgement is an in-doubt COMMIT, never an instruction to issue
ABORT.

An unresolved transaction found only in the older CrossShard WAL/snapshot format has no safe
decision mapping and causes CrossShard startup recovery to fail closed. Do not delete, replay, or
rewrite those records as a workaround; preserve the data and escalate for a reviewed recovery
procedure. This behavior is a migration guard, not a general cross-coordinator WAL conversion.
The optional in-process RPC response handler is test-only and applies only to explicit inproc or
loopback endpoints; production participant endpoints continue through the configured RPC
transport.

### Migration and repair health

- confirm the rebalancer is not blocking indefinitely,
- verify that migration conflict and rollback states are being resolved on time,
- review progress metrics to ensure the system does not drift into long partial-migration states.

### Stream transfer retry behavior (DIS-14)

`StreamTransferTask` schedules work on a process-wide pool of four workers; retry
delays are timer-queued and do not occupy a worker. A failed chunk write is
retried up to `StreamSessionConfig::max_retries` (values above eight are capped),
with exponential delay starting at `retry_delay_ms` and capped at five seconds.
The overall task deadline is `timeout_ms` from `start()` (`0` selects
`DEFAULT_TIMEOUT_MS`); retries are not scheduled past that deadline. `abort()`
is terminal even before `start()`, cancels queued steps, and waits for an active
file operation to return. A successful final chunk commits task completion
without an additional scheduled poll.
`StreamFileProgress::retry_count` reports additional attempts scheduled after
initial failures.

This contract describes the current local staging writer in
`StreamTransferTask::sendChunk`; it does not establish a network transport or
remote shard transfer. The registered DIS-14 test covers local staging failures
and bounded process thread growth; platform-specific release evidence remains
separate.

For DIS-03 staging, provision a dedicated RocksDB directory on durable storage
and explicit X.509 transfer bindings on the target. Register the trusted
assignment before PREPARE; a certificate alone does not grant transfer access.
Provide a current-assignment check that rejects old epochs. Never reuse a
staging directory as the live database.

After an interrupted stream, reissue PREPARE with the same manifest and
immutable export. Resume from the returned checkpoint, not a local byte count.
The bounded snapshot materializer is process-local: retain its export for
retries, and acquire a fresh migration assignment and ID if it is lost. Do
not rebuild an export under the old ID. Explicit abort retires the ID and
removes staged chunks logically;
RocksDB compaction controls when disk space is reclaimed. Verification means
that staged bytes match the source manifest, not that routing moved. While
fenced cutover is unconfigured, leave the source authoritative. Do not retry
or roll back an uncertain ownership decision until the authority is consulted.

## Recommended diagnostics sequence

When a sharding incident occurs, use this order:

1. check route status and topology validity,
2. inspect quorum and health transitions,
3. inspect transaction states and WAL diagnostics,
4. inspect migration, repair, and rebalance progress,
5. decide whether the issue is a configuration bug, a transient dependency failure, or a correctness violation.

This sequence keeps the investigation anchored in the layer that failed rather than in the downstream symptom.

## Good operating practice

- keep route topology and health decisions visible,
- return explicit error outcomes for failed writes and migrations,
- treat `QUORUM_LOST`, `WAL_CORRUPTION`, and `COORDINATOR_FAILURE` as operator- and safety-critical events,
- do not hide migration faults behind generic retry loops,
- maintain recovery checkpoints and logs sufficient to reconstruct the last safe shard state.

## Change management guidance

Any change involving route selection, consensus logic, migration, or WAL durability should be treated as a release-critical change. These are not isolated implementation details; they affect the correctness and safety of the distributed system.

## Summary

The sharding module is operationally healthy when topology, quorum, transaction, and migration state all remain explicit, bounded, and observable. In practice, the best operations discipline is to treat these as safety signals and act quickly when they drift away from the contract.
