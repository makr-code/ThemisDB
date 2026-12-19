#!/usr/bin/env python3
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools.ci.summarize_ctest_evidence import _read_build_profile, _summarize


class CTestEvidenceSummaryTests(unittest.TestCase):
    def test_reads_whitelisted_profile_from_cmake_cache(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            build_dir = Path(temp_dir)
            (build_dir / "CMakeCache.txt").write_text(
                "# cache comment\n"
                "CMAKE_GENERATOR:INTERNAL=Ninja\n"
                "THEMIS_BUILD_TESTS:BOOL=ON\n"
                "THEMIS_BUILD_BENCHMARKS:BOOL=OFF\n"
                "PRIVATE_TOKEN:STRING=do-not-export\n",
                encoding="utf-8",
            )

            profile = _read_build_profile(build_dir)

        self.assertEqual(
            profile,
            {
                "CMAKE_GENERATOR": "Ninja",
                "THEMIS_BUILD_TESTS": "ON",
                "THEMIS_BUILD_BENCHMARKS": "OFF",
            },
        )

    def test_summary_binds_attempt_profile_and_complete_test_inventory(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            junit = Path(temp_dir) / "ctest-results.xml"
            junit.write_text(
                '<testsuites><testsuite><testcase name="test_alpha_case"/>'
                "</testsuite></testsuites>",
                encoding="utf-8",
            )
            summary, valid = _summarize(
                [{"name": "test_alpha_case", "properties": []}],
                junit,
                {"alpha"},
                platform="Gate: Mainline Linux CTest",
                commit_sha="a" * 40,
                workflow_run_url="https://github.example/actions/runs/123",
                workflow_run_attempt=2,
                build_profile={
                    "CMAKE_GENERATOR": "Ninja",
                    "THEMIS_BUILD_TESTS": "ON",
                    "THEMIS_BUILD_BENCHMARKS": "OFF",
                },
            )

        self.assertTrue(valid)
        self.assertIn("- **Run attempt:** 2", summary)
        self.assertIn("- **Target scope:** full enabled CTest inventory", summary)
        self.assertIn('"THEMIS_BUILD_TESTS": "ON"', summary)
        self.assertIn("- **Status:** PASS", summary)

    def test_scoped_summary_reports_label_filter(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            junit = Path(temp_dir) / "ctest-results.xml"
            junit.write_text(
                '<testsuites><testsuite><testcase name="test_release_case"/>'
                "</testsuite></testsuites>",
                encoding="utf-8",
            )
            summary, valid = _summarize(
                [{"name": "test_release_case", "properties": [{"name": "LABELS", "value": "release_critical"}]}],
                junit,
                {"release"},
                platform="Gate: Mainline Windows CTest",
                commit_sha="b" * 40,
                workflow_run_url="https://example.invalid/actions/runs/456",
                run_attempt=1,
                build_profile={"CMAKE_GENERATOR": "Visual Studio 17 2022"},
                target_scope="CTest label filter `release_critical`",
            )

        self.assertTrue(valid)
        self.assertIn("- **Target scope:** CTest label filter `release_critical`", summary)


if __name__ == "__main__":
    unittest.main()
