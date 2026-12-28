---
name: themisdb-consistency-audit
description: Reconcile one bounded development claim across authorized snapshot, source, test, and documentation evidence.
metadata:
  AI_Used: true
  AI_Models: "unknown"
  AI_Contributor: "GitHub Copilot"
  Human_Review: false
  Human_Author: "unknown"
---

> AI provenance: Exact model backend not verifiable from this document alone.

# Audit ThemisDB development consistency

This skill does not discover a repository, load files, run tests or grant a
tool. It constrains an audit to explicitly available and authorized evidence.

1. Select one issue, PR or bounded claim and define the version boundary.
2. Reconcile snapshot evidence with source, tests and documentation. Require a
   concrete file/symbol for every implementation, validation and documentation
   statement.
3. Keep missing, invalid, incomplete, denied, timeout and successfully empty
   outcomes distinct. Snapshot path counts alone are not findings.
4. Report severity only when supported by concrete evidence, with selected
   identifiers, revision identities and uncertainty. Do not infer completeness
   across repositories or data generations.

This runtime skill is semantically aligned with the VSIX consistency skill but
does not load it, share state with it or inherit its MCP permissions.
