#!/usr/bin/env python3
"""Require safe timeout budgets for every job that executes directly."""

from __future__ import annotations

import argparse
import re
from pathlib import Path

import yaml


REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = REPO_ROOT / ".github" / "workflows"
JOB_HEADER = re.compile(r"^  ([A-Za-z0-9_-]+):\s*(?:#.*)?$")
RUNS_ON = re.compile(r"^    runs-on:\s*.+$")

LIGHT_JOB_TOKENS = (
    "summary",
    "feedback",
    "status",
    "notify",
    "finalize",
    "mark-",
    "detect",
    "preflight",
    "pre-validation",
    "validate-inputs",
    "gate-summary",
    "gate_status",
    "report",
    "command-help",
    "label",
    "collect-artifacts",
    "publish-results",
    "verify-results",
    "check-results",
)


def timeout_for(path: Path, job_name: str) -> int:
    lower = job_name.lower()
    name = path.name
    if any(token in lower for token in LIGHT_JOB_TOKENS):
        return 15
    if name.startswith(("build-", "coverage-", "msvc", "security-", "wave-")):
        return 360
    if name.startswith(("release-", "edition-")):
        return 180
    if name.startswith(("gate-", "test-", "maintenance-", "compliance-", "reusable-", "copilot-", "crda")):
        return 60
    return 30


def missing_jobs(path: Path) -> list[tuple[str, int]]:
    document = yaml.load(path.read_text(encoding="utf-8"), Loader=yaml.BaseLoader) or {}
    missing: list[tuple[str, int]] = []
    for name, job in (document.get("jobs") or {}).items():
        if not isinstance(job, dict):
            continue
        if "uses" in job or "timeout-minutes" in job:
            continue
        if "runs-on" in job:
            missing.append((name, timeout_for(path, name)))
    return missing


def apply_timeouts(path: Path, fixes: list[tuple[str, int]]) -> None:
    lines = path.read_text(encoding="utf-8").splitlines()
    replacements: dict[str, str] = {}
    for job_name, minutes in fixes:
        start = next(
            index for index, line in enumerate(lines)
            if (match := JOB_HEADER.match(line)) and match.group(1) == job_name
        )
        end = next(
            (
                index for index in range(start + 1, len(lines))
                if JOB_HEADER.match(lines[index])
            ),
            len(lines),
        )
        runs_on = next(
            (index for index in range(start + 1, end) if RUNS_ON.match(lines[index])),
            None,
        )
        if runs_on is None:
            raise ValueError(f"{path}: job {job_name} has no runs-on line")
        replacements[job_name] = f"    timeout-minutes: {minutes}"
        lines.insert(runs_on + 1, replacements[job_name])

    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fix", action="store_true", help="Insert inferred timeout budgets")
    args = parser.parse_args()

    failures = 0
    for path in sorted(WORKFLOWS_DIR.glob("*.yml")):
        missing = missing_jobs(path)
        if args.fix and missing:
            apply_timeouts(path, missing)
            print(f"{path.name}: added {len(missing)} timeout budget(s)")
            continue
        for name, suggested in missing:
            failures += 1
            print(f"{path}: {name} missing timeout-minutes (suggested {suggested})")

    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
