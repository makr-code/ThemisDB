from __future__ import annotations

import tempfile
from pathlib import Path

from tools.ci.check_workflow_timeouts import apply_timeouts, missing_jobs


def test_missing_direct_job_receives_classified_timeout(tmp_path: Path) -> None:
    workflow = tmp_path / "release-example.yml"
    workflow.write_text(
        """name: Example
on: workflow_dispatch
jobs:
  publish:
    runs-on: ubuntu-latest
    steps:
      - run: echo publish
  summary:
    runs-on: ubuntu-latest
    steps:
      - run: echo summary
  reusable:
    uses: ./.github/workflows/other.yml
""",
        encoding="utf-8",
    )

    missing = missing_jobs(workflow)
    assert missing == [("publish", 180), ("summary", 15)]
    apply_timeouts(workflow, missing)
    assert missing_jobs(workflow) == []
    text = workflow.read_text(encoding="utf-8")
    assert "timeout-minutes: 180" in text
    assert "timeout-minutes: 15" in text
    assert text.count("timeout-minutes:") == 2
