<!-- Status: current | validated: 2026-12-29 -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot | Human_Review: false | Human_Author: unknown -->
<!-- Exact model backend not verifiable from final document text alone. -->

# benchmarks/ai_working

`benchmark_compact.py` measures the real `scripts/ai-working-compact.py --compact`
operation on synthetic, isolated root `ai_working/` corpora. It requires Python
3 on Linux or macOS; there is no CMake or CTest target.

```bash
python benchmarks/ai_working/benchmark_compact.py --runner 'dedicated-host-storage-id' --output baseline.json
python benchmarks/ai_working/benchmark_compact.py --runner 'dedicated-host-storage-id' --baseline baseline.json --output current.json
```

Keep the baseline and subsequent JSON reports as durable, reviewed benchmark
artifacts outside the synthetic corpus. The runner identifier must uniquely
identify the same controlled machine and temporary-storage setup; do not reuse
it for different hosts, containers, or storage. Comparisons also require the
same OS, kernel release, architecture, Python version, workload version,
benchmark source fingerprint, corpus histogram and run count. The compactor
fingerprint is recorded but may differ so changes to the compactor can be
compared. Missing, malformed, or incompatible comparison data in baselines
fail; comparison returns exit 1 if either corpus p95 exceeds its baseline by
more than 15%, and 2 for input or execution errors. The first run creates a
candidate baseline, not a regression pass. Supplying `--baseline` is required
to enforce the limit; no automated CI gate or reviewed baseline is supplied.
Do not overwrite the baseline with the current report.

The deterministic corpus uses 512-, 4,096- and 16,384-byte Markdown files in
four topics, with fixed content and modification times. Corpus generation and
one warmup compaction are outside the measurement. Each of the default 20
measured runs executes compaction and manifest generation in a fresh Python
process against the warmed corpus and verifies the completed inventory. JSON
records the histogram and total bytes, runner and environment, benchmark and
compactor source SHA-256 fingerprints, all wall-clock
samples, median p50, nearest-rank p95, and the maximum per-process peak RSS in
bytes (`getrusage`, including Python process overhead). The timed interval
excludes process startup, fixture creation, and inventory verification.
`--runs` can be reduced for smoke tests, but reports with different run counts
cannot be compared. OS caches are warm, and CPU contention, filesystem,
thermal state, and virtualization can still affect results. This measures
compaction, not search quality, cold-start latency, archival, or semantic
freshness; production artifact distributions may differ.
