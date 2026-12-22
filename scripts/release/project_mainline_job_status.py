#!/usr/bin/env python3
"""Fail unless exact Mainline jobs completed successfully."""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys


def read_jobs(repository: str, run_id: int) -> list[dict[str, object]]:
    result = subprocess.run(
        [
            "gh",
            "api",
            "--paginate",
            "--slurp",
            f"repos/{repository}/actions/runs/{run_id}/jobs?per_page=100",
        ],
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise RuntimeError(f"Unable to read Mainline jobs: {result.stderr.strip()}")
    try:
        pages = json.loads(result.stdout)
    except json.JSONDecodeError as error:
        raise RuntimeError(f"GitHub returned invalid job JSON: {error}") from error
    jobs: list[dict[str, object]] = []
    for page in pages:
        if isinstance(page, dict) and isinstance(page.get("jobs"), list):
            jobs.extend(page["jobs"])
    return jobs


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY", ""))
    parser.add_argument(
        "--run-id",
        type=int,
        required=True,
        help="Completed Mainline Actions run ID",
    )
    parser.add_argument("--job-regex", action="append", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    try:
        jobs = read_jobs(args.repository, args.run_id)
        failures = []
        matches = []
        for raw_pattern in args.job_regex:
            pattern = re.compile(raw_pattern, re.IGNORECASE)
            selected = [job for job in jobs if pattern.search(str(job.get("name", "")))]
            if len(selected) != 1:
                failures.append(
                    f"{raw_pattern}: expected exactly one job, found {len(selected)}"
                )
                continue
            job = selected[0]
            matches.append(job)
            if job.get("conclusion") != "success":
                failures.append(
                    f"{job.get('name')}: {job.get('conclusion') or job.get('status')}"
                )

        summary = [
            f"## {args.summary}",
            "",
            f"- Source Mainline run: `{args.run_id}`",
            "",
            "| Job | Conclusion |",
            "|---|---|",
        ]
        summary.extend(
            f"| `{job.get('name')}` | {job.get('conclusion')} |"
            for job in matches
        )
        summary_path = os.environ.get("GITHUB_STEP_SUMMARY")
        if summary_path:
            with open(summary_path, "a", encoding="utf-8") as stream:
                stream.write("\n".join(summary) + "\n")
        if failures:
            for failure in failures:
                print(f"::error::{failure}", file=sys.stderr)
            return 1
        print(
            f"{args.summary}: {len(matches)} exact Mainline job(s) passed."
        )
        return 0
    except RuntimeError as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
