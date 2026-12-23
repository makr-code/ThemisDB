---
Author: "ThemisDB Team"
Created: "2026-12-23"
Last Updated: "2026-12-23"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Copilot Queue Token Split Plan

- Scope: Copilot queue credentials, agent-task dispatch, focused tests, and
  operating documentation.
- Acceptance: scheduled and push reconciliation can read/update queue state
  with `github.token`; only native Copilot task creation uses the separately
  supplied OAuth credential.
- Validation: focused queue/workflow tests, Actionlint, policy checks, and
  changed-scope validation.
