#!/usr/bin/env python3
"""Enforce least-privilege and release trust policy for workflow files."""

from __future__ import annotations

import argparse
from pathlib import Path

import yaml


REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = REPO_ROOT / ".github" / "workflows"
PRIVILEGED_EVENTS = {"workflow_run", "pull_request_target"}


def _on(workflow: dict) -> dict:
    value = workflow.get("on") or workflow.get(True) or {}
    return value if isinstance(value, dict) else {}


def validate_workflow(path: Path) -> list[str]:
    workflow = yaml.load(path.read_text(encoding="utf-8"), Loader=yaml.BaseLoader) or {}
    violations: list[str] = []
    permissions = workflow.get("permissions") or {}
    if isinstance(permissions, dict):
        for permission, level in permissions.items():
            if str(level).lower() == "write":
                violations.append(
                    f"{path}: workflow-level {permission}: write must be moved to the mutating job"
                )

    events = _on(workflow)
    privileged = bool(PRIVILEGED_EVENTS.intersection(events))
    for job_name, job in (workflow.get("jobs") or {}).items():
        if not isinstance(job, dict):
            continue
        if privileged and str(job.get("uses", "")).endswith("/release-build-matrix.yml"):
            cache_write = (job.get("with") or {}).get("cache_write_enabled")
            if not isinstance(cache_write, str) or "workflow_run" not in cache_write:
                violations.append(
                    f"{path}: {job_name} must disable cache writes for workflow_run builds"
                )

    if path.name == "release-mainline.yml":
        package = (workflow.get("jobs") or {}).get("package") or {}
        package_steps = package.get("steps") or []
        if not any(
            isinstance(step, dict)
            and "attest-build-provenance" in str(step.get("uses", ""))
            for step in package_steps
        ):
            violations.append(f"{path}: package job must attest final release artifacts")
        validate = (workflow.get("jobs") or {}).get("validate-release-manifest") or {}
        if not any(
            "gh attestation verify" in str(step.get("run", ""))
            for step in (validate.get("steps") or [])
            if isinstance(step, dict)
        ):
            violations.append(f"{path}: manifest validation must verify release attestations")

    return violations


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    violations = [
        violation
        for path in sorted(WORKFLOWS_DIR.glob("*.yml"))
        for violation in validate_workflow(path)
    ]
    for violation in violations:
        print(f"::error::{violation}")
    return 1 if violations else 0


if __name__ == "__main__":
    raise SystemExit(main())
