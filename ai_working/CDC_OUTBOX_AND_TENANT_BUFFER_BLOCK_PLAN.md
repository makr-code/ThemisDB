---
Author: "ThemisDB Team"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# CDC Outbox and Tenant Buffer Hardening Block

## Acceptance criteria

- One process owns relay publication for a bounded lease while duplicate
  relays fail closed or wait; expiry permits fenced takeover without duplicate
  feed/state publication.
- Relay crash/restart preserves either the complete publication unit or a
  retryable pending record, with legacy and malformed state handled explicitly.
- Tenant buffers preserve exact event/byte reservations, isolate retry/backoff,
  fence remove/stop against producers, and expose synchronized bounded
  completion under concurrent tenant load.
- Focused outbox and buffer/tenant-manager CTests pass in an LLM-disabled
  Windows Debug build on `F:`.

## Outbox files

- `include/cdc/outbox.h`
- `src/cdc/outbox.cpp`
- `tests/cdc/test_cdc_outbox.cpp`
- CDC CMake registration and module roadmap evidence

## Tenant buffer files

- `include/cdc/changefeed_buffer.h`
- `src/cdc/changefeed_buffer.cpp`
- `include/cdc/tenant_buffer_manager.h`
- `src/cdc/tenant_buffer_manager.cpp`
- `tests/cdc/test_cdc_changefeed_buffer.cpp`
- focused tenant-manager tests

## Verification

- Build only exact focused targets with warm sccache under
  `F:\CopilotSessionBuilds\ThemisDB`.
- Use `THEMIS_ENABLE_LLM=OFF` to isolate this CDC block from concurrent LLM work.
- Run focused CTests serially and `git diff --check`.
- Update source-owned CDC roadmap and derived diary evidence only after tests.

## Non-goals

- No exactly-once downstream sink guarantee.
- No production wrapper/compatibility layer.
- No sanitizer claim without an actual sanitizer-enabled build/run.
