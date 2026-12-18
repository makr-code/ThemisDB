# Training DB Authorization Plan

- **Roadmap item:** `src/training/ROADMAP.md` Wave 2.5-1, first P0 task:
  require an explicit caller/policy decision before DB-backed training reads.
- **Production change:** add a training collection-read access context, require it
  for `IncrementalLoRATrainer` database construction, and fail closed before
  AQL execution when policy is missing, malformed, denied, or throws.
- **Integration:** thread the context through DB-backed `TrainingPipeline`;
  preserve the no-engine offline constructor as an explicit offline-only path.
- **Focused tests:** missing policy, denied policy, throwing policy, allowed
  policy, and unauthorized selected-sample reads with zero samples trained.
- **Documentation:** synchronize module `ROADMAP.md`, `ARCHITECTURE.md`,
  `README.md`, and `API.md`.
- **Acceptance:** no query/read on denied or missing policy; allowed DB tests
  pass; existing offline tests remain on the no-engine path.
- **Verification:** build only the two focused training DB targets, then run
  their CTest registrations.
