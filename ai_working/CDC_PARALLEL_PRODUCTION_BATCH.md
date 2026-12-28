---
Author: "ThemisDB Team"
Created: "2026-12-27"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# CDC Parallel Production Batch

## Streams

1. **Kafka host lifecycle:** wire one configured KafkaCDCProducer into the
   production host, require explicit enable/configuration, start/stop it with
   the server lifecycle, and fail startup on invalid configured transport state.
2. **CDC real-cost benchmarks:** run and, where needed, harden the three CDC
   benchmark targets around real RocksDB for record/list/outbox/consumer costs.
3. **DLQ/outbox feature alignment:** make CDC enable/disable and DLQ/outbox
   behavior explicit across buffer/config/transport paths, with bounded
   fail-closed semantics and no compatibility fallback.

## Acceptance

- Kafka: no production path constructs multiple CDC Kafka producers; host
  lifecycle owns start/stop and restart checkpoint identity.
- Benchmarks: exact targets build; representative small runs retain workload,
  hardware/build metadata and p50/p95/p99 or throughput evidence separately
  from declared gates.
- DLQ/outbox: disabled CDC staging cannot create orphaned records; enabled
  failure paths retain one durable owner or report explicit failure.
- Focused CTests/builds run on `F:` with warm cache; no unrelated source edits.

## Verification

- Use isolated build trees and exact targets.
- Run focused CTests/benchmarks only.
- Record every external blocker; do not modify roadmap/diary in subagents.

## Benchmark completion plan

1. Configure an isolated `THEMIS_BUILD_BENCHMARKS=ON` tree with CDC storage
   dependencies but LLM/GPU paths disabled.
2. Build only `bench_cdc_pipeline`, `bench_cdc_delivery_gates`, and
   `bench_changefeed_throughput`.
3. Run the three real-RocksDB CTest registrations with `0.05s` smoke time and
   JSON output; keep synthetic/simulated WAN cases out of acceptance evidence.
4. Fix source, registration, cleanup, or measurement defects directly; do not
   add proxy benchmarks or compatibility aliases.
5. Record exact hardware/build/workload context in benchmark output and update
   `benchmarks/cdc/README.md` only after the runs succeed.
