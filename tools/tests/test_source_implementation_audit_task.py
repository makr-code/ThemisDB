from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools.ci.source_implementation_audit import (
    create_report,
    render_issue_body,
    render_markdown,
)


class SourceAuditTaskTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary_directory.name)
        source = self.root / "src" / "cache"
        source.mkdir(parents=True)
        (source / "cache.cpp").write_text(
            "// FIXME: inspect eviction\nint clear() { return 1; }\n",
            encoding="utf-8",
        )
        self.report = create_report(self.root, "develop", "b" * 40)
        self.markdown = render_markdown(self.report)

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def test_issue_contains_fingerprint_evidence_and_acceptance(self) -> None:
        body = render_issue_body(
            self.report,
            "https://github.com/x/y/actions/runs/1",
            "python3 scan.py",
        )

        self.assertIn(
            f"<!-- agentic-developer-doc-refresh-run:"
            f"{self.report['report_fingerprint']} -->",
            body,
        )
        self.assertIn("## Acceptance Criteria / Copilot Tasks", body)
        self.assertIn("draft PR against `develop`", body)
        self.assertIn("Marker candidates: **1**", body)
        self.assertIn("Changed file paths:", body)

    def test_bootstrap_report_is_pending_and_not_approved(self) -> None:
        self.assertEqual(self.report["baseline_mode"], "bootstrap")
        self.assertEqual(self.report["human_review"]["state"], "pending")
        self.assertIn("Human_Review: false", self.markdown)


if __name__ == "__main__":
    unittest.main()
