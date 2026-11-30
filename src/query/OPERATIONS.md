---
Author: "ThemisDB Contributors"
Created: "2026-10-21"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Query Module Operations Guide

## Role in operations

The Query module is a runtime-critical component in ThemisDB. It mediates the path from incoming queries to execution decisions, result streaming, and cache reuse. Its operational health directly affects latency, throughput, planner stability, and the reliability of distributed workloads.

## Core operational surfaces

The main operational surfaces are:

- parser health and syntax acceptance,
- optimizer decision correctness,
- execution timeout and cancellation,
- cache hit and invalidation behavior,
- distributed fetch and merge health,
- continuous query loop management.

## Health signals to watch

When operating the Query module, the most useful signals are:

- query latency by plan type and workload class,
- planner cost estimate drift,
- exact semantic cache hit rate,
- memory pressure from cached results,
- timeout and retry counts for federated paths,
- cancellation rate and query completion distribution.

A sustained drop in cache efficiency or a spike in timeout/retry counts is usually more informative than a single large query latency outlier.

## Operational configuration considerations

The query runtime is expected to be tuned with explicit configuration and bounded limits. The relevant knobs include:

- query result size and memory limits,
- cache entry caps and expiry behavior,
- timeout and cancellation deadlines,
- replication and federation retry policy,
- query planner and workload detection thresholds.

These are not optional settings for comfort. They are part of the module's bounded execution contract.

## Vectorized LIMIT and memory budget

`VectorizedExecutionEngine` accepts a pull-based row source. For plans containing
only row-preserving operators, an unsorted `LIMIT` requests no more source rows
than needed. A final `SORT + LIMIT` scans all source rows and retains the global
top K in a bounded heap; aggregates and sorts must consume their full input
before the final limit can be applied. The `execute(rows, ...)` overload still
receives caller-materialized input and cannot reduce that caller-side memory.

The engine's `Config::max_memory_bytes` (512 MiB by default; zero disables the
limit) caps an estimate of executor working memory and returns
`ERR_QUERY_MEMORY_LIMIT_EXCEEDED` when exceeded. The estimate includes each
returned source batch, but excludes caller-owned input and callback-private
temporary allocations, so callbacks must bound their own allocations.
Cancellation is checked between batches; a blocking callback must implement
its own cancellation.

`benchmarks/query/bench_query_limit_scaling.cpp` measures the pull-source
facade with synthetic rows at 100,000 and 10,000,000 available rows. It does
not measure a persisted storage scan or establish representative-hardware
performance compliance.

## Normal operating posture

A healthy query engine should exhibit the following:

- parse failures are isolated and actionable,
- exact cache hits are consistent with workload repetition,
- semantic cache decisions remain explainable and safe,
- planner choices remain consistent under steady workloads,
- distributed execution failures are visible and observable,
- cancellations and overloads are surfaced explicitly rather than hidden.

## Failure-aware operations

When a runtime degradation appears:

1. isolate whether the issue is local or distributed,
2. inspect cache metrics before changing optimizer logic,
3. verify timeout and cancellation behavior before assuming data correctness issues,
4. compare the failing workload to the expected planner path,
5. confirm whether the observed issue is due to a recent change in query semantics or execution policy.

## Rollback and containment

If a degradation is severe enough to place correctness or availability at risk:

- disable the most recent cache or planner change first,
- reduce query concurrency or isolate the affected federation domain,
- validate the rollback path with a focused reproducer,
- keep logs and query traces so the cause can be accounted for before re-enabling the feature.

## Escalation criteria

Operators should escalate to engineering ownership if:

- hit rate or latency regressions remain unexplained,
- distributed query results appear partial or inconsistent,
- a change in planner behavior is not isolated to a single workload,
- a production query path is no longer safely bounded by time or memory.

The Query module is a central runtime boundary. It deserves the same operational discipline as the scheduler, storage, or network paths it depends on.
