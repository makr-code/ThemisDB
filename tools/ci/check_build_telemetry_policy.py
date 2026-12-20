#!/usr/bin/env python3
"""Require transparent build telemetry on every direct CMake/CTest job."""

from __future__ import annotations

import re
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github" / "workflows"
TELEMETRY_ACTION = "./.github/actions/build-telemetry"
BUILD_COMMAND = re.compile(
    r"""(?mx)
    (?:^|&&|\|\||;|\$\()\s*
    (?:(?:if|then|elif|do|sudo|command|exec|time|env|!)\s+)*
    (?:[A-Za-z_][A-Za-z0-9_]*=(?:"[^"]*"|'[^']*'|\S+)\s+)*
    (?:[^\s"';&|]*/)?
    (?:cmake|ctest|ninja|cpack)(?:\.(?:exe|cmd))?(?=$|[\s;&|])
    """
)
FALSE_POSITIVE_JOBS = {("release-build-matrix.yml", "prepare-release-matrix")}


def main() -> int:
    missing: list[str] = []
    covered = 0
    for path in sorted(WORKFLOWS.glob("*.yml")):
        data = yaml.safe_load(path.read_text(encoding="utf-8")) or {}
        for job_name, job in (data.get("jobs") or {}).items():
            if not isinstance(job, dict) or (path.name, job_name) in FALSE_POSITIVE_JOBS:
                continue
            steps = job.get("steps", [])
            command_text = "\n".join(
                str(step.get("run", "")) for step in steps if isinstance(step, dict)
            )
            if not BUILD_COMMAND.search(command_text):
                continue
            has_adapter = any(
                str(step.get("uses", "")).endswith("/.github/actions/build-telemetry")
                for step in steps
                if isinstance(step, dict)
            )
            if path.name == "reusable-cmake-build.yml" and not has_adapter:
                missing.append(f"{path.name}:{job_name}")
            elif not has_adapter and str(job.get("uses", "")) != "./.github/workflows/reusable-cmake-build.yml":
                missing.append(f"{path.name}:{job_name}")
            else:
                covered += 1

    if missing:
        for item in missing:
            print(f"Build telemetry adapter missing: {item}")
        return 1
    print(f"Build telemetry policy passed: {covered} direct/reusable build jobs covered")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
