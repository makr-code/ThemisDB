---
Author: "ThemisDB Team"
Created: "2026-12-17"
Last Updated: "2026-12-17"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Hardware Telemetry Default-On Plan

## Scope

Enable the existing anonymous hardware telemetry path by default, start it
with the server, and retain an explicit configuration opt-out. The reporter
currently has no production startup caller, so changing only configuration
defaults would not activate collection or delivery.

## Changes

- Make the reporter and updates configuration defaults enabled; preserve an
  explicit `updates.telemetry.enabled: false`.
- Wire reporter startup and shutdown to the server lifecycle using the
  resolved server configuration.
- Keep performance metrics excluded unless separately configured and wired.
- Correct operator/config documentation about destination, cadence, payload,
  and opt-out; update focused default/override tests.

## Acceptance

- Default server startup starts one reporter and attempts an initial send,
  then reports at no more than once per 24-hour in-process interval.
- Explicit opt-out prevents the reporter from starting or sending.
- No performance provider, query contents, database contents, or stable
  instance identifier is added to the payload.
- Focused telemetry tests and the narrowest available server build pass.
