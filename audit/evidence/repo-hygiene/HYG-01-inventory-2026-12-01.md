---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# HYG-01 Repository Artifact Inventory — 2026-12-01

## Snapshot and reproduction

This refresh checks the current tracked tree against the 2026-11-09 inventory.
The [machine-readable inventory](HYG-01-inventory-2026-12-01.json) records the
baseline commit, staged-index tree, tracked blob sizes, files over 5 MiB, and
generated-output classifications. The before snapshot is the commit at the
start of this cleanup; the after snapshot is the staged index before this
inventory JSON is added.

Reproduce after staging the intended cleanup and evidence:

```sh
python3 tools/ci/repo_artifact_policy.py inventory \
  --before-ref <baseline-commit> \
  --after-ref INDEX \
  --output audit/evidence/repo-hygiene/HYG-01-inventory-2026-12-01.json
```

Git blob bytes measure tracked content, not compressed clone size. This change
does not rewrite history or prune historical Git objects.

## Tracked-content evidence

| Measure | Before | After |
|---|---:|---:|
| Tracked entries | 24,747 | 24,698 in the inventoried index; final tree adds the inventory JSON (24,699). |
| Tracked Git-blob bytes | 389,280,947 | 374,634,944 in the inventoried index; the inventory excludes its own JSON blob. |
| Tracked files strictly over 5 MiB | 4 | 3 intentional published-document files |
| Generated Doxygen smoke XML/XSLT/schema | 49 files / 1,012,255 bytes | 0 |
| Generated verification linker maps | 1 file / 13,639,168 bytes | 0 |

## Residual cleanup

- Removed the 13,639,168-byte generated linker map at
  `_artifacts/verification/snapshot-scan-independent-20261130/snapshot_tests.map`.
  No consumer reference exists; future copies are ignored and classified by the
  artifact inventory policy.
- Removed 49 generated Doxygen XML/XSLT/schema files (1,012,255 bytes) from
  `ai_context/developer_llm_wiki/module_doxygen_artifacts_smoke/retrieval/xml/`.
  The source summaries and smoke metadata remain; generated XML is ignored and
  inventoried with the other Doxygen output roots.
- Three files over 5 MiB remain: the versioned ThemisDB Kompendium PDF and the
  v1.4.0 compendium HTML/PDF. The existing inventory classifies these as linked
  published-document deliverables; they are outside this cleanup scope.
- The 38 linked historical benchmark results remain per the 2026-11-09
  retention decision. New benchmark runs continue to use 30-day CI artifacts.

## Gate and regression evidence

The PR artifact-size gate rejects newly added Git blobs strictly larger than
5 MiB; exactly 5 MiB and reviewed exact-path allowlist entries are covered by
the focused tests. The inventory also classifies generated Doxygen smoke XML
and verification linker maps, and repository ignore tests ensure neither
output is reintroduced as a tracked file.

Focused validation:

```sh
python3 -m unittest tools.tests.test_repo_artifact_policy
```

The 2026-12-01 run passed all 7 tests, including over-limit rejection,
allowlisted success, the exact 5 MiB boundary, generated-output classification,
and ignore-rule checks.

## Canonical references

- [`audit/ROADMAP.md`](../../ROADMAP.md) tracks HYG-01 and this evidence.
- [`.gitignore`](../../../.gitignore) excludes generated Doxygen smoke XML and
  verification linker maps.
- [`tools/ci/repo_artifact_policy.py`](../../../tools/ci/repo_artifact_policy.py)
  classifies generated outputs and enforces the 5 MiB PR gate.
- [`.github/WORKFLOW_GUIDELINES.md`](../../../.github/WORKFLOW_GUIDELINES.md)
  documents the artifact-size gate and CI retention policy.
