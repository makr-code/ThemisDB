#!/usr/bin/env python3
from __future__ import annotations

import re
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent
WORKFLOW = REPO_ROOT / ".github" / "workflows" / "maintenance-source-audit.yml"


class SourceAuditWorkflowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.text = WORKFLOW.read_text(encoding="utf-8")

    def test_is_repeatable_and_defaults_to_develop_dry_run(self) -> None:
        self.assertIn("schedule:", self.text)
        self.assertRegex(self.text, r"cron:\s*[\"']5 10 \* \* 1[\"']")
        self.assertRegex(self.text, r"default:\s*develop")
        self.assertRegex(self.text, r"dry_run:[\s\S]*?default:\s*true")

    def test_dispatch_is_source_delta_driven_and_idempotent(self) -> None:
        self.assertIn("BASELINE_ARGS=()", self.text)
        self.assertIn("--baseline audit/source/IMPLEMENTATION_AUDIT.json", self.text)
        self.assertIn(
            "No approved baseline exists; generating pending candidate evidence.",
            self.text,
        )
        self.assertIn("IMPLEMENTATION_AUDIT_CANDIDATE.json", self.text)
        self.assertIn("IMPLEMENTATION_AUDIT_CANDIDATE.md", self.text)
        self.assertIn("developer-wiki-modules", self.text)
        self.assertIn("developer-wiki-aggregates", self.text)
        self.assertIn("module_evidence.json", self.text)
        self.assertIn("agentic-developer-doc-refresh:weekly", self.text)
        self.assertIn("--execution-evidence", self.text)
        self.assertIn("developer_documentation_evidence.py", self.text)
        self.assertIn("material_delta", self.text)
        self.assertIn("gh issue list", self.text)
        self.assertIn('startswith("[Agentic Developer Docs Refresh]")', self.text)
        self.assertIn("queue/copilot", self.text)
        self.assertIn("changed source files", self.text.lower())
        self.assertIn("test_evidence_state", self.text)
        self.assertIn("benchmark_evidence_state", self.text)
        self.assertIn("coverage_evidence_state", self.text)
        self.assertIn("issues_prs_evidence_state", self.text)
        self.assertIn("sot_comparison_state", self.text)
        self.assertIn("gh issue comment", self.text)
        self.assertIn(
            "agentic-developer-doc-refresh-run:${REPORT_FINGERPRINT}",
            self.text,
        )
        self.assertNotIn("min_changed_domains:", self.text)

    def test_existing_tracker_is_updated_and_assignment_is_retryable(self) -> None:
        self.assertIn(
            '"<!-- agentic-developer-doc-refresh:weekly -->" in:body',
            self.text,
        )
        self.assertIn("REPORT_FINGERPRINT", self.text)
        self.assertIn("agentic-developer-doc-refresh-run:${REPORT_FINGERPRINT}", self.text)
        self.assertIn("gh issue comment", self.text)
        self.assertIn("steps.task.outputs.issue != ''", self.text)
        self.assertIn("gh issue view \"$ISSUE_NUMBER\"", self.text)
        self.assertIn('gh issue edit "$ISSUE_NUMBER"', self.text)
        self.assertIn('--add-label "queue/copilot"', self.text)
        self.assertIn("ASSIGNED", self.text)
        self.assertIn('.author.login == "github-actions[bot]"', self.text)
        self.assertIn("queue/copilot", self.text)
        self.assertIn('--add-label "priority:medium"', self.text)

    def test_producer_contracts_emit_required_execution_manifests(self) -> None:
        benchmark = (
            REPO_ROOT / ".github/workflows/reusable-benchmark-runner.yml"
        ).read_text(encoding="utf-8")
        coverage = (
            REPO_ROOT / ".github/workflows/coverage-report-nightly.yml"
        ).read_text(encoding="utf-8")
        cmake = (
            REPO_ROOT / ".github/workflows/reusable-cmake-build.yml"
        ).read_text(encoding="utf-8")

        self.assertIn('"schema_version": 1', benchmark)
        self.assertIn(
            '"run_attempt": int(os.environ["BENCHMARK_RUN_ATTEMPT"])',
            benchmark,
        )
        self.assertIn('"case_names": sorted(case_names)', benchmark)
        self.assertIn("coverage-run-manifest.json", coverage)
        self.assertIn('"CMAKE_BUILD_TYPE": "Debug"', coverage)
        self.assertIn("--run-attempt", cmake)

    def test_manual_dry_run_suppresses_issue_writes(self) -> None:
        self.assertIn(
            "github.event_name != 'workflow_dispatch' || inputs.dry_run != true",
            self.text,
        )
        self.assertIn("if-no-files-found: error", self.text)

    def test_copilot_assignment_requires_draft_pr_contract(self) -> None:
        self.assertIn("gh agent-task create", self.text)
        self.assertIn("CODING WORKFLOW", self.text)
        self.assertIn("Convert the plan into concrete TODOs", self.text)
        self.assertIn("AUTONOMOUS DECISION POLICY", self.text)
        self.assertIn("GH_TOKEN: ${{ secrets.THEMIS_TOKEN }}", self.text)
        self.assertIn("Fixes #$ISSUE_NUMBER", self.text)
        dispatch = self.text.split("- name: Assign Copilot to source audit task", 1)[1]
        dispatch = dispatch.split("- name: Write dispatch summary", 1)[0]
        self.assertIn("GH_TOKEN: ${{ secrets.THEMIS_TOKEN }}", dispatch)
        self.assertNotIn("GH_TOKEN: ${{ github.token }}", dispatch)
        self.assertIn("without returning agent task evidence", self.text)
        self.assertIn("Preserve the repository PR template", self.text)
        self.assertIn("draft PR against", self.text)
        self.assertIn("develop", self.text)
        self.assertIn(
            "github.event_name == 'schedule' || "
            "inputs.copilot_dispatch_enabled != false",
            self.text,
        )
        self.assertNotRegex(self.text, r"\bgh\s+pr\s+merge\b")
        self.assertNotRegex(self.text, r"pull-requests:\s*write")

    def test_permissions_are_separated_by_job(self) -> None:
        scan_block = re.search(r"  scan:(.*?)(?=\n  dispatch:)", self.text, re.DOTALL)
        self.assertIsNotNone(scan_block)
        self.assertIn("contents: read", scan_block.group(1))
        self.assertIn("actions: read", scan_block.group(1))
        self.assertIn("issues: read", scan_block.group(1))
        self.assertIn("pull-requests: read", scan_block.group(1))
        self.assertNotIn("issues: write", scan_block.group(1))

        dispatch_block = re.search(r"  dispatch:(.*?)(?=\n  run-summary:)", self.text, re.DOTALL)
        self.assertIsNotNone(dispatch_block)
        self.assertIn("issues: write", dispatch_block.group(1))
        self.assertNotIn("contents: write", dispatch_block.group(1))


if __name__ == "__main__":
    unittest.main()
