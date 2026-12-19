from __future__ import annotations

from pathlib import Path

from tools.ci.check_workflow_security_policy import WORKFLOWS_DIR, validate_workflow


def test_workflow_security_policy_repository_wide() -> None:
    violations = [
        violation
        for path in sorted(WORKFLOWS_DIR.glob("*.yml"))
        for violation in validate_workflow(path)
    ]
    assert violations == []


def test_workflow_security_policy_rejects_top_level_write(tmp_path: Path) -> None:
    workflow = tmp_path / "unsafe.yml"
    workflow.write_text(
        """name: Unsafe
on: workflow_dispatch
permissions:
  contents: write
jobs:
  test:
    runs-on: ubuntu-latest
    steps:
      - run: echo test
""",
        encoding="utf-8",
    )
    assert any("workflow-level" in item for item in validate_workflow(workflow))
