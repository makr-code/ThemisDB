from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
POLICY = ROOT / "tools" / "ci" / "check_ci_feedback_policy.py"
ACTION = ROOT / ".github" / "actions" / "status-flags-and-issues" / "action.yml"


def test_ci_feedback_policy_matches_current_legacy_surface() -> None:
    result = subprocess.run(
        [sys.executable, str(POLICY)],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    assert "new direct issue/PR mutations blocked" in result.stdout


def test_feedback_router_has_threshold_dry_run_recovery_and_pr_contract() -> None:
    text = ACTION.read_text(encoding="utf-8")
    for required in (
        "failure-fingerprint:",
        "occurrence-count:",
        "required-occurrences:",
        "recovery-run-count:",
        "close-after-recoveries:",
        "dry-run:",
        "occurrence threshold not met",
        "recovery threshold not met",
        "state_reason:",
        "upsert_pr",
        "github.rest.pulls.create",
        "dry-run-pr-replace",
        "pull.head?.repo?.full_name === `${owner}/${repo}`",
    ):
        assert required in text


def test_legacy_exceptions_are_owned_and_timed() -> None:
    config = json.loads(
        (ROOT / "tools" / "ci" / "ci_feedback_legacy_allowlist.json").read_text(
            encoding="utf-8"
        )
    )
    approved = config["approved"]
    assert approved
    assert len({(item["file"], item["kind"]) for item in approved}) == len(approved)
    assert all(item["owner"] and item["removal_target"] for item in approved)
