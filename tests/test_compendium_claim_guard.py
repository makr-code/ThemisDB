#!/usr/bin/env python3

import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "scripts"))

import compendium_claim_guard as guard  # noqa: E402


class CompendiumClaimGuardTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.docs = self.root / "docs" / "compendium" / "docs"
        self.docs.mkdir(parents=True)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def scan_text(self, text: str) -> list[guard.Finding]:
        path = self.docs / "chapter_test.md"
        path.write_text(text, encoding="utf-8")
        return guard.scan(self.root)

    def test_current_tree_passes(self) -> None:
        self.assertEqual(guard.scan(REPO_ROOT), [])

    def test_current_maturity_ratio_fails(self) -> None:
        findings = self.scan_text("# Test\n\n40/46 Production-Ready modules.\n")
        self.assertEqual([finding.rule for finding in findings], ["release-ratio"])

    def test_current_ga_table_claim_fails(self) -> None:
        findings = self.scan_text(
            "# Test\n\n| Feature | Status |\n|---|---|\n| PostgreSQL Wire | ✅ GA |\n"
        )
        self.assertEqual([finding.rule for finding in findings], ["maturity-table"])

    def test_negated_claim_passes(self) -> None:
        self.assertEqual(
            self.scan_text("The current release is not GA or production-ready.\n"),
            [],
        )

    def test_historical_section_passes(self) -> None:
        self.assertEqual(
            self.scan_text(
                "# Test\n\n"
                "## Historischer Inventarstand — nicht autoritativ\n\n"
                "| Feature | Status |\n|---|---|\n| Wire | ✅ GA |\n"
            ),
            [],
        )

    def test_historical_section_does_not_suppress_later_current_heading(self) -> None:
        findings = self.scan_text(
            "# Test\n\n"
            "## Historischer Inventarstand\n\n"
            "| Wire | ✅ GA |\n\n"
            "## Current Status\n\n"
            "| PostgreSQL Wire | ✅ GA |\n"
        )
        self.assertEqual([finding.rule for finding in findings], ["maturity-table"])

    def test_fenced_example_passes(self) -> None:
        self.assertEqual(
            self.scan_text(
                "# Test\n\n```markdown\n| Feature | Status |\n| Wire | ✅ GA |\n```\n"
            ),
            [],
        )

    def test_other_fence_marker_does_not_close_fence(self) -> None:
        self.assertEqual(
            self.scan_text(
                "# Test\n\n```markdown\n~~~\n"
                "| Feature | Status |\n| Wire | ✅ GA |\n```\n"
            ),
            [],
        )

    def test_multiline_html_comment_passes(self) -> None:
        self.assertEqual(
            self.scan_text(
                "# Test\n\n<!--\n"
                "| Feature | Status |\n| Wire | ✅ GA |\n"
                "-->\n"
            ),
            [],
        )

    def test_nearby_negation_does_not_hide_current_claim(self) -> None:
        findings = self.scan_text(
            "# Test\n\n"
            "The legacy release was not production-ready.\n"
            "ThemisDB is BSI C5 compliant and certified.\n"
        )
        self.assertEqual([finding.rule for finding in findings], ["certification"])

    def test_control_mapping_compliance_claim_passes(self) -> None:
        self.assertEqual(
            self.scan_text(
                "BSI C5 compliance is a control mapping; no certification is claimed.\n"
            ),
            [],
        )

    def test_unqualified_certification_claim_fails(self) -> None:
        findings = self.scan_text("ThemisDB is BSI C5 compliant and certified.\n")
        self.assertEqual([finding.rule for finding in findings], ["certification"])

    def test_reality_report_is_out_of_scope(self) -> None:
        report = self.docs / "REALITY_CHECK.md"
        report.write_text("43/46 Production-Ready was a rejected historical claim.\n")
        self.assertEqual(guard.scan(self.root), [])

    def test_changed_file_list_preserves_scope_filter(self) -> None:
        chapter = self.docs / "chapter_bad.md"
        chapter.write_text("| Feature | Status |\n|---|---|\n| Wire | ✅ GA |\n")
        report = self.docs / "README.md"
        report.write_text("43/46 Production-Ready historical text.\n")
        findings = guard.scan(
            self.root,
            [
                "docs/compendium/docs/README.md",
                "docs/compendium/docs/chapter_bad.md",
            ],
        )
        self.assertEqual([finding.file for finding in findings], [
            "docs/compendium/docs/chapter_bad.md"
        ])


if __name__ == "__main__":
    unittest.main()
