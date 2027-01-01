#!/usr/bin/env python3
"""
Check 100%-maturity hard exit criteria from roadmap and audit artifacts.
"""

from __future__ import annotations

import argparse
import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

RELEASE_CRITICAL_MODULES = ("transaction", "sharding", "replication", "voice", "gpu")
RELEASE_CRITICAL_EVIDENCE_HEADING = "### Release-Critical Closure Evidence"
RELEASE_CRITICAL_EVIDENCE_MARKERS = (
    "Focused regression closure",
    "Chaos/fault-injection evidence",
    "Fail-closed verification",
    "Representative-hardware p95/p99 baselines",
    "`release_critical` coverage",
)


@dataclass(frozen=True)
class CriterionResult:
    name: str
    passed: bool
    value: int
    target: int
    details: str
    title: str
    theme: str


def _print_console(message: str) -> None:
    try:
        print(message)
    except UnicodeEncodeError:
        print(message.encode("ascii", errors="backslashreplace").decode("ascii"))


def _read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def _resolve_maturity_report(repo_root: Path, maturity_report_arg: str | None) -> Path:
    if maturity_report_arg:
        candidate = Path(maturity_report_arg)
        if not candidate.is_absolute():
            candidate = repo_root / candidate
        return candidate.resolve()

    reports = sorted((repo_root / "audit").glob("MATURITY_REPORT_*.md"))
    if not reports:
        raise FileNotFoundError("No audit/MATURITY_REPORT_*.md file found.")
    return reports[-1].resolve()


def _extract_int_metric(markdown: str, metric_name: str) -> int:
    expected_label = re.sub(r"[^a-z0-9]+", "", metric_name.casefold())
    for line in markdown.splitlines():
        if not line.lstrip().startswith("|"):
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if len(cells) < 2:
            continue
        label = re.sub(r"[*`]", "", cells[0]).strip()
        normalized_label = re.sub(r"[^a-z0-9]+", "", label.casefold())
        if normalized_label != expected_label:
            continue
        value = re.search(r"\d+", cells[1])
        if value:
            return int(value.group())
    raise ValueError(f"Metric not found: {metric_name}")


def _count_open_roadmap_items(roadmap_paths: Iterable[Path]) -> tuple[int, int]:
    open_count = 0
    in_progress_count = 0
    for path in roadmap_paths:
        text = _read_text(path)
        open_count += len(re.findall(r"^\s*-\s*\[\s\]\s+", text, flags=re.MULTILINE))
        in_progress_count += len(re.findall(r"^\s*-\s*\[~\]\s+", text, flags=re.MULTILINE))
    return open_count, in_progress_count


def _collect_placeholder_modules(maturity_report: str) -> list[str]:
    modules: list[str] = []
    for line in maturity_report.splitlines():
        if not line.startswith("| `"):
            continue
        parts = [p.strip() for p in line.strip().split("|")]
        # Expected: ["", "`module`", "LOC", "Stubs", "D1", "Tests", "D2", "Bench", "D3", "Gesamt", ""]
        if len(parts) < 10:
            continue
        module = parts[1].strip("`")
        d1 = parts[4]
        if d1.startswith("⬛"):
            modules.append(module)
    return sorted(set(modules))


def _count_compliance_gap_markers(maturity_report: str) -> int:
    section_match = re.search(
        r"## 4\..*?(?=\n##\s+[5-9]\.)",
        maturity_report,
        flags=re.DOTALL,
    )
    section = section_match.group(0) if section_match else maturity_report
    markers = re.findall(r"\b(Fehlend|fehlende|offen|ausstehend)\b", section, flags=re.IGNORECASE)
    return len(markers)


def _check_release_critical_evidence(repo_root: Path) -> dict[str, list[str]]:
    missing: dict[str, list[str]] = {}
    for module in RELEASE_CRITICAL_MODULES:
        roadmap_path = repo_root / "src" / module / "ROADMAP.md"
        text = _read_text(roadmap_path)
        module_missing: list[str] = []
        if RELEASE_CRITICAL_EVIDENCE_HEADING not in text:
            module_missing.append(RELEASE_CRITICAL_EVIDENCE_HEADING)
        for marker in RELEASE_CRITICAL_EVIDENCE_MARKERS:
            if marker not in text:
                module_missing.append(marker)
        if module_missing:
            missing[module] = module_missing
    return missing


