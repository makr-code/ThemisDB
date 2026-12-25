---
Author: "ThemisDB Team"
Created: "2026-12-24"
Last Updated: "2026-12-24"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# CDC Strict Replay and Recovery Plan

Scope: `include/cdc/changefeed.h`, `src/cdc/changefeed.cpp`,
`tests/cdc/test_cdc_changefeed_sequence_counter.cpp`,
`tests/cdc/test_cdc_changefeed_replay_gates.cpp`, and `src/cdc/ROADMAP.md`.

Acceptance:

1. Startup fails closed on a corrupt or unreadable sequence counter.
2. A missing counter is valid only when no Changefeed event exists.
3. Replay rejects malformed keys, malformed JSON, key/sequence mismatch, and
   missing sequences before the retained low watermark boundary.
4. Iterator and storage errors expose no partial result.
5. Reopen and multiple writer instances preserve one contiguous durable
   publication order.

Validation:

- Build the exact sequence-counter, replay-gate, and CDC core focused targets.
- Run their registered CTests sequentially.
- Update the CDC roadmap only with executed evidence.
