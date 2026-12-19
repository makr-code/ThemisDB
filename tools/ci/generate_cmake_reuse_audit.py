#!/usr/bin/env python3
"""Generate the repository CMake/Ctest reuse inventory."""

from __future__ import annotations

import argparse
import csv
import re
from pathlib import Path

import yaml


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_WORKFLOWS = REPO_ROOT / ".github" / "workflows"
DEFAULT_OUTPUT = DEFAULT_WORKFLOWS / "cmake-reuse-audit.csv"
REUSABLE_CMAKE = "./.github/workflows/reusable-cmake-build.yml"
DIRECT_COMMAND = re.compile(
    r"(?m)(?:^|[;&|]\s*|\n\s*)(?:cmake|ctest|cpack)\b"
)


def classify_workflow(path: Path) -> tuple[str, str, str]:
    document = yaml.load(path.read_text(encoding="utf-8"), Loader=yaml.BaseLoader) or {}
    jobs = document.get("jobs") or {}
    uses_reusable = any(
        isinstance(job, dict) and job.get("uses") == REUSABLE_CMAKE
        for job in jobs.values()
    )
    direct_commands = any(
        isinstance(step, dict)
        and isinstance(step.get("run"), str)
        and DIRECT_COMMAND.search(step["run"])
        for job in jobs.values()
        if isinstance(job, dict)
        for step in (job.get("steps") or [])
    )

    if uses_reusable:
        classification = "uses reusable-cmake-build.yml"
    elif direct_commands:
        classification = "direct/inline CMake-or-CTest"
    else:
        classification = "exception-or-not-relevant"

    return (
        "yes" if uses_reusable else "no",
        "yes" if direct_commands else "no",
        classification,
    )


def generate_audit(workflows_dir: Path, output_path: Path) -> int:
    workflows = sorted(workflows_dir.glob("*.yml"))
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow((
            "workflow",
            "uses_reusable_cmake_build",
            "inline_cmake_or_ctest",
            "classification",
        ))
        for workflow in workflows:
            writer.writerow((workflow.name, *classify_workflow(workflow)))
    return len(workflows)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workflows-dir", type=Path, default=DEFAULT_WORKFLOWS)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    count = generate_audit(args.workflows_dir, args.output)
    print(f"Generated {args.output} for {count} workflows.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
