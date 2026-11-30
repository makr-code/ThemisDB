from __future__ import annotations

import re
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
GA_RELEASE_TYPE = "stable"


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def _current_changelog_section(changelog: str, version: str, release_type: str) -> str | None:
    identifier_pattern = re.escape(version)
    if release_type in {"alpha", "beta", "rc"} and not re.search(
        rf"-{release_type}\d*$", version, flags=re.IGNORECASE
    ):
        identifier_pattern += rf"-{release_type}\d*"

    match = re.search(
        rf"^## \[{identifier_pattern}\].*$([\s\S]*?)(?=^## \[|\Z)",
        changelog,
        flags=re.MULTILINE,
    )
    return match.group(0) if match else None


def _positive_release_claims(text: str) -> list[str]:
    unqualified = re.sub(
        r"\b(?:not|no|never)\s+(?:yet\s+)?(?:GA(?:\s+or\s+production[- ]ready)?|production[- ]ready)\b",
        "",
        text,
        flags=re.IGNORECASE,
    )
    unqualified = re.sub(
        r"\b(?:promotion to )?GA(?: promotion)?(?: has)? not (?:yet )?(?:been )?(?:reached|achieved|approved|met)\b",
        "",
        unqualified,
        flags=re.IGNORECASE,
    )
    patterns = (
        r"\bGA Release\b",
        r"\bGeneral Availability\b",
        r"\bcurrent GA lane\b",
        r"\bTechnical GA gates?\s+PASS\b",
        r"\bproduction[- ]ready\b",
        r"\bready for human release approval\b",
        r"\bstatus:\s*GA\b",
        r"\|\s*GA\s*\|",
        r"\b(?:all|every) technical gates?\b.{0,40}\bPASS\b",
        r"\b(?:sole|only) remaining\b.{0,80}\bblocker\b",
    )
    return [pattern for pattern in patterns if re.search(pattern, unqualified, re.IGNORECASE)]


def release_status_errors(root: Path) -> list[str]:
    version = _read(root / "VERSION").strip()
    release_type = _read(root / "RELEASE_TYPE").strip().lower()
    changelog = _read(root / "CHANGELOG.md")
    security = _read(root / "SECURITY.md")
    release_strategy = _read(root / "RELEASE_STRATEGY.md")
    versioning = _read(root / "VERSIONING.md")
    roadmap = _read(root / "ROADMAP.md")
    errors: list[str] = []

    if "`stable` (GA)" not in release_strategy:
        errors.append("RELEASE_STRATEGY.md must identify stable as the canonical GA release type")
    if f"`VERSION={version}`" not in roadmap or f"`RELEASE_TYPE={release_type}`" not in roadmap:
        errors.append("ROADMAP.md must state the current canonical VERSION/RELEASE_TYPE pair")

    roadmap_authority = re.search(
        r"^## Canonical Status Authority\s*(.*?)(?=^## |\Z)",
        roadmap,
        flags=re.MULTILINE | re.DOTALL,
    )
    strategy_status = re.search(
        r"^Current release status comes only from `ROADMAP\.md`\.(.*?)(?=^## 3\. Tags|\Z)",
        release_strategy,
        flags=re.MULTILINE | re.DOTALL,
    )
    versioning_status = re.search(
        r"^Current release status comes from `ROADMAP\.md`\.(.*?)(?=^### 4\.1|\Z)",
        versioning,
        flags=re.MULTILINE | re.DOTALL,
    )
    active_status_text = "\n".join(
        match.group(0) for match in (roadmap_authority, strategy_status, versioning_status) if match
    )
    active_claims = _positive_release_claims(active_status_text)

    current_row = next(
        (
            line
            for line in security.splitlines()
            if line.startswith("|")
            and f"`VERSION={version}`" in line
            and f"`RELEASE_TYPE={release_type}`" in line
        ),
        None,
    )
    if current_row is None:
        errors.append("SECURITY.md support table must identify the current VERSION and RELEASE_TYPE")

    release_claims: list[str] = []
    current_section = _current_changelog_section(changelog, version, release_type)
    if current_section is None:
        if release_type != "nightly":
            errors.append("CHANGELOG.md must contain a section matching the current release channel")
    else:
        summary_match = re.search(
            r"^### Summary\s*(.*?)(?=^### |^## \[|\Z)",
            current_section,
            flags=re.MULTILINE | re.DOTALL,
        )
        summary = summary_match.group(1) if summary_match else ""
        release_claims = _positive_release_claims(current_section.splitlines()[0] + "\n" + summary)
        if release_type != GA_RELEASE_TYPE:
            if not re.search(r"\bnot GA\b", summary, re.IGNORECASE):
                errors.append("current changelog summary must state that GA has not been reached")
            if not re.search(r"\bnot production[- ]ready\b", summary, re.IGNORECASE):
                errors.append("current changelog summary must state that production readiness has not been reached")
        if release_claims and release_type != GA_RELEASE_TYPE:
            errors.append("current changelog section contains a positive GA/production-readiness claim")
        if release_type != GA_RELEASE_TYPE and re.search(
            r"^### GA Release Quality Gates", current_section, re.MULTILINE | re.IGNORECASE
        ):
            errors.append("current changelog section must not present a GA Release Quality Gates checklist")

    support_claims = _positive_release_claims(current_row or "")
    if active_claims and release_type != GA_RELEASE_TYPE:
        errors.append("active release-status text contains a positive GA/production-readiness claim")
    if support_claims and release_type != GA_RELEASE_TYPE:
        errors.append("current SECURITY.md support row contains a positive GA/production-readiness claim")

    if release_type == GA_RELEASE_TYPE and (active_claims or release_claims or support_claims):
        approved_status = all(
            re.search(pattern, roadmap, re.IGNORECASE)
            for pattern in (
                r"\bGA Promotion Status:\*{0,2}\s*approved\b",
                r"\bEVD-01 Evidence:\*{0,2}\s*\[[^\]]+\]\([^)]+\)",
                r"\bD-11 Sign-off:\*{0,2}\s*complete\b",
            )
        )
        if not approved_status:
            errors.append(
                "stable release claims require explicit ROADMAP GA approval, linked EVD-01 evidence, and completed D-11 sign-off"
            )

    return errors


