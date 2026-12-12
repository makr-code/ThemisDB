#!/usr/bin/env python3
"""Collect and normalize retained Actions evidence for developer documentation."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import subprocess
import sys
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Protocol
from urllib.parse import quote
import xml.etree.ElementTree as ET


SCHEMA_VERSION = 2
NORMALIZER_VERSION = "2.0.0"
MAX_ARTIFACT_BYTES = 100 * 1024 * 1024
MAX_ZIP_FILES = 10_000
MAX_ZIP_RATIO = 100
STATES = {"pass", "fail", "unavailable", "stale"}
MAINLINE_WORKFLOW = "build-mainline.yml"
COVERAGE_WORKFLOW = "coverage-report-nightly.yml"
SHA_RE = re.compile(r"[0-9a-f]{40}")
AUDIT_TASK_MARKER = "<!-- agentic-developer-doc-refresh:weekly -->"
CTEST_PLATFORM_TITLES = {
    "linux": "Gate: Mainline Linux CTest",
    "windows": "Gate: Mainline Windows CTest",
}


class EvidenceError(RuntimeError):
    pass


class ArtifactClient(Protocol):
    def completed_runs(self, workflow: str) -> list[dict[str, Any]]: ...

    def artifacts(self, run_id: int) -> list[dict[str, Any]]: ...

    def artifact_files(
        self, artifact: dict[str, Any], destination: Path
    ) -> list[Path]: ...

    def issues(self) -> list[dict[str, Any]]: ...

    def pull_requests(self) -> list[dict[str, Any]]: ...



class GitHubArtifactClient:
    def __init__(self, repository: str, branch: str) -> None:
        self.repository = repository
        self.branch = branch

    def _api_json(self, endpoint: str) -> Any:
        try:
            result = subprocess.run(
                ["gh", "api", endpoint],
                check=True,
                capture_output=True,
                text=True,
                encoding="utf-8",
                env=os.environ.copy(),
            )
        except (OSError, subprocess.CalledProcessError, UnicodeError) as exc:
            raise EvidenceError(f"GitHub API request failed for {endpoint}: {exc}") from exc
        try:
            return json.loads(result.stdout)
        except json.JSONDecodeError as exc:
            raise EvidenceError(f"GitHub API returned malformed JSON for {endpoint}") from exc

    def completed_runs(self, workflow: str) -> list[dict[str, Any]]:
        endpoint = (
            f"/repos/{self.repository}/actions/workflows/{quote(workflow)}/runs"
            f"?branch={quote(self.branch)}&status=completed&per_page=100"
        )
        payload = self._api_json(endpoint)
        if not isinstance(payload, dict) or not isinstance(
            payload.get("workflow_runs"), list
        ):
            raise EvidenceError(f"workflow-run response is malformed for {workflow}")
        runs = [
            run
            for run in payload["workflow_runs"]
            if isinstance(run, dict)
            and run.get("head_branch") == self.branch
            and run.get("status") == "completed"
            and isinstance(run.get("id"), int)
        ]
        if len(runs) != len(payload["workflow_runs"]):
            raise EvidenceError(f"workflow-run response contains malformed entries for {workflow}")
        return sorted(
            runs,
            key=lambda run: (
                str(run.get("created_at") or ""),
                int(run.get("run_attempt") or 0),
                int(run["id"]),
            ),
            reverse=True,
        )

    def latest_run(self, workflow: str) -> dict[str, Any] | None:
        runs = self.completed_runs(workflow)
        return runs[0] if runs else None

    def artifacts(self, run_id: int) -> list[dict[str, Any]]:
        endpoint = f"/repos/{self.repository}/actions/runs/{run_id}/artifacts?per_page=100"
        payload = self._api_json(endpoint)
        if not isinstance(payload, dict) or not isinstance(payload.get("artifacts"), list):
            raise EvidenceError(f"artifact response is malformed for run {run_id}")
        artifacts = payload["artifacts"]
        if any(not isinstance(item, dict) for item in artifacts):
            raise EvidenceError(f"artifact response contains malformed entries for run {run_id}")
        return artifacts

    def artifact_files(
        self, artifact: dict[str, Any], destination: Path
    ) -> list[Path]:
        artifact_id = artifact.get("id")
        if not isinstance(artifact_id, int):
            raise EvidenceError("artifact is missing a numeric id")
        endpoint = (
            f"/repos/{self.repository}/actions/artifacts/{artifact_id}/zip"
        )
        try:
            result = subprocess.run(
                ["gh", "api", endpoint],
                check=True,
                capture_output=True,
                env=os.environ.copy(),
            )
        except (OSError, subprocess.CalledProcessError) as exc:
            raise EvidenceError(
                f"artifact download failed for {artifact.get('name', artifact_id)}: {exc}"
            ) from exc
        if len(result.stdout) > MAX_ARTIFACT_BYTES:
            raise EvidenceError("artifact ZIP exceeds the configured size limit")
        archive_path = destination.with_suffix(".zip")
        archive_path.parent.mkdir(parents=True, exist_ok=True)
        archive_path.write_bytes(result.stdout)
        return extract_zip(archive_path, destination)

    def issues(self) -> list[dict[str, Any]]:
        endpoint = (
            f"/repos/{self.repository}/issues"
            "?state=all&sort=updated&direction=desc&per_page=100"
        )
        payload = self._api_json(endpoint)
        if not isinstance(payload, list) or any(not isinstance(item, dict) for item in payload):
            raise EvidenceError("GitHub issues response is malformed")
        return [item for item in payload if "pull_request" not in item]

    def pull_requests(self) -> list[dict[str, Any]]:
        endpoint = (
            f"/repos/{self.repository}/pulls"
            "?state=all&sort=updated&direction=desc&per_page=100"
        )
        payload = self._api_json(endpoint)
        if not isinstance(payload, list) or any(not isinstance(item, dict) for item in payload):
            raise EvidenceError("GitHub pull-request response is malformed")
        return payload


def extract_zip(archive_path: Path, destination: Path) -> list[Path]:
    destination.mkdir(parents=True, exist_ok=True)
    extracted: list[Path] = []
    try:
        with zipfile.ZipFile(archive_path) as archive:
            members = archive.infolist()
            if len(members) > MAX_ZIP_FILES:
                raise EvidenceError("artifact ZIP contains too many files")
            names: set[str] = set()
            for member in members:
                normalized = Path(member.filename.replace("\\", "/"))
                unix_mode = (member.external_attr >> 16) & 0o170000
                if (
                    normalized.is_absolute()
                    or ".." in normalized.parts
                    or member.filename in names
                    or member.is_dir()
                    or unix_mode == 0o120000
                    or re.match(r"^[A-Za-z]:", member.filename)
                ):
                    raise EvidenceError(
                        f"artifact ZIP contains an unsafe or duplicate path: {member.filename}"
                    )
                names.add(member.filename)
                if member.file_size > MAX_ARTIFACT_BYTES:
                    raise EvidenceError("artifact ZIP member exceeds the configured size limit")
                if member.compress_size == 0:
                    ratio = 0.0
                else:
                    ratio = member.file_size / member.compress_size
                if ratio > MAX_ZIP_RATIO:
                    raise EvidenceError("artifact ZIP member exceeds the configured compression ratio")
            archive.extractall(destination)
            for member in members:
                extracted.append(destination / member.filename.replace("\\", "/"))
    except zipfile.BadZipFile as exc:
        raise EvidenceError(f"artifact download is not a valid ZIP: {archive_path}") from exc
    return extracted


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def json_file(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise EvidenceError(f"cannot parse required JSON evidence {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise EvidenceError(f"required JSON evidence root must be an object: {path}")
    return value


def unique_file(root: Path, pattern: str) -> Path:
    matches = [path for path in root.rglob(pattern) if path.is_file()]
    if len(matches) != 1:
        raise EvidenceError(
            f"expected exactly one {pattern!r} in {root}, found {len(matches)}"
        )
    return matches[0]


def validate_run(run: dict[str, Any], workflow: str) -> None:
    required = (
        "id",
        "run_attempt",
        "head_branch",
        "head_sha",
        "conclusion",
        "status",
        "created_at",
        "html_url",
    )
    if any(field not in run for field in required):
        raise EvidenceError(f"{workflow} run is missing required provenance fields")
    if (
        not isinstance(run["id"], int)
        or isinstance(run["id"], bool)
        or run["id"] < 1
        or not isinstance(run["run_attempt"], int)
        or isinstance(run["run_attempt"], bool)
        or run["run_attempt"] < 1
    ):
        raise EvidenceError(f"{workflow} run identifiers are malformed")
    if not isinstance(run["head_sha"], str) or not SHA_RE.fullmatch(run["head_sha"]):
        raise EvidenceError(f"{workflow} head SHA is malformed")
    if run["head_branch"] != "develop":
        raise EvidenceError(f"{workflow} run is not from the develop branch")
    if run["status"] != "completed":
        raise EvidenceError(f"{workflow} run is not completed")
    if not isinstance(run["conclusion"], str) or not run["conclusion"]:
        raise EvidenceError(f"{workflow} run conclusion is malformed")
    if (
        not isinstance(run["created_at"], str)
        or not run["created_at"]
        or not isinstance(run["html_url"], str)
        or not run["html_url"].startswith("https://")
        or (
            run.get("updated_at") is not None
            and not isinstance(run["updated_at"], str)
        )
    ):
        raise EvidenceError(f"{workflow} run timestamps or URL are malformed")


def run_provenance(run: dict[str, Any], workflow: str) -> dict[str, Any]:
    return {
        "workflow": workflow,
        "run_id": run["id"],
        "run_attempt": run["run_attempt"],
        "run_url": run["html_url"],
        "head_branch": run["head_branch"],
        "head_sha": run["head_sha"],
        "conclusion": run["conclusion"],
        "created_at": run["created_at"],
        "updated_at": run.get("updated_at"),
    }


def artifact_provenance(artifact: dict[str, Any] | None) -> dict[str, Any] | None:
    if artifact is None:
        return None
    required = ("id", "name", "expired", "expires_at", "created_at")
    if any(field not in artifact for field in required):
        raise EvidenceError(f"artifact is missing required provenance fields: {artifact}")
    if (
        not isinstance(artifact["id"], int)
        or isinstance(artifact["id"], bool)
        or artifact["id"] < 1
        or not isinstance(artifact["name"], str)
        or not artifact["name"]
        or not isinstance(artifact["expired"], bool)
        or not isinstance(artifact["expires_at"], str)
        or not artifact["expires_at"]
        or not isinstance(artifact["created_at"], str)
        or not artifact["created_at"]
        or (
            artifact.get("size_in_bytes") is not None
            and (
                not isinstance(artifact["size_in_bytes"], int)
                or isinstance(artifact["size_in_bytes"], bool)
                or artifact["size_in_bytes"] < 0
            )
        )
        or (
            artifact.get("archive_download_url") is not None
            and (
                not isinstance(artifact["archive_download_url"], str)
                or not artifact["archive_download_url"].startswith("https://")
            )
        )
    ):
        raise EvidenceError("artifact response contains malformed provenance values")
    return {
        "artifact_id": artifact["id"],
        "artifact_name": artifact["name"],
        "expired": artifact["expired"],
        "expires_at": artifact["expires_at"],
        "created_at": artifact["created_at"],
        "size_in_bytes": artifact.get("size_in_bytes"),
        "archive_download_url": artifact.get("archive_download_url"),
    }


def fingerprint(value: Any) -> str:
    return hashlib.sha256(
        json.dumps(value, sort_keys=True, separators=(",", ":")).encode("utf-8")
    ).hexdigest()


def base_record(
    state: str,
    reason: str,
    run: dict[str, Any] | None,
    workflow: str,
) -> dict[str, Any]:
    if state not in STATES:
        raise EvidenceError(f"invalid evidence state: {state}")
    record = {
        "state": state,
        "claim_eligible": state == "pass",
        "reason": reason,
        "provenance": run_provenance(run, workflow) if run else None,
        "artifacts": [],
        "files": [],
    }
    record["semantic_fingerprint"] = fingerprint(
        {
            "state": state,
            "reason": reason,
            "head_sha": run.get("head_sha") if run else None,
        }
    )
    return record


def parse_ctest_junit(path: Path) -> dict[str, Any]:
    try:
        root = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as exc:
        raise EvidenceError(f"malformed CTest JUnit evidence {path}: {exc}") from exc
    cases = list(root.iter("testcase"))
    if not cases:
        raise EvidenceError(f"CTest JUnit contains no testcases: {path}")
    names: set[str] = set()
    counts = {"passed": 0, "failed": 0, "skipped": 0}
    for case in cases:
        name = case.attrib.get("name")
        if not name or name in names:
            raise EvidenceError(f"CTest JUnit contains an empty or duplicate testcase: {name!r}")
        names.add(name)
        if case.find("failure") is not None or case.find("error") is not None:
            counts["failed"] += 1
        elif case.find("skipped") is not None:
            counts["skipped"] += 1
        else:
            counts["passed"] += 1
    return {
        "junit_testcases": len(cases),
        **counts,
        "test_names": sorted(names),
    }


def parse_ctest_summary(
    path: Path,
    *,
    expected_platform: str,
    expected_sha: str,
    expected_run_url: str,
    expected_run_attempt: int,
    junit_metrics: dict[str, Any],
) -> dict[str, Any]:
    try:
        summary = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise EvidenceError(f"cannot read CTest summary {path}: {exc}") from exc

    heading = re.findall(r"^## Full CTest Evidence — (.+)$", summary, re.MULTILINE)
    if heading != [expected_platform]:
        raise EvidenceError(f"CTest summary platform does not match artifact: {path}")

    def field(pattern: str, label: str) -> str:
        matches = re.findall(pattern, summary, re.MULTILINE)
        if len(matches) != 1:
            raise EvidenceError(f"CTest summary must contain one {label}: {path}")
        return matches[0]

    status = field(r"^- \*\*Status:\*\* (PASS|FAIL)$", "status")
    commit = field(r"^- \*\*Commit:\*\* `([0-9a-f]{40})`$", "commit SHA")
    run_url = field(r"^- \*\*Workflow run:\*\* (https://\S+)$", "run URL")
    if commit != expected_sha or run_url != expected_run_url:
        raise EvidenceError(f"CTest summary provenance does not match selected run: {path}")
    run_attempt = field(r"^- \*\*Run attempt:\*\* (\d+)$", "run attempt")
    if int(run_attempt) != expected_run_attempt:
        raise EvidenceError(f"CTest summary attempt does not match selected run: {path}")
    target_scope = field(r"^- \*\*Target scope:\*\* (.+)$", "target scope")
    if target_scope != "full enabled CTest inventory":
        raise EvidenceError(f"CTest summary target scope is unsupported: {path}")
    raw_profile = field(r"^- \*\*Build profile:\*\* `(.+)`$", "build profile")
    try:
        build_profile = json.loads(raw_profile)
    except json.JSONDecodeError as exc:
        raise EvidenceError(f"CTest summary build profile is malformed: {path}") from exc
    if (
        not isinstance(build_profile, dict)
        or not isinstance(build_profile.get("CMAKE_GENERATOR"), str)
        or build_profile.get("THEMIS_BUILD_TESTS") not in {"ON", "TRUE", "1"}
        or build_profile.get("THEMIS_BUILD_BENCHMARKS") not in {"OFF", "FALSE", "0"}
    ):
        raise EvidenceError(f"CTest summary build profile is incomplete or invalid: {path}")

    numeric_fields = {
        "enabled registered tests": r"^- \*\*Enabled registered tests:\*\* (\d+)$",
        "JUnit testcases": r"^- \*\*JUnit testcases:\*\* (\d+)$",
        "passed": r"^- \*\*Passed:\*\* (\d+)$",
        "failed": r"^- \*\*Failed:\*\* (\d+)$",
        "skipped": r"^- \*\*Skipped:\*\* (\d+)$",
    }
    counts = {
        label: int(field(pattern, label))
        for label, pattern in numeric_fields.items()
    }
    if counts["enabled registered tests"] < 1:
        raise EvidenceError(f"CTest summary reports no registered tests: {path}")
    if counts["JUnit testcases"] != junit_metrics["junit_testcases"]:
        raise EvidenceError(f"CTest summary and JUnit testcase totals differ: {path}")
    if any(
        counts[label] != junit_metrics[label]
        for label in ("passed", "failed", "skipped")
    ):
        raise EvidenceError(f"CTest summary and JUnit outcomes differ: {path}")
    if (
        status == "PASS"
        and (
            counts["enabled registered tests"] != counts["JUnit testcases"]
            or counts["failed"] != 0
            or counts["skipped"] != 0
        )
    ):
        raise EvidenceError(f"CTest summary has an inconsistent PASS status: {path}")
    return {
        "status": status,
        "run_attempt": expected_run_attempt,
        "target_scope": target_scope,
        "build_profile": build_profile,
    }


def artifact_named(
    artifacts: list[dict[str, Any]], expected_name: str
) -> dict[str, Any] | None:
    matches = [item for item in artifacts if item.get("name") == expected_name]
    if len(matches) > 1:
        raise EvidenceError(f"duplicate retained artifact name: {expected_name}")
    return matches[0] if matches else None


def retained_artifact(
    artifact: dict[str, Any] | None, expected_name: str
) -> tuple[bool, str]:
    if artifact is None:
        return False, f"required artifact is unavailable: {expected_name}"
    provenance = artifact_provenance(artifact)
    if provenance and provenance["expired"]:
        return False, f"required artifact is expired: {expected_name}"
    if provenance and not provenance["expires_at"]:
        raise EvidenceError(f"retained artifact lacks expiry metadata: {expected_name}")
    return True, "retained artifact available"


def collect_ctest(
    client: ArtifactClient,
    run: dict[str, Any] | None,
    source_sha: str,
    output_root: Path,
    artifacts: list[dict[str, Any]],
) -> dict[str, Any]:
    if run is None:
        return base_record("unavailable", "no completed Mainline run exists", run, MAINLINE_WORKFLOW)
    validate_run(run, MAINLINE_WORKFLOW)
    if run["head_sha"] != source_sha:
        return base_record(
            "stale",
            f"latest Mainline run tested {run['head_sha']} instead of {source_sha}",
            run,
            MAINLINE_WORKFLOW,
        )
    if run["conclusion"] != "success":
        return base_record(
            "fail",
            f"exact-SHA Mainline run concluded {run['conclusion']!r}",
            run,
            MAINLINE_WORKFLOW,
        )
    record = base_record(
        "pass" if run["conclusion"] == "success" else "fail",
        (
            "exact-SHA Mainline CTest evidence passed"
            if run["conclusion"] == "success"
            else f"Mainline run concluded {run['conclusion']!r}"
        ),
        run,
        MAINLINE_WORKFLOW,
    )
    platforms: dict[str, Any] = {}
    missing: list[str] = []
    parsed_failure = False
    for platform in ("linux", "windows"):
        expected_name = f"ctest-evidence-{platform}-{source_sha}-{run['id']}"
        artifact = artifact_named(artifacts, expected_name)
        available, reason = retained_artifact(artifact, expected_name)
        if not available:
            platforms[platform] = {
                "state": "unavailable",
                "artifact_name": expected_name,
                "reason": reason,
            }
            missing.append(expected_name)
            continue
        destination = output_root / "mainline" / platform
        files = client.artifact_files(artifact, destination)
        junit = unique_file(destination, "ctest-results.xml")
        metrics = parse_ctest_junit(junit)
        summaries = [path for path in files if path.name == "ctest-summary.md"]
        if len(summaries) != 1:
            raise EvidenceError(
                f"CTest artifact {expected_name} must contain exactly one ctest-summary.md"
            )
        summary_evidence = parse_ctest_summary(
            summaries[0],
            expected_platform=CTEST_PLATFORM_TITLES[platform],
            expected_sha=source_sha,
            expected_run_url=run["html_url"],
            expected_run_attempt=run["run_attempt"],
            junit_metrics=metrics,
        )
        platform_state = (
            "pass"
            if summary_evidence["status"] == "PASS"
            else "fail"
        )
        parsed_failure |= platform_state == "fail"
        platforms[platform] = {
            "state": platform_state,
            "artifact_name": expected_name,
            "summary_status": summary_evidence["status"],
            "run_attempt": summary_evidence["run_attempt"],
            "target_scope": summary_evidence["target_scope"],
            "build_profile": summary_evidence["build_profile"],
            "metrics": metrics,
            "summary_sha256": sha256(summaries[0]),
            "junit_sha256": sha256(junit),
        }
        record["artifacts"].append(artifact_provenance(artifact))
        record["files"].extend(
            [
                {
                    "path": str(junit.relative_to(output_root)),
                    "sha256": sha256(junit),
                    "kind": "ctest-junit",
                    "platform": platform,
                },
                {
                    "path": str(summaries[0].relative_to(output_root)),
                    "sha256": sha256(summaries[0]),
                    "kind": "ctest-summary",
                    "platform": platform,
                },
            ]
        )
    if record["state"] == "pass" and missing:
        record["state"] = "unavailable"
        record["reason"] = "successful exact-SHA Mainline run lacks required CTest artifacts"
    if parsed_failure:
        record["state"] = "fail"
        record["reason"] = "CTest JUnit reports failed or skipped tests"
    record["platforms"] = platforms
    record["claim_eligible"] = record["state"] == "pass"
    record["semantic_fingerprint"] = fingerprint(
        {
            "state": record["state"],
            "platforms": platforms,
        }
    )
    return record


def parse_benchmark_json(path: Path) -> dict[str, Any]:
    value = json_file(path)
    rows = value.get("benchmarks")
    if not isinstance(rows, list) or not rows:
        raise EvidenceError(f"benchmark result has no benchmark rows: {path}")
    normalized_rows = []
    for index, row in enumerate(rows):
        if (
            not isinstance(row, dict)
            or not isinstance(row.get("name"), str)
            or not row["name"].strip()
        ):
            raise EvidenceError(f"benchmark row {index} is malformed: {path}")
        error_occurred = row.get("error_occurred", False)
        error_message = row.get("error_message", "")
        if not isinstance(error_occurred, bool) or not isinstance(error_message, str):
            raise EvidenceError(f"benchmark row {index} has malformed error fields: {path}")
        failed = error_occurred or bool(error_message)
        normalized = {
            "name": row["name"],
            "failed": failed,
            "error_message": error_message,
        }
        if not failed:
            for field in ("real_time", "cpu_time"):
                measurement = row.get(field)
                if (
                    not isinstance(measurement, (int, float))
                    or isinstance(measurement, bool)
                    or not math.isfinite(measurement)
                    or measurement < 0
                ):
                    raise EvidenceError(
                        f"benchmark row {index} has invalid {field}: {path}"
                    )
                normalized[field] = measurement
            time_unit = row.get("time_unit")
            if not isinstance(time_unit, str) or not time_unit:
                raise EvidenceError(
                    f"benchmark row {index} lacks a time_unit: {path}"
                )
            normalized["time_unit"] = time_unit
        normalized_rows.append(normalized)
    return {
        "case_count": len(rows),
        "failed_case_count": sum(row["failed"] for row in normalized_rows),
        "case_names": sorted(row["name"] for row in normalized_rows),
        "cases": normalized_rows,
        "sha256": sha256(path),
    }


def collect_benchmarks(
    client: ArtifactClient,
    run: dict[str, Any] | None,
    repository: str,
    branch: str,
    source_sha: str,
    output_root: Path,
    artifacts: list[dict[str, Any]],
) -> dict[str, Any]:
    if run is None:
        return base_record(
            "unavailable", "no completed Mainline run exists", run, MAINLINE_WORKFLOW
        )
    validate_run(run, MAINLINE_WORKFLOW)
    if run["head_sha"] != source_sha:
        return base_record(
            "stale",
            f"latest Mainline run used {run['head_sha']} instead of {source_sha}",
            run,
            MAINLINE_WORKFLOW,
        )
    if run["conclusion"] != "success":
        return base_record(
            "fail",
            f"exact-SHA Mainline run concluded {run['conclusion']!r}",
            run,
            MAINLINE_WORKFLOW,
        )
    attempt = run["run_attempt"]
    expected_name = f"benchmark-results-{run['id']}-{attempt}"
    artifact = artifact_named(artifacts, expected_name)
    available, reason = retained_artifact(artifact, expected_name)
    if not available:
        state = "fail" if run["conclusion"] != "success" else "unavailable"
        record = base_record(state, reason, run, MAINLINE_WORKFLOW)
        record["semantic_fingerprint"] = fingerprint(
            {"state": state, "artifact_name": expected_name}
        )
        return record
    destination = output_root / "mainline" / "benchmarks"
    files = client.artifact_files(artifact, destination)
    manifest_path = unique_file(destination, "manifest.json")
    manifest = json_file(manifest_path)
    required_fields = {
        "schema_version",
        "run_id",
        "run_attempt",
        "sha",
        "branch",
        "repository",
        "run_count",
        "fail_count",
        "runner",
        "profile",
        "workload",
        "result_files",
    }
    if not required_fields.issubset(manifest):
        record = base_record(
            "unavailable",
            "benchmark artifact predates the required execution-scope manifest",
            run,
            MAINLINE_WORKFLOW,
        )
        record["artifacts"].append(artifact_provenance(artifact))
        return record
    if manifest["schema_version"] != 1:
        raise EvidenceError("benchmark manifest schema_version is unsupported")
    if (
        not isinstance(manifest["run_id"], int)
        or isinstance(manifest["run_id"], bool)
        or not isinstance(manifest["run_attempt"], int)
        or isinstance(manifest["run_attempt"], bool)
        or not isinstance(manifest["sha"], str)
        or not SHA_RE.fullmatch(manifest["sha"])
        or not isinstance(manifest["branch"], str)
        or not isinstance(manifest["repository"], str)
    ):
        raise EvidenceError("benchmark manifest provenance fields are malformed")
    if manifest["repository"] != repository:
        raise EvidenceError("benchmark manifest repository does not match the requested repository")
    if (
        manifest["run_id"] != run["id"]
        or manifest["run_attempt"] != run["run_attempt"]
        or manifest["sha"] != source_sha
        or manifest["branch"] != branch
    ):
        record = base_record(
            "stale",
            "benchmark manifest run, attempt, branch, or SHA does not match the selected run",
            run,
            MAINLINE_WORKFLOW,
        )
        record["artifacts"].append(artifact_provenance(artifact))
        return record
    for field in ("run_count", "fail_count"):
        if (
            not isinstance(manifest[field], int)
            or isinstance(manifest[field], bool)
            or manifest[field] < 0
        ):
            raise EvidenceError(f"benchmark manifest {field} is malformed")
    if manifest["run_count"] < 1:
        raise EvidenceError("benchmark manifest reports no valid runs")
    runner = manifest["runner"]
    profile = manifest["profile"]
    workload = manifest["workload"]
    if (
        not isinstance(runner, dict)
        or any(
            not isinstance(runner.get(field), str) or not runner[field]
            for field in ("label", "os", "arch", "name")
        )
        or not isinstance(profile, dict)
        or any(
            not isinstance(profile.get(field), str)
            for field in ("configure_flags", "benchmark_filter", "benchmark_format")
        )
        or not profile["configure_flags"].strip()
        or profile["benchmark_format"] != "json"
        or not isinstance(workload, dict)
        or not isinstance(workload.get("case_names"), list)
        or any(not isinstance(name, str) or not name for name in workload["case_names"])
    ):
        raise EvidenceError("benchmark manifest execution-scope metadata is malformed")
    names = manifest.get("result_files")
    if not isinstance(names, list) or not names:
        raise EvidenceError("benchmark manifest has no result_files")
    if (
        any(not isinstance(name, str) for name in names)
        or workload.get("result_files") != names
        or manifest["run_count"] != len(names)
    ):
        raise EvidenceError("benchmark manifest workload does not match result_files")
    results: list[dict[str, Any]] = []
    for name in names:
        if not isinstance(name, str) or Path(name).name != name:
            raise EvidenceError("benchmark manifest contains an invalid result filename")
        matches = [path for path in files if path.name == name]
        if len(matches) != 1:
            raise EvidenceError(
                f"benchmark artifact must contain exactly one listed result {name}"
            )
        metrics = parse_benchmark_json(matches[0])
        results.append(
            {
                "file": str(matches[0].relative_to(output_root)),
                "binary": Path(name).stem,
                **metrics,
            }
        )
    actual_case_names = sorted(
        {name for result in results for name in result["case_names"]}
    )
    if sorted(workload["case_names"]) != actual_case_names:
        raise EvidenceError("benchmark manifest case list does not match result files")
    benchmark_failed = manifest["fail_count"] != 0 or any(
        result["failed_case_count"] > 0 for result in results
    )
    record = base_record(
        "fail" if benchmark_failed else "pass",
        (
            "exact-SHA benchmark evidence contains failed binaries or cases"
            if benchmark_failed
            else "exact-SHA benchmark evidence passed"
        ),
        run,
        MAINLINE_WORKFLOW,
    )
    record["artifacts"].append(artifact_provenance(artifact))
    record["files"] = [
        {
            "path": item["file"],
            "sha256": item.pop("sha256"),
            "kind": "google-benchmark-json",
        }
        for item in results
    ]
    record["results"] = results
    record["execution_scope"] = {
        "runner": runner,
        "profile": profile,
        "workload": workload,
        "claim_limit": "execution only; no cross-platform performance claim",
    }
    record["manifest_sha256"] = sha256(manifest_path)
    record["semantic_fingerprint"] = fingerprint(
        {
            "state": record["state"],
            "results": results,
        }
    )
    return record


def validate_coverage_modules(payload: dict[str, Any]) -> dict[str, Any]:
    modules = payload.get("modules")
    if not isinstance(modules, dict) or not modules:
        raise EvidenceError("coverage JSON must contain a non-empty modules object")
    normalized: dict[str, Any] = {}
    for module, metrics in modules.items():
        if not isinstance(module, str) or not isinstance(metrics, dict):
            raise EvidenceError("coverage module records must be objects")
        for field in (
            "lines_covered",
            "lines_executable",
            "coverage_percent",
            "branches_covered",
            "branches_total",
            "branch_coverage_percent",
        ):
            if (
                field not in metrics
                or not isinstance(metrics[field], (int, float))
                or isinstance(metrics[field], bool)
                or not math.isfinite(metrics[field])
            ):
                raise EvidenceError(f"coverage module {module} lacks numeric {field}")
        for field in (
            "lines_covered",
            "lines_executable",
            "branches_covered",
            "branches_total",
        ):
            if not isinstance(metrics[field], int) or isinstance(metrics[field], bool):
                raise EvidenceError(f"coverage module {module} has non-integer {field}")
        if any(
            metrics[field] < 0
            for field in ("lines_covered", "lines_executable", "branches_covered", "branches_total")
        ):
            raise EvidenceError(f"coverage module {module} has negative coverage counts")
        if any(
            not 0 <= metrics[field] <= 100
            for field in ("coverage_percent", "branch_coverage_percent")
        ):
            raise EvidenceError(f"coverage module {module} has invalid coverage percentages")
        if metrics["lines_executable"] < metrics["lines_covered"]:
            raise EvidenceError(f"coverage module {module} covers more lines than executable")
        if metrics["branches_total"] < metrics["branches_covered"]:
            raise EvidenceError(f"coverage module {module} covers more branches than total")
        normalized[module] = {
            field: metrics[field]
            for field in (
                "lines_covered",
                "lines_executable",
                "coverage_percent",
                "branches_covered",
                "branches_total",
                "branch_coverage_percent",
            )
        }
    return normalized


def validate_lcov(path: Path) -> dict[str, int]:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as exc:
        raise EvidenceError(f"cannot read required LCOV evidence {path}: {exc}") from exc
    counts = {"source_files": 0, "lines": 0, "branches": 0}
    current_source: str | None = None
    sources: set[str] = set()
    for line in lines:
        if line.startswith("SF:"):
            source = line[3:].strip()
            if not source or current_source is not None or source in sources:
                raise EvidenceError(f"LCOV source record is empty, duplicate, or unterminated: {path}")
            current_source = source
            sources.add(source)
            counts["source_files"] += 1
        elif line.startswith("DA:"):
            fields = line[3:].split(",")
            if current_source is None or len(fields) not in {2, 3}:
                raise EvidenceError(f"LCOV line record is malformed: {path}")
            try:
                line_number, hit_count = int(fields[0]), int(fields[1])
            except ValueError as exc:
                raise EvidenceError(f"LCOV line record is malformed: {path}") from exc
            if line_number < 1 or hit_count < 0:
                raise EvidenceError(f"LCOV line record contains invalid counts: {path}")
            if len(fields) == 3 and not fields[2]:
                raise EvidenceError(f"LCOV line checksum is empty: {path}")
            counts["lines"] += 1
        elif line.startswith("BRDA:"):
            fields = line[5:].split(",")
            if current_source is None or len(fields) != 4:
                raise EvidenceError(f"LCOV branch record is malformed: {path}")
            try:
                line_number, block, branch = map(int, fields[:3])
                taken = fields[3]
                if taken != "-":
                    taken_count = int(taken)
                else:
                    taken_count = 0
            except ValueError as exc:
                raise EvidenceError(f"LCOV branch record is malformed: {path}") from exc
            if line_number < 1 or min(block, branch, taken_count) < 0:
                raise EvidenceError(f"LCOV branch record contains invalid counts: {path}")
            counts["branches"] += 1
        elif line == "end_of_record":
            if current_source is None:
                raise EvidenceError(f"LCOV end_of_record has no matching source: {path}")
            current_source = None
        elif line.startswith(("LF:", "LH:", "BRF:", "BRH:")):
            if current_source is None:
                raise EvidenceError(f"LCOV summary count has no source record: {path}")
            try:
                count = int(line.split(":", 1)[1])
            except ValueError as exc:
                raise EvidenceError(f"LCOV summary count is malformed: {path}") from exc
            if count < 0:
                raise EvidenceError(f"LCOV summary count is negative: {path}")
    if current_source is not None:
        raise EvidenceError(f"LCOV source record is unterminated: {path}")
    if counts["source_files"] == 0 or counts["lines"] == 0:
        raise EvidenceError(f"LCOV evidence contains no source/line records: {path}")
    return counts


def collect_coverage(
    client: ArtifactClient,
    run: dict[str, Any] | None,
    repository: str,
    source_sha: str,
    branch: str,
    output_root: Path,
    artifacts: list[dict[str, Any]],
) -> dict[str, Any]:
    if run is None:
        return base_record(
            "unavailable",
            "no completed nightly coverage run exists",
            run,
            COVERAGE_WORKFLOW,
        )
    validate_run(run, COVERAGE_WORKFLOW)
    if run["head_sha"] != source_sha:
        return base_record(
            "stale",
            f"latest coverage run used {run['head_sha']} instead of {source_sha}",
            run,
            COVERAGE_WORKFLOW,
        )
    if run["conclusion"] != "success":
        return base_record(
            "fail",
            f"exact-SHA coverage run concluded {run['conclusion']!r}",
            run,
            COVERAGE_WORKFLOW,
        )
    expected_name = f"coverage-report-{run['id']}"
    artifact = artifact_named(artifacts, expected_name)
    available, reason = retained_artifact(artifact, expected_name)
    if not available:
        state = "fail" if run["conclusion"] != "success" else "unavailable"
        record = base_record(state, reason, run, COVERAGE_WORKFLOW)
        record["semantic_fingerprint"] = fingerprint(
            {"state": state, "artifact_name": expected_name}
        )
        return record
    destination = output_root / "coverage"
    files = client.artifact_files(artifact, destination)
    manifest_matches = [
        path for path in files if path.name == "coverage-run-manifest.json"
    ]
    if not manifest_matches:
        record = base_record(
            "unavailable",
            "coverage artifact predates the required execution-scope manifest",
            run,
            COVERAGE_WORKFLOW,
        )
        record["artifacts"].append(artifact_provenance(artifact))
        return record
    if len(manifest_matches) != 1:
        raise EvidenceError("coverage artifact must contain exactly one run manifest")
    manifest_path = manifest_matches[0]
    manifest = json_file(manifest_path)
    required_fields = {
        "schema_version",
        "run_id",
        "run_attempt",
        "sha",
        "branch",
        "repository",
        "runner",
        "profile",
        "target_scope",
        "workload",
    }
    if not required_fields.issubset(manifest):
        raise EvidenceError("coverage run manifest is missing required fields")
    if manifest["schema_version"] != 1:
        raise EvidenceError("coverage run manifest schema_version is unsupported")
    if (
        not isinstance(manifest["run_id"], int)
        or isinstance(manifest["run_id"], bool)
        or not isinstance(manifest["run_attempt"], int)
        or isinstance(manifest["run_attempt"], bool)
        or not isinstance(manifest["sha"], str)
        or not SHA_RE.fullmatch(manifest["sha"])
        or not isinstance(manifest["branch"], str)
        or not isinstance(manifest["repository"], str)
    ):
        raise EvidenceError("coverage run manifest provenance fields are malformed")
    if manifest["repository"] != repository:
        raise EvidenceError("coverage manifest repository does not match the requested repository")
    if (
        manifest["run_id"] != run["id"]
        or manifest["run_attempt"] != run["run_attempt"]
        or manifest["sha"] != source_sha
        or manifest["branch"] != branch
    ):
        record = base_record(
            "stale",
            "coverage manifest run, attempt, branch, or SHA does not match the selected run",
            run,
            COVERAGE_WORKFLOW,
        )
        record["artifacts"].append(artifact_provenance(artifact))
        return record
    runner = manifest["runner"]
    profile = manifest["profile"]
    workload = manifest["workload"]
    if (
        not isinstance(runner, dict)
        or any(
            not isinstance(runner.get(field), str) or not runner[field]
            for field in ("label", "os", "arch", "name")
        )
        or not isinstance(profile, dict)
        or any(
            not isinstance(value, str) or not value
            for value in profile.values()
        )
        or profile.get("CMAKE_BUILD_TYPE") != "Debug"
        or profile.get("THEMIS_ENABLE_COVERAGE") != "ON"
        or profile.get("THEMIS_BUILD_TESTS") != "ON"
        or not isinstance(manifest["target_scope"], str)
        or not manifest["target_scope"]
        or not isinstance(workload, dict)
        or workload.get("coverage_source")
        != "lcov-captured project sources excluding /usr, third_party, and vcpkg"
        or workload.get("metrics") != ["line", "branch"]
        or not isinstance(workload.get("registered_tests"), str)
        or not isinstance(workload.get("executed_lanes"), list)
        or any(not isinstance(lane, str) or not lane for lane in workload["executed_lanes"])
    ):
        raise EvidenceError("coverage manifest execution-scope metadata is malformed")
    baseline_path = unique_file(destination, "coverage-baseline-latest.json")
    inventory_path = unique_file(destination, "test-quality-inventory-with-coverage.json")
    lcov_path = unique_file(destination, "coverage.lcov")
    delta_path = unique_file(destination, "coverage-delta.json")
    baseline = json_file(baseline_path)
    inventory = json_file(inventory_path)
    delta = json_file(delta_path)
    if inventory.get("source_commit") != source_sha or inventory.get("branch") != branch:
        raise EvidenceError("coverage inventory SHA/branch provenance does not match the audit checkout")
    modules = validate_coverage_modules(baseline)
    inventory_modules = inventory.get("modules")
    if not isinstance(inventory_modules, dict):
        raise EvidenceError("coverage test-quality inventory lacks a modules object")
    if not isinstance(delta, dict) or any(
        not isinstance(module, str)
        or not isinstance(value, (int, float))
        or isinstance(value, bool)
        or not math.isfinite(value)
        for module, value in delta.items()
    ):
        raise EvidenceError("coverage delta contains malformed module metrics")
    measured = {
        module: {
            "coverage_status": item.get("coverage_status"),
            "coverage": item.get("coverage"),
        }
        for module, item in inventory_modules.items()
        if isinstance(item, dict)
    }
    lcov = validate_lcov(lcov_path)
    record = base_record(
        "pass" if run["conclusion"] == "success" else "fail",
        (
            "exact-SHA nightly coverage evidence passed"
            if run["conclusion"] == "success"
            else f"coverage run concluded {run['conclusion']!r}"
        ),
        run,
        COVERAGE_WORKFLOW,
    )
    record["artifacts"].append(artifact_provenance(artifact))
    record["modules"] = modules
    record["inventory_modules"] = measured
    record["delta"] = delta
    record["lcov_records"] = lcov
    record["execution_scope"] = {
        "runner": runner,
        "profile": profile,
        "target_scope": manifest["target_scope"],
        "workload": workload,
    }
    record["files"] = [
        {
            "path": str(path.relative_to(output_root)),
            "sha256": sha256(path),
            "kind": kind,
        }
        for path, kind in (
            (baseline_path, "coverage-module-json"),
            (inventory_path, "test-quality-inventory"),
            (lcov_path, "lcov"),
            (delta_path, "coverage-delta"),
            (manifest_path, "coverage-run-manifest"),
        )
    ]
    record["semantic_fingerprint"] = fingerprint(
        {
            "state": record["state"],
            "modules": modules,
            "delta": delta,
        }
    )
    return record


def normalize_issue(item: dict[str, Any]) -> dict[str, Any]:
    required = ("number", "state", "title", "html_url", "created_at", "updated_at")
    if any(field not in item for field in required):
        raise EvidenceError("issue response is missing provenance fields")
    if (
        not isinstance(item["number"], int)
        or item["number"] < 1
        or item["state"] not in {"open", "closed"}
        or not isinstance(item["title"], str)
        or not item["title"].strip()
        or not isinstance(item["html_url"], str)
        or not item["html_url"].startswith("https://")
        or not isinstance(item["created_at"], str)
        or not isinstance(item["updated_at"], str)
        or (
            item.get("closed_at") is not None
            and not isinstance(item["closed_at"], str)
        )
    ):
        raise EvidenceError("issue response contains malformed provenance values")
    labels = item.get("labels", [])
    if not isinstance(labels, list) or any(
        not isinstance(label, dict)
        or not isinstance(label.get("name"), str)
        or not label["name"]
        for label in labels
    ):
        raise EvidenceError(f"issue {item['number']} labels are malformed")
    normalized_labels = sorted(label["name"] for label in labels)
    body = item.get("body")
    if body is not None and not isinstance(body, str):
        raise EvidenceError(f"issue {item['number']} body is malformed")
    milestone = item.get("milestone")
    if milestone is not None and (
        not isinstance(milestone, dict)
        or not isinstance(milestone.get("title"), str)
        or not milestone["title"]
    ):
        raise EvidenceError(f"issue {item['number']} milestone is malformed")
    return {
        "number": item["number"],
        "state": item["state"],
        "url": item["html_url"],
        "created_at": item.get("created_at"),
        "updated_at": item["updated_at"],
        "closed_at": item.get("closed_at"),
        "labels": normalized_labels,
        "milestone": milestone.get("title") if isinstance(milestone, dict) else None,
    }


def normalize_pull_request(item: dict[str, Any]) -> dict[str, Any]:
    normalized = normalize_issue(item)
    head = item.get("head")
    base = item.get("base")
    if (
        not isinstance(head, dict)
        or not isinstance(base, dict)
        or not SHA_RE.fullmatch(str(head.get("sha", "")))
        or not isinstance(head.get("ref"), str)
        or not isinstance(base.get("ref"), str)
        or not isinstance(item.get("draft"), bool)
        or (
            item.get("merged_at") is not None
            and not isinstance(item["merged_at"], str)
        )
    ):
        raise EvidenceError(
            f"pull request {item.get('number')} provenance is malformed"
        )
    normalized.update(
        {
            "head_sha": head["sha"],
            "head_ref": head.get("ref"),
            "base_ref": base.get("ref"),
            "draft": bool(item.get("draft")),
            "merged_at": item.get("merged_at"),
        }
    )
    return normalized


def is_audit_task(item: dict[str, Any]) -> bool:
    body = item.get("body")
    if body is not None and not isinstance(body, str):
        raise EvidenceError("issue or pull-request body is malformed")
    return AUDIT_TASK_MARKER in (body or "")


def collect_collaboration(client: ArtifactClient, branch: str) -> dict[str, Any]:
    raw_issues = client.issues()
    raw_pull_requests = client.pull_requests()
    if (
        not isinstance(raw_issues, list)
        or any(not isinstance(item, dict) for item in raw_issues)
        or not isinstance(raw_pull_requests, list)
        or any(not isinstance(item, dict) for item in raw_pull_requests)
    ):
        raise EvidenceError("GitHub issue/PR response must contain arrays of objects")
    issues = sorted(
        (
            normalize_issue(item)
            for item in raw_issues
            if not is_audit_task(item)
        ),
        key=lambda item: (item["number"], item["updated_at"]),
    )
    pull_requests = sorted(
        (
            normalize_pull_request(item)
            for item in raw_pull_requests
            if not is_audit_task(item)
        ),
        key=lambda item: (item["number"], item["updated_at"]),
    )
    record = base_record(
        "pass",
        "latest retained issue and pull-request metadata collected read-only",
        {
            "id": 0,
            "run_attempt": 0,
            "head_branch": branch,
            "head_sha": "0" * 40,
            "conclusion": "success",
            "status": "completed",
            "created_at": datetime.now(timezone.utc).replace(microsecond=0).isoformat(),
            "html_url": "github-api:issues-and-pulls",
        },
        "github-issues-and-pull-requests",
    )
    record["provenance"] = {
        "provider": "GitHub API",
        "repository_kind": "issues_and_pull_requests",
        "query_limit": 100,
        "issues_truncated": len(raw_issues) == 100,
        "pull_requests_truncated": len(raw_pull_requests) == 100,
        "content_policy": (
            "issue and pull-request titles and bodies are not retained; only "
            "bounded lifecycle metadata is recorded"
        ),
    }
    record["claim_eligible"] = False
    record["reason"] = (
        "Issue and PR metadata is intent/history context, not implementation or execution proof."
    )
    record["issues"] = issues
    record["pull_requests"] = pull_requests
    semantic_issues = [
        {key: value for key, value in item.items() if key != "updated_at"}
        for item in issues
    ]
    semantic_pull_requests = [
        {key: value for key, value in item.items() if key != "updated_at"}
        for item in pull_requests
    ]
    record["semantic_fingerprint"] = fingerprint(
        {"issues": semantic_issues, "pull_requests": semantic_pull_requests}
    )
    return record


def select_completed_run(
    runs: list[dict[str, Any]], source_sha: str, workflow: str
) -> dict[str, Any] | None:
    if not isinstance(runs, list) or any(not isinstance(run, dict) for run in runs):
        raise EvidenceError(f"completed-run response is malformed for {workflow}")
    for run in runs:
        validate_run(run, workflow)
    exact_sha = [
        run
        for run in runs
        if run["head_branch"] == "develop" and run["head_sha"] == source_sha
    ]
    candidates = exact_sha if exact_sha else runs
    return max(
        candidates,
        key=lambda run: (
            str(run["created_at"]),
            int(run["run_attempt"]),
            int(run["id"]),
        ),
        default=None,
    )


def collect_report(
    client: ArtifactClient,
    repository: str,
    branch: str,
    source_sha: str,
    output_root: Path,
) -> dict[str, Any]:
    if not SHA_RE.fullmatch(source_sha):
        raise EvidenceError("source SHA must be a full 40-character lowercase hexadecimal value")
    if branch != "develop":
        raise EvidenceError("retained developer-document evidence is defined only for develop")

    output_root.mkdir(parents=True, exist_ok=True)
    mainline_runs = client.completed_runs(MAINLINE_WORKFLOW)
    coverage_runs = client.completed_runs(COVERAGE_WORKFLOW)
    mainline_run = select_completed_run(
        mainline_runs, source_sha, MAINLINE_WORKFLOW
    )
    coverage_run = select_completed_run(
        coverage_runs, source_sha, COVERAGE_WORKFLOW
    )
    mainline_artifacts = (
        client.artifacts(mainline_run["id"])
        if mainline_run is not None and mainline_run.get("head_sha") == source_sha
        else []
    )
    coverage_artifacts = (
        client.artifacts(coverage_run["id"])
        if coverage_run is not None and coverage_run.get("head_sha") == source_sha
        else []
    )
    tests = collect_ctest(
        client, mainline_run, source_sha, output_root, mainline_artifacts
    )
    benchmarks = collect_benchmarks(
        client,
        mainline_run,
        repository,
        branch,
        source_sha,
        output_root,
        mainline_artifacts,
    )
    coverage = collect_coverage(
        client,
        coverage_run,
        repository,
        source_sha,
        branch,
        output_root,
        coverage_artifacts,
    )
    collaboration = collect_collaboration(client, branch)
    evidence = {
        "tests": tests,
        "benchmarks": benchmarks,
        "coverage": coverage,
        "issues_and_prs": collaboration,
    }
    semantic = {
        domain: record["semantic_fingerprint"] for domain, record in evidence.items()
    }
    return {
        "schema_version": SCHEMA_VERSION,
        "normalizer_version": NORMALIZER_VERSION,
        "manifest_type": "themisdb-developer-documentation-actions-evidence",
        "generated_at": datetime.now(timezone.utc).replace(microsecond=0).isoformat(),
        "repository": repository,
        "target_branch": branch,
        "source_sha": source_sha,
        "evidence": evidence,
        "semantic_fingerprint": fingerprint(semantic),
    }


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--target-branch", default="develop")
    parser.add_argument("--source-sha", required=True)
    parser.add_argument("--output-json", type=Path, required=True)
    parser.add_argument("--artifact-root", type=Path, required=True)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        report = collect_report(
            GitHubArtifactClient(args.repository, args.target_branch),
            args.repository,
            args.target_branch,
            args.source_sha.lower(),
            args.artifact_root.resolve(),
        )
        args.output_json.parent.mkdir(parents=True, exist_ok=True)
        args.output_json.write_text(
            json.dumps(report, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        states = ", ".join(
            f"{name}={value['state']}" for name, value in report["evidence"].items()
        )
        print(f"Collected retained developer-document evidence: {states}")
    except EvidenceError as exc:
        print(f"developer documentation evidence collection failed: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
