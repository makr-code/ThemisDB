#!/usr/bin/env python3
"""Detect unsupported current release claims in the Compendium."""

from __future__ import annotations

import argparse
import re
from dataclasses import dataclass
from pathlib import Path


COMPENDIUM_PREFIX = "docs/compendium/docs/"
HISTORICAL_HEADING = re.compile(
    r"(?i)^#{2,6}\s+.*(?:histor|version history|beispiel|illustrativ|"
    r"planned|nicht autoritativ)"
)
APPENDIX_HISTORICAL_MARKERS = {
    "## Historischer Inventarstand — nicht autoritativ",
}
QUALIFIERS = re.compile(
    r"(?i)\b(?:not|no|never|not yet|nicht|kein|keine|noch offen|nicht belegt|"
    r"unverified|unverified|histor|illustrativ|example|beispiel|target|planned|"
    r"referenz|roadmap|candidate|nachweiskandidat|control mapping|kontrollmapping|"
    r"evidence unavailable|release evidence.*open|nicht als.*freigegeben)\b"
)
FORBIDDEN_PATTERNS = (
    ("release-ratio", re.compile(r"(?i)\b\d+\s*/\s*\d+\s+production[- ]ready\b")),
    ("release-percent", re.compile(r"(?i)\b\d+(?:[.,]\d+)?\s*%\s+production[- ]ready\b")),
    (
        "maturity-table",
        re.compile(r"(?i)\|\s*✅\s*(?:production[- ]ready|ga|produktionsreif)\s*\|"),
    ),
    (
        "certification",
        re.compile(
            r"(?i)(?:100\s*%\s*)?(?:bsi\s+c5|iso\s*27001|soc\s*2|hipaa|pci\s*dss)"
            r".{0,60}\b(?:compliant|konform|certified|zertifiziert|production[- ]ready)\b"
        ),
    ),
    (
        "zero-loss-guarantee",
        re.compile(
            r"(?i)\b(?:zero[- ]data[- ]loss|kein\s+(?:daten)?verlust)\b.{0,50}"
            r"\b(?:guarantee|guaranteed|garantiert|garantie)\b"
        ),
    ),
    (
        "performance-current",
        re.compile(
            r"(?i)\b(?:91\s*%\s*scaling|4[-–]8\s*[×x]\s*throughput|"
            r"75\s*%\s*cost savings|80\s*%\s*memory reduction)\b"
        ),
    ),
)
WIRING_COMPONENTS = re.compile(
    r"(?i)\b(?:postgresql wire|grpc|cdc|materialized view|scheduler|"
    r"query[- ]result[- ]cache|saga)\b"
)
WIRING_MATURITY = re.compile(
    r"(?i)\b(?:production[- ]ready|produktionsreif|fully wired|✅\s*ga|mvp complete)\b"
)


@dataclass(frozen=True)
class Finding:
    file: str
    line: int
    rule: str
    text: str


def is_in_scope(path: str) -> bool:
    normalized = path.replace("\\", "/")
    if not normalized.startswith(COMPENDIUM_PREFIX):
        return False
    name = Path(normalized).name
    return (
        (name.startswith("chapter_") and name.endswith(".md"))
        or (name.startswith("appendix_") and name.endswith(".md"))
    )


def normalize_scope_text(
    lines: list[str], permanent_historical_markers: set[str] | None = None
) -> list[tuple[int, str, bool]]:
    result: list[tuple[int, str, bool]] = []
    fence_marker: str | None = None
    in_html_comment = False
    in_front_matter = bool(lines and lines[0].strip() == "---")
    historical_level = 0
    permanent_historical = False
    permanent_historical_markers = permanent_historical_markers or set()
    for number, raw in enumerate(lines, start=1):
        stripped = raw.strip()
        if number == 1 and in_front_matter:
            continue
        if in_front_matter:
            if stripped == "---":
                in_front_matter = False
            continue
        if in_html_comment:
            if "-->" in stripped:
                in_html_comment = False
            continue
        if "<!--" in stripped:
            in_html_comment = "-->" not in stripped
            continue
        fence_match = re.match(r"^(`{3,}|~{3,})", stripped)
        if fence_match:
            marker = fence_match.group(1)
            if fence_marker is None:
                fence_marker = marker
            elif marker[0] == fence_marker[0] and len(marker) >= len(fence_marker):
                fence_marker = None
            continue
        if fence_marker is not None:
            continue
        heading = re.match(r"^(#{1,6})\s+", stripped)
        if stripped in permanent_historical_markers:
            permanent_historical = True
        if heading:
            level = len(heading.group(1))
            if historical_level and level <= historical_level:
                historical_level = 0
            if HISTORICAL_HEADING.match(stripped):
                historical_level = level
        result.append(
            (number, raw, permanent_historical or bool(historical_level))
        )
    return result


def scan_file(path: Path, repo_root: Path) -> list[Finding]:
    rel_path = path.relative_to(repo_root).as_posix()
    permanent_markers = (
        APPENDIX_HISTORICAL_MARKERS
        if path.name == "appendix_d_feature_status.md"
        else None
    )
    lines = normalize_scope_text(
        path.read_text(encoding="utf-8").splitlines(), permanent_markers
    )
    findings: list[Finding] = []
    for number, text, historical in lines:
        if historical:
            continue
        stripped = text.strip()
        if not stripped or stripped.startswith("#") or stripped.startswith("> Exact model"):
            continue
        if QUALIFIERS.search(stripped):
            continue
        if WIRING_COMPONENTS.search(stripped) and WIRING_MATURITY.search(stripped):
            findings.append(Finding(rel_path, number, "known-wiring", stripped))
            continue
        for rule, pattern in FORBIDDEN_PATTERNS:
            if pattern.search(stripped):
                findings.append(Finding(rel_path, number, rule, stripped))
                break
    return findings


def read_file_list(path: Path) -> list[str]:
    return [
        line.strip().replace("\\", "/")
        for line in path.read_text(encoding="utf-8").splitlines()
        if line.strip()
    ]


def scan(repo_root: Path, files: list[str] | None = None) -> list[Finding]:
    if files is None:
        targets = sorted((repo_root / "docs/compendium/docs").glob("*.md"))
    else:
        targets = sorted(repo_root / file for file in files if file)
    findings: list[Finding] = []
    for path in targets:
        if not path.exists():
            continue
        rel_path = path.relative_to(repo_root).as_posix()
        if is_in_scope(rel_path):
            findings.extend(scan_file(path, repo_root))
    return findings


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", default=".", type=Path)
    parser.add_argument("--files-from", type=Path)
    args = parser.parse_args()
    repo_root = args.repo_root.resolve()
    files = read_file_list(args.files_from) if args.files_from else None
    findings = scan(repo_root, files)
    if not findings:
        print("Compendium reality claim guard: PASS")
        return 0
    print(f"Compendium reality claim guard: FAIL ({len(findings)} finding(s))")
    for finding in findings:
        print(
            f"{finding.file}:{finding.line}: [{finding.rule}] {finding.text}",
        )
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
