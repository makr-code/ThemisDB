# CDC incremental-view replay contract plan

## Scope

- `include/cdc/cdc_materialized_view.h`
- `src/cdc/cdc_materialized_view.cpp`
- focused CDC materialized-view tests
- CDC/outbox event-shape integration only where required
- `src/cdc/ROADMAP.md`

## Acceptance criteria

- Public apply APIs return a typed, `[[nodiscard]]` result.
- Invalid collection keys, event sequences, redacted rows, missing snapshots,
  malformed JSON, non-object JSON and empty rows fail closed without advancing
  the in-memory replay checkpoint or changing view state.
- PUT/DELETE image requirements, HTTP metadata collection resolution, outbox
  metadata resolution and transaction marker behavior are explicit.
- Duplicate and out-of-order delivery are rejected.
- Batch validation is atomic with respect to the maintainer checkpoint and views.
- A durable host checkpoint is documented as separate from event-count and
  last-update diagnostics.
- Focused tests use sequence-bearing shapes matching current HTTP and outbox
  producers rather than success-shaped malformed-input fallbacks.

## Verification

- Build only the affected CDC materialized-view, outbox and analytics incremental
  view targets in `F:\CopilotSessionBuilds\ThemisDB`.
- Run the corresponding focused CTests.
- Record exact evidence in `src/cdc/ROADMAP.md`.

## Guardrails

- Do not edit WebSocket or tenant-buffer implementation files.
- Do not add compatibility wrappers or legacy fallback APIs.
