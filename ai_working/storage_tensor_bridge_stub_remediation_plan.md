# Storage Tensor Bridge Stub Remediation Plan

## Scope

- `src/storage/ggml_tensor_bridge.cpp`
- Audit `src/storage/tensor_compaction_filter.cpp` for a real-path blocker
- Public GGML bridge header and direct test call sites
- Existing storage module documentation (`ROADMAP.md`, `ARCHITECTURE.md`,
  `README.md`, `API.md`)

## Acceptance checks

1. No fake GGML tensor pointer or placeholder type ID can report success when
   a real allocation/registration backend is unavailable.
2. The allocator injection callback receives tensor values so injected
   production backends can allocate and populate real GGML tensors.
3. Tensor compaction remains unchanged because its default
   `TensorTrainDecomposer` is already the real production path; its existing
   injection gate is not a simulated fallback.
4. Focused tests cover unavailable and injected GGML backends.
5. Existing backup and index work in the shared worktree remains untouched.

## Verification

- Configure with the smallest existing test-enabled preset/build directory.
- Build the focused storage/tensor test targets.
- Run only the corresponding CTest tests, then report any unrelated blockers.
