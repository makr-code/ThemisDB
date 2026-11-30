---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Architecture - Distributed Knowledge Module

<!-- Status: evidence reconciliation | source review: 2026-11-19; no real shard-topology validation -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The distributed_knowledge module provides in-process coordination components for capability announcements, federated aggregation, retrieval merge, feedback callbacks, and distillation callbacks. It does not implement a graph store, graph synchronization protocol, peer transport, durable replication, consensus, or restart recovery.

## Provider / consumer boundary

- **Provides:** Typed aggregation, merge and feedback interfaces; for example,
  [`QueryFederation`](../query/query_federation.cpp) calls an injected
  [`FederatedRAGMerger`](../../include/distributed_knowledge/federated_rag_merger.h), and
  [`FeedbackCollector`](../prompt_engineering/feedback_collector.cpp) calls
  an injected `CrossShardFeedbackSync` when an embedding model is present.
  [`LLMPluginManager`](../llm/llm_plugin_manager.cpp) calls an injected
  `GossipAdapterPublisher` after successful LoRA load/unload. These are source
  call sites, not proof of host injection; examples of setter wiring occur in
  [`query` tests](../../tests/query/test_query_federation.cpp) and
  [`LLM` tests](../../tests/llm/test_llm_gossip_adapter_publisher.cpp).
- **Consumes:** The publisher and feedback sync accept caller-supplied callbacks;
  policy objects are injected into coordination paths. The
  [module target](CMakeLists.txt) includes governance and decision-record
  sources; its root-CMake registration is inside the enterprise-plugin block
  ([build](../../cmake/CMakeLists.txt)), while focused tests can compile
  module sources directly if the target is absent
  ([tests](../../tests/distributed_knowledge/CMakeLists.txt)).
- **Contract:** Query and feedback consumers retain shared pointers; the LLM
  manager stores a non-owning publisher pointer and copies it under a mutex
  before calling it outside the lock. The owner must coordinate lifetime and
  shutdown with in-flight calls. Capability dispatch rejects missing/rejecting
  trust policies, but the callback does not authenticate transport; feedback
  can be dropped, and merge can be partial or throw. Mutexes protect selected
  state, not the lifetime of an external callback target
  ([publisher](adapter_capability_announcement.cpp),
  [feedback](cross_shard_feedback_sync.cpp)).
- **Target:** Keep typed, composable boundaries rather than introducing a
  generic bus; establish safe publisher lifetime and failure behavior with
  the [roadmap](ROADMAP.md). Real topology, cancellation and representative
  performance evidence remain open there; mock/stress tests are not topology
  or production-performance evidence.

## Main Execution Planes

1. Capability announcement plane
- local announcements are serialized and passed to a supplied gossip callback
- inbound announcements require a configured trust policy and are dispatched only after it permits them
- the module does not authenticate the transport; `AlwaysPermitTrustPolicy` is permissive, not an authentication mechanism

2. Federation and aggregation plane
- in-memory contribution intake and round coordination
- policy/privacy checks occur in the local coordinator; submissions from non-current rounds and duplicate shard IDs are ignored

3. Retrieval merge plane
- merges already-fetched shard results using the configured strategy
- failed/timed-out shard results are skipped if another response is usable; an all-timeout set fails with an exception
- no request fan-out, deadline enforcement, retry, or version/causal guard is performed

4. Feedback and distillation plane
- callback-based feedback publication with local bounded in-memory dedup state
- distillation uses in-memory rounds and invokes registered student callbacks synchronously

## Core Contracts

| Contract | Behavior |
|---|---|
| capability contract | unknown domain names fail deserialization; inbound delivery fails closed without an explicit trust policy |
| federation contract | configured participant, round, and privacy limits are checked locally; durability and peer agreement are external |
| merge contract | deterministic local merge over supplied responses; freshness is eventual and partial results are exposed through response counts |
| feedback/distillation contract | policy/privacy checks and callback dispatch are local; no durable delivery or cross-process state is provided |

## Failure Semantics

- a missing/rejecting capability trust policy and an unsupported capability domain do not dispatch inbound announcements.
- policy/privacy violations in aggregation and distillation reject the local operation.
- failed RAG shards can produce a partial result; all supplied shards timed out produces an exception.
- feedback policy rejection is counted and dropped; publish callback exceptions are counted as skipped publishes, not delivered.
- LoRA timeout overloads do not cancel unfinished work and are not hard wall-clock deadlines.
- all coordination state and counters are process-local; restart does not recover rounds, privacy budgets, or dedup state.

The consistency descriptions below apply only to these local APIs. They do not
establish graph consistency or cross-shard convergence:

| Surface | Local consistency | Degraded/invalid outcome |
|---|---|---|
| Capability announcement | callback order only; no version arbitration | invalid domain throws; missing/rejecting trust policy throws before callback |
| LoRA aggregation | current-round intake; in-memory round updates | stale/future/duplicate submissions are ignored; insufficient participants and privacy/policy violations throw |
| RAG merge | stateless eventual read merge | partial response counts remain visible; all-timeout input throws |
| Feedback sync | eventual, deduplicated within bounded local cache | policy rejection increments a counter and drops; callback exception increments skipped-publish count |
| Distillation | in-memory causal round counter | invalid config or exhausted limits/policy gate reject; callback failures can leave delivery partial |

## Sourcecode Verification (Module: distributed_knowledge/architecture)

- Verified files:
  - src/distributed_knowledge/adapter_capability_announcement.cpp
  - src/distributed_knowledge/lora_federation_coordinator.cpp
  - src/distributed_knowledge/federated_rag_merger.cpp
  - src/distributed_knowledge/cross_shard_feedback_sync.cpp
  - src/distributed_knowledge/federated_distillation_coordinator.cpp
- Verified architecture claims:
  - explicit capability/federation/merge/sync planes
  - bounded failure semantics for policy and timeout paths
  - module-local coordination ownership for distributed knowledge workflows

## Integration Points

The source-backed call sites and their injection limits are listed above.
Feedback deduplication is bounded and process-local; it does not guarantee
serialized or durable delivery.