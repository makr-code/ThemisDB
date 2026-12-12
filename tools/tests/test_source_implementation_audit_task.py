from __future__ import annotations

import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "ci"))

import source_implementation_audit as audit  # noqa: E402
import source_implementation_audit_task as task  # noqa: E402


class SourceAuditTaskTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary_directory.name)
        source = self.root / "src" / "cache"
        source.mkdir(parents=True)
        (source / "cache.cpp").write_text(
            "// FIXME: inspect eviction\nvoid Cache::clear() {}\n", encoding="utf-8"
        )
        self.manifest = audit.build_manifest(self.root, "b" * 40, "develop")
        self.markdown = audit.render_markdown(self.manifest, "2026-12-12", self.root)
        self.manifest_path = self.root / "audit.json"
        self.markdown_path = self.root / "audit.md"
        self.manifest_path.write_text(json.dumps(self.manifest), encoding="utf-8")
        self.markdown_path.write_text(self.markdown, encoding="utf-8")

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def test_issue_contains_verbatim_marker_evidence_and_acceptance(self):
        body = task.compose_task_body(
            self.manifest, self.markdown, "https://github.com/x/y/actions/runs/1", "python3 scan.py"
        )

        self.assertIn('`FIXME` `src/cache/cache.cpp:1`: JSON `"// FIXME: inspect eviction"`', body)
        self.assertIn("source-audit-revision: " + "b" * 40, body)
        self.assertIn("checked out at `source-checkout/`", body)
        self.assertIn("- [ ] Open a draft PR against `develop`", body)
        self.assertLessEqual(len(body), task.MAX_ISSUE_BODY)

    def test_dry_run_and_delta_suppression_do_not_write(self):
        with patch.object(task.GitHubIssues, "request", side_effect=AssertionError("network write")):
            preview = StringIO()
            with redirect_stdout(preview):
                dry_run = task.main(
                    [
                        "--manifest",
                        str(self.manifest_path),
                        "--markdown",
                        str(self.markdown_path),
                        "--repository",
                        "owner/repo",
                        "--run-url",
                        "https://github.com/owner/repo/actions/runs/1",
                        "--reproduction-command",
                        "python3 scan.py",
                        "--dry-run",
                        "--copilot-dispatch-enabled",
                    ]
                )
            self.assertEqual(dry_run, 0)
            self.assertIn("DRY RUN", preview.getvalue())

            self.manifest["delta"]["material_delta"] = False
            self.manifest_path.write_text(json.dumps(self.manifest), encoding="utf-8")
            arguments = [
                "--manifest",
                str(self.manifest_path),
                "--markdown",
                str(self.markdown_path),
                "--repository",
                "owner/repo",
                "--run-url",
                "https://github.com/owner/repo/actions/runs/1",
                "--reproduction-command",
                "python3 scan.py",
            ]
            preview = StringIO()
            with redirect_stdout(preview):
                suppressed = task.main(arguments)
            self.assertEqual(suppressed, 0)
            self.assertIn("No material source delta", preview.getvalue())

            dry_preview = StringIO()
            with redirect_stdout(dry_preview):
                dry_suppressed = task.main(arguments + ["--dry-run"])
            self.assertEqual(dry_suppressed, 0)
            self.assertIn("preview only", dry_preview.getvalue())
            self.assertIn("Recurr", dry_preview.getvalue())

    def test_mismatched_markdown_is_rejected(self):
        with self.assertRaisesRegex(task.TaskError, "does not match"):
            task.compose_task_body(self.manifest, "unrelated report", "run", "command")

    def test_existing_tracker_is_reused_without_duplicate_issue(self):
        existing_body = task.MARKER + "\nexisting evidence"
        issue = {
            "number": 9045,
            "body": existing_body,
            "labels": [{"name": task.TASK_LABEL}],
            "html_url": "https://github.com/owner/repo/issues/9045",
        }
        client = task.GitHubIssues("owner/repo", "test-token")
        with patch.object(client, "request", side_effect=[{"items": [issue]}, {"name": task.TASK_LABEL}]) as request:
            result, changed = client.sync("title", existing_body)

        self.assertEqual(result["number"], 9045)
        self.assertFalse(changed)
        self.assertEqual(request.call_count, 2)
        self.assertTrue(all(call.args[0] == "GET" for call in request.call_args_list))


if __name__ == "__main__":
    unittest.main()
