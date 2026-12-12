from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "ci"))

import source_implementation_audit as audit  # noqa: E402


class SourceImplementationAuditTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary_directory.name)

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def _repo(self) -> Path:
        source = self.root / "src" / "analytics"
        source.mkdir(parents=True)
        (source / "pipeline.cpp").write_text(
            "void Analytics::run() {}\n// TODO: verify edge behavior\nint value = 1;\n",
            encoding="utf-8",
        )
        (source / "pipeline.hpp").write_text("#pragma once\nstruct Analytics {};\n", encoding="utf-8")
        (source / "CMakeLists.txt").write_text(
            "add_library(analytics pipeline.cpp)\n", encoding="utf-8"
        )
        tests = self.root / "tests" / "analytics"
        tests.mkdir(parents=True)
        (tests / "CMakeLists.txt").write_text(
            "add_executable(test_analytics_pipeline pipeline_test.cpp)\n", encoding="utf-8"
        )
        (tests / "pipeline_test.cpp").write_text("int test_pipeline() { return 0; }\n", encoding="utf-8")
        benchmarks = self.root / "benchmarks" / "analytics"
        benchmarks.mkdir(parents=True)
        (benchmarks / "CMakeLists.txt").write_text(
            "add_executable(benchmark_analytics_pipeline pipeline_benchmark.cpp)\n", encoding="utf-8"
        )
        return self.root

    def _manifest(self, root: Path | None = None, previous: dict | None = None) -> dict:
        return audit.build_manifest(root or self._repo(), "a" * 40, "develop", previous)

    def test_inventory_metrics_and_private_paths(self):
        root = self._repo()
        private = root / "src" / "plugins" / "private"
        private.mkdir(parents=True)
        (private / "secret.cpp").write_text("void Secret::run() {}\n", encoding="utf-8")

        module = self._manifest(root)["modules"]["analytics"]

        self.assertEqual(module["source_file_count"], 2)
        self.assertEqual(module["header_file_count"], 1)
        self.assertEqual(module["translation_unit_count"], 1)
        self.assertEqual(module["implementation_line_count"], 3)
        self.assertTrue(all("private" not in item["path"] for item in module["source_files"]))

    def test_marker_and_empty_body_locations_are_candidates(self):
        module = self._manifest()["modules"]["analytics"]

        self.assertEqual(
            module["markers"],
            [
                {
                    "marker": "TODO",
                    "path": "src/analytics/pipeline.cpp",
                    "line": 2,
                    "text": "// TODO: verify edge behavior",
                }
            ],
        )
        self.assertEqual(module["empty_body_candidates"][0]["symbol"], "run")
        self.assertEqual(module["empty_body_candidates"][0]["line"], 1)
        self.assertEqual(module["empty_body_candidates"][0]["classification"], "candidate")

    def test_cmake_module_and_focused_test_mapping(self):
        module = self._manifest()["modules"]["analytics"]

        self.assertEqual(module["build_registration"]["state"], "source-present-unverified")
        self.assertEqual(module["build_registration"]["evidence"][0]["lines"][0]["line"], 1)
        self.assertEqual(module["focused_tests"]["state"], "source-present-unverified")
        self.assertEqual(module["focused_tests"]["evidence"][0]["path"], "tests/analytics/CMakeLists.txt")
        self.assertEqual(module["benchmarks"]["state"], "source-present-unverified")

    def test_manifest_and_markdown_are_deterministic(self):
        root = self._repo()
        first = self._manifest(root)
        second = self._manifest(root)

        self.assertEqual(json.dumps(first, sort_keys=True), json.dumps(second, sort_keys=True))
        self.assertEqual(
            audit.render_markdown(first, "2026-12-12", root),
            audit.render_markdown(second, "2026-12-12", root),
        )

    def test_delta_suppression_and_changed_source_detection(self):
        root = self._repo()
        baseline = self._manifest(root)
        unchanged = self._manifest(root, baseline)
        self.assertFalse(unchanged["delta"]["material_delta"])

        source = root / "src" / "analytics" / "pipeline.cpp"
        source.write_text(source.read_text(encoding="utf-8") + "// changed\n", encoding="utf-8")
        changed = self._manifest(root, baseline)
        self.assertTrue(changed["delta"]["material_delta"])
        self.assertEqual(changed["delta"]["changed_modules"], ["analytics"])

    def test_malformed_sha_and_missing_source_fail_closed(self):
        with self.assertRaisesRegex(audit.AuditError, "full checkout SHA"):
            audit.build_manifest(self.root, "invalid", "develop")

        root = self.root / "missing-src"
        root.mkdir()
        with self.assertRaisesRegex(audit.AuditError, "source root is missing"):
            audit.build_manifest(root, "a" * 40, "develop")
