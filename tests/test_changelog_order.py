#!/usr/bin/env python3

from __future__ import annotations

import re
import unittest
from datetime import date
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent
CHANGELOG_PATH = REPO_ROOT / "CHANGELOG.md"
RELEASE_HEADING = re.compile(r"^## \[([^\]]+)](?: - (\d{4}-\d{2}-\d{2})(?:\s.*)?)?$")


def validate_changelog_order(text: str) -> list[str]:
    releases: list[tuple[str, date, int]] = []
    errors: list[str] = []

    for line_number, line in enumerate(text.splitlines(), start=1):
        if not line.startswith("## [") or line == "## [Unreleased]":
            continue

        match = RELEASE_HEADING.fullmatch(line)
        if match is None or match.group(2) is None:
            errors.append(f"line {line_number}: release heading must include a YYYY-MM-DD date")
            continue

        version, release_date = match.group(1), match.group(2)
        try:
            parsed_date = date.fromisoformat(release_date)
        except ValueError:
            errors.append(f"line {line_number}: invalid release date {release_date!r}")
            continue
        releases.append((version, parsed_date, line_number))

    for (previous_version, previous_date, _), (version, release_date, line_number) in zip(
        releases, releases[1:]
    ):
        if release_date > previous_date:
            errors.append(
                f"line {line_number}: {version} ({release_date.isoformat()}) appears after "
                f"{previous_version} ({previous_date.isoformat()})"
            )

    return errors


class ChangelogOrderTests(unittest.TestCase):
    def test_repository_changelog_is_in_reverse_chronological_order(self) -> None:
        text = CHANGELOG_PATH.read_text(encoding="utf-8")
        self.assertEqual([], validate_changelog_order(text))

    def test_rejects_release_dates_in_ascending_order(self) -> None:
        text = (
            "# Changelog\n\n"
            "## [1.8.0] - 2026-03-22\n\n"
            "## [1.9.0] - 2026-04-11\n"
        )

        errors = validate_changelog_order(text)

        self.assertEqual(1, len(errors))
        self.assertIn("1.9.0", errors[0])

    def test_rejects_release_heading_without_date(self) -> None:
        errors = validate_changelog_order("## [1.9.0]\n")

        self.assertEqual(["line 1: release heading must include a YYYY-MM-DD date"], errors)


if __name__ == "__main__":
    unittest.main()
