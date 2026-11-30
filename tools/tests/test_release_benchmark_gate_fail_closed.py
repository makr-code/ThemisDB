from __future__ import annotations

import json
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
        audit_steps = jobs["audit_benchmarks"]["steps"]
        decision_steps = jobs["release_gate_decision"]["steps"]
        summary_steps = jobs["gate_summary"]["steps"]
        cls.audit_script = next(
            step["run"]
            for step in audit_steps
            if step.get("name") == "Evaluate release gate decision"
        )
        cls.decision_script = next(
            step["run"] for step in decision_steps if step.get("name") == "Parse gate status"
        )
        cls.summary_script = next(
            step["run"]
            for step in summary_steps
            if step.get("name") == "Propagate release gate failures to summary check"
        )
        cls.release_comment = next(
            step
            for step in decision_steps
            if step.get("name") == "Comment on release issue with gate result"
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

    def _run_audit_script(self, audit: dict) -> tuple[subprocess.CompletedProcess[str], str]:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output_path = Path(temporary_directory) / "github-output"
            environment = os.environ.copy()
            environment["AUDIT_JSON"] = json.dumps(audit)
            environment["GITHUB_OUTPUT"] = str(output_path)
            result = subprocess.run(
                ["bash", "-e", "-c", self.audit_script],
                check=False,
                capture_output=True,
                text=True,
                env=environment,
            )
            output = output_path.read_text(encoding="utf-8") if output_path.exists() else ""
            return result, output

    def test_audit_decision_emits_pass_and_fail_without_hiding_fail(self) -> None:
        for registered, expected_status in ((1, "PASS"), (0, "FAIL")):
            with self.subTest(expected_status=expected_status):
                result, output = self._run_audit_script(
                    {
                        "summary": {"ctest_coverage_percent": 100 if registered else 0},
                        "targets_by_module": {
                            "llm": {"with_source": 1, "ctest_registered": registered}
                        },
                        "findings": {},
                    }
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f"status={expected_status}", output)

                decision = self._run_script(
                    self.decision_script,
                    AUDIT_RESULT="success",
                    GATE_STATUS=expected_status,
                    REPORT_ONLY="false",
                )
                if expected_status == "FAIL":
                    self.assertNotEqual(decision.returncode, 0)
                else:
                    self.assertEqual(decision.returncode, 0, decision.stderr)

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

    def test_failure_report_runs_after_blocking_decision(self) -> None:
        self.assertIn("always()", self.release_comment["if"])


if __name__ == "__main__":
    unittest.main()
