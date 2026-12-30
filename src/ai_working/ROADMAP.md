# ROADMAP — ai_working Module

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: current | validated: 2026-11-18 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot | Human_Review: false | Human_Author: unknown -->
<!-- Exact model backend not verifiable from final document text alone. -->

## Current Status

`ai_working` is a documentation and working-artifact governance area, not a runtime module. There are no implementation files under `src/ai_working/`, public headers under `include/ai_working/`, or C++ test target under `tests/ai_working/`. Standard-library Python tests cover selected compactor safety and manifest cases; a script-only compactor benchmark exists under `benchmarks/ai_working/`. Do not infer product runtime maturity, API readiness, or performance from this module.

| Area | Verified state | Planning maturity* |
|---|---|---:|
| Runtime/API | No C++ runtime, public API, or module build target | N/A |
| Artifact lifecycle | Separate root `ai_working/` compaction/rotation and `src/ai_working/` archive flows | 2/5 |
| Governance check | `scripts/archive_ai_working.py --check-freshness` checks nine required docs for presence, one placeholder pattern, and minimum size; it does not check factual freshness | 2/5 |
| Tests | Focused Python tests include selected lifecycle, manifest and structural-check failure cases; no C++ target or CTest registration | 1/5 |
| Benchmarks | Script-only compactor benchmark and conditional baseline comparison; no reviewed baseline | 1/5 |
| Security evidence | Secret scanning exists at repository level, but this module's maintenance workflow does not itself establish scan coverage for these artifacts | 1/5 |

*\*Planning maturity is a qualitative 0–5 checklist (0 = no evidence, 5 = repeatable measured controls), not an audit or compliance score. Ratings describe available evidence only.*

The root artifact compactor groups eligible files by filename-derived topic, orders them by modification time, writes compact Markdown and an index, and applies age-based archive/cleanup operations (`scripts/ai-working-compact.py`). A versioned manifest snapshots active source paths, metadata and content hashes after selected operations; it is not authoritative, an archive history, or complete content-hash lineage for individual pages. For `--all`, pages are generated before archive/cleanup but the snapshot reflects the active files afterwards. It limits inline content to 15 files of at most 12 KiB each; other content is represented by heading extraction. Read failures terminate the command, and generated pages explicitly disclaim source-of-truth status. Archive collisions use a unique suffix rather than replacing an existing entry. Separately, `scripts/archive_ai_working.py --archive-stale` selects every unprotected top-level Markdown file in `src/ai_working/`; the name does not imply semantic stale detection.

### Operational evidence and execution history

