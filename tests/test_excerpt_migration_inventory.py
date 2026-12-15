import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import llm_wiki_mvp as legacy_wiki_mvp
from tools.excerpt.excerpt_migration_inventory import (
    inventory_index_artifact,
    inventory_workspace,
)


INVENTORY_SCRIPT = REPO_ROOT / "tools" / "excerpt" / "excerpt_migration_inventory.py"


class ExcerptMigrationInventoryTests(unittest.TestCase):
    def test_inventory_recognizes_mvp_index_without_exposing_content(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-mvp-index-") as temp_dir:
            root = Path(temp_dir)
            source_root = root / "sources"
            source_root.mkdir()
            (source_root / "private.md").write_text(
                "# Private Source\nPRIVATE_INDEX_TEXT",
                encoding="utf-8",
            )
            artifact_path = root / "index.json"
            artifact = legacy_wiki_mvp.build_index(
                source_root=source_root,
                output_path=artifact_path,
                provider_name="mock",
                dimensions=64,
                max_tokens=40,
                overlap_tokens=5,
            )
            artifact_before = artifact_path.read_bytes()

            report = inventory_index_artifact(artifact_path)
            serialized = json.dumps(report)

            self.assertTrue(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(
                report["artifact"]["candidate_format"],
                "mvp_json_index_candidate",
            )
            self.assertGreater(report["artifact"]["record_counts"]["chunks"], 0)
            self.assertEqual(report["files"][0]["path"], "index.json")
            self.assertNotIn("PRIVATE_INDEX_TEXT", serialized)
            self.assertNotIn(str(source_root), serialized)
            self.assertNotIn(
                json.dumps(artifact["chunks"][0]["embedding"]),
                serialized,
            )
            self.assertEqual(artifact_before, artifact_path.read_bytes())

    def test_mvp_index_embedding_dimension_mismatch_is_incomplete(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-mvp-index-invalid-") as temp_dir:
            root = Path(temp_dir)
            source_root = root / "sources"
            source_root.mkdir()
            (source_root / "private.md").write_text(
                "# Private Source\nPRIVATE_INDEX_TEXT",
                encoding="utf-8",
            )
            artifact_path = root / "index.json"
            artifact = legacy_wiki_mvp.build_index(
                source_root=source_root,
                output_path=artifact_path,
                provider_name="mock",
                dimensions=64,
                max_tokens=40,
                overlap_tokens=5,
            )
            artifact["chunks"][0]["embedding"] = []
            artifact_path.write_text(json.dumps(artifact), encoding="utf-8")

            report = inventory_index_artifact(artifact_path)

            self.assertFalse(report["inventory_complete"])
            self.assertIn(
                "embedding_dimension_mismatch",
                {issue["code"] for issue in report["issues"]},
            )
            self.assertNotIn("PRIVATE_INDEX_TEXT", json.dumps(report))

    def test_cli_inventories_mvp_index_artifact(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-mvp-index-cli-") as temp_dir:
            root = Path(temp_dir)
            source_root = root / "sources"
            source_root.mkdir()
            (source_root / "source.md").write_text("# CLI source\nText", encoding="utf-8")
            artifact_path = root / "index.json"
            legacy_wiki_mvp.build_index(
                source_root=source_root,
                output_path=artifact_path,
                provider_name="mock",
                dimensions=32,
                max_tokens=40,
                overlap_tokens=5,
            )

            result = subprocess.run(
                [
                    sys.executable,
                    str(INVENTORY_SCRIPT),
                    "--index-artifact",
                    str(artifact_path),
                ],
                capture_output=True,
                text=True,
                encoding="utf-8",
                check=False,
            )

            self.assertEqual(result.returncode, 0)
            report = json.loads(result.stdout)
            self.assertTrue(report["inventory_complete"])
            self.assertEqual(
                report["artifact"]["candidate_format"],
                "mvp_json_index_candidate",
            )

    def test_inventory_recognizes_python_mvp_writer_without_exposing_content(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-mvp-") as temp_dir:
            root = Path(temp_dir)
            source = root / "source.md"
            source.write_text("# Migration Fixture\nPRIVATE_MVP_SOURCE_TEXT", encoding="utf-8")
            workspace = root / "workspace"
            legacy_wiki_mvp.init_wiki_workspace(workspace)
            legacy_wiki_mvp.ingest_source(
                workspace_root=workspace,
                source_path=source,
                title="Migration Fixture",
                provider_name="mock",
                embedding_dim=64,
            )
            files_before = sorted(path.relative_to(workspace).as_posix() for path in workspace.rglob("*"))

            report = inventory_workspace(workspace)
            serialized = json.dumps(report)

            self.assertTrue(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(report["state"]["candidate_format"], "wiki_mvp_workspace_candidate")
            self.assertEqual(report["state"]["record_counts"]["sources"], 1)
            self.assertGreaterEqual(report["state"]["record_counts"]["pages"], 1)
            self.assertNotIn("PRIVATE_MVP_SOURCE_TEXT", serialized)
            self.assertEqual(
                files_before,
                sorted(path.relative_to(workspace).as_posix() for path in workspace.rglob("*")),
            )

    def test_inventory_reports_missing_python_mvp_page_and_source_copy(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-mvp-missing-") as temp_dir:
            root = Path(temp_dir)
            source = root / "source.md"
            source.write_text("# Migration Fixture\nSource text", encoding="utf-8")
            workspace = root / "workspace"
            legacy_wiki_mvp.init_wiki_workspace(workspace)
            legacy_wiki_mvp.ingest_source(
                workspace_root=workspace,
                source_path=source,
                title="Migration Fixture",
                provider_name="mock",
                embedding_dim=64,
            )
            state = json.loads((workspace / "wiki" / "state.json").read_text(encoding="utf-8"))
            source_copy = next(iter(state["sources"].values()))["raw_copy"]
            page_path = next(iter(state["pages"].values()))["path"]
            (workspace / "raw_sources" / source_copy).unlink()
            (workspace / "wiki" / "pages" / page_path).unlink()

            report = inventory_workspace(workspace)
            issue_codes = {issue["code"] for issue in report["issues"]}

            self.assertFalse(report["inventory_complete"])
            self.assertIn("missing_raw_source_copy", issue_codes)
            self.assertIn("missing_page_file", issue_codes)

    def test_inventory_recognizes_workspace_orchestrator_without_exposing_content(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-inventory-") as temp_dir:
            root = Path(temp_dir)
            source = root / "raw_sources" / "source.md"
            page = root / "wiki" / "pages" / "source.md"
            state_path = root / "wiki" / "state.json"
            source.parent.mkdir(parents=True)
            page.parent.mkdir(parents=True)
            source.write_text("SENSITIVE_SOURCE_TEXT", encoding="utf-8")
            page.write_text("# Source\nSENSITIVE_PAGE_TEXT", encoding="utf-8")
            state_path.write_text(
                json.dumps(
                    {
                        "version": "wiki-cpp-1",
                        "pages": {
                            "source": {
                                "title": "Source",
                                "source": r"C:\private\source.md",
                                "created": "2026-01-01T00:00:00Z",
                                "updated": "2026-01-01T00:00:00Z",
                            }
                        },
                        "revisions": [{"revision_id": "source:1"}],
                        "links": [],
                        "assertions": [],
                        "tasks": [],
                    }
                ),
                encoding="utf-8",
            )
            files_before = sorted(path.relative_to(root).as_posix() for path in root.rglob("*"))

            report = inventory_workspace(root)
            serialized = json.dumps(report)

            self.assertTrue(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(
                report["state"]["candidate_format"],
                "wiki_workspace_orchestrator_candidate",
            )
            self.assertEqual(report["state"]["record_counts"]["pages"], 1)
            source_record = next(item for item in report["files"] if item["path"] == "raw_sources/source.md")
            self.assertEqual(source_record["sha256"], hashlib.sha256(source.read_bytes()).hexdigest())
            self.assertNotIn("SENSITIVE_SOURCE_TEXT", serialized)
            self.assertNotIn("SENSITIVE_PAGE_TEXT", serialized)
            self.assertEqual(report, inventory_workspace(root))
            self.assertEqual(
                files_before,
                sorted(path.relative_to(root).as_posix() for path in root.rglob("*")),
            )

    def test_inventory_classifies_workspace_state_manager_checksum_as_unverified(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-state-manager-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text(
                json.dumps(
                    {
                        "version": "1.0.0",
                        "created_at": "2026-01-01T00:00:00Z",
                        "last_updated": "2026-01-01T00:00:00Z",
                        "workspace_root": str(root),
                        "checksum": "sha256:legacy-value",
                        "links": {"page-a": ["page-b"]},
                        "tasks": {"task-a": {"status": "open"}},
                    }
                ),
                encoding="utf-8",
            )

            report = inventory_workspace(root)

            self.assertTrue(report["inventory_complete"])
            self.assertEqual(
                report["state"]["candidate_format"],
                "workspace_state_manager_candidate",
            )
            self.assertEqual(report["state"]["legacy_checksum_status"], "present_unverified")
            self.assertEqual(report["state"]["record_counts"], {"links": 1, "tasks": 1})

    def test_unknown_state_shape_is_incomplete_and_not_conversion_ready(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-unknown-state-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text('{"version":"future","items":[]}', encoding="utf-8")

            report = inventory_workspace(root)

            self.assertFalse(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(report["state"]["candidate_format"], "unsupported")
            self.assertIn("unsupported_state_format", {issue["code"] for issue in report["issues"]})

    def test_duplicate_json_keys_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-duplicate-json-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text('{"version":"wiki-cpp-1","version":"1.0.0"}', encoding="utf-8")

            report = inventory_workspace(root)

            self.assertFalse(report["inventory_complete"])
            self.assertEqual(report["state"]["parse_status"], "invalid")
            self.assertIn("duplicate_json_key", {issue["code"] for issue in report["issues"]})

    def test_missing_page_and_raw_source_copy_are_reported(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-missing-records-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text(
                json.dumps(
                    {
                        "version": "wiki-cpp-1",
                        "pages": {
                            "lost-page": {
                                "title": "Lost",
                                "source": "lost.md",
                            }
                        },
                        "revisions": [],
                        "links": [],
                        "assertions": [],
                        "tasks": [],
                    }
                ),
                encoding="utf-8",
            )

            report = inventory_workspace(root)
            issue_codes = {issue["code"] for issue in report["issues"]}

            self.assertFalse(report["inventory_complete"])
            self.assertIn("missing_page_file", issue_codes)
            self.assertIn("missing_raw_source_copy", issue_codes)

    def test_duplicate_raw_source_basenames_are_ambiguous(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-source-collision-") as temp_dir:
            root = Path(temp_dir)
            for folder in ("first", "second"):
                source = root / "raw_sources" / folder / "source.md"
                source.parent.mkdir(parents=True)
                source.write_text(folder, encoding="utf-8")
            page = root / "wiki" / "pages" / "page.md"
            page.parent.mkdir(parents=True)
            page.write_text("# Page", encoding="utf-8")
            state_path = root / "wiki" / "state.json"
            state_path.write_text(
                json.dumps(
                    {
                        "version": "wiki-cpp-1",
                        "pages": {"page": {"source": r"C:\archive\source.md"}},
                        "revisions": [],
                        "links": [],
                        "assertions": [],
                        "tasks": [],
                    }
                ),
                encoding="utf-8",
            )

            report = inventory_workspace(root)
            issue_codes = {issue["code"] for issue in report["issues"]}

            self.assertFalse(report["inventory_complete"])
            self.assertIn("duplicate_raw_source_basename", issue_codes)
            self.assertIn("ambiguous_raw_source_copy", issue_codes)

    def test_inventory_does_not_follow_symlinks(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-symlink-") as temp_dir:
            root = Path(temp_dir) / "workspace"
            outside = Path(temp_dir) / "outside.md"
            linked = root / "raw_sources" / "outside.md"
            root.mkdir()
            linked.parent.mkdir()
            outside.write_text("outside workspace", encoding="utf-8")
            try:
                os.symlink(outside, linked)
            except (OSError, NotImplementedError) as exc:
                self.skipTest(f"symlink creation unavailable: {exc}")

            report = inventory_workspace(root)

            self.assertFalse(report["inventory_complete"])
            self.assertIn(
                {"code": "symlink_not_followed", "path": "raw_sources/outside.md"},
                report["issues"],
            )
            self.assertNotIn(
                "raw_sources/outside.md",
                {record["path"] for record in report["files"]},
            )

    def test_cli_emits_json_report_and_nonzero_for_unknown_state(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-inventory-cli-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text('{"version":"future","items":[]}', encoding="utf-8")

            result = subprocess.run(
                [sys.executable, str(INVENTORY_SCRIPT), str(root)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                check=False,
            )

            self.assertEqual(result.returncode, 2)
            report = json.loads(result.stdout)
            self.assertFalse(report["inventory_complete"])
            self.assertIn(
                "unsupported_state_format",
                {issue["code"] for issue in report["issues"]},
            )

    def test_cli_returns_zero_for_a_complete_known_candidate_inventory(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-inventory-cli-ok-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text(
                json.dumps(
                    {
                        "version": "1.0.0",
                        "created_at": "2026-01-01T00:00:00Z",
                        "last_updated": "2026-01-01T00:00:00Z",
                        "workspace_root": "legacy-root",
                        "links": {},
                        "tasks": {},
                    }
                ),
                encoding="utf-8",
            )

            result = subprocess.run(
                [sys.executable, str(INVENTORY_SCRIPT), str(root)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                check=False,
            )

            self.assertEqual(result.returncode, 0)
            report = json.loads(result.stdout)
            self.assertTrue(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(
                report["migration_disposition"]["unit_disposition"],
                "quarantined",
            )
            self.assertEqual(
                report["migration_disposition"]["counts"],
                {
                    "converted": 0,
                    "quarantined": 1,
                    "excluded": 0,
                    "unclassified": 0,
                },
            )
            self.assertFalse(
                report["migration_disposition"]["reconciliation_complete"]
            )

    def test_unknown_workspace_is_quarantined_with_unverified_reason_codes(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-wiki-disposition-") as temp_dir:
            root = Path(temp_dir)
            state_path = root / "wiki" / "state.json"
            state_path.parent.mkdir(parents=True)
            state_path.write_text('{"version":"future","items":[]}', encoding="utf-8")

            report = inventory_workspace(root)
            disposition = report["migration_disposition"]

            self.assertFalse(report["inventory_complete"])
            self.assertEqual(disposition["counted_unit"], "filesystem_workspace")
            self.assertEqual(disposition["unit_disposition"], "quarantined")
            self.assertEqual(disposition["counts"]["converted"], 0)
            self.assertEqual(disposition["counts"]["excluded"], 0)
            self.assertIn(
                "inventory_issues_require_quarantine",
                disposition["reason_codes"],
            )

    def test_index_artifact_disposition_is_quarantined_without_exposing_content(self) -> None:
        with tempfile.TemporaryDirectory(prefix="excerpt-index-disposition-") as temp_dir:
            root = Path(temp_dir)
            source_root = root / "sources"
            source_root.mkdir()
            (source_root / "private.md").write_text(
                "# Private\nPRIVATE_DISPOSITION_TEXT",
                encoding="utf-8",
            )
            artifact_path = root / "index.json"
            legacy_wiki_mvp.build_index(
                source_root=source_root,
                output_path=artifact_path,
                provider_name="mock",
                dimensions=32,
                max_tokens=40,
                overlap_tokens=5,
            )

            report = inventory_index_artifact(artifact_path)
            serialized = json.dumps(report)
            disposition = report["migration_disposition"]

            self.assertTrue(report["inventory_complete"])
            self.assertFalse(report["conversion_ready"])
            self.assertEqual(
                disposition["counted_unit"],
                "standalone_index_artifact",
            )
            self.assertEqual(disposition["unit_disposition"], "quarantined")
            self.assertEqual(disposition["counts"]["quarantined"], 1)
            self.assertNotIn("PRIVATE_DISPOSITION_TEXT", serialized)


if __name__ == "__main__":
    unittest.main()
