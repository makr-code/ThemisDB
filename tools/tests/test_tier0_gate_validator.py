from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

VALIDATOR_PATH = (
    Path(__file__).resolve().parents[2]
    / ".github"
    / "scripts"
    / "tier0_gate_validator.py"
)
SPEC = importlib.util.spec_from_file_location("tier0_gate_validator", VALIDATOR_PATH)
assert SPEC is not None and SPEC.loader is not None
tier0_gate_validator = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = tier0_gate_validator
SPEC.loader.exec_module(tier0_gate_validator)


class Tier0GateValidatorPhaseTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp_dir = tempfile.TemporaryDirectory()
        self.repo = Path(self.temp_dir.name)
        self._git("init", "-q")
        self._git("config", "user.email", "test@example.invalid")
        self._git("config", "user.name", "Tier 0 Test")
        self.roadmap = Path("src/example/ROADMAP.md")
        (self.repo / self.roadmap).parent.mkdir(parents=True)

    def tearDown(self) -> None:
        self.temp_dir.cleanup()

    def _git(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            ["git", "-C", str(self.repo), *args],
            check=True,
            capture_output=True,
            text=True,
        )

    def _commit(self, content: str, message: str) -> str:
        (self.repo / self.roadmap).write_text(content, encoding="utf-8")
        self._git("add", self.roadmap.as_posix())
        self._git("commit", "-qm", message)
        return self._git("rev-parse", "HEAD").stdout.strip()

    def test_new_phase_completion_requires_signoff_and_evidence(self) -> None:
        base = self._commit(
            "## Implementation Phases\n\n### Phase 1\n- [ ] Build contract\n",
            "base",
        )
        head = self._commit(
            "## Implementation Phases\n\n### Phase 1\n- [x] Build contract\n",
            "close phase",
        )

        result = tier0_gate_validator.validate_module_phase_changes(
            self.repo,
            self.roadmap,
            base,
            head,
        )

        self.assertEqual(result["status"], "FAIL")
        self.assertIn("closure sign-off", result["gates"][0]["details"])

    def test_complete_phase_closure_accepts_explicit_evidence(self) -> None:
        base = self._commit(
            "## Implementation Phases\n\n### Phase 1\n- [ ] Build contract\n",
            "base",
        )
        head = self._commit(
            """## Implementation Phases

### Phase 1
- [x] Build contract
  - Evidence: tests/example/test_contract.cpp

<!-- PHASE_CLOSURE_SIGN_OFF:
Module: example
Phase: 1
Approved By: @owner
Approval Date: 2026-12-19
Acceptance Criteria: 1 item, 1 test
Merge Commit: abc1234
-->
""",
            "close phase",
        )

        result = tier0_gate_validator.validate_module_phase_changes(
            self.repo,
            self.roadmap,
            base,
            head,
        )

        self.assertEqual(result["status"], "PASS")

    def test_phase_regression_is_blocked_even_with_signoff(self) -> None:
        base = self._commit(
            "## Implementation Phases\n\n### Phase 1\n- [x] Build contract\n",
            "base",
        )
        head = self._commit(
            "## Implementation Phases\n\n### Phase 1\n- [ ] Build contract\n",
            "regress phase",
        )

        result = tier0_gate_validator.validate_module_phase_changes(
            self.repo,
            self.roadmap,
            base,
            head,
        )

        self.assertEqual(result["status"], "FAIL")
        self.assertIn("reopened", result["gates"][0]["details"])

    def test_new_completed_task_and_removed_completed_task_are_blocked(self) -> None:
        base = self._commit(
            "## Implementation Phases\n\n"
            "### Phase 1\n"
            "- [ ] Existing task\n"
            "- [x] Locked task\n",
            "base",
        )
        head = self._commit(
            "## Implementation Phases\n\n"
            "### Phase 1\n"
            "- [ ] Existing task\n"
            "- [x] Newly added complete task\n"
            "  - Evidence: tests/example/test_new.cpp\n",
            "change tasks",
        )

        result = tier0_gate_validator.validate_module_phase_changes(
            self.repo,
            self.roadmap,
            base,
            head,
        )

        self.assertEqual(result["status"], "FAIL")
        self.assertTrue(any("closure sign-off" in gate["details"] for gate in result["gates"]))
        self.assertTrue(any("removed or renamed" in gate["details"] for gate in result["gates"]))


if __name__ == "__main__":
    unittest.main()