| Evidence | Observed result | Boundary |
|---|---|---|
| [Maintenance workflow run #89](https://github.com/makr-code/ThemisDB/actions/runs/44165966484), `develop`, revision `11ea223d`, 2026-11-17 | Compaction, archive, and required-document check steps succeeded; no generated changes were committed | The wiki-sync job was skipped on this push. Success is not semantic freshness, secret-scan coverage, or proof that generated changes were pushed. Workflow artifact retention is 14 days. |
| `ai_context/developer_llm_wiki/WIKI_STATUS.json`, generated 2026-12-28 09:43 UTC | Incremental snapshot: 9,770 sources; 49 added, 7 removed, 241 changed | Wiki health/delta metadata only; it does not report ai_working runtime or release status. |
| Focused local test suite | Standard-library tests cover manifest and selected lifecycle and structural-check failure cases | No exhaustive interruption or performance test. |

The push paths for the maintenance workflow do not include `src/ai_working/**` or `scripts/archive_ai_working.py`; this documentation change's compactor-script path does trigger the workflow, while other module-document changes rely on schedule/manual execution or another watched path. Missing/unreadable docs fail; placeholder and short-content findings are advisory unless maintainers approve rule-bound calibration for strict mode. No C++ invalid-input, degraded runtime, capability/trust configuration, fallback, or recovery semantics exist for this module. Each workflow push loop is bounded to three total attempts on non-fast-forward; only the compaction job treats protected-branch refusal as a warning/skip.

### Research and gap analysis

The research supports strengthening source traceability, evaluation, and lifecycle controls; it does not justify adding an application runtime or LLM summarizer to this documentation-only module:

- The RAG evaluation survey separates retrieval, generation, and additional requirements, while RAGAS proposes reference-free metrics across retrieval and generated-answer behavior. These are useful design precedents if artifact discovery or generated answers are introduced, but are not direct benchmarks for the current file compactor, which does not implement a RAG pipeline ([Yu et al., 2024](https://arxiv.org/abs/2405.07437); [Es et al., 2023, revised 2025](https://arxiv.org/abs/2309.15217)).
- NIST's Generative AI Profile recommends lifecycle risk management; OWASP's 2025 LLM Top 10 highlights prompt injection, sensitive information disclosure, data/model poisoning, and unbounded consumption. These become direct runtime threat requirements only if an LLM is later given access to artifacts; today the relevant controls are provenance, access/review boundaries, secret scanning, and safe archival ([NIST AI 600-1](https://doi.org/10.6028/NIST.AI.600-1); [OWASP Top 10 for LLM Applications 2025](https://genai.owasp.org/llm-top-10/)).
- NIST SP 800-92's lifecycle-oriented log-management guidance is a useful operational precedent for recording artifact movement and retention decisions, not a claim that the module is subject to that standard ([NIST SP 800-92](https://csrc.nist.gov/pubs/sp/800/92/final)).

**Gap:** structural presence/length checks can pass stale content; archive selection is not semantic; focused tests do not cover every failure; a controlled, reviewed performance baseline is not yet available; and the active-source manifest is neither a historical lineage ledger nor complete per-page source lineage. No current reviewed performance result or compliance percentage is available.

## In Progress

- [x] Source inventory and literature-informed v2.5.0/v3.0.0 plan recorded (Target: v2.5.0 planning gate).
- [ ] Maintainer confirms owners, release placement, effort ranges, and whether a structured index is needed (Target: v2.5.0 planning gate).

## Planned Features

### v2.5.0 — Safe, testable documentation tooling (priority: P0)

- [~] Expand the focused standard-library Python tests for current archive and compaction behavior; current tests cover the whitespace threshold, generated authority labeling, unreadable-source failure, and collision preservation. Remaining cases include dry-run non-mutation, protected files, empty/large inputs, and archive-helper failures (Target: v2.5.0).
- [ ] Establish a reproducible baseline for governance-check and compaction costs, and capture environment, corpus size, elapsed time, and peak memory before setting absolute performance limits (Target: v2.5.0).
- [x] Add a versioned active-source snapshot manifest with normalized relative path, topic, content hash, byte size, source modification time, generation time, and lifecycle state; source documents remain authoritative (Target: v2.5.0).
- [x] Add manifest/schema and path-containment checks to focused tests; invalid manifests leave files unchanged across all modes, and archive collision and move-failure cases preserve existing data. Broader interruption and concurrency coverage remains open (Target: v2.5.0).
- [ ] Confirm an applicable secret scan and review gate for changed active and archived artifacts; do not treat archive movement as redaction (Target: v2.5.0).

### v3.0.0 — Measured discovery and lifecycle governance (priority: P1, conditional)

- [ ] Build a human-reviewed artifact-discovery corpus with gold source paths and evaluate search/index quality separately from any generated answer quality (Target: v3.0.0).
- [x] Add a trendable benchmark for 1,000- and 10,000-artifact corpora with recorded artifact sizes, runner, repeated-run p50/p95 latency, and peak memory; after a baseline exists, hold p95 regression to at most 15% on the same runner (Target: v3.0.0). The [compactor benchmark](../../benchmarks/ai_working/README.md) enforces the limit when a compatible reviewed baseline is supplied; baseline capture remains open.
- [x] Add explicit artifact lifecycle, provenance, source-authority, and review-state reporting; keep automated freshness findings advisory unless maintainers validate their false-positive rate (Target: v3.0.0).
- [?] Consider LLM-assisted artifact discovery or summarization only after a separate threat-model and data-boundary approval; require source citations and human review, and do not add a public C++ API without a demonstrated runtime requirement (Target: v3.0.0).
  - Blocked: no separate LLM-specific threat-model and data-boundary approval is evidenced in the module documents. A maintainer must identify the security/data owner and record that approval before this consideration can proceed; the existing [security scope](SECURITY.md) covers committed artifacts, not LLM access.

## Implementation Phases

### Phase 1 — Design / API Contract / Evidence Baseline (Wave 1, v2.5.0)

- **Goal:** Keep `ai_working` documentation/tooling-only unless a concrete runtime requirement is approved; define authoritative versus historical artifacts and measurable acceptance criteria.
- **Tasks:** [x] Inspect the scoped module paths and scripts; [x] compare observed scope with relevant evaluation and risk-management literature; [x] proceed with the manifest use case per maintainer direction on issue #9385; [ ] confirm owners.
- **Dependencies:** Repository source, module docs, and governance/release source of truth.
- **Effort:** 1–2 person-days for implementation planning and review; source inventory and research are recorded here.
- **Risk:** The generated developer wiki may be stale or omit source files; it must not override repository source-of-truth documents.
- **Metric / validation:** All four scoped paths are explicitly classified; every roadmap claim is tied to repository evidence or marked as an assumption; maintainer decision is recorded before implementation.

### Phase 2 — Core Tests and Reproducible Baseline (Wave 2, v2.5.0)

- **Goal:** Make existing file-management behavior testable without introducing new dependencies or runtime APIs.
- **Tasks:** Add focused tests for the two Python helpers' existing behavior; test protected-file handling, dry-run, archive collision behavior, empty inputs, deterministic ordering, and non-mutation on rejected operations; measure a fixed representative corpus.
- **Dependencies:** Wave 1 scope decision; tests use existing Python standard library and repository test conventions.
- **Effort:** 4–6 person-days.
- **Risk:** Existing time-based behavior can make tests flaky; isolate fixtures and compare filesystem state instead of relying on wall-clock timing.
- **Metric / validation:** Each listed boundary has a passing test; repeated measurements on the same runner report input count/bytes, elapsed time, and peak memory; publish results before adopting absolute latency budgets.

### Phase 3 — Artifact Index and Safety Controls (Wave 3, v2.5.0)

- **Goal:** Improve discovery and traceability with an optional, bounded manifest while preserving raw artifacts and current authority rules.
- **Tasks:** After maintainer approval, define and validate the manifest fields listed above; generate it deterministically from the active artifact set; validate relative-path containment, schema version, source links, content hashes, and archive collision behavior; attach applicable secret scanning to changed artifacts.
- **Dependencies:** Wave 2 tests and baseline; agreement on manifest consumers and source-of-truth semantics.
- **Effort:** 5–8 person-days.
- **Risk:** A generated index may be mistaken for normative content or silently omit files; fail closed on invalid paths/schema and expose source counts and skipped-file findings.
- **Metric / validation:** 100% of indexed records have required fields and a valid in-repository path; repeat generation over unchanged inputs produces equivalent manifest data; all safety tests pass; no unresolved secret-scanner finding is accepted.

### Phase 4 — Discovery Quality Evaluation (Wave 4, v3.0.0)

- **Goal:** Prove that structured discovery helps agents find the correct authoritative working artifact without overstating model quality.
- **Tasks:** Create at least 50 maintainer-reviewed queries with gold source paths across the active topic groups; measure top-5 source recall and report results by topic; separately score source citation correctness if answer generation is later approved.
- **Dependencies:** Wave 3 manifest, approved corpus access and human-reviewed gold labels.
- **Effort:** 6–10 person-days.
- **Risk:** A small or biased query set can inflate scores; publish corpus composition and treat reference-free metrics as diagnostic rather than a substitute for human labels.
- **Metric / validation:** Top-5 recall is at least 90% overall and no topic falls below 80%; every cited source in any generated answer resolves to an authoritative repository path; report sample size and per-topic results.

### Phase 5 — Lifecycle, Security, and Scale Hardening (Wave 5, v3.0.0)

- **Goal:** Make archival and discovery operations auditable, bounded, and robust as the artifact corpus grows.
- **Tasks:** Record lifecycle transitions and manifest hashes; exercise interrupted operations, malformed metadata, path traversal attempts, duplicate names, and secret-bearing fixtures; benchmark 1,000- and 10,000-artifact corpora over 20 runs on a documented runner.
- **Dependencies:** Wave 3 manifest and Wave 4 corpus/metrics; security review before any LLM-backed operation.
- **Effort:** 5–8 person-days.
- **Risk:** Strict freshness or security checks can create false positives or block legitimate historical content; start advisory, measure findings, and require human review before promotion to blocking gates.
- **Metric / validation:** No test case loses or overwrites source artifacts; zero accepted secret-scanner findings; capture p50/p95 and peak memory; after baseline, p95 regression is no more than 15% on the same runner.

### Phase 6 — Documentation, Operations, and Acceptance (Wave 6, v3.0.0)

- **Goal:** Handoff a supportable governance tool with explicit limits and release evidence.
- **Tasks:** Synchronize module README, architecture, security, performance, audit, and enhancement docs with shipped behavior; document operator recovery and review procedures; confirm changed paths trigger the intended CI checks; obtain maintainer sign-off.
- **Dependencies:** Waves 1–5 and repository-level release/governance approval.
- **Effort:** 3–5 person-days plus review/CI time.
- **Risk:** A successful structural workflow may be mistaken for proof of factual freshness or compliance; preserve that distinction in output and documentation.
- **Metric / validation:** All required module docs pass the existing structural check; focused tests and CI pass on changed paths; zero unreviewed high-risk findings remain; maintainer sign-off recorded.

## Production Readiness Checklist

- [x] Module purpose and documentation-only boundary verified.
- [x] Active compaction and archive flows distinguished from historical artifacts.
- [x] Existing structural freshness check limitations and missing test/benchmark targets recorded.
- [~] Maintainer-directed manifest use case is implemented; scope ownership and release placement remain open.
- [~] Focused tests cover manifest and selected lifecycle safety properties; broader archive-helper and interrupted-operation checks remain open.
- [ ] Secret scanning, artifact provenance, and benchmark evidence are reviewed.
- [ ] Source-of-truth docs and operations guidance are synchronized before v3.0.0 acceptance.

## Known Issues and Limitations

- No C++ implementation, public header, C++ test case, or CMake benchmark target exists in the scoped module directories.
- The freshness check is structural, not semantic or date-based; `--archive-stale` does not identify semantic staleness.
- The root artifact compactor is distinct from the `src/ai_working/` archive helper. A current CI run/result was not verified as part of this documentation task.
- The checked-in wiki health snapshot is dated 2026-12-28 and reports 9,770 sources with 49 added, 7 removed, and 241 changed; this is a wiki delta signal, not current module status.
- A historical local incremental wiki-sync validation on 2026-11-18 reported 3 added, 12 removed, and more than 1,100 changed sources with zero validation findings. That broad generated refresh was not retained.
- The latest recorded maintenance run (#89) succeeded, but its wiki-sync job was skipped and its logs/reports expire after 14 days. Current evidence is a bounded snapshot, not durable execution-history storage.
- The freshness gate does not validate links or semantic currency; a short document only warns in the scheduled workflow's default non-strict mode.
- There are no current C++ runtime invalid/degraded/fallback/recovery states. The compactor prepares pages before writing, but lifecycle and output changes are not transactional; a failure after writing the `updating` marker and before the complete snapshot leaves that marker until a successful rerun.
- The performance values above are proposed test conditions/acceptance thresholds, not measured results.
- Owners, approved release dates, target-specific release gates, and a maintainer-labeled evaluation corpus remain open assumptions.

## Breaking Changes

None planned. Any future runtime/API proposal requires a separate demonstrated use case, design review, and compatibility assessment.
