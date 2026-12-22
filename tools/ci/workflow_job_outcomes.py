#!/usr/bin/env python3
"""Generate and enforce the outcome/feedback classification for every workflow job."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from collections import Counter
from pathlib import Path
from typing import Any

import yaml


DEFAULT_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_MANIFEST = ".github/workflow-job-outcomes.json"

CLASSES = {
    "error-issue": {
        "severity": "error",
        "blocking": True,
        "feedback": "issue-eligible",
        "rationale": (
            "Hard build, test, security, package or gate failure. Create one issue "
            "only when actionable code evidence exists and the CI feedback router "
            "accepts its deduplication/threshold policy; otherwise use the summary."
        ),
    },
    "error-summary": {
        "severity": "error",
        "blocking": True,
        "feedback": "summary-only",
        "rationale": (
            "Hard release, approval, publication, configuration or operational "
            "failure. Do not create a code issue; expose evidence in the run summary "
            "and, where applicable, the approval/status tracker."
        ),
    },
    "warning-summary": {
        "severity": "warning",
        "blocking": False,
        "feedback": "summary-only",
        "rationale": (
            "Explicitly non-blocking observation. Record a warning and decision in "
            "the run summary; never create an issue from a single warning."
        ),
    },
    "info-summary": {
        "severity": "info",
        "blocking": False,
        "feedback": "summary-only",
        "rationale": (
            "Run summary, notification, status-label or feedback-routing job. It "
            "reports the outcome of other classified jobs and is not an independent defect."
        ),
    },
}

INFO_JOB_ID = re.compile(
    r"(?:^run[-_]summary$|[-_]summary$|^summary$|[-_]feedback$|^feedback$|"
    r"^notify(?:[-_].*)?$|^gate[-_]status$|^wrapper[-_]summary$|"
    r"^update[-_]build[-_]labels$|^mark[-_]release[-_]pending$|"
    r"^finalize[-_]release[-_]status$)",
    re.IGNORECASE,
)
ACTIONABLE_DISPLAY = re.compile(
    r"^(?:Build|Validate|Gate|Security|Benchmark|Analyze|Test|Scan)\\b",
    re.IGNORECASE,
)
ACTIONABLE_ID = re.compile(
    r"(?:build|compile|test|cmake|ctest|lint|scan|smoke|sanitizer|package|"
    r"container|benchmark|validate|validation|security|fuzz)",
    re.IGNORECASE,
)
FAILURE_PROPAGATION = re.compile(
    r"(?:exit 1|core\.setFailed|throw new Error|::error::)",
    re.IGNORECASE,
)


def load_workflows(root: Path) -> dict[str, dict[str, Any]]:
    workflows: dict[str, dict[str, Any]] = {}
    directory = root / ".github" / "workflows"
    for path in sorted(directory.glob("*.yml")):
        data = yaml.safe_load(path.read_text(encoding="utf-8")) or {}
        jobs = data.get("jobs")
        if not isinstance(jobs, dict):
            raise ValueError(f"{path}: workflows must define a jobs mapping")
        workflows[path.name] = jobs
    return workflows


def source_signature(job: dict[str, Any]) -> str:
    canonical = json.dumps(job, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()[:16]


def default_class(job_id: str, job: dict[str, Any]) -> str:
    display = str(job.get("name") or job_id)
    if (
        FAILURE_PROPAGATION.search(json.dumps(job, ensure_ascii=False))
        and (
            INFO_JOB_ID.search(job_id)
            or re.search(r"summary|feedback|status|notify", display, re.IGNORECASE)
        )
    ):
        return "error-summary"
    if INFO_JOB_ID.search(job_id) or re.search(
        r"(?:run summary|workflow run summary|publication approval summary|"
        r"feedback \(|failure feedback|notify |notify build completion)",
        display,
        re.IGNORECASE,
    ):
        return "info-summary"
    if (
        job.get("continue-on-error") is True
        or str(job.get("continue-on-error")).lower() == "true"
    ):
        return "warning-summary"
    if ACTIONABLE_DISPLAY.search(display) or ACTIONABLE_ID.search(job_id):
        return "error-issue"
    return "error-summary"


def expected_jobs(workflows: dict[str, dict[str, Any]]) -> dict[str, dict[str, str]]:
    return {
        workflow: {
            job_id: {
                "class": default_class(job_id, job),
                "signature": source_signature(job),
                "nonblocking": (
                    job.get("continue-on-error") is True
                    or str(job.get("continue-on-error", "")).lower() == "true"
                ),
            }
            for job_id, job in sorted(jobs.items())
        }
        for workflow, jobs in sorted(workflows.items())
    }


def read_manifest(path: Path) -> dict[str, Any]:
    if not path.is_file():
        raise ValueError(f"Missing workflow job outcome manifest: {path}")
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("version") != 1 or not isinstance(data.get("jobs"), dict):
        raise ValueError(f"{path}: expected version 1 and a jobs mapping")
    return data


def check_manifest(root: Path, manifest_path: Path) -> tuple[list[str], Counter[str]]:
    data = read_manifest(manifest_path)
    actual = expected_jobs(load_workflows(root))
    configured = data["jobs"]
    errors: list[str] = []
    counts: Counter[str] = Counter()

    for workflow, jobs in sorted(actual.items()):
        if workflow not in configured:
            errors.append(f"Missing workflow classification: {workflow}")
            continue
        if not isinstance(configured[workflow], dict):
            errors.append(f"Invalid workflow classification mapping: {workflow}")
            continue
        actual_ids = set(jobs)
        configured_ids = set(configured[workflow])
        for job_id in sorted(actual_ids - configured_ids):
            errors.append(f"Missing job classification: {workflow}:{job_id}")
        for job_id in sorted(configured_ids - actual_ids):
            errors.append(f"Stale job classification: {workflow}:{job_id}")
        for job_id in sorted(actual_ids & configured_ids):
            entry = configured[workflow][job_id]
            if not isinstance(entry, dict):
                errors.append(f"Invalid job classification: {workflow}:{job_id}")
                continue
            job_class = entry.get("class")
            if job_class not in CLASSES:
                errors.append(
                    f"Unknown class '{job_class}' for {workflow}:{job_id}"
                )
            elif entry.get("signature") != jobs[job_id]["signature"]:
                errors.append(f"Job signature changed: {workflow}:{job_id}")
            else:
                configured_nonblocking = not CLASSES[job_class]["blocking"]
                actual_nonblocking = jobs[job_id]["nonblocking"]
                if configured_nonblocking != actual_nonblocking:
                    errors.append(
                        f"Blocking behavior mismatch for {workflow}:{job_id}: "
                        f"class={job_class}, continue-on-error={actual_nonblocking}"
                    )
            counts[job_class] += 1

    for workflow in sorted(set(configured) - set(actual)):
        errors.append(f"Stale workflow classification: {workflow}")
    return errors, counts


def write_manifest(
    root: Path, manifest_path: Path, *, reset_classes: bool = False
) -> tuple[Counter[str], int]:
    actual = expected_jobs(load_workflows(root))
    existing: dict[str, Any] = {}
    if manifest_path.is_file():
        existing = read_manifest(manifest_path)
    configured = existing.get("jobs", {})
    changed = 0
    output_jobs: dict[str, Any] = {}
    for workflow, jobs in sorted(actual.items()):
        output_jobs[workflow] = {}
        for job_id, generated in sorted(jobs.items()):
            previous = configured.get(workflow, {}).get(job_id, {}) if isinstance(configured, dict) else {}
            job_class = generated["class"] if reset_classes else previous.get(
                "class", generated["class"]
            )
            if job_class not in CLASSES:
                job_class = generated["class"]
            entry = {"class": job_class, "signature": generated["signature"]}
            output_jobs[workflow][job_id] = entry
            if previous != entry:
                changed += 1

    output = {
        "version": 1,
        "classes": CLASSES,
        "jobs": output_jobs,
    }
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text(
        json.dumps(output, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    counts = Counter(
        entry["class"]
        for jobs in output_jobs.values()
        for entry in jobs.values()
    )
    return counts, changed


def apply_nonblocking(root: Path, manifest_path: Path) -> int:
    manifest = read_manifest(manifest_path)
    configured = manifest["jobs"]
    changed = 0
    for path in sorted((root / ".github" / "workflows").glob("*.yml")):
        text = path.read_text(encoding="utf-8")
        workflow = yaml.safe_load(text) or {}
        jobs = workflow.get("jobs", {})
        insertions: list[int] = []
        for job_id, job in jobs.items():
            entry = configured.get(path.name, {}).get(job_id)
            if not isinstance(entry, dict):
                continue
            job_class = entry.get("class")
            if job_class not in CLASSES or CLASSES[job_class]["blocking"]:
                continue
            actual_nonblocking = (
                job.get("continue-on-error") is True
                or str(job.get("continue-on-error", "")).lower() == "true"
            )
            if actual_nonblocking:
                continue
            pattern = re.compile(
                rf"^  {re.escape(job_id)}:[ \t]*(?:\r?\n)",
                re.MULTILINE,
            )
            matches = list(pattern.finditer(text))
            if len(matches) != 1:
                raise ValueError(
                    f"{path}: expected one job declaration for {job_id}, found {len(matches)}"
                )
            insertions.append(matches[0].end())
        if not insertions:
            continue
        for position in sorted(insertions, reverse=True):
            newline = "\r\n" if "\r\n" in text else "\n"
            text = (
                text[:position]
                + f"    continue-on-error: true{newline}"
                + text[position:]
            )
            changed += 1
        path.write_text(text, encoding="utf-8")
    return changed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=DEFAULT_ROOT)
    parser.add_argument("--manifest", type=Path, default=Path(DEFAULT_MANIFEST))
    parser.add_argument("--write", action="store_true", help="Create or refresh the manifest")
    parser.add_argument(
        "--apply-nonblocking",
        action="store_true",
        help="Set job-level continue-on-error for warning/info classes",
    )
    parser.add_argument(
        "--reset-classes",
        action="store_true",
        help="Reapply automatic classes; otherwise reviewed class edits are preserved",
    )
    args = parser.parse_args()
    root = args.root.resolve()
    manifest = args.manifest
    if not manifest.is_absolute():
        manifest = root / manifest

    try:
        if args.write and args.apply_nonblocking:
            write_manifest(root, manifest, reset_classes=args.reset_classes)
        if args.apply_nonblocking:
            changed = apply_nonblocking(root, manifest)
            print(
                f"Applied job-level continue-on-error to {changed} warning/info jobs; "
                "regenerate signatures with --write."
            )
            if not args.write:
                return 0
        if args.write:
            counts, changed = write_manifest(
                root, manifest, reset_classes=args.reset_classes
            )
            print(
                f"Wrote {manifest}: {sum(counts.values())} jobs, "
                f"{changed} added/changed entries, classes={dict(sorted(counts.items()))}"
            )
            return 0
        errors, counts = check_manifest(root, manifest)
    except (OSError, ValueError, json.JSONDecodeError, yaml.YAMLError) as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1

    if errors:
        for error in errors:
            print(f"::error::{error}", file=sys.stderr)
        print(
            "::notice::Run python3 tools/ci/workflow_job_outcomes.py --write, "
            "then review every class change.",
            file=sys.stderr,
        )
        return 1
    print(
        f"Workflow job outcome policy passed: {sum(counts.values())} jobs, "
        f"classes={dict(sorted(counts.items()))}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
