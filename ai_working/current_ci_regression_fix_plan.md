---
Author: "ThemisDB Team"
Created: "2026-12-24"
Last Updated: "2026-12-24"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Current CI Regression Fix Plan

## Scope

- Restore current `develop` Mainline and sanitizer compilation.
- Restore Wave A dependency setup and Wave B transaction test selection.
- Restore benchmark coverage registration and remove migrated root duplicates.
- Restore Copilot Queue agent dispatch authentication.

## Acceptance criteria

- `themis_transaction` compiles after the missing `GraphIndexManager` declaration is restored.
- Transaction CTest selection contains no duplicate enabled names and only registered wrapper metadata.
- Benchmark audit reports zero errors/warnings and full CTest registration.
- WinGet/Queue and changed workflow policies remain unchanged and green.
- No fabricated release evidence is used to suppress governance failures.

## Validation

- Focused CMake build for `themis_transaction` and affected test targets.
- Focused workflow Python tests, Actionlint, benchmark audit, policy checks.
- Live queue dry-run after OAuth secret rotation.

## Non-goals

- Do not fabricate maturity, sanitizer, benchmark-performance, or release evidence.
- Do not bypass protected publication approvals or human merge gates.
