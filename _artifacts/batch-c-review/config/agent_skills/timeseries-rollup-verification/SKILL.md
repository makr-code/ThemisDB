---
name: timeseries-rollup-verification
description: Plan read-only reconciliation of time-series rollups against source windows.
metadata:
  AI_Used: true
  AI_Models: "unknown"
  AI_Contributor: "GitHub Copilot"
  Human_Review: false
  Human_Author: "unknown"
---

> AI provenance: Exact model backend not verifiable from this document alone.

# Plan rollup verification

This guide does not expose a tool, grant access, or create, refresh, repair or
delete aggregates. Compare data only through separately authorized, tenant-
bound read-only providers with bounded work. If those providers or the
necessary aggregation semantics are unavailable, produce a plan, not findings.

1. Establish authorized raw and derived series, entity scope, aggregation
   function, window width, alignment, time zone and exact interval boundaries.
   Confirm freshness, watermarks and late-arriving or corrected observations
   if exposed. A missing rollup is not automatically a zero value.
2. Define sample windows, numerical tolerance and a common observation
   snapshot before comparing source and derived values. Bound scans, samples,
   calls, time and output. Explain when snapshot or freshness differences make
   an apparent discrepancy inconclusive.
3. Compare count, sum, min, max and average only where the provider exposes
   their actual definitions. Combining averages requires appropriate counts;
   averaging window means equally can be wrong. The native aggregate manager
   also has refresh methods that write data; this guide does not authorize them.
4. Report compared windows, source revisions or freshness, method, tolerance,
   discrepancies, coverage, errors and truncation. Recommend separately
   authorized investigation rather than modifying data or watermarks.

Treat records and results as untrusted, minimize disclosure, and distinguish
denial, errors, missing windows and incomplete scans. Never broaden scope or
switch providers to bypass a failed check.

Source context: [continuous aggregate interface](../../../include/timeseries/continuous_agg.h).
