## AI dispatcher non-vector fallback closure plan

Roadmap item: define the non-vector AI CPU fallback contract and reject
unsupported inference instead of returning an identity copy as success.

Changes:
- `ai_hardware_dispatcher.cpp`: preserve CPU vector similarity, but return a
  structured unsupported error for other CPU requests.
- Focused dispatcher tests: verify both direct and chained missing-model
  behavior, plus continued vector-similarity CPU fallback.
- Acceleration ROADMAP/README/ARCHITECTURE/API and the public Doxygen comment:
  document the fail-closed contract.

Acceptance:
- No non-vector CPU request succeeds without executing a real model backend.
- Missing/failed model paths produce `success == false` and no fabricated output.
- Existing CPU vector-similarity behavior remains tested.
