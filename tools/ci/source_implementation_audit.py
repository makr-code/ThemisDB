#!/usr/bin/env python3
"""Build deterministic, source-grounded implementation inventory evidence."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from datetime import date
from pathlib import Path
from typing import Any

SCANNER_VERSION = "1.0.0"
SCHEMA_VERSION = 1
SOURCE_EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".ipp", ".tpp"}
HEADER_EXTENSIONS = {".h", ".hh", ".hpp", ".hxx", ".ipp", ".tpp"}
PRIVATE_PARTS = {"private", "private_plugins", "plugins_private"}
MARKER_RE = re.compile(r"\b(TODO|FIXME|STUB|MOCK|NOT_IMPLEMENTED|SIMULATION|MOCKUP)\b", re.I)
EMPTY_BODY_RE = re.compile(
    r"(?P<signature>(?:\b[A-Za-z_]\w*(?:::\w+)*\s+)+"
    r"(?:(?:[A-Za-z_]\w*::)*(?P<symbol>~?[A-Za-z_]\w*))"
    r"\s*\([^;{}]*\)\s*(?:const\s*)?(?:noexcept\s*)?)\{\s*\}"
)


class AuditError(ValueError):
    """Raised when required source evidence is unavailable or malformed."""


def _relative(path: Path, root: Path) -> str:
    return path.relative_to(root).as_posix()


def _read_sources(source_root: Path, repo_root: Path) -> dict[str, list[dict[str, Any]]]:
    if not source_root.exists() or not source_root.is_dir():
        raise AuditError(f"source root is missing or unreadable: {source_root}")
    try:
        modules = sorted(path for path in source_root.iterdir() if path.is_dir())
    except OSError as exc:
        raise AuditError(f"cannot read source root: {exc}") from exc
    result: dict[str, list[dict[str, Any]]] = {}
    for module_dir in modules:
        if module_dir.name.lower() in PRIVATE_PARTS:
            continue
        files: list[dict[str, Any]] = []
        try:
            candidates = sorted(module_dir.rglob("*"))
            for path in candidates:
                if not path.is_file() or path.suffix.lower() not in SOURCE_EXTENSIONS:
                    continue
                relative_parts = {part.lower() for part in path.relative_to(source_root).parts}
                if relative_parts & PRIVATE_PARTS or path.is_symlink():
                    continue
                try:
                    content = path.read_text(encoding="utf-8")
                except (OSError, UnicodeError) as exc:
                    raise AuditError(f"cannot read source file {_relative(path, repo_root)}: {exc}") from exc
                lines = content.splitlines()
                files.append(
                    {
                        "path": _relative(path, repo_root),
                        "line_count": len(lines),
                        "sha256": hashlib.sha256(content.encode("utf-8")).hexdigest(),
                        "is_header": path.suffix.lower() in HEADER_EXTENSIONS,
                        "lines": lines,
                    }
                )
        except OSError as exc:
            raise AuditError(f"cannot inventory module {module_dir.name}: {exc}") from exc
        if files:
            result[module_dir.name] = files
    if not result:
        raise AuditError(f"no readable C/C++ source files found under {source_root}")
    return result


def _registration_evidence(repo_root: Path, module: str, kind: str) -> list[dict[str, Any]]:
    root = repo_root / kind
    if not root.is_dir():
        return []
    matches: list[dict[str, Any]] = []
    token = re.compile(rf"(?i)(?:^|[/_.-]){re.escape(module)}(?:$|[/_.-])")
    try:
        files = sorted(path for path in root.rglob("*") if path.is_file() and path.name == "CMakeLists.txt")
    except OSError as exc:
        raise AuditError(f"cannot read {kind} registration sources: {exc}") from exc
    for path in files:
        try:
            lines = path.read_text(encoding="utf-8").splitlines()
        except (OSError, UnicodeError) as exc:
            raise AuditError(f"cannot read registration file {_relative(path, repo_root)}: {exc}") from exc
        selected = [
            {"line": index, "text": line.strip()[:240]}
            for index, line in enumerate(lines, 1)
            if token.search(line) or (kind == "src" and module.lower() in line.lower())
        ]
        if selected:
            matches.append({"path": _relative(path, repo_root), "lines": selected})
    return matches


def _module_record(module: str, files: list[dict[str, Any]], repo_root: Path) -> dict[str, Any]:
    markers: list[dict[str, Any]] = []
    empty_candidates: list[dict[str, Any]] = []
    implementation_lines = 0
    for source in files:
        lines: list[str] = source["lines"]
        if not source["is_header"]:
            implementation_lines += source["line_count"]
        for line_number, line in enumerate(lines, 1):
            for match in MARKER_RE.finditer(line):
                markers.append(
                    {
                        "marker": match.group(1).upper(),
                        "path": source["path"],
                        "line": line_number,
                        "text": line.strip()[:240],
                    }
                )
        text = "\n".join(lines)
        for match in EMPTY_BODY_RE.finditer(text):
            line_number = text.count("\n", 0, match.start()) + 1
            empty_candidates.append(
                {
                    "symbol": match.group("symbol"),
                    "path": source["path"],
                    "line": line_number,
                    "classification": "candidate",
                    "rule": "empty-function-body-v1",
                }
            )
    digest = hashlib.sha256(
        "".join(f"{item['path']}:{item['sha256']}\n" for item in files).encode("utf-8")
    ).hexdigest()
    header_count = sum(item["is_header"] for item in files)
    source_count = len(files) - header_count
    module_cmake = _registration_evidence(repo_root, module, "src")
    tests = _registration_evidence(repo_root, module, "tests")
    benchmarks = _registration_evidence(repo_root, module, "benchmarks")
    return {
        "module": module,
        "source_file_count": len(files),
        "implementation_line_count": implementation_lines,
        "header_file_count": header_count,
        "translation_unit_count": source_count,
        "header_to_source_ratio": round(header_count / source_count, 4) if source_count else None,
        "source_fingerprint": digest,
        "source_files": [
            {key: value for key, value in item.items() if key != "lines"} for item in files
        ],
        "implementation": {
            "state": "source-present-unverified",
            "note": "Inventory confirms source presence only; runtime behavior was not semantically verified.",
        },
        "build_registration": {
            "state": "source-present-unverified" if module_cmake else "not-found",
            "evidence": module_cmake,
        },
        "focused_tests": {
            "state": "source-present-unverified" if tests else "not-found",
            "evidence": tests,
        },
        "benchmarks": {
            "state": "source-present-unverified" if benchmarks else "not-found",
            "evidence": benchmarks,
        },
        "execution": {"state": "execution-unavailable", "evidence": []},
        "acceptance": {"state": "not-evaluated", "evidence": []},
        "human_sign_off": {"state": "pending", "evidence": []},
        "markers": markers,
        "empty_body_candidates": empty_candidates,
        "provider_consumer_wiring": {
            "state": "not-evaluated",
            "anchors": [],
            "note": "Static inventory does not infer provider/consumer edges.",
        },
        "documentation_conflicts": [],
        "evidence_limits": [
            "Source presence does not establish runtime correctness or completeness.",
            "CMake token matching is static and may miss generated or conditional registration.",
            "Test and benchmark mappings are candidates, not execution evidence.",
        ],
        "confidence": "low",
        "follow_up_actions": [
            {
                "id": f"SRC-AUDIT-{module.upper()}-REVIEW",
                "action": "Review source-level runtime paths, integration boundaries, and documentation claims.",
                "evidence_rule": "module-source-inventory-v1",
            }
        ],
    }


def _material_view(manifest: dict[str, Any]) -> dict[str, Any]:
    return manifest["modules"]


def compare_previous(manifest: dict[str, Any], previous: dict[str, Any] | None) -> dict[str, Any]:
    if previous is None:
        return {
            "baseline": True,
            "material_delta": True,
            "added_modules": sorted(manifest["modules"]),
            "removed_modules": [],
            "changed_modules": [],
        }
    if previous.get("schema_version") != SCHEMA_VERSION or not isinstance(previous.get("modules"), dict):
        raise AuditError("previous manifest has an unsupported schema")
    before = _material_view(previous)
    after = _material_view(manifest)
    added = sorted(after.keys() - before.keys())
    removed = sorted(before.keys() - after.keys())
    changed = sorted(name for name in after.keys() & before.keys() if after[name] != before[name])
    return {
        "baseline": False,
        "material_delta": bool(added or removed or changed),
        "added_modules": added,
        "removed_modules": removed,
        "changed_modules": changed,
    }


def build_manifest(repo_root: Path, source_sha: str, source_branch: str, previous: dict[str, Any] | None = None) -> dict[str, Any]:
    if not re.fullmatch(r"[0-9a-fA-F]{40,64}", source_sha):
        raise AuditError("a full checkout SHA (40-64 hexadecimal characters) is required")
    if not source_branch or source_branch.strip() != source_branch:
        raise AuditError("source branch is required")
    repo_root = repo_root.resolve()
    inventory = _read_sources(repo_root / "src", repo_root)
    modules = {
        name: _module_record(name, files, repo_root) for name, files in sorted(inventory.items())
    }
    manifest: dict[str, Any] = {
        "schema_version": SCHEMA_VERSION,
        "scanner": {"name": "source_implementation_audit", "version": SCANNER_VERSION},
        "source": {"branch": source_branch, "sha": source_sha.lower()},
        "scope": {
            "root": "src/",
            "module_count": len(modules),
            "private_paths_excluded": True,
            "claim": "Implementation evidence only; not a formal security audit, certification, or release approval.",
        },
        "dimensions": [
            "implementation",
            "build_registration",
            "execution",
            "acceptance",
            "human_sign_off",
        ],
        "modules": modules,
    }
    manifest["delta"] = compare_previous(manifest, previous)
    return manifest


def _evidence_link(path: str, line: int, root: Path, report_dir: Path) -> str:
    relative = Path(path)
    target = Path("..") / ".." / relative
    return f"[{path}#L{line}]({target.as_posix()}#L{line})"


def render_markdown(manifest: dict[str, Any], report_date: str, repo_root: Path) -> str:
    date.fromisoformat(report_date)
    report_dir = repo_root / "audit" / "source"
    source = manifest["source"]
    lines = [
        "---",
        'Author: "ThemisDB Team"',
        f'Created: "{report_date}"',
        f'Last Updated: "{report_date}"',
        'Status: "draft"',
        "AI_Used: true",
        'AI_Models: "unknown"',
        'AI_Contributor: "GitHub Copilot"',
        "Human_Review: false",
        'Human_Author: "ThemisDB Team"',
        "---",
        "",
        "Exact model backend not verifiable from final document text alone.",
        "",
        f"# Source implementation audit — {report_date}",
        "",
        f"- Source revision: `{source['branch']}` at [`{source['sha']}`](https://github.com/makr-code/ThemisDB/commit/{source['sha']})",
        f"- Scanner: `{manifest['scanner']['name']} {manifest['scanner']['version']}`; schema `{manifest['schema_version']}`",
        f"- Modules inventoried: {manifest['scope']['module_count']} (`src/`; private plugin paths excluded)",
        f"- Delta: `{json.dumps(manifest['delta'], sort_keys=True)}`",
        "- Evidence caveat: this source-derived inventory is not a formal security audit, certification, benchmark result, or release approval.",
        "- States are independent: implementation, build registration, execution, acceptance, and human sign-off.",
        "",
        "## Per-module evidence",
        "",
    ]
    for name, module in manifest["modules"].items():
        files = module["source_files"]
        source_refs = ", ".join(
            _evidence_link(item["path"], 1, repo_root, report_dir) for item in files[:8]
        )
        if len(files) > 8:
            source_refs += f" (first 8 of {len(files)} source files; full inventory in JSON)"
        lines.extend(
            [
                f"### `{name}`",
                "",
                f"- Inventory: {module['source_file_count']} C/C++ files, {module['implementation_line_count']} implementation lines; header/source ratio `{module['header_to_source_ratio']}`. Rule: `module-source-inventory-v1`. Evidence: {source_refs}",
                f"- Implementation: `{module['implementation']['state']}`; source presence is not runtime verification. Rule: `source-presence-only-v1`.",
                f"- Build registration: `{module['build_registration']['state']}`; static CMake token mapping. Rule: `cmake-token-map-v1`.",
                f"- Focused test mapping: `{module['focused_tests']['state']}`; test files/CMake matches are not execution evidence. Rule: `test-token-map-v1`.",
                f"- Benchmark mapping: `{module['benchmarks']['state']}`; benchmark files/CMake matches are not execution evidence. Rule: `benchmark-token-map-v1`.",
                "- Execution: `execution-unavailable`; acceptance: `not-evaluated`; human sign-off: `pending`.",
                "- Provider/consumer wiring: `not-evaluated`; static inventory does not infer runtime edges.",
                f"- Evidence limits: {'; '.join(module['evidence_limits'])}",
                f"- Confidence: `{module['confidence']}`. Follow-up ID: `{module['follow_up_actions'][0]['id']}`.",
            ]
        )
        if module["markers"]:
            lines.append("- Marker candidates:")
            for hit in module["markers"]:
                lines.append(
                    f"  - `{hit['marker']}` at {_evidence_link(hit['path'], hit['line'], repo_root, report_dir)} — `{hit['text']}` (`marker-location-v1`; not automatically a defect)."
                )
        else:
            lines.append("- Marker scan: no configured markers found (`marker-location-v1` over the inventoried module sources); absence does not prove completeness.")
        if module["empty_body_candidates"]:
            lines.append("- Empty-body candidates (heuristic; manual source review required):")
            for item in module["empty_body_candidates"]:
                lines.append(
                    f"  - `{item['symbol']}` at {_evidence_link(item['path'], item['line'], repo_root, report_dir)} (`{item['rule']}`; candidate only)."
                )
        else:
            lines.append("- Empty-body scan: no candidates matched `empty-function-body-v1`; heuristic absence is not proof of implementation.")
        lines.append("")
    return "\n".join(lines).rstrip() + "\n"


def _load_previous(path: Path | None) -> dict[str, Any] | None:
    if path is None:
        return None
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise AuditError(f"cannot load previous audit manifest: {exc}") from exc
    if not isinstance(value, dict):
        raise AuditError("previous manifest must contain a JSON object")
    return value


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path.cwd())
    parser.add_argument("--source-sha", required=True)
    parser.add_argument("--source-branch", required=True)
    parser.add_argument("--previous-manifest", type=Path)
    parser.add_argument("--report-date", default=date.today().isoformat())
    parser.add_argument("--json-output", type=Path, required=True)
    parser.add_argument("--markdown-output", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        manifest = build_manifest(
            args.repo_root,
            args.source_sha,
            args.source_branch,
            _load_previous(args.previous_manifest),
        )
        date.fromisoformat(args.report_date)
        markdown = render_markdown(manifest, args.report_date, args.repo_root.resolve())
        args.json_output.parent.mkdir(parents=True, exist_ok=True)
        args.markdown_output.parent.mkdir(parents=True, exist_ok=True)
        args.json_output.write_text(
            json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        args.markdown_output.write_text(markdown, encoding="utf-8")
    except (AuditError, OSError, ValueError) as exc:
        print(f"source audit failed closed: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
