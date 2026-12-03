---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# CHIMERA production-use boundary

**Purpose / audience:** make clear that CHIMERA is a database benchmark and focused-test harness, not a deployable ThemisDB product module. There is no CHIMERA production-readiness claim or release gate.

## Product boundary

`THEMIS_BUILD_CHIMERA` supplies sources to opt-in focused tests only. Benchmark executables are separately controlled by `THEMIS_BUILD_BENCHMARKS`. Neither option may add CHIMERA code to product targets or be enabled in the product release presets.

If a future request proposes using a CHIMERA adapter at runtime, treat that as a new product/API decision. It requires explicit scope approval, a supported backend contract, ownership/lifecycle design, security review, and its own module roadmap before implementation; this document does not approve such use.

## Benchmark evidence limits

In-process adapter operations and local router/merge stubs are not external database measurements, deployment evidence, or product release gates. Any live backend run must document its driver, credentials handling, workload, and environment without implying runtime support by ThemisDB.

## References

`CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `benchmarks/CMakeLists.txt`, `include/chimera/*.hpp`, `src/chimera/*.cpp`, [`SECURITY.md`](SECURITY.md), [`ARCHITECTURE.md`](ARCHITECTURE.md).

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
