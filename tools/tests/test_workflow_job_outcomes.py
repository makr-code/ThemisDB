from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "ci" / "workflow_job_outcomes.py"
MANIFEST = ROOT / ".github" / "workflow-job-outcomes.json"


def run_tool(root: Path, *arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(SCRIPT), "--root", str(root), *arguments],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )


def test_repository_manifest_covers_every_workflow_job() -> None:
    result = run_tool(ROOT)
    assert result.returncode == 0, result.stdout + result.stderr
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    job_count = sum(len(jobs) for jobs in manifest["jobs"].values())
    assert f"{job_count} jobs" in result.stdout


def test_classifier_and_signature_drift_are_fail_closed(tmp_path: Path) -> None:
    workflow_dir = tmp_path / ".github" / "workflows"
    workflow_dir.mkdir(parents=True)
    workflow = workflow_dir / "sample.yml"
    workflow.write_text(
        yaml.safe_dump({
            "name": "Sample",
            "jobs": {
                "build": {
                    "name": "Build: focused",
                    "runs-on": "ubuntu-latest",
                    "steps": [{"run": "echo build"}],
                },
                "publish": {
                    "name": "Publish: image",
                    "runs-on": "ubuntu-latest",
                    "steps": [{"run": "echo publish"}],
                },
                "observe": {
                    "name": "Validate: Run Summary",
                    "runs-on": "ubuntu-latest",
                    "steps": [{"run": "echo summary"}],
                },
                "optional": {
                    "name": "Optional observation",
                    "runs-on": "ubuntu-latest",
                    "continue-on-error": True,
                    "steps": [{"run": "echo warning"}],
                },
                "propagate": {
                    "name": "Validate: Run Summary",
                    "runs-on": "ubuntu-latest",
                    "steps": [{"run": "echo failure; exit 1"}],
                },
            },
        }),
        encoding="utf-8",
    )
    created = run_tool(tmp_path, "--write")
    assert created.returncode == 0, created.stdout + created.stderr
    data = json.loads(
        (tmp_path / ".github" / "workflow-job-outcomes.json").read_text(encoding="utf-8")
    )
    assert data["jobs"]["sample.yml"]["build"]["class"] == "error-issue"
    assert data["jobs"]["sample.yml"]["publish"]["class"] == "error-summary"
    assert data["jobs"]["sample.yml"]["observe"]["class"] == "info-summary"
    assert data["jobs"]["sample.yml"]["optional"]["class"] == "warning-summary"
    assert data["jobs"]["sample.yml"]["propagate"]["class"] == "error-summary"

    refreshed = run_tool(tmp_path, "--write", "--apply-nonblocking")
    assert refreshed.returncode == 0, refreshed.stdout + refreshed.stderr
    checked = run_tool(tmp_path)
    assert checked.returncode == 0, checked.stdout + checked.stderr
    aligned = yaml.safe_load(workflow.read_text(encoding="utf-8"))
    assert aligned["jobs"]["observe"]["continue-on-error"] is True
    assert "continue-on-error" not in aligned["jobs"]["propagate"]

    changed = yaml.safe_load(workflow.read_text(encoding="utf-8"))
    changed["jobs"]["build"]["steps"][0]["run"] = "echo changed"
    workflow.write_text(yaml.safe_dump(changed), encoding="utf-8")
    drift = run_tool(tmp_path)
    assert drift.returncode == 1
    assert "Job signature changed: sample.yml:build" in drift.stderr


def test_manifest_classes_expose_feedback_policy() -> None:
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    assert manifest["classes"]["error-issue"]["feedback"] == "issue-eligible"
    assert manifest["classes"]["error-summary"]["feedback"] == "summary-only"
    assert manifest["classes"]["warning-summary"]["blocking"] is False
    assert manifest["classes"]["info-summary"]["blocking"] is False
