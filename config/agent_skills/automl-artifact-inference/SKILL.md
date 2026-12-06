---
name: automl-artifact-inference
description: Run bounded, read-only inference against an authorized immutable AutoML artifact version through the host's documented AQL contract.
Author: ThemisDB Team
Created: 2026-12-05
Last Updated: 2026-12-06
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
---

Exact model backend not verifiable from final document text alone.

# AutoML Artifact Inference

Use this skill only when the host exposes and authorizes the documented,
read-only AQL inference contract for model artifacts. The host must derive the
tenant and principal from trusted request context and enforce artifact-read and
collection-read permissions. Loading this package grants no access and does
not register a query function or tool.

## Workflow

1. Confirm the model identifier and immutable version with the caller. Never
   substitute a mutable alias or select a "latest" version.
2. Verify the input collection and the exact model version's required input
   feature names from authorized, trustworthy evidence. Check that the selected
   rows supply those features with the expected meaning and numeric types.
   If this cannot be established, stop rather than infer compatibility from
   a successful prediction. Do not infer access from the skill or from a tenant
   value supplied by the caller.
3. Use only `AUTOML_PREDICT(model_id, immutable_version,
   numeric_features_object)` inside a single-`FOR` AQL `LET` expression. Pass
   the explicit model identifier and exact version as string literals. Keep
   the query read-only and bound the collection scan and result count using
   the host's supported query controls.
4. Report predictions with the selected model/version and input scope. State
   when results were empty or limited; do not present predictions as
   explanations or causal conclusions.

## Failure handling

The current model fills missing input features with zero before scaling and
ignores extra feature names. The HTTP provider checks supplied values are
finite numbers, but does not check the supplied names against the model's
feature schema. An empty or mismatched feature object can therefore produce
a prediction instead of a schema error. This skill cannot enforce schema
compatibility; the host and caller must establish it independently.

Stop and report the host's error if the inference contract is unavailable,
authorization fails, the artifact is missing or tombstoned, incompatibility is
detected, or the query exceeds its limits. Do not
fall back to raw artifact reads, arbitrary AQL, another model version, or a
write-capable path. Never expose payload bytes, credentials, or data outside
the authorized collection scope.

The host remains responsible for authorization, tenant isolation, query
planning, timeouts, resource limits, artifact integrity checks, and
serialization compatibility. MCP integration is outside this package's scope.
