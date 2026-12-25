import contextlib
import hashlib
import importlib.util
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "ai-working-compact.py"
SPEC = importlib.util.spec_from_file_location("ai_working_compact", SCRIPT)
COMPACT = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = COMPACT
SPEC.loader.exec_module(COMPACT)

ARCHIVE_SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "archive_ai_working.py"
ARCHIVE_SPEC = importlib.util.spec_from_file_location("archive_ai_working", ARCHIVE_SCRIPT)
ARCHIVE = importlib.util.module_from_spec(ARCHIVE_SPEC)
sys.modules[ARCHIVE_SPEC.name] = ARCHIVE
ARCHIVE_SPEC.loader.exec_module(ARCHIVE)


class CompactTests(unittest.TestCase):
    def run_tool(self, root, *args, success=True):
        result = subprocess.run(
            [sys.executable, str(SCRIPT), "--repo-root", str(root), *args],
            text=True, capture_output=True,
        )
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return result

    def test_manifest_tracks_post_operation_active_sources(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            work = root / "ai_working"
            work.mkdir()
            old = work / "AQL_old.md"
            old.write_bytes(b"old")
            os.utime(old, (1, 1))
            live = work / "SECURITY_live.md"
            live.write_bytes(b"live\n")
            self.run_tool(root, "--all", "--archive-days", "1", "--cleanup-days", "1")
            manifest_path = work / "compact" / "MANIFEST.json"
            data = json.loads(manifest_path.read_text())
            self.assertEqual(data["schema_version"], 1)
            self.assertEqual(data["status"], "complete")
            self.assertEqual(len(data["sources"]), 1)
            record = data["sources"][0]
            self.assertEqual(record["path"], "ai_working/SECURITY_live.md")
            self.assertEqual(record["topic"], "SECURITY")
            self.assertEqual(record["sha256"], hashlib.sha256(b"live\n").hexdigest())
            self.assertEqual(record["size_bytes"], 5)
            self.assertEqual(record["lifecycle_state"], "active")
            self.assertTrue(datetime.fromisoformat(record["source_mtime"]).tzinfo)
            self.assertTrue(datetime.fromisoformat(data["generated_at"]).tzinfo)
            archives = list(work.glob("ARCHIVE_*/AQL_old.md"))
            self.assertEqual(archives, [])
            self.run_tool(root, "--compact")
            again = json.loads(manifest_path.read_text())
            self.assertEqual(data["sources"], again["sources"])
            self.assertEqual(data["sources"], sorted(data["sources"], key=lambda r: r["path"]))
            self.run_tool(root, "--archive", "--archive-days", "0")
            self.assertEqual(json.loads(manifest_path.read_text())["sources"], [])
            empty = work / "empty.txt"
            empty.touch()
            self.run_tool(root, "--cleanup", "--cleanup-days", "1")
            self.assertFalse(empty.exists())
            self.assertEqual(json.loads(manifest_path.read_text())["sources"], [])

    def test_dry_run_and_invalid_existing_manifest_do_not_mutate(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            work = root / "ai_working"
            work.mkdir()
            (work / "x.md").write_text("data")
            self.run_tool(root, "--compact")
            before = {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}
            self.run_tool(root, "--all", "--dry-run", "--archive-days", "0")
            self.assertEqual(before, {p.relative_to(root): p.read_bytes()
                                      for p in root.rglob("*") if p.is_file()})
            manifest = work / "compact" / "MANIFEST.json"
            manifest.write_text('{"schema_version": 99}')
            result = self.run_tool(root, "--archive", "--archive-days", "0", success=False)
            self.assertIn("Invalid manifest", result.stderr)
            self.assertEqual(manifest.read_text(), '{"schema_version": 99}')
            self.assertTrue((work / "x.md").exists())

    def test_sorted_inventory_and_fresh_dry_run(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            work = root / "ai_working"
            work.mkdir()
            for name in ("z.txt", "a.md", "00_START_HERE.md", "ignored.bin"):
                (work / name).write_text(name)
            self.run_tool(root, "--all", "--dry-run")
            self.assertFalse((work / "compact").exists())
            self.run_tool(root, "--compact")
            manifest = work / "compact" / "MANIFEST.json"
            first = json.loads(manifest.read_text())
            self.assertEqual([r["path"] for r in first["sources"]],
                             ["ai_working/a.md", "ai_working/z.txt"])
            self.run_tool(root, "--compact")
            second = json.loads(manifest.read_text())
            self.assertEqual(first["sources"], second["sources"])

    def test_symlinked_manifest_and_archive_entry_are_rejected(self):
        for kind in ("manifest", "archive"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as temp_dir:
                root = Path(temp_dir)
                work = root / "ai_working"
                work.mkdir()
                (work / "x.md").write_text("source")
                outside = root / "outside"
                outside.write_text("unchanged")
                if kind == "manifest":
                    (work / "compact").mkdir()
                    (work / "compact" / "MANIFEST.json").symlink_to(outside)
                else:
                    (work / "ARCHIVE_PRE_2020_01").mkdir()
                    (work / "ARCHIVE_PRE_2020_01" / "entry.md").symlink_to(outside)
                self.run_tool(root, "--all", success=False)
                self.assertEqual(outside.read_text(), "unchanged")
                self.assertTrue((work / "x.md").exists())

    def test_rejects_source_and_output_symlinks(self):
        for symlink_output in (False, True):
            with self.subTest(symlink_output=symlink_output), tempfile.TemporaryDirectory() as temp_dir:
                root = Path(temp_dir)
                work = root / "ai_working"
                work.mkdir()
                outside = root / "outside"
                outside.mkdir()
                (outside / "data.md").write_text("untouched")
                if symlink_output:
                    (work / "compact").symlink_to(outside, target_is_directory=True)
                else:
                    (work / "link.md").symlink_to(outside / "data.md")
                result = self.run_tool(root, "--all", success=False)
                self.assertIn("Symlink not allowed", result.stderr)
                self.assertEqual((outside / "data.md").read_text(), "untouched")
                self.assertFalse((outside / "MANIFEST.json").exists())

    def test_rejects_traversal_in_existing_manifest(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            work = root / "ai_working"
            work.mkdir()
            (work / "x.md").write_text("source")
            self.run_tool(root, "--compact")
            manifest = work / "compact" / "MANIFEST.json"
            data = json.loads(manifest.read_text())
            data["sources"][0]["path"] = "ai_working/../x.md"
            manifest.write_text(json.dumps(data))
            self.run_tool(root, "--cleanup", success=False)
            self.assertTrue((work / "x.md").exists())

    def test_rejects_non_utc_manifest_timestamps_without_mutation(self):
        for field in ("generated_at", "source_mtime"):
            for value in ("2026-11-18T12:00:00", "2026-11-18T12:00:00+01:00"):
                with self.subTest(field=field, value=value), tempfile.TemporaryDirectory() as temp_dir:
                    root = Path(temp_dir)
                    work = root / "ai_working"
                    work.mkdir()
                    source = work / "x.md"
                    source.write_text("source")
                    self.run_tool(root, "--compact")
                    manifest = work / "compact" / "MANIFEST.json"
                    data = json.loads(manifest.read_text())
                    target = data if field == "generated_at" else data["sources"][0]
                    target[field] = value
                    manifest.write_text(json.dumps(data))
                    before = manifest.read_bytes()
                    result = self.run_tool(root, "--archive", "--archive-days", "0", success=False)
                    self.assertIn("timestamp must have a UTC offset", result.stderr)
                    self.assertEqual(manifest.read_bytes(), before)
                    self.assertEqual(source.read_text(), "source")

    def test_accepts_utc_manifest_timestamps(self):
        for value in ("2026-11-18T12:00:00Z", "2026-11-18T12:00:00+00:00"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as temp_dir:
                root = Path(temp_dir)
                work = root / "ai_working"
                work.mkdir()
                (work / "x.md").write_text("source")
                self.run_tool(root, "--compact")
                manifest = work / "compact" / "MANIFEST.json"
                data = json.loads(manifest.read_text())
                data["generated_at"] = value
                data["sources"][0]["source_mtime"] = value
                manifest.write_text(json.dumps(data))
                self.run_tool(root, "--compact")

    def test_failure_after_invalidation_leaves_updating_marker(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            work = root / "ai_working"
            work.mkdir()
            (work / "x.md").write_text("source")
            previous_cwd = Path.cwd()
            try:
                with patch.object(COMPACT, "archive", side_effect=RuntimeError("interrupted")):
                    with self.assertRaisesRegex(RuntimeError, "interrupted"):
                        COMPACT.main(["--repo-root", str(root), "--archive"])
            finally:
                os.chdir(previous_cwd)
            data = json.loads((work / "compact" / "MANIFEST.json").read_text())
            self.assertEqual(data["status"], "updating")
            self.assertEqual(data["sources"], [])
            self.run_tool(root, "--compact")
            self.assertEqual(json.loads((work / "compact" / "MANIFEST.json").read_text())["status"],
                             "complete")

    def test_generated_summary_is_non_normative(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            source = Path(temp_dir) / "source.md"
            source.write_text("Evidence source", encoding="utf-8")
            entry = COMPACT.FileEntry(
                path=source,
                mtime=datetime(2026, 11, 18, tzinfo=timezone.utc),
                size=source.stat().st_size,
            )

            page = COMPACT._build_compact_page("MISC", [entry], "2026-11-18")

        self.assertIn("non-normative generated summary", page)
        self.assertIn("Canonical repository sources remain authoritative.", page)

    def test_freshness_counter_excludes_all_whitespace(self):
        self.assertEqual(ARCHIVE._substantive_chars("a \t\n\r\v\f\u00a0b"), 2)

    def test_unreadable_source_fails_instead_of_omitting_content(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            source = Path(temp_dir) / "missing.md"

            with self.assertRaisesRegex(RuntimeError, "missing.md"):
                COMPACT._safe_read(source)

    def test_archive_collision_never_overwrites_existing_entries(self):
        fixed_now = datetime(2026, 11, 18, 12, tzinfo=timezone.utc)
        archive_name = (fixed_now - timedelta(days=1)).strftime("ARCHIVE_PRE_%Y_%m")
        previous_cwd = Path.cwd()

        class FixedDateTime(datetime):
            @classmethod
            def now(cls, tz=None):
                return fixed_now

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            source_dir = root / "ai_working"
            archive_dir = source_dir / archive_name
            source_dir.mkdir()
            archive_dir.mkdir()
            source = source_dir / "report.md"
            original_collision = archive_dir / "report.md"
            duplicate_collision = archive_dir / "report_dup.md"
            source.write_text("new report", encoding="utf-8")
            original_collision.write_text("existing report", encoding="utf-8")
            duplicate_collision.write_text("existing duplicate", encoding="utf-8")
            old_timestamp = (fixed_now - timedelta(days=2)).timestamp()
            os.utime(source, (old_timestamp, old_timestamp))

            try:
                os.chdir(root)
                with patch.object(COMPACT, "AI_WORKING", Path("ai_working")), patch.object(
                    COMPACT, "datetime", FixedDateTime
                ), contextlib.redirect_stdout(io.StringIO()):
                    COMPACT.archive(archive_days=1, dry_run=False, stats=COMPACT.Stats())
            finally:
                os.chdir(previous_cwd)

            self.assertFalse(source.exists())
            self.assertEqual(original_collision.read_text(encoding="utf-8"), "existing report")
            self.assertEqual(duplicate_collision.read_text(encoding="utf-8"), "existing duplicate")
            self.assertEqual(
                (archive_dir / "report_dup_1.md").read_text(encoding="utf-8"),
                "new report",
            )


if __name__ == "__main__":
    unittest.main()
