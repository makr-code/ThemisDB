"""Tests for the incremental CMake test-registration guard."""

from __future__ import annotations

import json
import os
import sys
import subprocess
import tempfile
import unittest
from pathlib import Path

REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
if str(REPOSITORY_ROOT) not in sys.path:
    sys.path.insert(0, str(REPOSITORY_ROOT))

from tools.ci.check_test_registration import (
    find_added_test_source_guards,
    build_test_source_inventory,
    build_unconfigured_test_source_inventory,
    find_deregistered_sources,
    find_duplicate_target_sources,
    find_unregistered_sources,
)


class TestRegistrationGuardTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary_directory.name)
        self.test_source = self.root / "tests" / "sample" / "test_sample.cpp"
        self.test_source.parent.mkdir(parents=True)
        self.test_source.write_text("TEST(Sample, Runs) {}", encoding="utf-8")
        self.changed_files = self.root / "changed-files.txt"
        self.changed_files.write_text("tests/sample/test_sample.cpp\n", encoding="utf-8")
        self.compilation_database = self.root / "compile_commands.json"

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def test_ctest_evidence_mode_rejects_missing_executable_without_building(self) -> None:
        missing_target = self.root / "missing-test-runner"
        environment = os.environ.copy()
        environment["THEMIS_CTEST_DISABLE_ON_DEMAND_BUILD"] = "1"

        result = subprocess.run(
            [
                "cmake",
                f"-DTARGET_NAME=missing_test_runner",
                f"-DTARGET_FILE={missing_target}",
                f"-DBUILD_DIR={self.root}",
                "-P",
                str(REPOSITORY_ROOT / "tests" / "cmake" / "RunRegisteredTest.cmake"),
            ],
            capture_output=True,
            text=True,
            env=environment,
            check=False,
        )

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("On-demand builds are disabled", result.stderr)

    @unittest.skipIf(os.name == "nt", "requires an executable script")
    def test_ctest_can_emit_successful_test_output_for_evidence(self) -> None:
        target = self.root / "sample-test-runner"
        target.write_text(
            f"#!{sys.executable}\n"
            "print('[ RUN      ] Sample.Runs')\n"
            "print('[       OK ] Sample.Runs')\n",
            encoding="utf-8",
        )
        target.chmod(0o755)
        command = [
            "cmake",
            "-DTARGET_NAME=sample_test_runner",
            f"-DTARGET_FILE={target}",
            f"-DBUILD_DIR={self.root}",
            "-P",
            str(REPOSITORY_ROOT / "tests" / "cmake" / "RunRegisteredTest.cmake"),
        ]
        environment = os.environ.copy()
        environment.pop("THEMIS_CTEST_EMIT_TEST_OUTPUT", None)
        default = subprocess.run(command, capture_output=True, text=True, env=environment)
        self.assertEqual(default.returncode, 0)
        self.assertNotIn("[ RUN      ]", default.stdout + default.stderr)

        environment["THEMIS_CTEST_EMIT_TEST_OUTPUT"] = "1"
        emitted = subprocess.run(command, capture_output=True, text=True, env=environment)
        self.assertEqual(emitted.returncode, 0)
        self.assertIn("[ RUN      ] Sample.Runs", emitted.stdout + emitted.stderr)
        manifest = self.root / "CTestTestfile.cmake"
        manifest.write_text(
            "add_test(sample "
            + " ".join(json.dumps(arg) for arg in command)
            + ')\nset_tests_properties(sample PROPERTIES LABELS "llm_rag_doku")\n',
            encoding="utf-8",
        )
        ctest_command = [
            "ctest", "--test-dir", str(self.root), "--verbose",
            "--no-tests=error", "--output-on-failure", "-L", "^llm_rag_doku$",
        ]
        ctest = subprocess.run(ctest_command, capture_output=True, text=True, env=environment)
        self.assertEqual(ctest.returncode, 0, ctest.stderr)
        log = self.root / "test.log"
        log.write_text(ctest.stdout + ctest.stderr, encoding="utf-8")
        checker = [
            "bash", str(REPOSITORY_ROOT / "scripts" / "ci-check-llm-skip-budget.sh"),
            "llm", "0", str(log),
        ]
        result = subprocess.run(
            checker, capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        target.write_text(
            f"#!{sys.executable}\n"
            "print('[ RUN      ] Sample.Skips')\n"
            "print('[  SKIPPED ] Sample.Skips')\n",
            encoding="utf-8",
        )
        ctest = subprocess.run(ctest_command, capture_output=True, text=True, env=environment)
        self.assertEqual(ctest.returncode, 0, ctest.stderr)
        log.write_text(ctest.stdout + ctest.stderr, encoding="utf-8")
        result = subprocess.run(checker, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("skip budget exceeded", result.stderr)
        environment["THEMIS_CTEST_STRICT_EVIDENCE"] = "1"
        strict_ctest = subprocess.run(
            ctest_command, capture_output=True, text=True, env=environment
        )
        self.assertNotEqual(strict_ctest.returncode, 0)
        self.assertIn(
            "Strict evidence rejects empty or skipped",
            strict_ctest.stdout + strict_ctest.stderr,
        )

    def write_compilation_database(
        self, sources: list[Path], targets: list[str] | None = None
    ) -> None:
        targets = targets or ["sample_tests"] * len(sources)
        entries = [
            {
                "directory": str(self.root),
                "file": str(source),
                "output": str(
                    self.root / "build" / "CMakeFiles" / f"{target}.dir" / "sample.obj"
                ),
            }
            for source, target in zip(sources, targets, strict=True)
        ]
        self.compilation_database.write_text(json.dumps(entries), encoding="utf-8")

    def test_registered_source_is_accepted(self) -> None:
        self.write_compilation_database([self.test_source])

        self.assertEqual(
            find_unregistered_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            [],
        )

    def test_unregistered_source_is_reported(self) -> None:
        self.write_compilation_database([])

        self.assertEqual(
            find_unregistered_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            [self.test_source],
        )

    def test_multiple_focused_targets_for_changed_source_are_reported(self) -> None:
        self.write_compilation_database(
            [self.test_source, self.test_source],
            ["sample_focused", "sample_integration"],
        )

        self.assertEqual(
            find_duplicate_target_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            {self.test_source: ["sample_focused", "sample_integration"]},
        )

    def test_aggregate_and_one_focused_target_are_allowed(self) -> None:
        self.write_compilation_database(
            [self.test_source] * 4,
            [
                "themis_tests",
                "themis_tests_critical",
                "sample_focused",
                "sample_focused",
            ],
        )

        self.assertEqual(
            find_duplicate_target_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            {},
        )

    def test_inventory_does_not_count_critical_aggregate_as_focused(self) -> None:
        self.write_compilation_database(
            [self.test_source, self.test_source],
            ["module_sample_test_sample_focused", "themis_tests_critical"],
        )

        inventory = build_test_source_inventory(self.root, self.compilation_database)

        self.assertEqual(inventory["summary"]["multiple_focused_target_sources"], 0)

    def test_missing_target_metadata_fails_closed(self) -> None:
        self.compilation_database.write_text(
            json.dumps([{"directory": str(self.root), "file": str(self.test_source)}]),
            encoding="utf-8",
        )

        self.assertEqual(
            find_duplicate_target_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            {self.test_source: ["<unresolved CMake target>"]},
        )

    def test_shared_gtest_runner_is_allowed_in_multiple_focused_targets(self) -> None:
        runner_source = self.root / "tests" / "test_gtest_main.cpp"
        runner_source.parent.mkdir(parents=True, exist_ok=True)
        runner_source.write_text("int main() { return 0; }", encoding="utf-8")
        self.changed_files.write_text("tests/test_gtest_main.cpp\n", encoding="utf-8")
        self.write_compilation_database(
            [runner_source] * 6,
            [
                "module_network_test_transport_security_checker_focused",
                "module_security_test_hsm_security_checker_focused",
                "module_updates_test_updates_production_focused",
                "test_auto_failover_recovery_focused",
                "test_production_mode_security_focused",
                "test_wal_storage_focused",
            ],
        )

        self.assertEqual(
            find_duplicate_target_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            {},
        )

    def test_shared_gtest_runner_still_requires_target_metadata(self) -> None:
        runner_source = self.root / "tests" / "test_gtest_main.cpp"
        runner_source.parent.mkdir(parents=True, exist_ok=True)
        runner_source.write_text("int main() { return 0; }", encoding="utf-8")
        self.changed_files.write_text("tests/test_gtest_main.cpp\n", encoding="utf-8")
        self.compilation_database.write_text(
            json.dumps([{"directory": str(self.root), "file": str(runner_source)}]),
            encoding="utf-8",
        )

        self.assertEqual(
            find_duplicate_target_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            {runner_source: ["<unresolved CMake target>"]},
        )

    def test_inventory_reports_profile_coverage_and_duplicate_targets(self) -> None:
        another_source = self.root / "tests" / "sample" / "test_not_in_profile.cpp"
        another_source.write_text("TEST(Sample, NotBuilt) {}", encoding="utf-8")
        self.write_compilation_database(
            [self.test_source, self.test_source],
            ["sample_focused", "sample_integration"],
        )

        inventory = build_test_source_inventory(self.root, self.compilation_database)

        self.assertEqual(
            inventory["summary"],
            {
                "total_test_sources": 2,
                "compiled_sources": 1,
                "not_in_profile_sources": 1,
                "profile_unverified_sources": 0,
                "unknown_target_sources": 0,
                "multiple_focused_target_sources": 1,
                "sources_requiring_review": 1,
            },
        )
        self.assertEqual(
            inventory["sources"],
            [
                {
                    "path": "tests/sample/test_not_in_profile.cpp",
                    "status": "not_in_profile",
                    "targets": [],
                    "review_status": "requires_review",
                    "review_note": (
                        "No compile entry exists for this source in this build profile; "
                        "intentional exclusion is not proven."
                    ),
                },
                {
                    "path": "tests/sample/test_sample.cpp",
                    "status": "compiled",
                    "targets": ["sample_focused", "sample_integration"],
                    "review_status": "registered",
                    "review_note": None,
                },
            ],
        )
        self.assertEqual(
            inventory["build_profile"], self.compilation_database.parent.name
        )
        self.assertTrue(inventory["profile_configured"])
        self.assertIsInstance(inventory["platform"], str)

    def test_inventory_distinguishes_compiled_sources_without_target_metadata(self) -> None:
        self.compilation_database.write_text(
            json.dumps(
                [{"directory": str(self.root), "file": str(self.test_source)}]
            ),
            encoding="utf-8",
        )

        inventory = build_test_source_inventory(self.root, self.compilation_database)

        self.assertEqual(
            inventory["summary"],
            {
                "total_test_sources": 1,
                "compiled_sources": 1,
                "not_in_profile_sources": 0,
                "profile_unverified_sources": 0,
                "unknown_target_sources": 1,
                "multiple_focused_target_sources": 0,
                "sources_requiring_review": 1,
            },
        )
        self.assertEqual(inventory["sources"][0]["status"], "compiled")
        self.assertEqual(inventory["sources"][0]["targets"], [])
        self.assertEqual(inventory["sources"][0]["review_status"], "target_unresolved")
        self.assertIn("target metadata is unresolved", inventory["sources"][0]["review_note"])

    def test_unconfigured_inventory_marks_registration_as_unknown(self) -> None:
        inventory = build_unconfigured_test_source_inventory(self.root)

        self.assertFalse(inventory["profile_configured"])
        self.assertIsNone(inventory["compilation_database"])
        self.assertIsNone(inventory["build_profile"])
        self.assertEqual(
            inventory["summary"],
            {
                "total_test_sources": 1,
                "compiled_sources": 0,
                "not_in_profile_sources": 0,
                "profile_unverified_sources": 1,
                "unknown_target_sources": 0,
                "multiple_focused_target_sources": 0,
                "sources_requiring_review": 1,
            },
        )
        self.assertEqual(inventory["sources"][0]["status"], "profile_unverified")
        self.assertEqual(inventory["sources"][0]["targets"], [])
        self.assertEqual(inventory["sources"][0]["review_status"], "requires_review")
        self.assertIn("registration is unknown", inventory["sources"][0]["review_note"])

    def test_unconfigured_inventory_allows_an_empty_test_tree(self) -> None:
        self.test_source.unlink()

        inventory = build_unconfigured_test_source_inventory(self.root)

        self.assertFalse(inventory["profile_configured"])
        self.assertEqual(inventory["summary"]["total_test_sources"], 0)
        self.assertEqual(inventory["summary"]["profile_unverified_sources"], 0)
        self.assertEqual(inventory["sources"], [])

    def test_inventory_cli_generates_unconfigured_manifest_without_compile_database(self) -> None:
        report = self.root / "evidence" / "inventory.json"
        script = str(REPOSITORY_ROOT / "tools" / "ci" / "check_test_registration.py")
        result = subprocess.run(
            [
                sys.executable,
                script,
                "--repository-root",
                str(self.root),
                "--inventory-report",
                str(report),
            ],
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("registration is unverified", result.stderr)
        inventory = json.loads(report.read_text(encoding="utf-8"))
        self.assertFalse(inventory["profile_configured"])
        self.assertEqual(inventory["sources"][0]["status"], "profile_unverified")

        self.write_compilation_database([self.test_source])
        diff = self.root / "empty-cmake.diff"
        diff.write_text("", encoding="utf-8")
        configured = subprocess.run(
            [
                sys.executable,
                script,
                "--repository-root",
                str(self.root),
                "--compile-commands",
                str(self.compilation_database),
                "--changed-files",
                str(self.changed_files),
                "--cmake-diff",
                str(diff),
                "--inventory-report",
                str(report),
            ],
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertEqual(configured.returncode, 0, configured.stderr)
        configured_inventory = json.loads(report.read_text(encoding="utf-8"))
        self.assertTrue(configured_inventory["profile_configured"])
        self.assertEqual(configured_inventory["sources"][0]["status"], "compiled")

    def test_tst03_wal_and_failover_sources_have_focused_registrations(self) -> None:
        cmake_lists = REPOSITORY_ROOT / "tests" / "CMakeLists.txt"
        cmake_text = cmake_lists.read_text(encoding="utf-8")

        wal_source = REPOSITORY_ROOT / "tests" / "test_wal_storage.cpp"
        self.assertTrue(wal_source.is_file())
        self.assertIn(
            'add_executable(test_wal_storage_focused "${CMAKE_CURRENT_LIST_DIR}/test_wal_storage.cpp")',
            cmake_text,
        )
        self.assertIn("TARGET test_wal_storage_focused", cmake_text)
        self.assertIn("NAME WALStorageFocusedTests", cmake_text)

        failover_source = REPOSITORY_ROOT / "tests" / "test_auto_failover_recovery.cpp"
        self.assertTrue(failover_source.is_file())
        self.assertIn(
            'set(_auto_failover_recovery_source\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/test_auto_failover_recovery.cpp")',
            cmake_text,
        )
        self.assertIn("Required failover recovery test source is missing", cmake_text)
        self.assertIn("add_executable(test_auto_failover_recovery_focused", cmake_text)
        self.assertIn("TARGET test_auto_failover_recovery_focused", cmake_text)
        self.assertIn("NAME auto_failover_recovery_FocusedTests", cmake_text)

    def test_non_test_cpp_changes_are_ignored(self) -> None:
        self.changed_files.write_text("tests/sample/helper.cpp\n", encoding="utf-8")
        self.write_compilation_database([])

        self.assertEqual(
            find_unregistered_sources(
                self.root, self.compilation_database, self.changed_files
            ),
            [],
        )

    def test_missing_changed_test_source_fails_closed(self) -> None:
        self.test_source.unlink()
        self.write_compilation_database([])

        with self.assertRaisesRegex(ValueError, "does not exist"):
            find_unregistered_sources(
                self.root, self.compilation_database, self.changed_files
            )

    def test_added_test_source_existence_guard_is_rejected(self) -> None:
        diff = self.root / "cmake.diff"
        diff.write_text(
            '+if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_missing.cpp")\n'
            "+elseif(UNIX AND EXISTS test_platform.cpp)\n"
            "+if(\n"
            '+    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_multiline.cpp"\n'
            "+)\n"
            " if(EXISTS old_test.cpp)\n",
            encoding="utf-8",
        )

        self.assertEqual(
            find_added_test_source_guards(diff),
            [
                'if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_missing.cpp")',
                "elseif(UNIX AND EXISTS test_platform.cpp)",
                'if( EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_multiline.cpp" )',
            ],
        )

    def test_removed_registration_for_existing_uncompiled_source_is_reported(self) -> None:
        diff = self.root / "cmake.diff"
        diff.write_text(
            "diff --git a/tests/sample/CMakeLists.txt b/tests/sample/CMakeLists.txt\n"
            "--- a/tests/sample/CMakeLists.txt\n"
            "+++ b/tests/sample/CMakeLists.txt\n"
            "@@ -1 +0,0 @@\n"
            "-add_executable(sample_tests test_sample.cpp)\n",
            encoding="utf-8",
        )
        self.write_compilation_database([])

        self.assertEqual(
            find_deregistered_sources(diff, self.compilation_database, self.root),
            ["tests/sample/test_sample.cpp"],
        )

    def test_removed_registration_is_accepted_when_source_remains_compiled(self) -> None:
        diff = self.root / "cmake.diff"
        diff.write_text(
            "diff --git a/tests/sample/CMakeLists.txt b/tests/sample/CMakeLists.txt\n"
            "--- a/tests/sample/CMakeLists.txt\n"
            "+++ b/tests/sample/CMakeLists.txt\n"
            "-add_executable(sample_tests test_sample.cpp)\n",
            encoding="utf-8",
        )
        self.write_compilation_database([self.test_source])

        self.assertEqual(
            find_deregistered_sources(diff, self.compilation_database, self.root),
            [],
        )

    def test_removed_registration_for_deleted_source_is_ignored(self) -> None:
        diff = self.root / "cmake.diff"
        diff.write_text(
            "diff --git a/tests/sample/CMakeLists.txt b/tests/sample/CMakeLists.txt\n"
            "--- a/tests/sample/CMakeLists.txt\n"
            "+++ b/tests/sample/CMakeLists.txt\n"
            "-add_executable(sample_tests test_sample.cpp)\n",
            encoding="utf-8",
        )
        self.test_source.unlink()
        self.write_compilation_database([])

        self.assertEqual(
            find_deregistered_sources(diff, self.compilation_database, self.root),
            [],
        )


if __name__ == "__main__":
    unittest.main()
