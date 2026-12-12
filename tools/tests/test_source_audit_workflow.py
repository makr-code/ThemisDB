from __future__ import annotations

import unittest
from pathlib import Path

import yaml

REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOW_PATH = REPO_ROOT / ".github" / "workflows" / "maintenance-source-audit.yml"
TASK_SCRIPT = REPO_ROOT / "tools" / "ci" / "source_implementation_audit_task.py"


class SourceAuditWorkflowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.text = WORKFLOW_PATH.read_text(encoding="utf-8")
        cls.workflow = yaml.load(cls.text, Loader=yaml.BaseLoader)

    def test_schedule_and_manual_inputs(self):
        triggers = self.workflow["on"]
        self.assertIn("schedule", triggers)
        self.assertEqual(triggers["schedule"][0]["cron"], "0 9 * * 1")
        inputs = triggers["workflow_dispatch"]["inputs"]
        self.assertEqual(inputs["target_branch"]["default"], "develop")
        self.assertEqual(inputs["dry_run"]["default"], "true")
        self.assertEqual(inputs["force_refresh"]["default"], "false")
        self.assertEqual(inputs["copilot_dispatch_enabled"]["default"], "false")

    def test_job_permissions_are_least_privilege(self):
        jobs = self.workflow["jobs"]
        self.assertEqual(jobs["collect-evidence"]["permissions"], {"contents": "read"})
        self.assertEqual(
            jobs["synchronize-tracker"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        self.assertNotIn("issues", jobs["collect-evidence"]["permissions"])
        self.assertNotIn("pull-requests", jobs["synchronize-tracker"]["permissions"])

    def test_dry_run_uploads_evidence_and_only_previews_tracker(self):
        self.assertIn("actions/upload-artifact", self.text)
        self.assertIn("steps.collect.outputs.dry_run == 'true'", self.text)
        self.assertIn("needs.collect-evidence.outputs.dry_run == 'true'", self.text)
        self.assertIn('if [[ "$DRY_RUN" == "true" ]]; then args+=(--dry-run); fi', self.text)
        task_source = TASK_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("if args.dry_run:", task_source)
        self.assertLess(task_source.index("if args.dry_run:"), task_source.index("GitHubIssues(args.repository"))

    def test_delta_suppression_and_idempotency_marker(self):
        self.assertIn("material_delta == 'true'", self.text)
        self.assertIn("force_refresh == 'true'", self.text)
        self.assertIn("No material change; tracker task creation is suppressed.", self.text)
        task_source = TASK_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("<!-- source-implementation-audit -->", task_source)
        self.assertIn("find_tracker", task_source)
        self.assertIn("self.find_tracker()", task_source)

    def test_branch_is_checked_out_and_revision_is_pinned(self):
        collect = self.workflow["jobs"]["collect-evidence"]
        checkout = next(
            step for step in collect["steps"] if step.get("name") == "Checkout exact target branch"
        )
        self.assertEqual(checkout["with"]["ref"], "${{ steps.context.outputs.target_branch }}")
        self.assertEqual(checkout["with"]["path"], "source-checkout")
        tooling_checkout = next(
            step for step in collect["steps"] if step.get("name") == "Checkout trusted audit tooling"
        )
        self.assertEqual(tooling_checkout["with"]["ref"], "${{ github.sha }}")
        self.assertIn('git -C "$source_root" rev-parse --verify', self.text)
        self.assertIn('python3 "$GITHUB_WORKSPACE/tools/ci/source_implementation_audit.py"', self.text)
        self.assertIn("--repo-root \"$source_root\"", self.text)
        self.assertIn('if [[ -L "$source_root/audit" || -L "$source_root/audit/source" ]]', self.text)
        self.assertIn("Audit output files must not be symlinks", self.text)
        self.assertIn("previous_manifest: ${{ steps.collect.outputs.previous_manifest }}", self.text)
        self.assertIn('"source-checkout/$PREVIOUS_MANIFEST"', self.text)
        task_job = self.workflow["jobs"]["synchronize-tracker"]
        task_tooling_checkout = next(
            step for step in task_job["steps"] if step.get("name") == "Checkout audit task tooling"
        )
        self.assertEqual(task_tooling_checkout["with"]["ref"], "${{ github.sha }}")
        self.assertIn('if [[ "$GITHUB_REF" != "refs/heads/develop" ]]', self.text)
        self.assertIn('git check-ref-format --branch "$REQUESTED_BRANCH"', self.text)
        self.assertIn("git -C \"$source_root\" rev-parse --verify 'HEAD^{commit}'", self.text)
        self.assertIn("source_sha", collect["outputs"])

    def test_copilot_assignment_is_explicit_and_never_auto_merges(self):
        task_source = TASK_SCRIPT.read_text(encoding="utf-8")
        self.assertIn('if args.copilot_dispatch_enabled:', task_source)
        self.assertIn('{"assignees": ["Copilot"]}', task_source)
        self.assertNotIn("auto-merge", self.text.lower())
        self.assertNotIn("merge_pull_request", self.text)
        self.assertNotIn("pull-requests: write", self.text)


if __name__ == "__main__":
    unittest.main()
