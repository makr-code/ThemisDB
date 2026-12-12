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
        (self.root / "CMakeLists.txt").write_text(
            "add_subdirectory(src/analytics)\n", encoding="utf-8"
        )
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
        (root / "src" / "docs-only").mkdir()
        private = root / "src" / "plugins" / "private"
        private.mkdir(parents=True)
        (private / "secret.cpp").write_text("void Secret::run() {}\n", encoding="utf-8")

        module = self._manifest(root)["modules"]["analytics"]

        self.assertEqual(module["source_file_count"], 2)
        self.assertEqual(module["header_file_count"], 1)
        self.assertEqual(module["translation_unit_count"], 1)
        self.assertEqual(module["implementation_line_count"], 3)
        self.assertTrue(all("private" not in item["path"] for item in module["source_files"]))
        self.assertIn("docs-only", self._manifest(root)["modules"])
        self.assertEqual(self._manifest(root)["modules"]["docs-only"]["implementation"]["state"], "not-found")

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
        self.assertTrue(
            any(entry["path"] == "CMakeLists.txt" for entry in module["build_registration"]["evidence"])
        )
        self.assertEqual(module["focused_tests"]["state"], "source-present-unverified")
        self.assertEqual(module["focused_tests"]["evidence"][0]["path"], "tests/analytics/CMakeLists.txt")
        self.assertEqual(module["benchmarks"]["state"], "source-present-unverified")

    def test_private_plugin_paths_are_filtered_from_evidence(self):
        root = self._repo()
        source = root / "src" / "analytics" / "pipeline.cpp"
        source.write_text(
            source.read_text(encoding="utf-8") + "// TODO plugins/private/example\n",
            encoding="utf-8",
        )
        cmake = root / "src" / "analytics" / "CMakeLists.txt"
        cmake.write_text(
            "add_library(analytics pipeline.cpp)\n"
            "add_subdirectory(plugins/private/example)\n",
            encoding="utf-8",
        )

        module = self._manifest(root)["modules"]["analytics"]

        self.assertEqual([hit["line"] for hit in module["markers"]], [2])
        self.assertTrue(
            all(
                "plugins/private" not in registration["lines"][0]["text"].lower()
                for registration in module["build_registration"]["evidence"]
            )
        )

    def test_registration_symlinks_are_not_read(self):
        root = self._repo()
        cmake = root / "cmake"
        cmake.mkdir()
        external = self.root / "external.cmake"
        external.write_text("add_library(analytics external.cpp)\n", encoding="utf-8")
        (cmake / "outside.cmake").symlink_to(external)

        evidence = self._manifest(root)["modules"]["analytics"]["build_registration"]["evidence"]

        self.assertNotIn("cmake/outside.cmake", [item["path"] for item in evidence])

    def test_manifest_and_markdown_are_deterministic(self):
        root = self._repo()
        first = self._manifest(root)
        second = self._manifest(root)

        self.assertEqual(json.dumps(first, sort_keys=True), json.dumps(second, sort_keys=True))
        first_markdown = audit.render_markdown(first, "2026-12-12", root)
        self.assertEqual(first_markdown, audit.render_markdown(second, "2026-12-12", root))
        self.assertIn("[src/analytics/pipeline.cpp#L1](../../src/analytics/pipeline.cpp)", first_markdown)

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
