---
Author: "ThemisDB Team"
Created: "2026-11-18"
Last Updated: "2026-12-29"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "src/ai_working/README.md; src/ai_working/ARCHITECTURE.md; src/ai_working/ROADMAP.md; scripts/ai-working-compact.py; scripts/archive_ai_working.py; .github/workflows/maintenance-ai-working.yml"
---

> Exact model backend not verifiable from final document text alone.

# ai_working — Developer LLM Wiki

This page is secondary coding context. The module has no C++ runtime, public
headers, or build target. Its executable surfaces are repository
artifact-maintenance scripts, a Python compactor benchmark, and their supporting tooling. The module
[README](../../src/ai_working/README.md),
[architecture](../../src/ai_working/ARCHITECTURE.md),
[roadmap](../../src/ai_working/ROADMAP.md), and
[audit](../../src/ai_working/AUDIT.md) are the detailed documentation sources.

## Artifact authority and lifecycle

- Root `ai_working/` files are working artifacts and historical evidence unless
  active governance explicitly promotes them. Generated compact pages are
  non-normative; repository source-of-truth documents remain authoritative.
- `scripts/ai-working-compact.py` groups eligible top-level files by
  filename-derived topic. It inlines at most 15 files up to 12 KiB each and
  extracts headings for other inputs. A versioned manifest snapshots active
  source paths, metadata, and content hashes after selected operations.
  It is non-normative, is not an archive history, and can become stale after
  external changes. See the [README](../../src/ai_working/README.md) for
  scope, lifecycle ordering, symlink restrictions, and recovery.
- The successful run summary reports actual compaction, archive, and removal
  transitions with source paths and hashes, destinations, non-normative
  authority, and pending review. It is overwritten per run, not a history;
  dry-run writes no report and failures may leave unreported partial changes.
- Default archive/cleanup thresholds are 90 and 365 days. `--dry-run` previews
  compaction, archive, and cleanup operations without writing. `--all` cleanup
  can immediately delete newly archived files under the existing age policy;
  dry-run does not simulate that post-archive state.
- Unreadable compaction input fails with a source path rather than silently
  omitting content. Archive collisions use a unique suffix instead of
  overwriting existing entries.
- `scripts/archive_ai_working.py --archive-stale` selects all unprotected
  top-level Markdown files under `src/ai_working/`; it does not determine
  semantic staleness. Its `--check-freshness` check is structural: required
  file presence, one placeholder pattern, and minimum size. Missing or
  unreadable docs fail; placeholder and short-content findings are advisory
  unless `--strict` has maintainer-approved rule-bound calibration. No
  calibration is currently approved. JSON reports observed paths and hashes,
  lifecycle, source authority and unknown document review states; it never
  infers human approval from content. See the README for calibration evidence.
  It does not check links, dates, or factual currency.

## Operations and failure boundaries

- `.github/workflows/maintenance-ai-working.yml` runs compaction, archival,
  and the non-strict document check. Each non-fast-forward push loop is bounded
  to three total attempts. Only the compaction job treats protected-branch
  push refusal as a warning/skip; this is not successful publication.
  Workflow logs and reports are retained for 14 days.
- [Workflow run #89](https://github.com/makr-code/ThemisDB/actions/runs/44165966484)
  on `develop` completed successfully on 2026-11-17. Compaction, archive, and
  freshness steps passed with no commit to create; wiki sync was skipped. This
  is not evidence of semantic freshness, secret scanning, or wiki publication.
- The wiki health file generated on 2026-12-28 reports 9,770 sources and a
  delta of 49 added, 7 removed, and 241 changed. It is not module runtime or
  release-status evidence.
- An incremental sync validated locally on 2026-11-18 with zero findings but
  reported 3 added, 12 removed, and more than 1,100 changed sources across the repository.
  Its broad generated inventory refresh was not retained.
- Invalid capability/trust/configuration runtime states, runtime fallback,
  and recovery do not apply because this module has no application runtime.

## Tests and performance evidence

- Run the focused Python tests with
  `python -m unittest discover -s tests/ai_working -p 'test_*.py'`. Tests
  cover selected manifest, lifecycle, path-safety, and existing compactor cases.
  They are not registered with CTest and do not cover all interruption behavior.
- The [script-only benchmark](../../benchmarks/ai_working/README.md) measures
  compaction on synthetic 1,000- and 10,000-artifact corpora and compares p95
  against a supplied compatible baseline. No reviewed baseline or automated CI
  gate exists; this is not evidence of discovery quality.

For code or status decisions, follow the source priority in
[documentation governance](../../DOCUMENTATION_GOVERNANCE.md); this wiki page
does not redefine module or release status.
