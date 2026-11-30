---
Author: "ThemisDB Operations"
Created: "2026-11-09"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Restore Runbook

**Version:** 1.2 (documentation review; operator approval pending)
**Last Updated:** 2026-11-30
**Target Audience:** Operations Teams, DBAs

> **Readiness status:** Review only. The procedures and RPO/RTO figures below have
> not been validated in a current production-like drill. Treat the figures as
> planning references, not v2.5.0 RC acceptance gates, until an authorized
> maintainer approves the objectives. RUN-01 remains open pending an executed
> restore/failover drill and recorded recovery verification.
>
> No generic `themisdb-cli` restore/drill command is established by this
> repository. Confirm every command and recovery control against the deployed
> version and provider documentation before use. For safe drill prerequisites,
> timestamps, RPO/RTO calculations, and evidence retention, follow the
> [DRP drill protocol](../DISASTER_RECOVERY_PLAN.md#testing-validation) and
> complete the [drill record template](DRILL_RECORD_TEMPLATE.md).
>
> **Not an executable ThemisDB restore procedure:** the in-tree
> [`themisctl`](../../../tools/themisctl.cpp) dispatch does not provide backup
> or restore subcommands. The C++ `BackupManager` API is not evidence of an
> operator CLI or a validated deployment workflow. The
> [storage roadmap](../../../src/storage/ROADMAP.md#in-progress) records
> unresolved destructive restore behavior: restore may close the database and
> remove its configured directory before copy/reopen succeeds. Do not execute
> the command examples below or restore over production data. An authorized,
> version-specific procedure must first validate an isolated destination,
> checksums, consistency, rollback, and restart behavior.

---

## Overview

This runbook provides procedures for restoring ThemisDB from backups in various scenarios.

### Restore Scenarios — unapproved planning proposals

The following values have not been approved for a deployed topology and are
not measured results or acceptance gates.

| Scenario | Proposed RTO | Proposed RPO | Procedure |
|----------|-----|-----|-----------|
| Single table corruption | 30 min | 15 min | Point-in-time restore |
| Complete data loss | 4 hours | 1 hour | Full restore |
| Ransomware recovery | 6 hours | 1 hour | Clean backup restore |
| Accidental deletion | 1 hour | 15 min | Selective restore |

---

## Pre-Restore Checklist

- [ ] Identify backup to restore from
- [ ] Verify backup integrity
- [ ] Assess impact and downtime
- [ ] Notify stakeholders
- [ ] Prepare rollback plan

---

## Full Database Restore

### Step 1: Identify Backup

```bash
# List available backups
themisdb-cli backup list --last 30-days

# Verify backup integrity
themisdb-cli backup verify --backup-id <backup-id> --deep-check

# Get backup metadata
themisdb-cli backup info --backup-id <backup-id>
```

### Step 2: Prepare for Restore

```bash
# Stop all write operations
themisdb-cli maintenance-mode enable --read-only

# Create snapshot of current state (for forensics)
themisdb-cli backup create --type full --label "before-restore-$(date +%Y%m%d-%H%M%S)"

# Drain all nodes
for NODE in $(themisdb-cli cluster list-nodes); do
  themisdb-cli node drain $NODE --wait
done
```

### Step 3: Execute Restore

```bash
# Restore from backup
themisdb-cli restore \
  --backup-id <backup-id> \
  --verify-consistency \
  --parallel-streams 4

# Expected output:
# ✓ Downloading backup from S3
# ✓ Verifying checksums
# ✓ Extracting data
# ✓ Restoring to /var/lib/themisdb/data
# ✓ Replaying WAL logs
# ✓ Rebuilding indexes
# ✓ Verifying data integrity
# ✓ Restore complete in 45m 32s
```

### Step 4: Verify and Validate

```bash
# Start database in verification mode
themisdb-cli start --verify-mode

# Run integrity checks
themisdb-cli data verify \
  --check-indexes \
  --check-constraints \
  --check-references

# Compare row counts
themisdb-cli metrics compare \
  --baseline backup-metadata.json \
  --current now \
  --tolerance 0.1%

# Run smoke tests
themisdb-cli test smoke --suite full
```

### Step 5: Resume Operations

```bash
# Disable maintenance mode
themisdb-cli maintenance-mode disable

# Undrain nodes
for NODE in $(themisdb-cli cluster list-nodes); do
  themisdb-cli node undrain $NODE
done

# Notify stakeholders
themisdb-cli incident update --status resolved --notify all
```

---

## Point-in-Time Restore (PITR)

### Overview

Restore database to a specific timestamp using continuous backups and WAL replay.

### Procedure

```bash
# Step 1: Identify target timestamp
TARGET_TIME="2026-01-24T14:30:00Z"

# Step 2: Find base backup before target time
BACKUP_ID=$(themisdb-cli backup find-before --timestamp $TARGET_TIME)

# Step 3: Perform PITR
themisdb-cli restore pitr \
  --target-time $TARGET_TIME \
  --backup-id $BACKUP_ID \
  --verify-consistency \
  --dry-run

# Step 4: Review dry-run results
themisdb-cli restore pitr-status

# Step 5: Execute if acceptable
themisdb-cli restore pitr \
  --target-time $TARGET_TIME \
  --backup-id $BACKUP_ID \
  --verify-consistency \
  --execute

# Step 6: Verify restoration
themisdb-cli data verify --timestamp $TARGET_TIME
```

---

## Selective Table Restore

### Procedure

```bash
# Step 1: Identify corrupted table
TABLE_NAME="users"

# Step 2: Export table from backup
themisdb-cli restore extract-table \
  --backup-id <backup-id> \
  --table $TABLE_NAME \
  --output /tmp/users-restore.sql

# Step 3: Create temporary table
themisdb-cli exec "CREATE TABLE users_temp AS SELECT * FROM users WHERE 1=0"

# Step 4: Import data to temp table
themisdb-cli restore import \
  --file /tmp/users-restore.sql \
  --table users_temp \
  --verify

# Step 5: Verify data
themisdb-cli data compare \
  --table-a users \
  --table-b users_temp \
  --sample-size 10000

# Step 6: Swap tables (within transaction)
themisdb-cli exec "
  BEGIN;
  ALTER TABLE users RENAME TO users_old;
  ALTER TABLE users_temp RENAME TO users;
  COMMIT;
"

# Step 7: Rebuild indexes
themisdb-cli index rebuild --table users
```

---

## Cross-Region Restore

### Procedure

```bash
# Restore from backup in different region
themisdb-cli restore \
  --backup-id <backup-id> \
  --source-region us-east-1 \
  --target-region us-west-2 \
  --transfer-mode direct \
  --encryption in-transit

# Monitor transfer progress
watch -n 5 'themisdb-cli restore status'
```

---

## Troubleshooting

### Restore Fails with Checksum Error

```bash
# Verify backup integrity
themisdb-cli backup verify --backup-id <backup-id> --repair

# Retry restore
themisdb-cli restore --backup-id <backup-id> --force-verify
```

### Out of Disk Space During Restore

```bash
# Check disk space
df -h /var/lib/themisdb

# Clean up old data
themisdb-cli storage cleanup --aggressive

# Increase disk size or use alternate location
themisdb-cli restore --backup-id <backup-id> --temp-dir /mnt/large-volume
```

### Slow Restore Performance

```bash
# Increase parallelism
themisdb-cli restore --backup-id <backup-id> --parallel-streams 8

# Use faster storage for temp files
themisdb-cli restore --backup-id <backup-id> --temp-dir /mnt/nvme
```

Never bypass integrity verification to improve restore speed. The commands in
this section are unverified examples; tune concurrency or staging storage only
through controls supported by the deployed backup provider and preserve
post-restore integrity checks.

---

## Validation Tests

```bash
# Standard validation suite
themisdb-cli validate suite --suite post-restore

# Custom validation queries
themisdb-cli exec "SELECT COUNT(*) FROM users" # Compare with expected
themisdb-cli exec "SELECT MAX(created_at) FROM events" # Verify timestamp

# Performance baseline
themisdb-cli benchmark --suite standard --compare-to baseline.json
```

---

## Success Criteria

- [ ] Backup restored successfully
- [ ] All integrity checks pass
- [ ] Row counts match expected values
- [ ] All tests passing
- [ ] Performance within acceptable range
- [ ] No data corruption detected

---

**Emergency Contact**: DBA On-Call +1-555-0123  
**Escalation Path**: DBA → Engineering Manager → CTO
