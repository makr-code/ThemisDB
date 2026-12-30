---
Author: "ThemisDB Contributors"
Created: "2026-09-23"
Last Updated: "2026-12-30"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# GitHub Wiki Publication Approval

## Purpose

Wiki content is built and validated automatically, while the final push to the
GitHub Wiki requires an explicit repository-owner approval in the protected
GitHub Environment `wiki-production`.

No issue comment, pull request, tracking label, or separate approval workflow is
used to authorize publication.

## Canonical workflow

`.github/workflows/publish-wiki.yml` owns the complete path:

1. Build `/tmp/wiki-staging` from the selected source branch.
2. Validate internal wiki links and private-content boundaries.
3. Optionally enrich generated module pages.
4. Upload the exact staging directory, manifest and link report as
   `wiki-staging-<run-number>`.
5. Request the `wiki-production` Environment.
6. After owner approval, download that exact artifact and push it to the
   repository wiki.

The publication job never rebuilds the wiki. This preserves the identity of the
validated content that the owner approved.

## Triggers and dry-run behavior

- **Documentation workflow completion:** A successful `Maintenance: Docs` or
  `Maintenance: AI Working Cleanup - LLM Wiki` run builds and validates a
  candidate, then waits for owner approval.
- **Scheduled:** Builds, validates and waits for owner approval before pushing.
- **Manual, default:** `dry_run: true`; builds and validates without requesting
  approval or changing the wiki.
- **Manual, publication:** `dry_run: false`; builds and validates, then waits
  for owner approval.

The scheduled and manual non-dry paths are the same artifact/evidence path.

## Environment protection

`wiki-production` is configured in the GitHub repository with:

- Required reviewer: repository owner `makr-code` only.
- Administrator bypass: disabled.
- Deployment refs: `develop` and `community`.
- No wait timer.

The workflow verifies this configuration after approval and before downloading
the artifact. A missing owner reviewer or enabled administrator bypass fails the
publication job closed.

This is the authoritative human-in-the-loop boundary. Workflow YAML cannot
configure Environment reviewers; repository administrators must keep the
Environment protection synchronized with this contract.

## Review evidence

The pending deployment shows the build run. The reviewer can inspect:

- generated page count;
- private-content block count;
- primary, secondary and metadata source counts;
- link health and checked-link count;
- the uploaded manifest and link report;
- source branch and exact source commit;
- the `wiki-staging-<run-number>` artifact identity.

Approving the Environment authorizes only that run's immediately following
publication job.

## Publication safety

- Build and link validation finish before the approval request.
- The publish job receives `contents: write`; the build job is read-only.
- The artifact comes from the same workflow run and is not rebuilt after
  approval.
- `develop` and `community` are the only allowed source branches.
- An empty or missing staging artifact fails closed.
- A no-op diff produces no wiki commit.
- Each changed wiki push records the source run and commit in its commit
  message.

## Broader release-owner policy

The same owner-review contract applies to external publication Environments for:

- GitHub Release: `github-release-production`;
- Community release staging: `community-release-production`;
- Nightly GitHub Release: `nightly-release-production`;
- Docker: `docker-production`;
- WinGet: `winget-production`;
- Linux distribution: `linux-distro-production`;
- Windows distribution: `windows-distro-production`;
- DevDB Marketplace: `devdb-marketplace-production`;
- WordPress press publication: `wordpress-production`;
- Private editions: `enterprise-release`, `hyperscaler-release`,
  `military-release`, `minimal-release`, and `private-release`.

Each Environment requires `makr-code`, rejects administrator bypass, and gates
only the final external side effect. Build, test, package, scan and dry-run jobs
remain read-only and can complete before approval.

`wordpress-validation` is the non-protected dry-run Environment. It may build a
press preview but cannot publish because the mutation step remains disabled.

## Local validation

```bash
python scripts/build_wiki.py \
  --repo-root . \
  --output /tmp/wiki-staging \
  --enable-breadcrumbs \
  --sort-by currency \
  --source-branch develop \
  --manifest /tmp/wiki-manifest.json

python scripts/validate_wiki_links.py \
  --wiki-dir /tmp/wiki-staging \
  --report /tmp/wiki-link-report.txt \
  --fail-on-broken
```

## Operational references

- Workflow: `.github/workflows/publish-wiki.yml`
- Shared external publication gate:
  `.github/workflows/reusable-release-publication-gate.yml`
- Documentation governance: `DOCUMENTATION_GOVERNANCE.md`
- Release governance: `docs/governance/RELEASE_GOVERNANCE.md`
- Wiki builder: `scripts/build_wiki.py`
- Link validator: `scripts/validate_wiki_links.py`
