#!/usr/bin/env python3
from __future__ import annotations

import json
import shutil
import tempfile
import unittest
import zipfile
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from tools.ci.developer_documentation_evidence import (
    AUDIT_TASK_MARKER,
    EvidenceError,
    GitHubArtifactClient,
    collect_collaboration,
    collect_report,
    extract_zip,
)


SHA = "a" * 40
RUN_ID = 1234
COVERAGE_RUN_ID = 5678
RUN_URL = f"https://github.example/actions/runs/{RUN_ID}"


class FakeClient:
    def __init__(self, fixture_root: Path, mainline_sha: str = SHA) -> None:
        self.fixture_root = fixture_root
        self.mainline = run("build-mainline.yml", mainline_sha)
        self.coverage = run("coverage-report-nightly.yml", SHA)
        self.coverage["id"] = COVERAGE_RUN_ID
        self.coverage["html_url"] = f"https://github.example/actions/runs/{COVERAGE_RUN_ID}"
        self.downloads = 0
        self.issue_records = [
            {
                "number": 41,
                "state": "open",
                "title": "Research: evidence topology",
                "html_url": "https://github.example/issues/41",
                "created_at": "2026-12-12T08:00:00Z",
                "updated_at": "2026-12-12T08:05:00Z",
                "closed_at": None,
                "labels": [{"name": "research"}],
                "milestone": None,
            }
        ]
        self.pull_request_records = [
            {
                "number": 42,
                "state": "open",
                "title": "docs: refresh evidence",
                "html_url": "https://github.example/pulls/42",
                "created_at": "2026-12-12T08:00:00Z",
                "updated_at": "2026-12-12T08:06:00Z",
                "closed_at": None,
                "merged_at": None,
                "labels": [{"name": "documentation"}],
                "milestone": None,
                "head": {"sha": "c" * 40, "ref": "copilot/docs-refresh"},
                "base": {"ref": "develop"},
                "draft": True,
            }
        ]

    def latest_run(self, workflow: str):
        return self.mainline if workflow == "build-mainline.yml" else self.coverage

    def completed_runs(self, workflow: str):
        return [self.mainline] if workflow == "build-mainline.yml" else [self.coverage]

    def artifacts(self, run_id: int):
        if run_id == self.mainline["id"]:
            return [
                artifact(f"ctest-evidence-linux-{SHA}-{RUN_ID}", "ctest-linux"),
                artifact(f"ctest-evidence-windows-{SHA}-{RUN_ID}", "ctest-windows"),
                artifact(f"benchmark-results-{RUN_ID}-1", "benchmarks"),
            ]
        return [artifact(f"coverage-report-{COVERAGE_RUN_ID}", "coverage")]

    def issues(self):
        return self.issue_records

    def pull_requests(self):
        return self.pull_request_records

    def artifact_files(self, artifact, destination: Path):
        self.downloads += 1
        shutil.copytree(
            self.fixture_root / artifact["fixture"],
            destination,
            dirs_exist_ok=True,
        )
        return [path for path in destination.rglob("*") if path.is_file()]


def run(workflow: str, head_sha: str):
    return {
        "id": RUN_ID,
        "run_attempt": 1,
        "head_branch": "develop",
        "head_sha": head_sha,
        "conclusion": "success",
        "status": "completed",
        "created_at": "2026-12-12T08:00:00Z",
        "updated_at": "2026-12-12T08:10:00Z",
        "html_url": RUN_URL,
        "workflow": workflow,
    }


def artifact(name: str, fixture: str):
    return {
        "id": hash(name) % 100000,
        "name": name,
        "fixture": fixture,
        "expired": False,
        "expires_at": "2027-03-12T08:00:00Z",
        "created_at": "2026-12-12T08:10:00Z",
        "size_in_bytes": 123,
    }


class DeveloperDocumentationEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.fixtures = self.root / "fixtures"
        self.output = self.root / "output"
        self._write_fixtures()

    def tearDown(self) -> None:
        self.temp.cleanup()

    @patch("tools.ci.developer_documentation_evidence.subprocess.run")
    def test_github_api_json_uses_utf8(self, run_mock) -> None:
        run_mock.return_value = SimpleNamespace(stdout='{"city":"Zürich"}')

        payload = GitHubArtifactClient("makr-code/ThemisDB", "develop")._api_json(
            "/repos/makr-code/ThemisDB/issues"
        )

        self.assertEqual(payload, {"city": "Zürich"})
        self.assertEqual(run_mock.call_args.kwargs["encoding"], "utf-8")

    @patch("tools.ci.developer_documentation_evidence.subprocess.run")
    def test_github_api_invalid_utf8_fails_closed(self, run_mock) -> None:
        run_mock.side_effect = UnicodeDecodeError(
            "utf-8", b"\xff", 0, 1, "invalid start byte"
        )

        with self.assertRaises(EvidenceError):
            GitHubArtifactClient("makr-code/ThemisDB", "develop")._api_json(
                "/repos/makr-code/ThemisDB/issues"
            )

    def _write_fixtures(self) -> None:
        for platform in ("linux", "windows"):
            directory = self.fixtures / f"ctest-{platform}"
            directory.mkdir(parents=True)
            (directory / "ctest-results.xml").write_text(
                '<testsuites><testsuite><testcase name="alpha.test"/></testsuite></testsuites>',
                encoding="utf-8",
            )
            platform_title = (
                "Gate: Mainline Linux CTest"
                if platform == "linux"
                else "Gate: Mainline Windows CTest"
            )
            build_profile = {
                "CMAKE_GENERATOR": "Ninja",
                "THEMIS_BUILD_TESTS": "ON",
                "THEMIS_BUILD_BENCHMARKS": "OFF",
            }
            (directory / "ctest-summary.md").write_text(
                f"## Full CTest Evidence — {platform_title}\n\n"
                f"- **Status:** PASS\n"
                f"- **Commit:** `{SHA}`\n"
                f"- **Workflow run:** {RUN_URL}\n"
                f"- **Run attempt:** 1\n"
                f"- **Target scope:** full enabled CTest inventory\n"
                f"- **Build profile:** `{json.dumps(build_profile, sort_keys=True)}`\n"
                f"- **Enabled registered tests:** 1\n"
                f"- **JUnit testcases:** 1\n"
                f"- **Passed:** 1\n"
                f"- **Failed:** 0\n"
                f"- **Skipped:** 0\n",
                encoding="utf-8",
            )

        benchmarks = self.fixtures / "benchmarks"
        (benchmarks / "results").mkdir(parents=True)
        (benchmarks / "manifest.json").write_text(
            json.dumps(
                {
                    "schema_version": 1,
                    "run_id": RUN_ID,
                    "run_attempt": 1,
                    "sha": SHA,
                    "branch": "develop",
                    "repository": "makr-code/ThemisDB",
                    "run_count": 1,
                    "fail_count": 0,
                    "result_files": ["bench_alpha.json"],
                    "runner": {
                        "label": "ubuntu-24.04",
                        "os": "Linux",
                        "arch": "X64",
                        "name": "GitHub Actions 1",
                    },
                    "profile": {
                        "configure_flags": "-DTHEMIS_BUILD_BENCHMARKS=ON",
                        "benchmark_filter": "",
                        "benchmark_format": "json",
                    },
                    "workload": {
                        "result_files": ["bench_alpha.json"],
                        "case_names": ["alpha"],
                    },
                }
            ),
            encoding="utf-8",
        )
        (benchmarks / "results" / "bench_alpha.json").write_text(
            json.dumps(
                {
                    "benchmarks": [
                        {
                            "name": "alpha",
                            "real_time": 12.3,
                            "cpu_time": 12.1,
                            "time_unit": "ns",
                            "error_occurred": False,
                            "error_message": "",
                        }
                    ]
                }
            ),
            encoding="utf-8",
        )

        coverage = self.fixtures / "coverage"
        (coverage / ".github").mkdir(parents=True)
        (coverage / "build").mkdir()
        (coverage / "coverage-run-manifest.json").write_text(
            json.dumps(
                {
                    "schema_version": 1,
                    "run_id": COVERAGE_RUN_ID,
                    "run_attempt": 1,
                    "sha": SHA,
                    "branch": "develop",
                    "repository": "makr-code/ThemisDB",
                    "runner": {
                        "label": "ubuntu-latest",
                        "os": "Linux",
                        "arch": "X64",
                        "name": "GitHub Actions 1",
                    },
                    "profile": {
                        "CMAKE_BUILD_TYPE": "Debug",
                        "CMAKE_C_COMPILER": "gcc",
                        "CMAKE_CXX_COMPILER": "g++",
                        "THEMIS_ENABLE_COVERAGE": "ON",
                        "THEMIS_BUILD_TESTS": "ON",
                    },
                    "target_scope": "project coverage and focused/release-critical test lanes",
                    "workload": {
                        "coverage_source": "lcov-captured project sources excluding /usr, third_party, and vcpkg",
                        "metrics": ["line", "branch"],
                        "registered_tests": "build/ctest-tests.json",
                        "executed_lanes": ["focused"],
                    },
                }
            ),
            encoding="utf-8",
        )
        (coverage / ".github" / "coverage-baseline-latest.json").write_text(
            json.dumps(
                {
                    "modules": {
                        "alpha": {
                            "lines_covered": 8,
                            "lines_executable": 10,
                            "coverage_percent": 80.0,
                            "branches_covered": 6,
                            "branches_total": 8,
                            "branch_coverage_percent": 75.0,
                        }
                    }
                }
            ),
            encoding="utf-8",
        )
        (coverage / "build" / "test-quality-inventory-with-coverage.json").write_text(
            json.dumps(
                {
                    "source_commit": SHA,
                    "branch": "develop",
                    "modules": {
                        "alpha": {
                            "coverage_status": "measured",
                            "coverage": {"coverage_percent": 80.0},
                        }
                    },
                }
            ),
            encoding="utf-8",
        )
        (coverage / "coverage.lcov").write_text(
            "SF:src/alpha/alpha.cpp\nDA:1,1\nDA:2,0\nLF:2\nLH:1\nend_of_record\n",
            encoding="utf-8",
        )
        (coverage / "coverage-delta.json").write_text("{}", encoding="utf-8")

    def test_collects_exact_sha_evidence_with_provenance(self) -> None:
        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["schema_version"], 2)
        self.assertEqual(report["source_sha"], SHA)
        for domain in ("tests", "benchmarks", "coverage", "issues_and_prs"):
            self.assertEqual(report["evidence"][domain]["state"], "pass")
            self.assertEqual(
                report["evidence"][domain]["claim_eligible"],
                domain != "issues_and_prs",
            )
            if domain != "issues_and_prs":
                self.assertEqual(
                    report["evidence"][domain]["provenance"]["head_sha"], SHA
                )
            if domain != "issues_and_prs":
                self.assertTrue(report["evidence"][domain]["artifacts"])
        self.assertEqual(len(report["evidence"]["issues_and_prs"]["issues"]), 1)
        self.assertTrue(
            report["evidence"]["issues_and_prs"]["pull_requests"][0]["draft"]
        )
        self.assertIn(
            "execution_scope", report["evidence"]["benchmarks"]
        )
        self.assertIn("execution_scope", report["evidence"]["coverage"])

    def test_malformed_collaboration_metadata_fails_closed(self) -> None:
        client = FakeClient(self.fixtures)
        client.issue_records[0]["labels"] = [{"name": None}]

        with self.assertRaises(EvidenceError):
            collect_report(
                client,
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )

    def test_artifact_zip_path_traversal_is_rejected(self) -> None:
        archive_path = self.root / "unsafe.zip"
        destination = self.root / "safe" / "extract"
        with zipfile.ZipFile(archive_path, "w") as archive:
            archive.writestr("../escaped.txt", "not extracted")

        with self.assertRaises(EvidenceError):
            extract_zip(archive_path, destination)

        self.assertFalse((destination.parent / "escaped.txt").exists())

    def test_mismatched_sha_is_stale_and_not_downloaded(self) -> None:
        client = FakeClient(self.fixtures, mainline_sha="b" * 40)

        report = collect_report(
            client,
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["tests"]["state"], "stale")
        self.assertEqual(report["evidence"]["benchmarks"]["state"], "stale")
        self.assertFalse(report["evidence"]["tests"]["claim_eligible"])
        self.assertEqual(client.downloads, 1)

    def test_newest_exact_sha_run_precedes_newer_mismatched_run(self) -> None:
        client = FakeClient(self.fixtures)
        newer_mismatch = run("build-mainline.yml", "b" * 40)
        newer_mismatch.update(
            {
                "id": 9999,
                "created_at": "2026-12-12T09:00:00Z",
                "updated_at": "2026-12-12T09:10:00Z",
                "html_url": "https://github.example/actions/runs/9999",
            }
        )
        original = client.completed_runs
        client.completed_runs = lambda workflow: (
            [newer_mismatch, client.mainline]
            if workflow == "build-mainline.yml"
            else original(workflow)
        )

        report = collect_report(
            client,
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["tests"]["state"], "pass")
        self.assertEqual(
            report["evidence"]["tests"]["provenance"]["run_id"], RUN_ID
        )

    def test_successful_exact_sha_run_precedes_failed_rerun(self) -> None:
        client = FakeClient(self.fixtures)
        failed_rerun = run("build-mainline.yml", SHA)
        failed_rerun.update(
            {
                "id": 9999,
                "run_attempt": 2,
                "conclusion": "failure",
                "created_at": "2026-12-12T09:00:00Z",
                "updated_at": "2026-12-12T09:10:00Z",
                "html_url": "https://github.example/actions/runs/9999",
            }
        )
        original = client.completed_runs
        client.completed_runs = lambda workflow: (
            [failed_rerun, client.mainline]
            if workflow == "build-mainline.yml"
            else original(workflow)
        )

        report = collect_report(
            client,
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        evidence = report["evidence"]["tests"]
        self.assertEqual(evidence["state"], "fail")
        self.assertEqual(evidence["provenance"]["run_id"], 9999)
        self.assertFalse(evidence["claim_eligible"])

    def test_malformed_required_benchmark_manifest_fails_closed(self) -> None:
        (self.fixtures / "benchmarks" / "manifest.json").write_text(
            json.dumps({"run_id": RUN_ID, "sha": "b" * 40}),
            encoding="utf-8",
        )

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["benchmarks"]["state"], "unavailable")
        self.assertFalse(report["evidence"]["benchmarks"]["claim_eligible"])
        self.assertIn(
            "predates",
            report["evidence"]["benchmarks"]["reason"],
        )

    def test_ctest_summary_failure_is_not_reported_as_pass(self) -> None:
        summary = self.fixtures / "ctest-linux" / "ctest-summary.md"
        summary.write_text(
            summary.read_text(encoding="utf-8").replace(
                "**Status:** PASS", "**Status:** FAIL"
            ),
            encoding="utf-8",
        )

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        evidence = report["evidence"]["tests"]
        self.assertEqual(evidence["state"], "fail")
        self.assertEqual(
            evidence["platforms"]["linux"]["summary_status"], "FAIL"
        )

    def test_ctest_summary_wrong_run_attempt_fails_closed(self) -> None:
        summary = self.fixtures / "ctest-linux" / "ctest-summary.md"
        summary.write_text(
            summary.read_text(encoding="utf-8").replace(
                "**Run attempt:** 1", "**Run attempt:** 2"
            ),
            encoding="utf-8",
        )

        with self.assertRaises(EvidenceError):
            collect_report(
                FakeClient(self.fixtures),
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )

    def test_ctest_summary_wrong_platform_fails_closed(self) -> None:
        summary = self.fixtures / "ctest-linux" / "ctest-summary.md"
        summary.write_text(
            summary.read_text(encoding="utf-8").replace(
                "Gate: Mainline Linux CTest", "Gate: Mainline Windows CTest"
            ),
            encoding="utf-8",
        )

        with self.assertRaises(EvidenceError):
            collect_report(
                FakeClient(self.fixtures),
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )

    def test_malformed_benchmark_measurements_fail_closed(self) -> None:
        path = self.fixtures / "benchmarks" / "results" / "bench_alpha.json"
        payload = json.loads(path.read_text(encoding="utf-8"))
        payload["benchmarks"][0]["real_time"] = "fast"
        path.write_text(json.dumps(payload), encoding="utf-8")

        with self.assertRaises(EvidenceError):
            collect_report(
                FakeClient(self.fixtures),
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )

    def test_standard_benchmark_rows_without_error_fields_are_supported(self) -> None:
        path = self.fixtures / "benchmarks" / "results" / "bench_alpha.json"
        payload = json.loads(path.read_text(encoding="utf-8"))
        payload["benchmarks"][0].pop("error_occurred")
        payload["benchmarks"][0].pop("error_message")
        path.write_text(json.dumps(payload), encoding="utf-8")

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["benchmarks"]["state"], "pass")
        self.assertEqual(
            report["evidence"]["benchmarks"]["results"][0]["failed_case_count"],
            0,
        )

    def test_failed_benchmark_case_is_not_reported_as_pass(self) -> None:
        path = self.fixtures / "benchmarks" / "results" / "bench_alpha.json"
        payload = json.loads(path.read_text(encoding="utf-8"))
        payload["benchmarks"][0] = {
            "name": "alpha",
            "error_occurred": True,
            "error_message": "benchmark failed",
        }
        path.write_text(json.dumps(payload), encoding="utf-8")

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        evidence = report["evidence"]["benchmarks"]
        self.assertEqual(evidence["state"], "fail")
        self.assertFalse(evidence["claim_eligible"])

    def test_benchmark_manifest_sha_mismatch_is_stale(self) -> None:
        path = self.fixtures / "benchmarks" / "manifest.json"
        payload = json.loads(path.read_text(encoding="utf-8"))
        payload["sha"] = "b" * 40
        path.write_text(json.dumps(payload), encoding="utf-8")

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["benchmarks"]["state"], "stale")
        self.assertFalse(report["evidence"]["benchmarks"]["claim_eligible"])

    def test_coverage_manifest_sha_mismatch_is_stale(self) -> None:
        path = self.fixtures / "coverage" / "coverage-run-manifest.json"
        payload = json.loads(path.read_text(encoding="utf-8"))
        payload["sha"] = "b" * 40
        path.write_text(json.dumps(payload), encoding="utf-8")

        report = collect_report(
            FakeClient(self.fixtures),
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["coverage"]["state"], "stale")
        self.assertFalse(report["evidence"]["coverage"]["claim_eligible"])

    def test_malformed_lcov_line_record_fails_closed(self) -> None:
        path = self.fixtures / "coverage" / "coverage.lcov"
        path.write_text(
            "SF:src/alpha/alpha.cpp\nDA:invalid,1\nLF:1\nLH:1\nend_of_record\n",
            encoding="utf-8",
        )

        with self.assertRaises(EvidenceError):
            collect_report(
                FakeClient(self.fixtures),
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )

    def test_coverage_run_failure_is_reported_without_claiming_pass(self) -> None:
        client = FakeClient(self.fixtures)
        client.coverage["conclusion"] = "failure"

        report = collect_report(
            client,
            "makr-code/ThemisDB",
            "develop",
            SHA,
            self.output,
        )

        self.assertEqual(report["evidence"]["coverage"]["state"], "fail")
        self.assertFalse(report["evidence"]["coverage"]["claim_eligible"])

    def test_tracker_issue_and_pr_are_excluded_from_evidence(self) -> None:
        client = FakeClient(self.fixtures)
        tracker = dict(client.issue_records[0])
        tracker.update(
            number=43,
            title="[Agentic Developer Docs Refresh] audit",
            body=f"{AUDIT_TASK_MARKER}\nGenerated tracker",
        )
        generated_pr = dict(client.pull_request_records[0])
        generated_pr.update(
            number=44,
            title="docs: source audit refresh",
            body=f"{AUDIT_TASK_MARKER}\nCloses #43",
        )
        client.issue_records.append(tracker)
        client.pull_request_records[0]["body"] = None
        client.pull_request_records.append(generated_pr)

        evidence = collect_collaboration(client, "develop")

        self.assertEqual([item["number"] for item in evidence["issues"]], [41])
        self.assertEqual(
            [item["number"] for item in evidence["pull_requests"]], [42]
        )

    def test_collaboration_evidence_excludes_issue_and_pr_text(self) -> None:
        client = FakeClient(self.fixtures)
        private_issue_text = "unpublished research details must not be copied"
        private_pr_text = "private implementation notes must not be copied"
        client.issue_records[0]["body"] = private_issue_text
        client.pull_request_records[0]["body"] = private_pr_text

        evidence = collect_collaboration(client, "develop")
        serialized = json.dumps(evidence)

        self.assertNotIn(private_issue_text, serialized)
        self.assertNotIn(private_pr_text, serialized)
        self.assertNotIn("title", evidence["issues"][0])
        self.assertNotIn("body_sha256", evidence["issues"][0])
        self.assertIn("content_policy", evidence["provenance"])

    def test_collaboration_fingerprint_ignores_updated_timestamps(self) -> None:
        client = FakeClient(self.fixtures)
        first = collect_collaboration(client, "develop")
        client.issue_records[0]["updated_at"] = "2026-12-13T08:05:00Z"
        client.pull_request_records[0]["updated_at"] = "2026-12-13T08:06:00Z"

        second = collect_collaboration(client, "develop")

        self.assertEqual(
            first["semantic_fingerprint"], second["semantic_fingerprint"]
        )

    def test_run_from_non_develop_branch_is_rejected(self) -> None:
        client = FakeClient(self.fixtures)
        client.mainline["head_branch"] = "community"

        with self.assertRaises(EvidenceError):
            collect_report(
                client,
                "makr-code/ThemisDB",
                "develop",
                SHA,
                self.output,
            )


if __name__ == "__main__":
    unittest.main()
