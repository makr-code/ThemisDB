# ai_working Module

<!-- Status: current | validated: 2026-11-18 -->
<!-- Links: ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot | Human_Review: false | Human_Author: unknown -->
<!-- Exact model backend not verifiable from final document text alone. -->

## Module Purpose

The `ai_working` module is the designated context and working-artifact container for AI agent planning and execution activities within ThemisDB. It provides a governed location for AI-generated planning documents, gap analysis artifacts, wave execution reports, and agent collaboration materials produced during active development cycles.

## Scope

In scope:
- AI agent working documents and execution plans
- Wave execution status reports and completion summaries
- Cross-module gap analysis and action packets produced by AI agents
- Agent collaboration artifacts and design review facilitation documents

Out of scope:
- Runtime C++ source code implementation (no production code in this module)
- Module-internal API headers
- C++ test or benchmark executables

## Module Layout

| Path | Role |
|---|---|
| `ai_working/` (root) | AI working artifacts, wave plans, execution reports |
| `src/ai_working/` | Module governance documentation |
| `tests/ai_working/` | Standard-library Python tests; no C++ tests or CTest target |
| `benchmarks/ai_working/` | Script-only compactor benchmark and runner instructions; no CMake target |

## Developer Quickstart

There is no C++ module target to build or run. The available governance commands are:

```bash
python scripts/archive_ai_working.py --check-freshness
python scripts/archive_ai_working.py --check-freshness --report-json /tmp/ai-working-report.json
python scripts/archive_ai_working.py --archive-stale --dry-run
python -m unittest discover -s tests/ai_working -p 'test_*.py'
python scripts/ai-working-compact.py --all --dry-run --repo-root .
```

`--check-freshness` checks nine required module documents for presence, a placeholder pattern, and minimum content length; it does not validate factual currency. Missing or unreadable documents fail; placeholder matches and documents shorter than 200 non-whitespace characters are advisory by default. Its optional JSON report records each path, observed SHA-256, lifecycle and source authority; missing/unreadable provenance and document review state are unknown. The report itself is non-normative and human-review-pending; document text is never proof of approval.

`--strict --calibration PATH` fails closed unless the evidence is valid for the current tool version and rule fingerprint and its exact SHA-256 is in the script's maintainer-reviewed `APPROVED_CALIBRATION_SHA256` set. No evidence is currently approved. Evidence is JSON with exactly `tool_version`, `rules_sha256` (from `_rules_sha256()`), positive integer `sample_size`, integer `false_positives` between zero and sample size, and nonempty `review_reference`. Maintainers must review the sample, false-positive rate, methodology and approval reference before adding its hash via normal code review; this tool does not verify the review independently. A changed rule, tool version or evidence requires renewed review. Rejected calibration is an error, not a heuristic gate.

Review `--archive-stale --dry-run` output before running without `--dry-run`: it archives every unprotected top-level Markdown file in `src/ai_working/`, regardless of age or semantic status.

The root `ai_working/` documents are a separate working-artifact area, not module source or runtime data. `scripts/ai-working-compact.py --all` compacts eligible root files, archives files older than the configured cutoff (90 days by default), and removes empty root files and old archive entries (older than 365 days by default). Use `--dry-run` to preview these operations. Compacted pages are explicitly non-normative; unreadable inputs fail the command instead of being silently omitted. Archive name collisions receive a unique suffix.

Every successful non-dry-run invocation writes `ai_working/compact/MANIFEST.json`, a non-normative schema-version 1 **point-in-time snapshot** of eligible, unpinned top-level `.md`, `.txt`, `.json`, `.yml`, and `.yaml` sources. `generated_at` is the UTC snapshot time; `status` is `complete` or `updating`. Sorted `sources` records contain repository-relative `path`, filename-derived `topic`, SHA-256 `sha256` of the source bytes, `size_bytes` from the same read, UTC `source_mtime`, and `lifecycle_state: "active"`. Generated files, pinned files, archives, and other extensions are outside the inventory; this is not an archive history or an assertion of authority. Canonical repository sources remain authoritative.

`--all` writes compact pages first, then archives and cleans, and snapshots the remaining active sources **after** both operations; pages may therefore describe pre-archive inputs. Standalone `--archive` and `--cleanup` also refresh the snapshot, but do not regenerate pages. Under the existing cleanup policy, `--all` can immediately delete a newly archived file if its source mtime is older than the cleanup cutoff; removal is logged. Dry-run makes no changes and previews each phase against the current filesystem, not a simulated post-archive filesystem, so it will not show such post-archive deletions.

The existing `compact/COMPACT_RUN_SUMMARY.json` records actual transitions for a successful run: each changed compact page's input paths and SHA-256 hashes, and each archived or removed file's source path and hash, states and destination (including collision suffixes). Compaction leaves sources active. The summary is non-normative and human-review-pending, overwritten on the next successful run, and not a history ledger. A failed or interrupted run may leave partial changes without a new summary; dry-run writes no summary and makes no transition claims. Hashes describe bytes read by the process, not review or semantic freshness; use exclusive access.

Before mutations, an existing manifest must validate or the command fails without replacing it. The tool atomically writes an empty `updating` marker before work and a `complete` snapshot after success; if interrupted or a phase fails, treat `updating` as invalid and rerun after resolving the error. A snapshot can become stale after subsequent external file changes. Run with exclusive access to the working tree: path checks reject symlinks in managed paths, but are not a defense against concurrent filesystem replacement. Compaction reads all pages before writing them, but writes and lifecycle actions are not transactional; review any partial output after failure. Cleanup is destructive for old archive files and empty active files; preview and back up as appropriate. Manifest hashes and archives are not secret redaction, and changed artifacts still require secret review.

Each maintenance-workflow push loop makes at most three attempts for non-fast-forward conflicts and records its run log and freshness report as a 14-day artifact. The compaction job reports a protected-branch push refusal as a warning and skips it; the separate wiki-sync job does not use that skip policy. A successful maintenance job therefore does not prove that generated changes were pushed. The module has no C++ runtime, public API, invalid-input runtime behavior, fallback, or recovery loop; those concepts do not apply here.

## Known Limitations

- This module contains no C++ implementation; all content is documentation and planning artifacts.
- The module archive helper moves non-protected top-level Markdown files to `docs/ARCHIVED/ai-working-history/`; it does not determine whether they are superseded.
- The module has no release-critical runtime behavior.
- Focused Python tests cover selected manifest, lifecycle and safety cases; they do not establish complete interruption, concurrency, or performance coverage.

## Related Documentation

- [ARCHITECTURE.md](ARCHITECTURE.md) — structural overview and context
- [ROADMAP.md](ROADMAP.md) — planned and completed work
- [FUTURE_ENHANCEMENTS.md](FUTURE_ENHANCEMENTS.md) — extension areas
- [CHANGELOG.md](CHANGELOG.md) — governance change history
- [AUDIT.md](AUDIT.md) — compliance and audit findings
- [SECURITY.md](SECURITY.md) — security considerations
