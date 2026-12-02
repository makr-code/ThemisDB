# ThemisDB Branching Strategy

> Author: ThemisDB Contributors
> Created: 2026-08-28
> Status: Active
> Last Updated: 2026-12-02
> AI_Used: true
> AI_Models: unknown
> AI_Contributor: GitHub Copilot
> Human_Review: false
> Human_Author: ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

This file is the canonical branch model reference used by root onboarding and release governance documents.

## Canonical Permanent Branches

- `develop`
- `minimal`
- `community`
- `enterprise`
- `hyperscaler`
- `military`

## Legacy Branch Names — Historical Migration Context Only

These names are retained only to interpret historical branches and release records. They are not valid targets for new PRs, workflows, development, or release preparation.

- `main` -> replaced by `community`
- `millitary` -> replaced by `military`

Historical branch-strategy records are preserved in
[`docs/ci-cd/branching-release-history/`](docs/ci-cd/branching-release-history/).

## Rules

1. Default implementation work targets `develop`.
2. Community release work targets `community`.
3. Military release work targets `military`.
4. New PRs, workflows, and docs must not introduce legacy branch names.
5. Branching, release, and versioning updates must stay synchronized across:
   - `BRANCHING_STRATEGY.md`
   - `RELEASE_STRATEGY.md`
   - `VERSIONING.md`
   - `CHANGELOG.md`
   - `ROADMAP.md`

## Supporting Context

- Root governance references should point to this file.