def evaluate(repo_root: Path, maturity_report_path: Path) -> dict:
    report_text = _read_text(maturity_report_path)

    technical_blockers = _extract_int_metric(report_text, "GA-Blocker (technisch)")
    governance_blockers = _extract_int_metric(report_text, "GA-Blocker (Governance)")
    modules_with_zero_tests = _extract_int_metric(report_text, "Module mit 0 Tests")
    modules_with_zero_bench = _extract_int_metric(report_text, "Module mit 0 Benchmarks")

    roadmap_paths = [repo_root / "ROADMAP.md", *sorted((repo_root / "src").glob("*/ROADMAP.md"))]
    open_items, in_progress_items = _count_open_roadmap_items(roadmap_paths)

    placeholder_modules = _collect_placeholder_modules(report_text)
    compliance_markers = _count_compliance_gap_markers(report_text)
    release_critical_evidence_gaps = _check_release_critical_evidence(repo_root)

    checks = [
        CriterionResult(
            name="ga_blockers_technical",
            passed=technical_blockers == 0,
            value=technical_blockers,
            target=0,
            details="GA-Blocker (technisch) must be 0.",
            title="Technical release blockers",
            theme="Release Readiness",
        ),
        CriterionResult(
            name="ga_blockers_governance",
            passed=governance_blockers == 0,
            value=governance_blockers,
            target=0,
            details="GA-Blocker (Governance) must be 0, including §9 sign-off closure.",
            title="Governance release blockers",
            theme="Release Readiness",
        ),
        CriterionResult(
            name="modules_with_zero_tests",
            passed=modules_with_zero_tests == 0,
            value=modules_with_zero_tests,
            target=0,
            details="All modules require automated tests.",
            title="Modules without automated tests",
            theme="Test Coverage",
        ),
        CriterionResult(
            name="modules_with_zero_benchmarks",
            passed=modules_with_zero_bench == 0,
            value=modules_with_zero_bench,
            target=0,
            details="All modules require benchmark coverage.",
            title="Modules without benchmark coverage",
            theme="Performance Evidence",
        ),
        CriterionResult(
            name="placeholder_scaffold_modules",
            passed=len(placeholder_modules) == 0,
            value=len(placeholder_modules),
            target=0,
            details="No module may remain in D1 placeholder/scaffold status.",
            title="Placeholder or scaffold modules",
            theme="Module Delivery",
        ),
        CriterionResult(
            name="roadmap_open_items",
            passed=open_items == 0,
            value=open_items,
            target=0,
            details="Root and src/*/ROADMAP.md must not contain open [ ] items.",
            title="Open roadmap items",
            theme="Scope Closure",
        ),
        CriterionResult(
            name="roadmap_in_progress_items",
            passed=in_progress_items == 0,
            value=in_progress_items,
            target=0,
            details="Root and src/*/ROADMAP.md must not contain in-progress [~] items.",
            title="In-progress roadmap items",
            theme="Scope Closure",
        ),
        CriterionResult(
            name="compliance_gap_markers",
            passed=compliance_markers == 0,
            value=compliance_markers,
            target=0,
            details="Compliance section should not contain open/missing markers.",
            title="Open compliance gaps",
            theme="Compliance",
        ),
        CriterionResult(
            name="release_critical_module_evidence",
            passed=len(release_critical_evidence_gaps) == 0,
            value=len(release_critical_evidence_gaps),
            target=0,
            details="Release-critical modules must document regression, chaos, fail-closed, p95/p99, and release_critical evidence.",
            title="Release-critical module evidence blocks",
            theme="Release Readiness",
        ),
    ]

    return {
        "repo_root": str(repo_root),
        "maturity_report": str(maturity_report_path),
        "pass": all(c.passed for c in checks),
        "checks": [c.__dict__ for c in checks],
        "details": {
            "placeholder_modules": placeholder_modules,
            "release_critical_evidence_gaps": release_critical_evidence_gaps,
            "roadmap_files_checked": [str(p) for p in roadmap_paths],
        },
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Check ThemisDB 100%-maturity hard exit criteria.")
    parser.add_argument(
        "--repo-root",
        default="/home/runner/work/ThemisDB/ThemisDB",
        help="Absolute path to repository root.",
    )
    parser.add_argument(
        "--maturity-report",
        default=None,
        help="Path to maturity report file (absolute or relative to repo root). Defaults to the latest audit/MATURITY_REPORT_*.md.",
    )
    parser.add_argument(
        "--output-json",
        default="artifacts/maturity_exit_criteria.json",
        help="Output JSON path (absolute or relative to repo root).",
    )
    parser.add_argument(
        "--observe-only",
        action="store_true",
        help=(
            "Record a non-passing maturity state as evidence without making "
            "the workflow fail; release publication gates must not use this mode."
        ),
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    maturity_report_path = _resolve_maturity_report(repo_root, args.maturity_report)

    output_json_path = Path(args.output_json)
    if not output_json_path.is_absolute():
        output_json_path = repo_root / output_json_path
    output_json_path.parent.mkdir(parents=True, exist_ok=True)

    result = evaluate(repo_root=repo_root, maturity_report_path=maturity_report_path)
    output_json_path.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    _print_console(f"Result: {'PASS' if result['pass'] else 'FAIL'}")
    _print_console(f"Artifact: {output_json_path}")
    for check in result["checks"]:
        status = "PASS" if check["passed"] else "FAIL"
        _print_console(
            f"- {status} {check['theme']} / {check['title']}: "
            f"{check['value']} (target {check['target']}) — {check['details']}"
        )
    if result["details"]["placeholder_modules"]:
        _print_console(
            "Placeholder modules: "
            + ", ".join(result["details"]["placeholder_modules"])
        )

    if args.observe_only and not result["pass"]:
        _print_console(
            "Observation mode: maturity remains NOT READY; this run records evidence only."
        )
        return 0
    return 0 if result["pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
