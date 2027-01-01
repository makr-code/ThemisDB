import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
ARCHIVE_SCRIPT = ROOT / "scripts" / "archive_ai_working.py"
COMPACT_SCRIPT = ROOT / "scripts" / "ai-working-compact.py"
SPEC = importlib.util.spec_from_file_location("governance_reporting_archive", ARCHIVE_SCRIPT)
ARCHIVE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = ARCHIVE
SPEC.loader.exec_module(ARCHIVE)


class GovernanceReportingTests(unittest.TestCase):
    def test_compaction_archive_collision_and_cleanup_sequence(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            work = root / "ai_working"
            work.mkdir()
            source = work / "AQL_report.md"
            source.write_bytes(b"source content\n")
            os.utime(source, (1, 1))
            # Ask the tool for its current archive label without depending on midnight.
            from datetime import datetime, timedelta, timezone
            label = (datetime.now(timezone.utc) - timedelta(days=1)).strftime("ARCHIVE_PRE_%Y_%m")
            archive = work / label
            archive.mkdir()
            (archive / source.name).write_bytes(b"existing")
            result = subprocess.run(
                [sys.executable, str(COMPACT_SCRIPT), "--repo-root", str(root), "--all",
                 "--archive-days", "1", "--cleanup-days", "1"],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            summary_path = work / "compact" / "COMPACT_RUN_SUMMARY.json"
            summary = json.loads(summary_path.read_text())
            self.assertEqual(summary["source_authority"], "non-normative")
            self.assertEqual(summary["review_state"], "human-review-pending")
            events = summary["transitions"]
            self.assertEqual([event["action"] for event in events],
                             ["compacted", "archived", "removed"])
            digest = hashlib.sha256(b"source content\n").hexdigest()
            self.assertTrue(all(event["source"]["sha256"] == digest for event in events))
            self.assertEqual(events[0]["destination"], "ai_working/compact/AQL.md")
            dest = f"ai_working/{label}/AQL_report_dup.md"
            self.assertEqual(events[1]["destination"], dest)
            self.assertEqual(events[2]["source"]["path"], dest)
            self.assertEqual((archive / source.name).read_bytes(), b"existing")
            self.assertFalse((root / dest).exists())
            before = {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}
            dry = subprocess.run(
                [sys.executable, str(COMPACT_SCRIPT), "--repo-root", str(root), "--all", "--dry-run"],
                capture_output=True, text=True,
            )
            self.assertEqual(dry.returncode, 0, dry.stderr)
            self.assertEqual(before, {p.relative_to(root): p.read_bytes()
                                      for p in root.rglob("*") if p.is_file()})

    def test_advisory_structural_errors_and_unknown_states(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            work = root / "src" / "ai_working"
            work.mkdir(parents=True)
            for name in ARCHIVE.REQUIRED_GOVERNANCE_DOCS:
                (work / name).write_text("x" * 250)
            (work / "README.md").write_text("# Title\n\nModule placeholder for mirrored\n")
            (work / "ARCHITECTURE.md").write_text("short")
            (work / "AUDIT.md").write_text("Human_Review: true\n" + "x" * 250)
            with patch.object(ARCHIVE, "REPO_ROOT", root), patch.object(ARCHIVE, "SRC_AI_WORKING", work):
                report = ARCHIVE.check_freshness(None, False)
                self.assertFalse(report.has_errors)
                self.assertEqual({f.severity for f in report.findings}, {"warning"})
                by_name = {Path(a["path"]).name: a for a in report.artifacts}
                self.assertEqual(by_name["AUDIT.md"]["review_state"], "unknown")
                self.assertEqual(by_name["AUDIT.md"]["provenance_state"], "observed")
                self.assertEqual(by_name["AUDIT.md"]["sha256"],
                                 hashlib.sha256((work / "AUDIT.md").read_bytes()).hexdigest())
                (work / "ROADMAP.md").unlink()
                (work / "SECURITY.md").unlink()
                (work / "SECURITY.md").mkdir()
                report = ARCHIVE.check_freshness(None, False)
                self.assertTrue(report.has_errors)
                self.assertEqual({f.code for f in report.findings if f.severity == "error"},
                                 {"AW-FRESH-002", "AW-FRESH-003"})
                by_name = {Path(a["path"]).name: a for a in report.artifacts}
                self.assertEqual(by_name["ROADMAP.md"]["lifecycle_state"], "missing")
                self.assertEqual(by_name["ROADMAP.md"]["provenance_state"], "unknown")
                self.assertEqual(by_name["SECURITY.md"]["lifecycle_state"], "unknown")
                self.assertIsNone(by_name["SECURITY.md"]["sha256"])

    def test_calibration_rejects_missing_invalid_stale_and_unreviewed(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "evidence.json"
            evidence = {"tool_version": ARCHIVE.TOOL_VERSION, "rules_sha256": ARCHIVE._rules_sha256(),
                        "sample_size": 100, "false_positives": 2, "review_reference": "review/123"}
            with self.assertRaisesRegex(ValueError, "requires"):
                ARCHIVE._validate_calibration(None)
            with self.assertRaisesRegex(ValueError, "cannot read"):
                ARCHIVE._validate_calibration(path)
            for change in ({"sample_size": 0}, {"false_positives": 101},
                           {"rules_sha256": "stale"}, {"review_reference": ""},
                           {"tool_version": "old"}, {"sample_size": True}):
                with self.subTest(change=change):
                    path.write_text(json.dumps(evidence | change))
                    with self.assertRaisesRegex(ValueError, "invalid or stale"):
                        ARCHIVE._validate_calibration(path)
            path.write_text(json.dumps(evidence))
            with self.assertRaisesRegex(ValueError, "not been approved"):
                ARCHIVE._validate_calibration(path)
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            with patch.object(ARCHIVE, "APPROVED_CALIBRATION_SHA256", frozenset({digest})):
                self.assertEqual(ARCHIVE._validate_calibration(path)["state"], "approved")
                work = Path(temp) / "src" / "ai_working"
                work.mkdir(parents=True)
                for name in ARCHIVE.REQUIRED_GOVERNANCE_DOCS:
                    (work / name).write_text("x" * 250)
                (work / "README.md").write_text("# Title\nModule placeholder for mirrored")
                (work / "AUDIT.md").write_text("short")
                with patch.object(ARCHIVE, "REPO_ROOT", Path(temp)), patch.object(
                    ARCHIVE, "SRC_AI_WORKING", work
                ):
                    report = ARCHIVE.check_freshness(None, True, path)
                    self.assertEqual({f.code for f in report.findings if f.severity == "error"},
                                     {"AW-FRESH-004", "AW-FRESH-005"})
                path.write_text(json.dumps(evidence | {"rules_sha256": "stale"}))
                with self.assertRaisesRegex(ValueError, "invalid or stale"):
                    ARCHIVE._validate_calibration(path)
                with patch.object(ARCHIVE, "REPO_ROOT", Path(temp)), patch.object(
                    ARCHIVE, "SRC_AI_WORKING", work
                ):
                    report = ARCHIVE.check_freshness(None, True, path)
                    self.assertEqual({f.code for f in report.findings if f.severity == "error"},
                                     {"AW-FRESH-006"})
                    self.assertEqual({f.code for f in report.findings if f.severity == "warning"},
                                     {"AW-FRESH-004", "AW-FRESH-005"})

    def test_cli_writes_report_for_missing_directory_and_strict_rejection(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "scripts").mkdir()
            script = root / "scripts" / ARCHIVE_SCRIPT.name
            shutil.copyfile(ARCHIVE_SCRIPT, script)
            output = root / "report.json"
            run = subprocess.run([sys.executable, str(script), "--check-freshness",
                                  "--strict", "--report-json", str(output)],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 1, run.stderr)
            report = json.loads(output.read_text())
            self.assertEqual(report["calibration"]["state"], "rejected")
            self.assertIn("AW-FRESH-001", {f["code"] for f in report["findings"]})
            self.assertIn("AW-FRESH-006", {f["code"] for f in report["findings"]})
            self.assertEqual(len(report["artifacts"]), len(ARCHIVE.REQUIRED_GOVERNANCE_DOCS))
            self.assertIn("advisory; human review pending", run.stdout)


if __name__ == "__main__":
    unittest.main()
