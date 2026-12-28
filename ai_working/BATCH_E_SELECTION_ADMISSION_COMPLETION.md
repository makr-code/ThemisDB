---
Status: active
Owner: ThemisDB Team
---

# Batch E selection and admission implementation checkpoint

## Acceptance checks (not release-qualified)

The checks below describe the intended consolidation contract. This checkpoint
is not completion evidence; each item requires the named build/CTest evidence
and retained runtime qualification record before any roadmap acceptance.

1. Profile selection is deterministic, owns one exact registered plugin runtime,
   and only uses the profile's explicitly named fallback.
2. Scheduler submission rejects missing, stale, incompatible or over-budget
   plans before queue insertion; queued requests are grouped only across exactly
   compatible execution plans.
3. Exact tokenizer counts include prompt and system prompt, and the reserved
   prompt/output budget cannot exceed the authorized plan.
4. OpenAI responses preserve the telemetry envelope and expose the complete
   allowlisted selection/placement decision metadata.
5. Focused router, scheduler and OpenAI tests pass in a production build.

