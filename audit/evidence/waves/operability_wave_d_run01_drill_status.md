---
Author: "ThemisDB Team"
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

# RUN-01 Restore/Failover Drill Evidence Status

**Target:** v2.5.0 RC / M1  
**Status:** NOT EXECUTED — this status note is not a drill record and does not satisfy RUN-01.

No current executed restore/failover drill record or authorized RPO/RTO approval was available in the evidence package during this refresh. No production-like drill was run as part of this change. Wave D and RUN-01 must remain open.

The 2026-11-30 documentation update adds a [blank drill record template](../../../docs/production/RUNBOOKS/DRILL_RECORD_TEMPLATE.md) and links it from the operations indexes. This improves the future evidence path only; the template is not an executed record, this update did not run a drill, and the approval/measurement fields below remain unfulfilled.

The 2026-11-30 source review also reconciled the DRP and dedicated restore/failover runbooks against the in-tree [`themisctl` dispatch](../../../tools/themisctl.cpp) and [storage roadmap](../../../src/storage/ROADMAP.md#in-progress). The CLI does not expose backup, restore, or failover subcommands, and staged failure-safe restore remains open. Recovery command examples are therefore explicitly non-executable/unverified, while scenario figures are marked as unapproved proposals. This is documentation correction only; it is not operational review, approval, validation, or drill evidence.

## Required record before acceptance

- **Workload and data size:** Not run
- **Hardware and configuration:** Not run
- **Target commit SHA:** Not run
- **Workflow/run URL and run ID:** None
- **Start/end time and duration:** Not run
- **Injected failure and observed outcome:** Not run
- **Measured RPO/RTO:** Not measured; the WS8 values in `audit/ROADMAP.md` are proposals pending explicit maintainer approval
- **Recovery and data-consistency verification:** Not run
- **Archived logs, metrics, and traces:** None
- **Operations/architecture review and authorized release approval:** Pending

Attach the completed, signed drill record here only after a representative restore/failover exercise has actually run. Record the approved recovery objectives and their approver separately; do not infer target approval from measured results.