class ReleaseStatusAlignmentTests(unittest.TestCase):
    def test_repository_release_status_is_aligned(self) -> None:
        self.assertEqual(release_status_errors(ROOT), [])

    def test_prerelease_section_allows_numbered_suffix(self) -> None:
        section = _current_changelog_section(
            "## [2.4.0-alpha1] - Alpha release\n\n### Summary\n",
            "2.4.0",
            "alpha",
        )
        self.assertIsNotNone(section)

    def _fixture(
        self,
        release_type: str,
        changelog_title: str,
        summary: str,
        support_row: str,
        roadmap_status: str = "",
    ) -> Path:
        temp_dir = tempfile.TemporaryDirectory()
        self.addCleanup(temp_dir.cleanup)
        root = Path(temp_dir.name)
        (root / "VERSION").write_text("2.4.0\n", encoding="utf-8")
        (root / "RELEASE_TYPE").write_text(f"{release_type}\n", encoding="utf-8")
        (root / "CHANGELOG.md").write_text(
            f"## [{changelog_title}] - GA Release\n\n### Summary\n\n{summary}\n",
            encoding="utf-8",
        )
        (root / "SECURITY.md").write_text(
            "## Supported Versions\n\n"
            "| Version / Line | Status | Security Module | Notes |\n"
            "|---|---|---|---|\n"
            f"| {support_row} |\n",
            encoding="utf-8",
        )
        (root / "RELEASE_STRATEGY.md").write_text("| `stable` (GA) |\n", encoding="utf-8")
        (root / "VERSIONING.md").write_text(
            "Current release status comes from `ROADMAP.md`.\n### 4.1 Stable / GA Promotion Evidence\n",
            encoding="utf-8",
        )
        (root / "ROADMAP.md").write_text(
            f"`VERSION=2.4.0` and `RELEASE_TYPE={release_type}`\n{roadmap_status}\n",
            encoding="utf-8",
        )
        return root

    def test_non_ga_release_rejects_positive_release_claims(self) -> None:
        root = self._fixture(
            "alpha",
            "2.4.0-alpha",
            "Status: production-ready.",
            "**2.4.0-alpha (`VERSION=2.4.0`, `RELEASE_TYPE=alpha`)** | current GA lane | PASS |",
        )
        errors = release_status_errors(root)
        self.assertTrue(any("not been reached" in error for error in errors))
        self.assertTrue(any("positive GA/production-readiness" in error for error in errors))

    def test_stable_release_may_make_ga_claims(self) -> None:
        root = self._fixture(
            "stable",
            "2.4.0",
            "Status: GA and production-ready.",
            "**2.4.0 (`VERSION=2.4.0`, `RELEASE_TYPE=stable`)** | GA | PASS |",
            "**GA Promotion Status:** approved\n"
            "**EVD-01 Evidence:** [dated full-suite artifact](https://example.invalid/evidence)\n"
            "**D-11 Sign-off:** complete",
        )
        self.assertEqual(release_status_errors(root), [])

    def test_stable_channel_alone_does_not_authorize_ga_claims(self) -> None:
        root = self._fixture(
            "stable",
            "2.4.0",
            "Status: GA and production-ready.",
            "**2.4.0 (`VERSION=2.4.0`, `RELEASE_TYPE=stable`)** | GA | PASS |",
            "Current full-suite evidence is unavailable (EVD-01); D-11 remains open.",
        )
        errors = release_status_errors(root)
        self.assertTrue(any("require explicit ROADMAP GA approval" in error for error in errors))


if __name__ == "__main__":
    unittest.main()
