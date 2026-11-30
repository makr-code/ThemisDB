from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = ROOT / ".github" / "workflows" / "gate-release-benchmark-validation.yml"


class ReleaseBenchmarkGateFailClosedTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        jobs = workflow["jobs"]
        decision_steps = jobs["release_gate_decision"]["steps"]
        summary_steps = jobs["gate_summary"]["steps"]
        cls.decision_script = next(
            step["run"] for step in decision_steps if step.get("name") == "Parse gate status"
        )
        cls.summary_script = next(
            step["run"]
            for step in summary_steps
            if step.get("name") == "Propagate release gate failures to summary check"
        )

    def _run_script(self, script: str, **values: str) -> subprocess.CompletedProcess[str]:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output_path = Path(temporary_directory) / "github-output"
            environment = os.environ.copy()
            environment.update(values)
            environment["GITHUB_OUTPUT"] = str(output_path)
            return subprocess.run(
                ["bash", "-e", "-c", script],
                check=False,
                capture_output=True,
                text=True,
                env=environment,
            )

    def test_pass_and_warn_gate_results_succeed(self) -> None:
        for status in ("PASS", "WARN"):
            with self.subTest(status=status):
                result = self._run_script(
                    self.decision_script,
                    AUDIT_RESULT="success",
                    GATE_STATUS=status,
                    REPORT_ONLY="false",
                )
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_fail_gate_result_requires_explicit_report_only(self) -> None:
        blocking = self._run_script(
            self.decision_script,
            AUDIT_RESULT="success",
            GATE_STATUS="FAIL",
            REPORT_ONLY="false",
        )
        self.assertNotEqual(blocking.returncode, 0)

        report_only = self._run_script(
            self.decision_script,
            AUDIT_RESULT="success",
            GATE_STATUS="FAIL",
            REPORT_ONLY="true",
        )
        self.assertEqual(report_only.returncode, 0, report_only.stderr)

    def test_unknown_status_fails_even_in_report_only_mode(self) -> None:
        result = self._run_script(
            self.decision_script,
            AUDIT_RESULT="success",
            GATE_STATUS="UNKNOWN",
            REPORT_ONLY="true",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("no valid decision", result.stdout + result.stderr)

    def test_failed_audit_cannot_be_hidden_by_report_only(self) -> None:
        result = self._run_script(
            self.decision_script,
            AUDIT_RESULT="failure",
            GATE_STATUS="UNKNOWN",
            REPORT_ONLY="true",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("audit job did not succeed", result.stdout + result.stderr)

    def test_required_summary_check_propagates_upstream_failures(self) -> None:
        passed = self._run_script(
            self.summary_script,
            AUDIT_RESULT="success",
            DECISION_RESULT="success",
        )
        self.assertEqual(passed.returncode, 0, passed.stderr)

        for audit_result, decision_result in (
            ("failure", "success"),
            ("success", "failure"),
        ):
            with self.subTest(audit_result=audit_result, decision_result=decision_result):
                failed = self._run_script(
                    self.summary_script,
                    AUDIT_RESULT=audit_result,
                    DECISION_RESULT=decision_result,
                )
                self.assertNotEqual(failed.returncode, 0)


if __name__ == "__main__":
    unittest.main()
