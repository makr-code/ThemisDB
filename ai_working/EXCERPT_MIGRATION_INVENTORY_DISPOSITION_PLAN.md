# Excerpt migration inventory disposition slice

## Scope

- Add an explicit, read-only migration disposition summary to the existing
  Excerpt filesystem workspace and standalone index inventory reports.
- Reconcile one counted inventory unit per report as `converted`,
  `quarantined`, or `excluded`.
- Keep conversion at zero: this utility inventories and shape-checks only.

## Affected files

- `tools/excerpt/excerpt_migration_inventory.py`
- `tests/test_excerpt_migration_inventory.py`
- `src/excerpt/ROADMAP.md`
- `src/excerpt/FUTURE_ENHANCEMENTS.md`

## Acceptance criteria

- Complete and incomplete inventories expose deterministic disposition counts.
- Inventories remain content-free and do not modify input files.
- Rights, ownership, writer identity, snapshot consistency, and RocksDB remain
  unverified in this slice.
- No destination conversion, restore, or permission claim is added.
- Focused Python tests pass for workspace, index-artifact, and unsupported
  inventory cases.
