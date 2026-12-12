#!/usr/bin/env python3
"""Generate deterministic, source-grounded C++ implementation evidence."""

from __future__ import annotations

import argparse
import bisect
import concurrent.futures
import hashlib
import json
import os
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


SCHEMA_VERSION = 3
SCANNER_VERSION = "3.1.0"
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".ipp", ".tpp"}
CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx"}
TEST_SUFFIXES = {".c", ".cc", ".cpp", ".cxx"}
MARKER_RE = re.compile(r"\b(TODO|FIXME|STUB|MOCK|NOT_IMPLEMENTED)\b", re.IGNORECASE)
CPP_NON_CODE_RE = re.compile(
    r'//[^\n]*|/\*.*?(?:\*/|\Z)|'
    r'R"([^\s()\\]{0,16})\(.*?(?:\)\1"|\Z)|'
    r'"(?:\\[\s\S]?|[^"\\])*?(?:"|\Z)|'
    r"'(?:\\[\s\S]?|[^'\\])*?(?:'|\Z)",
    re.DOTALL,
)
CPP_STRUCTURAL_RE = re.compile(r"[{};]")
NEWLINE_RE = re.compile(r"\n")
FUNCTION_SIGNATURE_RE = re.compile(
    r"(?P<symbol>(?:[A-Za-z_]\w*::)*~?[A-Za-z_]\w*)\s*\([^()]*\)\s*$"
)
MARKER_PREVIEW_LIMIT = 200
ISSUE_MARKER = "<!-- agentic-developer-doc-refresh:weekly -->"
PRIVATE_PATH_PARTS = {
    "private",
    "personal",
    "unpublished",
    "confidential",
    "credential",
    "credentials",
    "secret",
    "secrets",
}
SENSITIVE_PATH_RE = re.compile(
    r"(?<![A-Za-z0-9._-])(?:[A-Za-z0-9._-]+[\\/])*"
    r"(?:private|personal|unpublished|confidential|credential|credentials|secret|secrets)"
    r"(?:[\\/][A-Za-z0-9._*?{}-]+)+",
    re.IGNORECASE,
)
SECRET_PATTERNS = (
    re.compile(r"\bgh[pousr]_[A-Za-z0-9_]{20,}\b"),
    re.compile(r"\bgithub_pat_[A-Za-z0-9_]{20,}\b"),
    re.compile(r"\bAKIA[0-9A-Z]{16}\b"),
    re.compile(
        r"""(?i)\b(?:api[_-]?key|client[_-]?secret|access[_-]?token|password)\s*[:=]\s*['"]?[A-Za-z0-9+/=_-]{8,}"""
    ),
    re.compile(r"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----"),
    re.compile(r"(?i)\bBearer\s+[A-Za-z0-9._~+/-]{16,}"),
)
EXCLUDED_PARTS = {
    ".git",
    "CMakeFiles",
    "build",
    "generated",
    "third_party",
    "vendor",
    "external",
    "vcpkg",
    "private",
    "personal",
    "confidential",
    "unpublished",
}
SOT_FILES = (
    "AUDIT.md",
    "README.md",
    "ROADMAP.md",
    "FUTURE_ENHANCEMENTS.md",
    "CHANGELOG.md",
    "DOCUMENTATION_GOVERNANCE.md",
    "BRANCHING_STRATEGY.md",
    "RELEASE_STRATEGY.md",
    "audit/AUDIT.md",
    "audit/README.md",
    "ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md",
    "src/DEVELOPER_DIARIES.md",
    "docs/compendium/CHAPTER_ROADMAP_MAPPING.yml",
)
SOT_DIRECTORIES = (
    "docs",
    "research",
)
SOT_PATTERNS = ("ROADMAP.md", "FUTURE_ENHANCEMENTS.md", "README.md")
TEMPORAL_STATES = (
    "planned",
    "implemented_in_source",
    "execution_verified",
    "accepted",
    "released_documented",
)


class AuditError(RuntimeError):
    pass


RELEVANT_WORKTREE_PATHS = (
    "src",
    "include",
    "tests",
    "benchmarks",
    "cmake",
    "tools/ci",
    "audit",
    "ai_working",
    "docs",
    "research",
    "ai_context",
    ".github/workflows",
    ".github/copilot-instructions.md",
    *SOT_FILES,
    "CMakeLists.txt",
    "CMakePresets.json",
)


def tracked_repository_paths(repo_root: Path) -> set[str] | None:
    try:
        repository_check = subprocess.run(
            ["git", "rev-parse", "--is-inside-work-tree"],
            cwd=repo_root,
            check=False,
            capture_output=True,
            text=True,
        )
        if repository_check.returncode != 0:
            return None
        tracked = subprocess.run(
            ["git", "ls-files", "-z"],
            cwd=repo_root,
            check=True,
            capture_output=True,
        ).stdout
    except (OSError, subprocess.CalledProcessError) as exc:
        raise AuditError(f"cannot inspect tracked repository paths: {exc}") from exc
    return {
        path.decode("utf-8", errors="surrogateescape")
        for path in tracked.split(b"\0")
        if path
    }


def tracked_files_under(
    repo_root: Path, tracked_paths: set[str], relative_directory: str
) -> list[Path]:
    prefix = relative_directory.rstrip("/") + "/"
    return [
        repo_root / relative
        for relative in sorted(tracked_paths)
        if relative.startswith(prefix)
    ]


def excluded_inventory_path(parts: tuple[str, ...]) -> bool:
    return any(
        part in EXCLUDED_PARTS
        or part.startswith("build-")
        or part.startswith("build_")
        for part in parts
    )


def has_sensitive_path(path: str) -> bool:
    parts = Path(path).parts
    components = {part.casefold() for part in parts} | {
        Path(part).stem.casefold() for part in parts
    }
    return bool(components & PRIVATE_PATH_PARTS)


def ensure_safe_path(path: str) -> None:
    if has_sensitive_path(path):
        raise AuditError(
            f"sensitive path component prevents audit publication: {path}"
        )


def redact_sensitive_paths(text: str) -> str:
    return SENSITIVE_PATH_RE.sub("[sensitive path redacted]", text)


def contains_credential_like_text(text: str) -> bool:
    return any(pattern.search(text) for pattern in SECRET_PATTERNS)


def resolve_source_sha(repo_root: Path, supplied: str | None) -> str:
    if supplied:
        sha = supplied.strip()
    else:
        try:
            sha = subprocess.run(
                ["git", "rev-parse", "HEAD"],
                cwd=repo_root,
                check=True,
                capture_output=True,
                text=True,
            ).stdout.strip()
        except (OSError, subprocess.CalledProcessError) as exc:
            raise AuditError(f"cannot resolve source revision: {exc}") from exc
    if not re.fullmatch(r"[0-9a-fA-F]{40}", sha):
        raise AuditError(f"source revision must be a full 40-character SHA: {sha!r}")
    normalized = sha.lower()
    try:
        repository_check = subprocess.run(
            ["git", "rev-parse", "--is-inside-work-tree"],
            cwd=repo_root,
            check=False,
            capture_output=True,
            text=True,
        )
    except OSError:
        repository_check = None
    if repository_check is None or repository_check.returncode != 0:
        if os.environ.get("THEMIS_AUDIT_ALLOW_NON_GIT_FIXTURE") == "1":
            return normalized
        raise AuditError(
            "production audit requires a Git worktree with an exact committed SHA"
        )
    head = subprocess.run(
        ["git", "rev-parse", "HEAD"],
        cwd=repo_root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout.strip().lower()
    if supplied and normalized != head:
        raise AuditError(
            f"supplied source revision {normalized} does not equal checked-out HEAD {head}"
        )
    status = subprocess.run(
        [
            "git",
            "status",
            "--porcelain=v1",
            "--untracked-files=no",
            "--ignore-submodules=dirty",
            "--",
            *RELEVANT_WORKTREE_PATHS,
        ],
        cwd=repo_root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    if status.strip():
        preview = "; ".join(status.splitlines()[:10])
        raise AuditError(
            f"tracked relevant worktree is dirty while auditing checked-out HEAD: {preview}"
        )
    return normalized


def discover_source_files(
    src_dir: Path,
    include_dir: Path | None = None,
    tracked_paths: set[str] | None = None,
) -> dict[str, list[Path]]:
    modules: dict[str, list[Path]] = {}
    repo_root = src_dir.parent
    roots = [src_dir]
    if include_dir is not None and include_dir.is_dir():
        roots.append(include_dir)
    if tracked_paths is None:
        candidates = sorted(
            candidate
            for root in roots
            for candidate in root.rglob("*")
        )
    else:
        prefixes = [root.relative_to(repo_root).as_posix() + "/" for root in roots]
        candidates = [
            repo_root / relative
            for relative in sorted(tracked_paths)
            if relative.startswith(tuple(prefixes))
        ]
    for path in candidates:
        if path.is_symlink():
            raise AuditError(
                f"tracked symlink is not eligible for audit inventory: "
                f"{path.relative_to(repo_root).as_posix()}"
            )
        if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
            continue
        repository_relative = path.relative_to(repo_root).as_posix()
        if tracked_paths is not None and repository_relative not in tracked_paths:
            continue
        ensure_safe_path(repository_relative)
        if excluded_inventory_path(path.relative_to(repo_root).parts):
            continue
        inventory_root = (
            include_dir
            if include_dir is not None and path.is_relative_to(include_dir)
            else src_dir
        )
        relative = path.relative_to(inventory_root)
        if len(relative.parts) > 1:
            module = relative.parts[0]
        elif inventory_root == include_dir and path.stem:
            module = path.stem
        else:
            module = "_root"
        modules.setdefault(module, []).append(path)
    return modules


def cmake_corpus(
    repo_root: Path, tracked_paths: set[str] | None = None
) -> str:
    chunks: list[str] = []
    scan_roots = ("cmake/", "src/", "tests/", "benchmarks/")
    if tracked_paths is None:
        candidates: list[Path] = []
        root_cmake = repo_root / "CMakeLists.txt"
        if root_cmake.is_file():
            candidates.append(root_cmake)
        for scan_root in (
            repo_root / "cmake",
            repo_root / "src",
            repo_root / "tests",
            repo_root / "benchmarks",
        ):
            if not scan_root.is_dir():
                continue
            candidates.extend(scan_root.rglob("CMakeLists.txt"))
            candidates.extend(scan_root.rglob("*.cmake"))
    else:
        candidates = [
            repo_root / relative
            for relative in sorted(tracked_paths)
            if relative == "CMakeLists.txt"
            or (
                relative.startswith(scan_roots)
                and (
                    Path(relative).name == "CMakeLists.txt"
                    or Path(relative).suffix.lower() == ".cmake"
                )
            )
        ]
    for path in sorted(candidates):
        if path.is_symlink():
            raise AuditError(
                f"tracked symlink is not eligible for CMake evidence: "
                f"{path.relative_to(repo_root).as_posix()}"
            )
        if not path.is_file():
            continue
        try:
            relative = path.relative_to(repo_root)
        except ValueError:
            continue
        repository_relative = relative.as_posix()
        if tracked_paths is not None and repository_relative not in tracked_paths:
            continue
        if excluded_inventory_path(relative.parts) or any(
            part.startswith(".") for part in relative.parts
        ):
            continue
        try:
            chunks.append(path.read_text(encoding="utf-8", errors="replace"))
        except OSError as exc:
            raise AuditError(f"cannot read CMake source {relative.as_posix()}: {exc}") from exc
    return "\n".join(chunks)


def mask_cpp_non_code(content: str) -> str:
    def blank(match: re.Match[str]) -> str:
        return "".join(
            char if char in "\r\n" else " " for char in match.group(0)
        )

    return CPP_NON_CODE_RE.sub(blank, content)


def function_body_analysis(
    content: str,
    relative: str,
) -> tuple[list[dict[str, Any]], int]:
    code = mask_cpp_non_code(content)
    candidates: list[dict[str, Any]] = []
    control_names = {"if", "for", "while", "switch", "catch"}
    newline_offsets = [match.start() for match in NEWLINE_RE.finditer(code)]
    stack: list[tuple[int, int, str | None]] = []
    last_boundary = -1
    substantive_lines = 0
    for token in CPP_STRUCTURAL_RE.finditer(code):
        index = token.start()
        char = token.group(0)
        if char == "{":
            start = last_boundary + 1
            signature = code[start:index].strip()
            for qualifier in ("const", "volatile", "noexcept", "override", "final"):
                if signature.endswith(qualifier):
                    prefix = signature[: -len(qualifier)]
                    if prefix and prefix[-1].isspace():
                        signature = prefix.rstrip()
                        break
            match = (
                FUNCTION_SIGNATURE_RE.search(signature)
                if signature.endswith(")")
                else None
            )
            symbol = (
                match.group("symbol")
                if match
                and match.group("symbol").split("::")[-1] not in control_names
                else None
            )
            symbol_start = start + (match.start("symbol") if symbol else 0)
            stack.append((index, symbol_start, symbol))
            last_boundary = index
        elif char == "}" and stack:
            opening, symbol_start, symbol = stack.pop()
            body = code[opening + 1:index]
            if symbol is not None:
                if not body.strip():
                    candidates.append(
                        {
                            "file": relative,
                            "symbol": symbol,
                            "start_line": bisect.bisect_right(
                                newline_offsets, symbol_start
                            ) + 1,
                            "end_line": bisect.bisect_right(
                                newline_offsets, index
                            ) + 1,
                            "rule": "empty-function-body-candidate",
                            "classification": (
                                "candidate; source inspection required"
                            ),
                        }
                    )
                else:
                    substantive_lines += sum(
                        bool(line.strip())
                        and not re.fullmatch(r"[{};]+", line.strip())
                        for line in body.splitlines()
                    )
            last_boundary = index
        elif char == ";" and not stack:
            last_boundary = index
    return candidates, substantive_lines


def empty_function_body_candidates(
    content: str, relative: str
) -> list[dict[str, Any]]:
    candidates, _ = function_body_analysis(content, relative)
    return candidates


def substantive_function_body_line_count(content: str) -> int:
    _, substantive_lines = function_body_analysis(content, "<source>")
    return substantive_lines


def include_dependency_anchors(
    content: str,
    relative: str,
    repo_root: Path,
    tracked_paths: set[str] | None = None,
) -> list[dict[str, Any]]:
    source_relative = Path(relative)
    anchors: list[dict[str, Any]] = []
    include_pattern = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
    for line_number, line in enumerate(content.splitlines(), start=1):
        match = include_pattern.match(line)
        if not match:
            continue
        include_name = match.group(1)
        include_path = Path(include_name)
        if include_path.is_absolute() or ".." in include_path.parts:
            continue
        if tracked_paths is not None:
            candidates = (
                source_relative.parent / include_path,
                include_path,
                Path("include") / include_path,
                Path("src") / include_path,
            )
            provider_relative = next(
                (
                    candidate.as_posix()
                    for candidate in candidates
                    if candidate.as_posix() in tracked_paths
                ),
                None,
            )
            if provider_relative is None:
                continue
            provider = repo_root / Path(provider_relative)
        else:
            source_path = repo_root / source_relative
            candidates = (
                source_path.parent / include_path,
                repo_root / include_path,
                repo_root / "include" / include_path,
                repo_root / "src" / include_path,
            )
            provider = next(
                (
                    path
                    for path in candidates
                    if path.is_file()
                    and path.resolve().is_relative_to(repo_root.resolve())
                ),
                None,
            )
            if provider is None:
                continue
        if provider is not None:
            anchors.append(
                {
                    "consumer": relative,
                    "line": line_number,
                    "provider": provider.relative_to(repo_root).as_posix(),
                    "include": include_name,
                    "relation": "include-dependency candidate; runtime wiring unverified",
                }
            )
    return anchors


def source_file_record(
    path: Path,
    repo_root: Path,
    cmake_text: str,
    tracked_paths: set[str] | None = None,
) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    relative = path.relative_to(repo_root).as_posix()
    try:
        content = path.read_text(encoding="utf-8", errors="replace")
        lines = content.splitlines()
    except OSError as exc:
        raise AuditError(f"cannot read source file {relative}: {exc}") from exc

    markers: list[dict[str, Any]] = []
    for line_number, line in enumerate(lines, start=1):
        match = MARKER_RE.search(line)
        if not match:
            continue
        if contains_credential_like_text(line):
            raise AuditError(
                f"credential-like marker text prevents audit publication: "
                f"{relative}:{line_number}"
            )
        markers.append(
            {
                "file": relative,
                "line": line_number,
                "marker": match.group(1).upper(),
            }
        )
    empty_bodies, substantive_lines = function_body_analysis(content, relative)
    include_anchors = include_dependency_anchors(
        content, relative, repo_root, tracked_paths
    )
    if path.suffix.lower() not in CPP_SUFFIXES:
        substantive_lines = 0

    basename_registered = bool(re.search(rf"(?<![\w.-]){re.escape(path.name)}(?![\w.-])", cmake_text))
    path_registered = relative in cmake_text or path.name in cmake_text
    return (
        {
            "path": relative,
            "kind": "implementation" if path.suffix.lower() in CPP_SUFFIXES else "header_or_template",
            "content_sha256": hashlib.sha256(content.encode("utf-8")).hexdigest(),
            "lines": len(lines),
            "nonblank_lines": sum(bool(line.strip()) for line in lines),
            "cmake_path_reference_candidate": path_registered,
            "cmake_basename_reference_candidate": basename_registered,
            "marker_count": len(markers),
            "substantive_code_lines": substantive_lines,
            "empty_body_candidates": empty_bodies,
            "provider_consumer_anchors": include_anchors,
        },
        markers,
    )


def count_test_sources(
    repo_root: Path,
    module: str,
    directory: str,
    cmake_text: str,
    tracked_paths: set[str] | None = None,
) -> dict[str, Any]:
    root = repo_root / directory
    module_dir = root / module
    files: list[Path] = []
    if module != "_root" and module_dir.is_dir():
        if tracked_paths is None:
            files = sorted(
                path
                for path in module_dir.rglob("*")
                if path.is_file() and path.suffix.lower() in TEST_SUFFIXES
            )
        else:
            files = [
                path
                for path in tracked_files_under(
                    repo_root, tracked_paths, f"{directory}/{module}"
                )
                if path.is_file() and path.suffix.lower() in TEST_SUFFIXES
            ]
    relative_files = [path.relative_to(repo_root).as_posix() for path in files]
    registration_candidates = [
        relative
        for relative in relative_files
        if relative in cmake_text
        or re.search(
            rf"(?<![\w.-]){re.escape(Path(relative).name)}(?![\w.-])",
            cmake_text,
        )
    ]
    return {
        "count": len(files),
        "files": relative_files,
        "cmake_registration_candidates": registration_candidates,
        "registration_state": (
            "candidate" if registration_candidates else "unverified"
        ),
    }


def module_record(
    module: str,
    files: list[Path],
    repo_root: Path,
    cmake_text: str,
    tracked_paths: set[str] | None = None,
) -> dict[str, Any]:
    records: list[dict[str, Any]] = []
    markers: list[dict[str, Any]] = []
    for path in files:
        record, file_markers = source_file_record(
            path, repo_root, cmake_text, tracked_paths
        )
        records.append(record)
        markers.extend(file_markers)

    implementation = sum(record["kind"] == "implementation" for record in records)
    substantive_implementation_lines = sum(
        record["substantive_code_lines"] for record in records
    )
    if implementation == 0:
        implementation_state = "source_present_unverified"
    elif (
        markers
        or any(record["empty_body_candidates"] for record in records)
        or substantive_implementation_lines == 0
    ):
        implementation_state = "candidate_partial"
    else:
        implementation_state = "implemented_in_source"
    cmake_reference_candidate_count = sum(
        record["cmake_path_reference_candidate"] for record in records
    )
    test_sources = count_test_sources(
        repo_root, module, "tests", cmake_text, tracked_paths
    )
    benchmark_sources = count_test_sources(
        repo_root, module, "benchmarks", cmake_text, tracked_paths
    )
    registration_state = (
        "static_candidate"
        if (
            cmake_reference_candidate_count
            or test_sources["cmake_registration_candidates"]
            or benchmark_sources["cmake_registration_candidates"]
        )
        else "unverified"
    )
    source_names = {Path(record["path"]).name.casefold() for record in records}
    module_token = module.casefold()
    registration_references = sorted(
        line.strip()
        for line in cmake_text.splitlines()
        if line.strip()
        and (
            module_token in line.casefold()
            or any(name and name in line.casefold() for name in source_names)
        )
    )
    payload = {
        "name": module,
        "implementation_state": implementation_state,
        "registration_state": registration_state,
        "registration_references": registration_references,
        "source_file_count": len(records),
        "implementation_file_count": implementation,
        "header_or_template_file_count": len(records) - implementation,
        "total_lines": sum(record["lines"] for record in records),
        "nonblank_lines": sum(record["nonblank_lines"] for record in records),
        "implementation_nonblank_lines": sum(
            record["nonblank_lines"]
            for record in records
            if record["kind"] == "implementation"
        ),
        "header_or_template_nonblank_lines": sum(
            record["nonblank_lines"]
            for record in records
            if record["kind"] == "header_or_template"
        ),
        "header_to_implementation_file_ratio": (
            (len(records) - implementation) / implementation
            if implementation
            else None
        ),
        "cmake_reference_candidate_count": cmake_reference_candidate_count,
        "test_sources": test_sources,
        "benchmark_sources": benchmark_sources,
        "marker_count": len(markers),
        "markers": markers[:MARKER_PREVIEW_LIMIT],
        "marker_preview_truncated": len(markers) > MARKER_PREVIEW_LIMIT,
        "empty_body_candidate_count": sum(
            len(record["empty_body_candidates"]) for record in records
        ),
        "empty_body_candidates": [
            candidate
            for record in records
            for candidate in record["empty_body_candidates"]
        ][:MARKER_PREVIEW_LIMIT],
        "provider_consumer_anchor_count": sum(
            len(record["provider_consumer_anchors"]) for record in records
        ),
        "provider_consumer_anchors": [
            anchor
            for record in records
            for anchor in record["provider_consumer_anchors"]
        ][:MARKER_PREVIEW_LIMIT],
        "files": records,
    }
    payload["fingerprint"] = hashlib.sha256(
        json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
    ).hexdigest()
    return payload


_MODULE_WORKER_STATE: dict[str, Any] = {}


def initialize_module_worker(
    repo_root: str,
    cmake_text: str,
    tracked_paths: set[str] | None,
) -> None:
    _MODULE_WORKER_STATE.update(
        repo_root=Path(repo_root),
        cmake_text=cmake_text,
        tracked_paths=tracked_paths,
    )


def module_record_worker(item: tuple[str, list[str]]) -> dict[str, Any]:
    module, paths = item
    repo_root = _MODULE_WORKER_STATE["repo_root"]
    return module_record(
        module,
        [repo_root / Path(path) for path in paths],
        repo_root,
        _MODULE_WORKER_STATE["cmake_text"],
        _MODULE_WORKER_STATE["tracked_paths"],
    )


def load_baseline(path: Path | None) -> dict[str, Any] | None:
    if path is None or not path.exists():
        return None
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditError(f"cannot read baseline {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise AuditError(f"baseline root must be an object: {path}")
    if value.get("schema_version") != SCHEMA_VERSION:
        raise AuditError(
            f"baseline schema_version must be {SCHEMA_VERSION}: {path}"
        )
    if value.get("target_branch") != "develop":
        raise AuditError(f"baseline target_branch must be 'develop': {path}")
    if not re.fullmatch(r"[0-9a-f]{40}", str(value.get("source_sha", ""))):
        raise AuditError(f"baseline source_sha must be a full lowercase SHA: {path}")
    approval = value.get("human_review")
    if (
        not isinstance(approval, dict)
        or approval.get("state") != "approved"
        or not isinstance(approval.get("reviewer"), str)
        or not approval["reviewer"].strip()
        or not isinstance(approval.get("approved_at"), str)
        or not approval["approved_at"].strip()
        or not isinstance(approval.get("merged_pr"), str)
        or not re.fullmatch(r"[^/#\s]+/[^/#\s]+#\d+", approval["merged_pr"])
    ):
        raise AuditError(
            f"baseline lacks explicit human approval and merged-PR provenance: {path}"
        )
    return value


def load_execution_evidence(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditError(f"cannot read execution evidence {path}: {exc}") from exc
    if not isinstance(value, dict) or value.get("schema_version") != 2:
        raise AuditError(f"execution evidence must use supported schema version 2: {path}")
    evidence = value.get("evidence")
    if not isinstance(evidence, dict):
        raise AuditError(f"execution evidence is missing an evidence object: {path}")
    for domain in ("tests", "benchmarks", "coverage", "issues_and_prs"):
        record = evidence.get(domain)
        if not isinstance(record, dict):
            raise AuditError(f"execution evidence is missing {domain}: {path}")
        if record.get("state") not in {"pass", "fail", "unavailable", "stale"}:
            raise AuditError(f"execution evidence has an invalid {domain} state: {path}")
        if not isinstance(record.get("semantic_fingerprint"), str):
            raise AuditError(f"execution evidence {domain} lacks a semantic fingerprint: {path}")
        expected_claim_eligibility = (
            record["state"] == "pass" and domain != "issues_and_prs"
        )
        if record.get("claim_eligible") is not expected_claim_eligibility:
            raise AuditError(
                f"execution evidence has invalid claim eligibility for {domain}: {path}"
            )
    return value


def local_execution_evidence(source_sha: str, target_branch: str) -> dict[str, Any]:
    evidence = {}
    for domain in ("tests", "benchmarks", "coverage", "issues_and_prs"):
        record = {
            "state": "unavailable",
            "claim_eligible": False,
            "reason": "retained Actions evidence was not supplied for this local scan",
            "provenance": None,
            "artifacts": [],
            "files": [],
        }
        if domain == "issues_and_prs":
            record["issues"] = []
            record["pull_requests"] = []
        record["semantic_fingerprint"] = hashlib.sha256(
            json.dumps(
                {"domain": domain, "state": record["state"]},
                sort_keys=True,
                separators=(",", ":"),
            ).encode("utf-8")
        ).hexdigest()
        evidence[domain] = record
    return {
        "schema_version": 2,
        "normalizer_version": "local-unavailable",
        "manifest_type": "themisdb-developer-documentation-actions-evidence",
        "repository": None,
        "target_branch": target_branch,
        "source_sha": source_sha,
        "evidence": evidence,
        "semantic_fingerprint": hashlib.sha256(
            json.dumps(
                {
                    domain: record["semantic_fingerprint"]
                    for domain, record in evidence.items()
                },
                sort_keys=True,
                separators=(",", ":"),
            ).encode("utf-8")
        ).hexdigest(),
    }


def document_temporal_role(relative: str) -> str:
    name = Path(relative).name
    if name in {"ROADMAP.md", "FUTURE_ENHANCEMENTS.md"}:
        return "planned_target_only"
    if name in {"README.md", "CHANGELOG.md"}:
        return "actual_current_or_released_only"
    return "canonical_or_downstream_sot"


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def inventory_paths(
    repo_root: Path,
    files: tuple[str, ...],
    directories: tuple[str, ...],
    patterns: tuple[str, ...] = (),
) -> dict[str, Any]:
    by_path: dict[str, dict[str, Any]] = {}
    tracked_paths = tracked_repository_paths(repo_root)

    def add(relative_path: Path) -> None:
        path = relative_path if relative_path.is_absolute() else repo_root / relative_path
        if path.is_symlink():
            raise AuditError(
                f"tracked symlink is not eligible for SOT inventory: "
                f"{path.relative_to(repo_root).as_posix()}"
            )
        if not path.is_file():
            return
        relative = path.relative_to(repo_root).as_posix()
        if has_sensitive_path(relative):
            return
        if tracked_paths is not None and relative not in tracked_paths:
            return
        if excluded_inventory_path(path.relative_to(repo_root).parts):
            return
        ensure_safe_path(relative)
        try:
            content_hash = file_sha256(path)
        except OSError as exc:
            raise AuditError(f"cannot hash inventory file {relative}: {exc}") from exc
        by_path[relative] = {
            "path": relative,
            "sha256": content_hash,
            "bytes": path.stat().st_size,
            "temporal_role": document_temporal_role(relative),
        }

    for relative in files:
        add(Path(relative))
    if tracked_paths is not None:
        directory_prefixes = tuple(f"{Path(item).as_posix().rstrip('/')}/" for item in directories)
        for relative in sorted(tracked_paths):
            path = repo_root / Path(relative)
            in_directory = any(
                relative == prefix.rstrip("/") or relative.startswith(prefix)
                for prefix in directory_prefixes
            )
            matches_pattern = any(Path(relative).name == pattern for pattern in patterns)
            if in_directory or matches_pattern:
                add(path)
    else:
        for relative in directories:
            root = repo_root / relative
            if not root.is_dir():
                continue
            for path in sorted(root.rglob("*")):
                if not path.is_file() or ".git" in path.parts:
                    continue
                add(path)
        for pattern in patterns:
            for path in sorted(repo_root.rglob(pattern)):
                relative_parts = path.relative_to(repo_root).parts
                if path.is_file() and not excluded_inventory_path(relative_parts):
                    add(path)
    records = list(by_path.values())
    records.sort(key=lambda item: item["path"])
    return {
        "file_count": len(records),
        "total_bytes": sum(item["bytes"] for item in records),
        "files": records,
        "fingerprint": hashlib.sha256(
            json.dumps(records, sort_keys=True, separators=(",", ":")).encode("utf-8")
        ).hexdigest(),
    }


def scan_raw_inputs(repo_root: Path) -> dict[str, Any]:
    ai_working = inventory_paths(repo_root, (), ("ai_working",))
    return {
        "ai_working": {
            **ai_working,
            "immutability": "read-only",
            "authority": "historical working evidence; not canonical SOT",
        },
        "fingerprint": hashlib.sha256(
            ai_working["fingerprint"].encode("utf-8")
        ).hexdigest(),
    }


def downstream_delta(
    baseline: dict[str, Any] | None,
    raw_changed_domains: list[str],
) -> dict[str, Any]:
    previous = (baseline or {}).get("downstream_domains", {})
    current_inputs = set(raw_changed_domains)
    domain_inputs = {
        "development_status": {
            "inputs": {
                "source_code",
                "tests",
                "benchmarks",
                "coverage",
                "ai_working",
                "issues_and_prs",
                "sot_documents",
            },
            "targets": [
                "audit/AUDIT.md",
                "audit/source/",
                "audit/README.md",
                "src/DEVELOPER_DIARIES.md",
                "CHANGELOG.md",
                "docs/operations/",
            ],
        },
        "documentation": {
            "inputs": {
                "source_code",
                "tests",
                "benchmarks",
                "coverage",
                "ai_working",
                "issues_and_prs",
                "sot_documents",
            },
            "targets": [
                "Doxygen/public API comments",
                "docs/",
                "docs/compendium/",
                "ai_context/developer_llm_wiki/",
            ],
        },
        "research": {
            "inputs": {
                "source_code",
                "tests",
                "benchmarks",
                "coverage",
                "ai_working",
                "issues_and_prs",
                "sot_documents",
            },
            "targets": ["research/"],
        },
    }
    domains: dict[str, Any] = {}
    for name, definition in domain_inputs.items():
        inputs = sorted(current_inputs & definition["inputs"])
        semantic = hashlib.sha256(
            json.dumps(
                {"inputs": inputs, "targets": definition["targets"]},
                sort_keys=True,
                separators=(",", ":"),
            ).encode("utf-8")
        ).hexdigest()
        previous_semantic = previous.get(name, {}).get("semantic_fingerprint")
        material = bool(inputs) or baseline is None
        domains[name] = {
            "state": "refresh-required" if material else "unchanged",
            "material": material,
            "raw_inputs_changed": inputs,
            "targets": definition["targets"],
            "human_review": "pending",
            "semantic_fingerprint": semantic,
            "previous_semantic_fingerprint": previous_semantic,
            "claim_authority": "derived; canonical SOT remains authoritative",
        }
    return domains


def temporal_transition_manifest(
    modules: list[dict[str, Any]],
    execution: dict[str, Any],
    previous_modules: dict[str, Any],
    previous_execution: dict[str, Any],
) -> dict[str, Any]:
    evidence = execution["evidence"]
    passing_tests = evidence["tests"]["state"] == "pass"
    passing_benchmarks = evidence["benchmarks"]["state"] == "pass"
    passing_coverage = evidence["coverage"]["state"] == "pass"
    test_names = {
        name.lower()
        for platform in evidence["tests"].get("platforms", {}).values()
        for name in platform.get("metrics", {}).get("test_names", [])
        if isinstance(name, str)
    }
    benchmark_names = {
        str(result.get("binary", "")).lower()
        for result in evidence["benchmarks"].get("results", [])
    }
    coverage_modules = set(evidence["coverage"].get("modules", {}))
    transitions: dict[str, Any] = {}
    for module in modules:
        name = module["name"]
        token = name.lower().replace("-", "_")
        test_matches = sorted(
            value
            for value in test_names
            if re.search(rf"(?:^|_){re.escape(token)}(?:_|$)", value)
        )
        benchmark_matches = sorted(
            value for value in benchmark_names if token in value
        )
        coverage_match = name in coverage_modules
        execution_matches = []
        matched_execution_domains = []
        if test_matches:
            matched_execution_domains.append("tests")
        if passing_tests and test_matches:
            execution_matches.append("tests")
        if benchmark_matches:
            matched_execution_domains.append("benchmarks")
        if passing_benchmarks and benchmark_matches:
            execution_matches.append("benchmarks")
        matched_coverage = coverage_match
        if passing_coverage and coverage_match:
            execution_matches.append("coverage")
        previous = previous_modules.get(name)
        applicable_execution_domains = set(execution_matches)
        unchanged_accepted_baseline = bool(
            isinstance(previous, dict)
            and previous.get("fingerprint") == module["fingerprint"]
            and applicable_execution_domains
            and all(
                previous_execution.get(domain, {}).get("semantic_fingerprint")
                == evidence[domain].get("semantic_fingerprint")
                and previous_execution.get(domain, {}).get("state") == "pass"
                for domain in applicable_execution_domains
            )
        )
        state = "planned"
        transitions_reached: list[str] = []
        if module["implementation_state"] == "implemented_in_source":
            state = "implemented_in_source"
            transitions_reached.append("implemented_in_source")
        if state == "implemented_in_source" and execution_matches:
            state = "execution_verified"
            transitions_reached.append("execution_verified")
        if unchanged_accepted_baseline and state == "execution_verified":
            state = "accepted"
            transitions_reached.append("accepted")
        transitions[name] = {
            "current_state": state,
            "ordered_transitions": transitions_reached,
            "implementation_state": module["implementation_state"],
            "implemented_in_source": (
                module["implementation_state"] == "implemented_in_source"
            ),
            "execution_verified_by": execution_matches,
            "matched_execution_domains": matched_execution_domains,
            "matched_coverage": matched_coverage,
            "execution_evidence": {
                "test_name_matches": test_matches,
                "benchmark_matches": benchmark_matches,
                "coverage_module_match": coverage_match,
            },
            "accepted_from_prior_baseline": unchanged_accepted_baseline,
            "accepted_execution_domains": sorted(applicable_execution_domains),
            "released_documented": False,
            "released_documented_reason": (
                "No explicit reviewed release manifest was supplied; "
                "README/CHANGELOG updates require current source and exact-SHA "
                "execution evidence plus human acceptance."
            ),
            "readme_changelog_eligibility": {
                "readme_current_state": state == "accepted",
                "changelog_released_state": False,
                "basis": (
                    "README may receive actual/current state only from an "
                    "accepted baseline; CHANGELOG requires a reviewed release "
                    "record and exact evidence."
                ),
            },
            "roadmap_role": "planned expectation or target only; never proof of implementation",
        }
    return {
        "ordered_states": list(TEMPORAL_STATES),
        "authority": {
            "planned": (
                "ROADMAP.md and FUTURE_ENHANCEMENTS.md contain target/expected "
                "state only and cannot establish implementation."
            ),
            "implemented_in_source": (
                "Derived from the exact checked-out source and static registration."
            ),
            "execution_verified": (
                "Requires claim-eligible exact-SHA retained test, benchmark, "
                "or coverage evidence."
            ),
            "accepted": (
                "Requires unchanged reviewed baseline evidence; generated "
                "proposals remain pending human review."
            ),
            "released_documented": (
                "README.md and CHANGELOG.md may describe current/released state "
                "only after source evidence, execution evidence, and human "
                "acceptance establish the transition."
            ),
        },
        "modules": transitions,
    }


CLAIM_SCOPES = {
    "planned_target_only": (
        "planned_target",
        "planned expectation only; it is not implementation, execution, or release evidence",
    ),
    "actual_current_or_released_only": (
        "documented_actual_state",
        "actual/current or historical release claim; review exact temporal scope",
    ),
}


def claim_contradiction_candidates(
    repo_root: Path,
    sot_inventory: dict[str, Any],
    temporal_transitions: dict[str, Any],
) -> list[dict[str, Any]]:
    candidates: list[dict[str, Any]] = []
    modules = temporal_transitions["modules"]
    if not modules:
        return candidates
    modules_by_token: dict[str, list[str]] = {}
    for module in modules:
        token = re.sub(r"[ _-]+", "_", module.casefold())
        modules_by_token.setdefault(token, []).append(module)
    alternatives = sorted(
        (
            "".join(
                "[ _-]" if char == "_" else re.escape(char)
                for char in token
            )
            for token in modules_by_token
        ),
        key=len,
        reverse=True,
    )
    module_token = re.compile(
        rf"(?<![A-Za-z0-9_])(?P<module>{'|'.join(alternatives)})(?![A-Za-z0-9_])",
        re.IGNORECASE,
    )
    positive_current = re.compile(
        r"\b(?:available|supported|supports|provides|implemented|enabled|ready|ships|shipped)\b",
        re.IGNORECASE,
    )
    release_historical = re.compile(
        r"\b(?:released|introduced|added|shipped|removed|changed|fixed)\b",
        re.IGNORECASE,
    )
    planned_target = re.compile(
        r"\b(?:planned|target|future|will|shall|roadmap|todo|proposed)\b",
        re.IGNORECASE,
    )
    for record in sot_inventory["files"]:
        relative = record["path"]
        name = Path(relative).name
        if name not in {
            "README.md",
            "CHANGELOG.md",
            "ROADMAP.md",
            "FUTURE_ENHANCEMENTS.md",
        }:
            continue
        path = repo_root / relative
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError as exc:
            raise AuditError(f"cannot inspect claim-bearing document {relative}: {exc}") from exc
        for line_number, line in enumerate(lines, start=1):
            stripped = line.strip()
            if not stripped:
                continue
            if name == "README.md":
                claim_scope = "current_availability"
                matcher = positive_current
            elif name == "CHANGELOG.md":
                claim_scope = "historical_release"
                matcher = release_historical
            else:
                claim_scope = "planned_target"
                matcher = planned_target
            if not matcher.search(stripped):
                continue
            matched_modules = {
                module
                for match in module_token.finditer(stripped)
                for module in modules_by_token.get(
                    re.sub(r"[ _-]+", "_", match.group("module").casefold()), ()
                )
            }
            for module in matched_modules:
                transition = modules[module]
                if claim_scope == "current_availability":
                    eligible = transition["readme_changelog_eligibility"][
                        "readme_current_state"
                    ]
                    classification = (
                        "current_availability_claim_supported"
                        if eligible
                        else "current_availability_claim_not_yet_accepted"
                    )
                    contradiction = not eligible
                    rule = (
                        "README current-availability claims require an accepted "
                        "module transition; source presence alone is insufficient."
                    )
                elif claim_scope == "historical_release":
                    eligible = transition["readme_changelog_eligibility"][
                        "changelog_released_state"
                    ]
                    classification = (
                        "historical_release_claim_supported"
                        if eligible
                        else "historical_release_claim_needs_release_provenance"
                    )
                    contradiction = False
                    rule = (
                        "CHANGELOG text is historical release evidence, not proof "
                        "that the module is currently available at this SHA."
                    )
                else:
                    classification = "planned_target_never_implementation"
                    contradiction = False
                    rule = (
                        "ROADMAP/FUTURE_ENHANCEMENTS text records target state and "
                        "cannot advance the temporal implementation state."
                    )
                candidates.append(
                    {
                        "path": relative,
                        "line": line_number,
                        "module": module,
                        "claim_scope": claim_scope,
                        "claim": redact_sensitive_paths(stripped[:500]),
                        "module_current_state": transition["current_state"],
                        "module_implementation_state": transition[
                            "implementation_state"
                        ],
                        "candidate_classification": classification,
                        "contradiction": contradiction,
                        "evidence_rule": rule,
                    }
                )
    return sorted(
        candidates,
        key=lambda item: (item["path"], item["line"], item["module"]),
    )


def create_report(
    repo_root: Path,
    target_branch: str,
    source_sha: str,
    baseline: dict[str, Any] | None = None,
    execution_evidence: dict[str, Any] | None = None,
) -> dict[str, Any]:
    if target_branch != "develop":
        raise AuditError("source implementation audit is defined only for develop")
    if not re.fullmatch(r"[0-9a-f]{40}", source_sha):
        raise AuditError("source implementation audit requires a full lowercase SHA")
    src_dir = repo_root / "src"
    if not src_dir.is_dir():
        raise AuditError(f"missing source root: {src_dir}")

    tracked_paths = tracked_repository_paths(repo_root)
    cmake_text = cmake_corpus(repo_root, tracked_paths)
    discovered = discover_source_files(
        src_dir, repo_root / "include", tracked_paths
    )
    worker_count = 1
    try:
        worker_count = max(
            1,
            int(os.environ.get("THEMIS_AUDIT_WORKERS", "1")),
        )
    except ValueError as exc:
        raise AuditError("THEMIS_AUDIT_WORKERS must be an integer") from exc
    if worker_count == 1:
        modules = [
            module_record(module, files, repo_root, cmake_text, tracked_paths)
            for module, files in discovered.items()
        ]
    else:
        tasks = [
            (
                module,
                [path.relative_to(repo_root).as_posix() for path in files],
            )
            for module, files in discovered.items()
        ]
        with concurrent.futures.ProcessPoolExecutor(
            max_workers=worker_count,
            initializer=initialize_module_worker,
            initargs=(str(repo_root), cmake_text, tracked_paths),
        ) as executor:
            modules = list(executor.map(module_record_worker, tasks))
    modules.sort(key=lambda item: item["name"])
    previous_modules = {
        module.get("name"): module
        for module in (baseline or {}).get("modules", [])
        if isinstance(module, dict) and isinstance(module.get("name"), str)
    }
    changed_modules: list[str] = []
    new_modules: list[str] = []
    changed_files: list[str] = []
    for module in modules:
        previous = previous_modules.get(module["name"])
        if previous is None:
            module["delta_state"] = "new"
            module["changed_files"] = [
                record["path"] for record in module["files"]
            ]
            new_modules.append(module["name"])
            changed_modules.append(module["name"])
            changed_files.extend(record["path"] for record in module["files"])
            continue
        previous_files = {
            record.get("path"): record
            for record in previous.get("files", [])
            if isinstance(record, dict) and isinstance(record.get("path"), str)
        }
        current_files = {record["path"]: record for record in module["files"]}
        changed_paths = sorted(
            path
            for path in current_files.keys() | previous_files.keys()
            if current_files.get(path, {}).get("content_sha256")
            != previous_files.get(path, {}).get("content_sha256")
        )
        registration_or_analysis_changed = (
            previous.get("fingerprint") != module["fingerprint"]
        )
        module["delta_state"] = (
            "changed"
            if changed_paths or registration_or_analysis_changed
            else "unchanged"
        )
        module["changed_files"] = changed_paths
        module["registration_or_analysis_changed"] = (
            registration_or_analysis_changed and not bool(changed_paths)
        )
        if changed_paths or registration_or_analysis_changed:
            changed_modules.append(module["name"])
            changed_files.extend(changed_paths)
    removed_modules = sorted(set(previous_modules) - {module["name"] for module in modules})
    removed_files = sorted(
        record["path"]
        for module_name in removed_modules
        for record in previous_modules[module_name].get("files", [])
        if isinstance(record, dict) and isinstance(record.get("path"), str)
    )
    changed_files.extend(removed_files)
    changed_files = sorted(set(changed_files))
    changed_modules = sorted(set(changed_modules))
    changed_files = sorted(set(changed_files))
    core = {
        "schema_version": SCHEMA_VERSION,
        "scanner_version": SCANNER_VERSION,
        "modules": modules,
    }
    fingerprint_payload = {
        "schema_version": SCHEMA_VERSION,
        "scanner_version": SCANNER_VERSION,
        "modules": [
            {"name": module["name"], "fingerprint": module["fingerprint"]}
            for module in modules
        ],
    }
    fingerprint = hashlib.sha256(
        json.dumps(fingerprint_payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
    ).hexdigest()
    execution = execution_evidence or local_execution_evidence(source_sha, target_branch)
    if execution.get("source_sha") != source_sha:
        raise AuditError(
            "execution evidence source SHA does not match the checked-out source revision"
        )
    if execution.get("target_branch") != target_branch:
        raise AuditError(
            "execution evidence target branch does not match the requested branch"
        )
    previous_fingerprint = baseline.get("report_fingerprint") if baseline else None
    previous_execution = (baseline or {}).get("execution_evidence", {}).get(
        "evidence", {}
    )
    execution_domains_changed = {
        domain: (
            previous_execution.get(domain, {}).get("semantic_fingerprint")
            != execution["evidence"][domain]["semantic_fingerprint"]
        )
        for domain in ("tests", "benchmarks", "coverage", "issues_and_prs")
    }
    execution_delta_domains = sorted(
        domain for domain, changed in execution_domains_changed.items() if changed
    )
    raw_inputs = scan_raw_inputs(repo_root)
    previous_raw = (baseline or {}).get("raw_inputs", {})
    ai_working_changed = (
        baseline is None
        or previous_raw.get("ai_working", {}).get("fingerprint")
        != raw_inputs["ai_working"]["fingerprint"]
    )
    raw_inputs.update(
        {
            "source_code": {
                "paths": ["src/", "include/"],
                "immutability": "read-only",
                "module_count": len(modules),
                "file_count": sum(module["source_file_count"] for module in modules),
                "fingerprint": fingerprint,
            },
            "test_results": {
                "immutability": "retained Actions artifact; read-only",
                "fingerprint": execution["evidence"]["tests"][
                    "semantic_fingerprint"
                ],
                "state": execution["evidence"]["tests"]["state"],
            },
            "benchmark_results": {
                "immutability": "retained Actions artifact; read-only",
                "fingerprint": execution["evidence"]["benchmarks"][
                    "semantic_fingerprint"
                ],
                "state": execution["evidence"]["benchmarks"]["state"],
            },
            "coverage_results": {
                "immutability": "retained Actions artifact; read-only",
                "fingerprint": execution["evidence"]["coverage"][
                    "semantic_fingerprint"
                ],
                "state": execution["evidence"]["coverage"]["state"],
            },
            "issues_and_prs": {
                "immutability": "GitHub metadata API; read-only",
                "fingerprint": execution["evidence"]["issues_and_prs"][
                    "semantic_fingerprint"
                ],
                "state": execution["evidence"]["issues_and_prs"]["state"],
            },
        }
    )
    raw_inputs["fingerprint"] = hashlib.sha256(
        json.dumps(
            {
                key: value["fingerprint"]
                for key, value in raw_inputs.items()
                if isinstance(value, dict) and "fingerprint" in value
            },
            sort_keys=True,
            separators=(",", ":"),
        ).encode("utf-8")
    ).hexdigest()
    sot_inventory = inventory_paths(
        repo_root, SOT_FILES, SOT_DIRECTORIES, SOT_PATTERNS
    )
    previous_sot = (baseline or {}).get("sot_inventory", {})
    previous_sot_files = {
        item.get("path"): item.get("sha256")
        for item in previous_sot.get("files", [])
        if isinstance(item, dict)
    }
    current_sot_files = {
        item["path"]: item["sha256"] for item in sot_inventory["files"]
    }
    sot_added = sorted(set(current_sot_files) - set(previous_sot_files))
    sot_removed = sorted(set(previous_sot_files) - set(current_sot_files))
    sot_changed = sorted(
        path
        for path in current_sot_files.keys() & previous_sot_files.keys()
        if current_sot_files[path] != previous_sot_files[path]
    )
    sot_drift = (
        baseline is None or bool(sot_added or sot_removed or sot_changed)
    )
    raw_changed_domains = sorted(
        (
            ["source_code"] if changed_modules or removed_modules or baseline is None else []
        )
        + execution_delta_domains
        + (["ai_working"] if ai_working_changed else [])
        + (["sot_documents"] if sot_drift else [])
    )
    downstream_domains = downstream_delta(baseline, raw_changed_domains)
    temporal_transitions = temporal_transition_manifest(
        modules, execution, previous_modules, previous_execution
    )
    contradiction_candidates = claim_contradiction_candidates(
        repo_root, sot_inventory, temporal_transitions
    )
    marker_count = sum(module["marker_count"] for module in modules)
    material_delta = bool(
        changed_modules
        or removed_modules
        or baseline is None
        or execution_delta_domains
        or ai_working_changed
        or sot_drift
    )
    combined_fingerprint = hashlib.sha256(
        json.dumps(
            {
                "schema_version": SCHEMA_VERSION,
                "source_fingerprint": fingerprint,
                "execution_semantic_fingerprint": execution["semantic_fingerprint"],
                "raw_inputs_fingerprint": raw_inputs["fingerprint"],
                "sot_fingerprint": sot_inventory["fingerprint"],
            },
            sort_keys=True,
            separators=(",", ":"),
        ).encode("utf-8")
    ).hexdigest()
    for module in modules:
        name = module["name"]
        transition = temporal_transitions["modules"][name]
        test_evidence = execution["evidence"]["tests"]
        benchmark_evidence = execution["evidence"]["benchmarks"]
        coverage_evidence = execution["evidence"]["coverage"]
        test_matches = transition["execution_evidence"]["test_name_matches"]
        benchmark_matches = transition["execution_evidence"]["benchmark_matches"]

        def scoped_state(evidence: dict[str, Any], matches: list[str]) -> str:
            if matches and evidence["state"] in {"pass", "fail"}:
                return "verified" if evidence["state"] == "pass" else "failed"
            if evidence["state"] == "stale":
                return "stale"
            return "unavailable"

        test_state = scoped_state(test_evidence, test_matches)
        benchmark_state = scoped_state(benchmark_evidence, benchmark_matches)
        execution_state = (
            "verified"
            if "verified" in {test_state, benchmark_state}
            else (
                "failed"
                if "failed" in {test_state, benchmark_state}
                else (
                    "stale"
                    if "stale" in {test_state, benchmark_state}
                    else "unavailable"
                )
            )
        )
        coverage_module_matches = transition["execution_evidence"][
            "coverage_module_match"
        ]
        coverage_state = (
            "measured"
            if coverage_evidence["state"] == "pass" and coverage_module_matches
            else (
                "failed"
                if coverage_evidence["state"] == "fail" and coverage_module_matches
                else (
                    "stale"
                    if coverage_evidence["state"] == "stale"
                    else "unavailable"
                )
            )
        )
        previous = previous_modules.get(name)
        module["evidence_states"] = {
            "source": module["implementation_state"],
            "registration": module["registration_state"],
            "execution": execution_state,
            "coverage": coverage_state,
            "acceptance": (
                "accepted" if transition["current_state"] == "accepted" else "pending"
            ),
            "human_signoff": (
                "approved" if transition["current_state"] == "accepted" else "pending"
            ),
            "execution_by_domain": {
                "tests": test_state,
                "benchmarks": benchmark_state,
            },
        }
        module["provenance"] = {
            "branch": target_branch,
            "source_sha": source_sha,
            "scanner_version": SCANNER_VERSION,
            "source_fingerprint": fingerprint,
            "report_fingerprint": combined_fingerprint,
            "execution_evidence_fingerprint": execution["semantic_fingerprint"],
            "retained_evidence": {
                "tests": test_evidence.get("provenance") if test_matches else None,
                "benchmarks": (
                    benchmark_evidence.get("provenance")
                    if benchmark_matches
                    else None
                ),
                "coverage": (
                    coverage_evidence.get("provenance")
                    if coverage_module_matches
                    else None
                ),
            },
        }
        module["confidence"] = {
            "overall": "medium",
            "source_inventory": "high",
            "implementation_classification": "medium",
            "registration": "low",
            "execution": "high" if execution_state == "verified" else "none",
            "coverage": "high" if coverage_state == "measured" else "none",
            "rationale": (
                "Tracked content hashes are deterministic; implementation and "
                "registration classifications remain static candidates."
            ),
        }
        module["evidence_limits"] = [
            "Marker and empty-body matches are review candidates, not proof of defects.",
            "CMake token matches do not evaluate conditions or prove runtime wiring.",
            "Execution and coverage are attributable only through retained exact-SHA evidence.",
            "Untracked, ignored, generated, build-tree, vendored, and submodule contents are excluded.",
        ]
        module["baseline_delta_identity"] = {
            "baseline_source_sha": baseline.get("source_sha") if baseline else None,
            "baseline_report_fingerprint": previous_fingerprint,
            "baseline_module_fingerprint": (
                previous.get("fingerprint") if isinstance(previous, dict) else None
            ),
            "current_source_fingerprint": fingerprint,
            "current_module_fingerprint": module["fingerprint"],
            "current_report_fingerprint": combined_fingerprint,
            "delta_state": module["delta_state"],
            "changed_files": module["changed_files"],
        }
    return {
        **core,
        "target_branch": target_branch,
        "source_sha": source_sha,
        "previous_source_sha": baseline.get("source_sha") if baseline else None,
        "human_review": {"state": "pending", "reviewer": None},
        "generated_at": datetime.now(timezone.utc).replace(microsecond=0).isoformat(),
        "source_report_fingerprint": fingerprint,
        "report_fingerprint": combined_fingerprint,
        "previous_report_fingerprint": previous_fingerprint,
        "material_delta": material_delta,
        "baseline_mode": "bootstrap" if baseline is None else "approved",
        "execution_evidence": execution,
        "raw_inputs": raw_inputs,
        "sot_inventory": sot_inventory,
        "sot_comparison": {
            "state": "drift" if sot_drift else "unchanged",
            "added_files": sot_added,
            "removed_files": sot_removed,
            "changed_files": sot_changed,
            "review_rule": (
                "Raw evidence is compared against current canonical SOT; "
                "semantic conflicts require human review and must not be silently reconciled."
            ),
        },
        "downstream_domains": downstream_domains,
        "temporal_transitions": temporal_transitions,
        "contradiction_candidates": contradiction_candidates,
        "delta": {
            "changed_modules": changed_modules,
            "new_modules": new_modules,
            "removed_modules": removed_modules,
            "removed_files": removed_files,
            "changed_files": changed_files,
            "changed_module_count": len(changed_modules),
            "drifted_module_count": len(changed_modules) + len(removed_modules),
            "changed_file_count": len(changed_files),
            "execution_domains_changed": execution_delta_domains,
            "raw_domains_changed": raw_changed_domains,
            "sot_drift": sot_drift,
            "material_domain_count": (
                int(bool(changed_modules or removed_modules))
                + len(execution_delta_domains)
                + int(ai_working_changed)
                + int(sot_drift)
            ),
        },
        "summary": {
            "module_count": len(modules),
            "source_file_count": sum(module["source_file_count"] for module in modules),
            "public_header_file_count": sum(
                record["path"].startswith("include/")
                for module in modules
                for record in module["files"]
            ),
            "implementation_file_count": sum(module["implementation_file_count"] for module in modules),
            "nonblank_line_count": sum(module["nonblank_lines"] for module in modules),
            "marker_count": marker_count,
            "modules_with_markers": sum(module["marker_count"] > 0 for module in modules),
            "empty_body_candidate_count": sum(
                module["empty_body_candidate_count"] for module in modules
            ),
            "provider_consumer_anchor_count": sum(
                module["provider_consumer_anchor_count"] for module in modules
            ),
            "contradiction_candidate_count": len(contradiction_candidates),
        },
    }


def rewrite_candidate_internal_links(text: str) -> str:
    """Make Markdown links embedded in source claims resolve from audit/source/."""
    pattern = re.compile(r"\]\(([^)#][^)]*)\)")

    def replace(match: re.Match[str]) -> str:
        target = match.group(1)
        if re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*://", target):
            return match.group(0)
        if target.startswith(("mailto:", "/", "../")):
            return match.group(0)
        return f"](../../{target})"

    return pattern.sub(replace, text)


def render_markdown(report: dict[str, Any]) -> str:
    summary = report["summary"]
    lines = [
        "---",
        'Author: "ThemisDB Contributors"',
        f'Created: "{datetime.now(timezone.utc).date().isoformat()}"',
        f'Last Updated: "{datetime.now(timezone.utc).date().isoformat()}"',
        'Status: "review"',
        "AI_Used: false",
        "AI_Models: n/a",
        'AI_Contributor: "deterministic source scanner"',
        "Human_Review: false",
        'Human_Author: "ThemisDB Team"',
        "---",
        "",
        "# Source-Grounded C++ Implementation Audit",
        "",
        f"- Source branch: `{report['target_branch']}`",
        f"- Source revision: `{report['source_sha']}`",
        f"- Scanner: `{report['scanner_version']}`",
        f"- Report fingerprint: `{report['report_fingerprint']}`",
        "- Human review state: `pending`",
        f"- Modules: **{summary['module_count']}**",
        f"- C/C++ source files: **{summary['source_file_count']}**",
        f"- Nonblank lines: **{summary['nonblank_line_count']}**",
        f"- Explicit marker candidates: **{summary['marker_count']}**",
        f"- Empty-function-body candidates: **{summary['empty_body_candidate_count']}**",
        f"- Internal include-dependency anchors: **{summary['provider_consumer_anchor_count']}**",
        "",
        "> This report combines source presence with retained exact-SHA Actions "
        "evidence. Stale or unavailable execution evidence is suppressed from "
        "documentation claims. It is not a release, security, certification, or GA claim.",
        "",
        "## Execution Evidence",
        "",
        "| Domain | State | Claim eligible | Workflow run | Artifact |",
        "|---|---|---:|---|---|",
    ]
    for domain in ("tests", "benchmarks", "coverage"):
        evidence = report["execution_evidence"]["evidence"][domain]
        provenance = evidence.get("provenance") or {}
        artifact_names = ", ".join(
            f"`{item['artifact_name']}`"
            for item in evidence.get("artifacts", [])
            if isinstance(item, dict) and item.get("artifact_name")
        ) or "unavailable"
        lines.append(
            f"| {domain} | `{evidence['state']}` | "
            f"`{str(evidence['claim_eligible']).lower()}` | "
            f"{provenance.get('run_url', 'unavailable')} | {artifact_names} |"
        )
    lines.extend(
        [
            "",
            "## Raw Inputs and Downstream Delta",
            "",
            f"- AI-working files inventoried read-only: **{report['raw_inputs']['ai_working']['file_count']}**",
            f"- Issues and PRs: **{len(report['execution_evidence']['evidence']['issues_and_prs']['issues'])} / {len(report['execution_evidence']['evidence']['issues_and_prs']['pull_requests'])}**",
            f"- Canonical SOT comparison: `{report['sot_comparison']['state']}`",
            "",
            "| Downstream domain | State | Raw inputs changed | Targets |",
            "|---|---|---|---|",
        ]
    )
    for name, domain in report["downstream_domains"].items():
        lines.append(
            f"| {name} | `{domain['state']}` | "
            f"{', '.join(f'`{item}`' for item in domain['raw_inputs_changed']) or 'none'} | "
            f"{', '.join(f'`{item}`' for item in domain['targets'])} |"
        )
    lines.extend(
        [
            "",
            "## Temporal State Model",
            "",
            "Roadmap/future-enhancement content is an expectation target only. "
            "README and changelog content may be updated as actual/released state "
            "only after the ordered evidence transitions are satisfied.",
            "",
            "| Module | Current state | Execution verified by | Accepted baseline | README current eligible | CHANGELOG released eligible |",
            "|---|---|---|---:|---:|---:|",
        ]
    )
    for name, transition in report["temporal_transitions"]["modules"].items():
        lines.append(
            f"| `{name}` | `{transition['current_state']}` | "
            f"{', '.join(f'`{item}`' for item in transition['execution_verified_by']) or 'none'} | "
            f"`{str(transition['accepted_from_prior_baseline']).lower()}` | "
            f"`{str(transition['readme_changelog_eligibility']['readme_current_state']).lower()}` | "
            f"`{str(transition['readme_changelog_eligibility']['changelog_released_state']).lower()}` |"
        )
    lines.extend(
        [
            "",
            "## Module Inventory",
            "",
            "| Module | Source path | Source files | Source state | Registration state | Execution | Coverage | Acceptance / sign-off | Confidence | Implementation nonblank lines | Header/implementation files | CMake refs (candidate) | Test sources / CMake candidates | Benchmark sources / CMake candidates | Markers | Empty bodies | Include anchors |",
            "|---|---|---:|---|---|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|",
        ]
    )
    for module in report["modules"]:
        evidence_states = module["evidence_states"]
        lines.append(
            f"| `{module['name']}` | `src|include/{module['name']}/` | "
            f"{module['source_file_count']} | "
            f"`{module['implementation_state']}` | "
            f"`{evidence_states['registration']}` | "
            f"`{evidence_states['execution']}` | "
            f"`{evidence_states['coverage']}` | "
            f"`{evidence_states['acceptance']}` / "
            f"`{evidence_states['human_signoff']}` | "
            f"`{module['confidence']['overall']}` | "
            f"{module['implementation_nonblank_lines']} | "
            f"{module['header_or_template_file_count']}/{module['implementation_file_count']} | "
            f"{module['cmake_reference_candidate_count']} | "
            f"{module['test_sources']['count']} / {len(module['test_sources']['cmake_registration_candidates'])} | "
            f"{module['benchmark_sources']['count']} / {len(module['benchmark_sources']['cmake_registration_candidates'])} | "
            f"{module['marker_count']} | {module['empty_body_candidate_count']} | "
            f"{module['provider_consumer_anchor_count']} |"
        )
    lines.extend(
        [
            "",
            "## Module Evidence Identity",
            "",
            "Each module below inherits the exact branch, source SHA, scanner version, "
            "and report fingerprint shown above. Retained evidence is listed only "
            "when the module has a matching target.",
            "",
            "| Module | Baseline source SHA | Baseline module fingerprint | Current module fingerprint | Delta | Changed files | Test run | Benchmark run | Coverage run | Confidence (overall/source/registration/execution/coverage) |",
            "|---|---|---|---|---|---|---|---|---|---|",
        ]
    )
    for module in report["modules"]:
        identity = module["baseline_delta_identity"]
        retained = module["provenance"]["retained_evidence"]
        evidence_run_urls = {
            domain: (
                retained[domain].get("run_url", "unavailable")
                if isinstance(retained.get(domain), dict)
                else "unavailable"
            )
            for domain in ("tests", "benchmarks", "coverage")
        }
        confidence = module["confidence"]
        confidence_values = "/".join(
            confidence[key]
            for key in (
                "overall",
                "source_inventory",
                "registration",
                "execution",
                "coverage",
            )
        )
        changed_paths = ", ".join(
            f"`{path}`" for path in identity["changed_files"]
        ) or "none"
        lines.append(
            f"| `{module['name']}` | "
            f"`{identity['baseline_source_sha'] or 'none'}` | "
            f"`{identity['baseline_module_fingerprint'] or 'none'}` | "
            f"`{identity['current_module_fingerprint']}` | "
            f"`{identity['delta_state']}` | {changed_paths} | "
            f"{evidence_run_urls['tests']} | "
            f"{evidence_run_urls['benchmarks']} | "
            f"{evidence_run_urls['coverage']} | `{confidence_values}` |"
        )
    lines.extend(
        [
            "",
            "## Evidence Limits",
            "",
            "- Marker and empty-body matches are review candidates, not proof of defects.",
            "- CMake token matches do not evaluate conditions or prove runtime wiring.",
            "- Execution and coverage are attributable only through retained exact-SHA evidence.",
            "- Untracked, ignored, generated, build-tree, vendored, and submodule contents are excluded.",
        ]
    )
    lines.extend(["", "## Marker Candidates", ""])
    markers = [
        (module["name"], marker)
        for module in report["modules"]
        for marker in module["markers"]
    ]
    if not markers:
        lines.append("No explicit `TODO|FIXME|STUB|MOCK|NOT_IMPLEMENTED` markers found.")
    else:
        for module, marker in markers[:500]:
            lines.append(
                f"- `{module}` — `{marker['file']}:{marker['line']}` "
                f"— `{marker['marker']}` — candidate only; inspect the exact source line."
            )
        if len(markers) > 500:
            lines.append(f"- Additional marker candidates omitted: {len(markers) - 500}.")
    lines.extend(["", "## Empty Function Body Candidates", ""])
    empty_candidates = [
        candidate
        for module in report["modules"]
        for candidate in module["empty_body_candidates"]
    ]
    if not empty_candidates:
        lines.append("No empty function-body candidates were identified by the static scanner.")
    else:
        for candidate in empty_candidates[:500]:
            lines.append(
                f"- `{candidate['file']}:{candidate['start_line']}-{candidate['end_line']}` "
                f"`{candidate['symbol']}` — candidate only; inspect source before classification."
            )
        if len(empty_candidates) > 500:
            lines.append(
                f"- Additional empty-body candidates omitted: {len(empty_candidates) - 500}."
            )
    lines.extend(
        [
            "",
            "## Provider/Consumer Navigation Anchors",
            "",
            "These are internal `#include` dependency candidates only; they do not prove "
            "runtime provider/consumer wiring or execution.",
        ]
    )
    anchors = [
        anchor
        for module in report["modules"]
        for anchor in module["provider_consumer_anchors"]
    ]
    if not anchors:
        lines.append("No internal include-dependency anchors were resolved.")
    else:
        for anchor in anchors[:500]:
            lines.append(
                f"- `{anchor['consumer']}:{anchor['line']}` includes "
                f"`{anchor['provider']}` — runtime wiring unverified."
            )
        if len(anchors) > 500:
            lines.append(f"- Additional include anchors omitted: {len(anchors) - 500}.")
    lines.extend(
        [
            "",
            "## Claim-Scoped Contradiction Candidates",
            "",
            "README is evaluated as current availability, CHANGELOG as historical "
            "release text, and ROADMAP/FUTURE_ENHANCEMENTS as planned target text. "
            "These candidates require human review; they do not rewrite canonical claims.",
        ]
    )
    if not report["contradiction_candidates"]:
        lines.append("No claim-scoped candidates matched inventoried source modules.")
    else:
        for candidate in report["contradiction_candidates"][:500]:
            lines.append(
                f"- `{candidate['path']}:{candidate['line']}` — module "
                f"`{candidate['module']}` — scope `{candidate['claim_scope']}` — "
                f"`{candidate['candidate_classification']}` — "
                f"{rewrite_candidate_internal_links(candidate['claim'])}"
            )
        if len(report["contradiction_candidates"]) > 500:
            lines.append(
                f"- Additional contradiction candidates omitted: "
                f"{len(report['contradiction_candidates']) - 500}."
            )
    return "\n".join(lines) + "\n"


def write_module_artifacts(
    report: dict[str, Any],
    output_dir: Path,
) -> list[str]:
    evidence = report["execution_evidence"]["evidence"]
    written: list[str] = []

    for module in report["modules"]:
        name = module["name"]
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", name):
            continue
        directory = output_dir / name
        directory.mkdir(parents=True, exist_ok=True)
        transition = report["temporal_transitions"]["modules"][name]
        matching_execution_domains = [
            domain
            for domain in transition["matched_execution_domains"]
            if domain in {"tests", "benchmarks"}
        ]
        if not matching_execution_domains:
            global_execution_states = {
                evidence[domain]["state"]
                for domain in ("tests", "benchmarks")
            }
            if "stale" in global_execution_states:
                module_execution_state = "execution-stale"
            elif "fail" in global_execution_states:
                module_execution_state = "executed-fail"
            else:
                module_execution_state = "execution-unavailable"
        elif any(
            evidence[domain]["state"] == "fail"
            for domain in matching_execution_domains
        ):
            module_execution_state = "executed-fail"
        elif any(
            evidence[domain]["state"] == "stale"
            for domain in matching_execution_domains
        ):
            module_execution_state = "execution-stale"
        else:
            module_execution_state = "executed-pass"
        if not transition["matched_coverage"]:
            module_coverage_state = {
                "stale": "coverage-stale",
                "fail": "coverage-below-threshold",
            }.get(evidence["coverage"]["state"], "coverage-unavailable")
        elif evidence["coverage"]["state"] == "fail":
            module_coverage_state = "coverage-below-threshold"
        elif evidence["coverage"]["state"] == "stale":
            module_coverage_state = "coverage-stale"
        elif evidence["coverage"]["state"] == "pass":
            module_coverage_state = "coverage-measured"
        else:
            module_coverage_state = "coverage-unavailable"

        provenance = [
            {
                "path": record["path"],
                "source_class": "primary",
                "source_weight": 100,
                "revision_or_run": report["source_sha"],
                "locator": f"lines 1-{record['lines']}",
            }
            for record in module["files"][:500]
        ]
        source_manifest_sha256 = hashlib.sha256(
            json.dumps(
                {
                    "module": name,
                    "files": [
                        {
                            "path": record["path"],
                            "sha256": record["content_sha256"],
                        }
                        for record in module["files"]
                    ],
                },
                sort_keys=True,
                separators=(",", ":"),
            ).encode("utf-8")
        ).hexdigest()
        implementation_state = module["implementation_state"].replace("_", "-")
        registration_state = (
            "registered-static"
            if module["registration_state"] == "static_candidate"
            else "registration-unverified"
        )
        module_evidence = {
            "schema_version": 1,
            "module": name,
            "target_branch": report["target_branch"],
            "source_sha": report["source_sha"],
            "generated_at": report["generated_at"],
            "generator": {
                "name": "source-implementation-audit",
                "version": report["scanner_version"],
            },
            "baseline": {
                "source_manifest_sha256": source_manifest_sha256,
                "source_audit_fingerprint": report["previous_report_fingerprint"],
                "previous_source_sha": report.get("previous_source_sha"),
            },
            "delta": {
                "source": [
                    path
                    for path in report["delta"]["changed_files"]
                    if path.startswith(f"src/{name}/") or
                       path.startswith(f"include/{name}/")
                ],
                "documentation": [],
                "execution_evidence": report["delta"]["execution_domains_changed"],
                "contradictions": [
                    candidate
                    for candidate in report["contradiction_candidates"]
                    if candidate["module"] == name
                ],
            },
            "provenance": provenance,
            "evidence_states": {
                "implementation": implementation_state,
                "registration": registration_state,
                "execution": module_execution_state,
                "coverage": module_coverage_state,
            },
            "evidence_attribution": {
                "execution": (
                    "module-matched"
                    if matching_execution_domains
                    else "global-domain-state"
                ),
                "coverage": (
                    "module-matched"
                    if transition["matched_coverage"]
                    else "global-domain-state"
                ),
            },
            "confidence": {
                "level": "medium",
                "rationale": "Exact source inventory and static registration are available; retained execution remains separate.",
                "scope": f"Source and registration evidence for module {name}",
            },
            "evidence_limits": [
                "No claim is promoted by source presence or CMake registration.",
                "Retained exact-SHA execution and coverage evidence are required for execution claims.",
            ],
            "contradictions": [
                candidate
                for candidate in report["contradiction_candidates"]
                if candidate["module"] == name
            ],
            "human_review": {
                "state": "pending",
                "reviewer": None,
            },
            "output_routes": {
                "development_status": [
                    "audit/AUDIT.md",
                    "audit/source/",
                    "docs/operations/",
                    "src/DEVELOPER_DIARIES.md",
                ],
                "documentation": [
                    f"ai_context/developer_llm_wiki/modules/{name}/",
                    "docs/",
                    "docs/compendium/",
                ],
                "research": ["research/"],
            },
        }
        (directory / "module_evidence.json").write_text(
            json.dumps(module_evidence, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )

        summary = (
            "---\n"
            'Author: "ThemisDB Contributors"\n'
            f'Created: "{datetime.now(timezone.utc).date().isoformat()}"\n'
            f'Last Updated: "{datetime.now(timezone.utc).date().isoformat()}"\n'
            'Status: "review"\n'
            "AI_Used: true\n"
            'AI_Models: "unknown"\n'
            'AI_Contributor: "GitHub Copilot"\n'
            "Human_Review: false\n"
            'Human_Author: "ThemisDB Team"\n'
            "---\n\n"
            f"# Module Evidence: {name}\n\n"
            f"- Implementation state: `{module_evidence['evidence_states']['implementation']}`\n"
            f"- Registration state: `{module_evidence['evidence_states']['registration']}`\n"
            f"- Execution state: `{module_evidence['evidence_states']['execution']}`\n"
            f"- Coverage state: `{module_evidence['evidence_states']['coverage']}`\n"
            "- Human review: `pending`\n\n"
            "Source and static registration evidence only; no release or execution claim is promoted.\n"
        )
        (directory / "module_summary.md").write_text(summary, encoding="utf-8")

        gap_lines = [
            "---\n",
            'Author: "ThemisDB Contributors"\n',
            f'Created: "{datetime.now(timezone.utc).date().isoformat()}"\n',
            f'Last Updated: "{datetime.now(timezone.utc).date().isoformat()}"\n',
            'Status: "review"\n',
            "AI_Used: true\n",
            'AI_Models: "unknown"\n',
            'AI_Contributor: "GitHub Copilot"\n',
            "Human_Review: false\n",
            'Human_Author: "ThemisDB Team"\n',
            "---\n\n",
            f"# Gap Report: {name}\n\n",
        ]
        gap_lines.append(
            f"- Marker candidates: {module['marker_count']}\n"
        )
        gap_lines.append(
            f"- Empty function-body candidates: {module['empty_body_candidate_count']}\n"
        )
        gap_lines.append(
            f"- Provider/consumer include anchors: {module['provider_consumer_anchor_count']}\n"
        )
        if module["markers"]:
            gap_lines.append("\n## Marker candidates\n")
            gap_lines.extend(
                f"- `{item['file']}:{item['line']}`: `{item['marker']}`\n"
                for item in module["markers"][:200]
            )
        (directory / "module_gap_report.md").write_text(
            "".join(gap_lines),
            encoding="utf-8",
        )

        doxygen_evidence = {
            "schema_version": 1,
            "module": name,
            "source_sha": report["source_sha"],
            "target_branch": report["target_branch"],
            "public_headers": [
                record["path"]
                for record in module["files"]
                if record["kind"] == "header_or_template"
            ],
            "doxygen_result": "unavailable",
            "human_review": "pending",
        }
        (directory / "doxygen_evidence.json").write_text(
            json.dumps(doxygen_evidence, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        written.append(name)

    return sorted(written)


def write_wiki_aggregate_artifacts(
    report: dict[str, Any],
    module_output_dir: Path,
    aggregate_output_dir: Path,
) -> list[str]:
    aggregate_output_dir.mkdir(parents=True, exist_ok=True)
    modules = sorted(
        module_output_dir.iterdir(),
        key=lambda path: path.name,
    ) if module_output_dir.is_dir() else []
    module_names = [path.name for path in modules if path.is_dir()]

    def md_header(title: str) -> str:
        return (
            "---\n"
            'Author: "ThemisDB Contributors"\n'
            f'Created: "{datetime.now(timezone.utc).date().isoformat()}"\n'
            f'Last Updated: "{datetime.now(timezone.utc).date().isoformat()}"\n'
            'Status: "review"\n'
            "AI_Used: true\n"
            'AI_Models: "unknown"\n'
            'AI_Contributor: "GitHub Copilot"\n'
            "Human_Review: false\n"
            'Human_Author: "ThemisDB Team"\n'
            "---\n\n"
            f"# {title}\n\n"
        )

    modules_api = md_header("Developer LLM Wiki - Modules and APIs")
    modules_api += (
        "This aggregate is derived from source-audit module evidence only.\n"
        "It is not implementation or execution proof.\n\n"
        "| Module | Implementation | Registration | Execution | Coverage | Evidence |\n"
        "|---|---|---|---|---|---|\n"
    )
    module_records: list[dict[str, Any]] = []
    for name in module_names:
        evidence_path = module_output_dir / name / "module_evidence.json"
        if evidence_path.is_file():
            try:
                evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                continue
            states = evidence.get("evidence_states", {})
            module_records.append(evidence)
            modules_api += (
                f"| `{name}` | `{states.get('implementation', 'unknown')}` | "
                f"`{states.get('registration', 'unknown')}` | "
                f"`{states.get('execution', 'execution-unavailable')}` | "
                f"`{states.get('coverage', 'coverage-unavailable')}` | "
                f"`modules/{name}/module_evidence.json` |\n"
            )
    (aggregate_output_dir / "MODULES_AND_APIS.md").write_text(
        modules_api,
        encoding="utf-8",
    )

    build_ops = md_header("Developer LLM Wiki - Build, Test, CI and Operations")
    build_ops += (
        "Registration and execution are separate states. No CMake or test-source "
        "mapping is converted into an execution pass.\n\n"
    )
    for evidence in module_records:
        build_ops += (
            f"- `{evidence['module']}`: implementation="
            f"`{evidence['evidence_states']['implementation']}`, registration="
            f"`{evidence['evidence_states']['registration']}`, execution="
            f"`{evidence['evidence_states']['execution']}`\n"
        )
    (aggregate_output_dir / "BUILD_TEST_CI_AND_OPERATIONS.md").write_text(
        build_ops,
        encoding="utf-8",
    )

    index = md_header("Developer LLM Wiki - Source Audit Index")
    index += (
        "Generated module evidence and aggregate summaries are downstream review "
        "artifacts; root governance and audit SOT remain authoritative.\n\n"
    )
    for evidence in module_records:
        name = evidence["module"]
        index += f"- [`{name}`](modules/{name}/module_summary.md)\n"
    (aggregate_output_dir / "INDEX.md").write_text(index, encoding="utf-8")

    source_manifest = {
        "schema_version": 1,
        "source_sha": report["source_sha"],
        "target_branch": report["target_branch"],
        "report_fingerprint": report["report_fingerprint"],
        "human_review": "pending",
        "modules": [
            {
                "module": evidence["module"],
                "evidence_path": (
                    f"ai_context/developer_llm_wiki/modules/"
                    f"{evidence['module']}/module_evidence.json"
                ),
                "implementation": evidence["evidence_states"]["implementation"],
                "registration": evidence["evidence_states"]["registration"],
                "execution": evidence["evidence_states"]["execution"],
                "coverage": evidence["evidence_states"]["coverage"],
            }
            for evidence in module_records
        ],
    }
    (aggregate_output_dir / "SOURCE_MANIFEST.json").write_text(
        json.dumps(source_manifest, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )

    wiki_status = {
        "schema_version": 1,
        "source_sha": report["source_sha"],
        "target_branch": report["target_branch"],
        "report_fingerprint": report["report_fingerprint"],
        "baseline_mode": report["baseline_mode"],
        "human_review": "pending",
        "material_delta": report["material_delta"],
        "generated_at": report["generated_at"],
    }
    (aggregate_output_dir / "WIKI_STATUS.json").write_text(
        json.dumps(wiki_status, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )

    delta_report = md_header("Developer LLM Wiki - Delta Report")
    delta_report += (
        f"- Source SHA: `{report['source_sha']}`\n"
        f"- Report fingerprint: `{report['report_fingerprint']}`\n"
        f"- Baseline mode: `{report['baseline_mode']}`\n"
        f"- Material delta: `{str(report['material_delta']).lower()}`\n"
        f"- Changed modules: {len(report['delta']['changed_modules'])}\n"
        f"- Changed files: {len(report['delta']['changed_files'])}\n"
        "- Human review: `pending`\n"
    )
    (aggregate_output_dir / "WIKI_DELTA_REPORT.md").write_text(
        delta_report,
        encoding="utf-8",
    )

    return [
        "MODULES_AND_APIS.md",
        "BUILD_TEST_CI_AND_OPERATIONS.md",
        "INDEX.md",
        "SOURCE_MANIFEST.json",
        "WIKI_STATUS.json",
        "WIKI_DELTA_REPORT.md",
    ]


def render_issue_body(report: dict[str, Any], run_url: str, reproduction: str) -> str:
    summary = report["summary"]
    changed_modules = report["delta"]["changed_modules"] + report["delta"]["removed_modules"]
    module_preview = ", ".join(f"`{name}`" for name in changed_modules[:20]) or "none"
    changed_files = report["delta"]["changed_files"]
    changed_file_preview = ", ".join(
        f"`{path}`" for path in changed_files[:40]
    ) or "none"
    if len(changed_files) > 40:
        changed_file_preview += f", plus {len(changed_files) - 40} more"
    evidence_lines: list[str] = []
    for domain in ("tests", "benchmarks", "coverage"):
        evidence = report["execution_evidence"]["evidence"][domain]
        provenance = evidence.get("provenance") or {}
        artifacts = ", ".join(
            f"`{artifact.get('artifact_name')}`"
            for artifact in evidence.get("artifacts", [])
            if isinstance(artifact, dict) and artifact.get("artifact_name")
        ) or "unavailable"
        files = ", ".join(
            f"`{item['path']}` SHA-256 `{item['sha256']}`"
            for item in evidence.get("files", [])
            if isinstance(item, dict)
            and isinstance(item.get("path"), str)
            and isinstance(item.get("sha256"), str)
        ) or "none"
        evidence_lines.append(
            f"- **{domain}:** `{evidence['state']}`; "
            f"reason: {evidence.get('reason', 'not supplied')}; "
            f"run: {provenance.get('run_url', 'unavailable')}; "
            f"artifacts: {artifacts}; files: {files}"
        )
    baseline_summary = (
        "No approved baseline exists yet. This task must create the initial "
        "bootstrap proposal and require maintainer approval before it becomes "
        "the next baseline."
        if report["baseline_mode"] == "bootstrap"
        else (
            "The approved developer-documentation evidence snapshot no longer "
            "matches the exact `develop` revision."
        )
    )
    if len(changed_modules) > 20:
        module_preview += f", plus {len(changed_modules) - 20} more"
    return f"""{ISSUE_MARKER}
<!-- report-fingerprint: {report['report_fingerprint']} -->
<!-- agentic-developer-doc-refresh-run:{report['report_fingerprint']} -->

## Summary

{baseline_summary} Refresh the developer docs from C++ source plus
retained exact-SHA test, benchmark, and coverage evidence, and open a
**draft PR against `develop`**. Stale or unavailable execution evidence must
not be converted into a positive documentation claim.

## Scan Evidence

- Branch: `{report['target_branch']}`
- Commit: `{report['source_sha']}`
- Scanner version: `{SCANNER_VERSION}`
- Report fingerprint: `{report['report_fingerprint']}`
- Previous fingerprint: `{report['previous_report_fingerprint'] or 'none'}`
- Baseline mode: **{report['baseline_mode']}**
- Modules: **{summary['module_count']}**
- C/C++ source and public-header files: **{summary['source_file_count']}**
- Public headers: **{summary['public_header_file_count']}**
- Nonblank lines: **{summary['nonblank_line_count']}**
- Marker candidates: **{summary['marker_count']}** in {summary['modules_with_markers']} modules
- Empty function-body candidates: **{summary['empty_body_candidate_count']}**
- Internal include-dependency anchors (runtime wiring unverified): **{summary['provider_consumer_anchor_count']}**
- Claim-scoped contradiction candidates: **{summary['contradiction_candidate_count']}**
- Source-drift modules: {module_preview}
- Changed source files: **{len(report['delta']['changed_files'])}**
- Changed file paths: {changed_file_preview}
- Removed modules: **{len(report['delta']['removed_modules'])}**
- Workflow run: {run_url}
- Test evidence: **{report['execution_evidence']['evidence']['tests']['state']}**
- Benchmark evidence: **{report['execution_evidence']['evidence']['benchmarks']['state']}**
- Coverage evidence: **{report['execution_evidence']['evidence']['coverage']['state']}**
- Execution domains changed: **{", ".join(report['delta']['execution_domains_changed']) or 'none'}**
- AI-working raw input changed: **{report['delta']['raw_domains_changed'] and 'ai_working' in report['delta']['raw_domains_changed']}**
- Issues/PR metadata changed: **{report['delta']['raw_domains_changed'] and 'issues_and_prs' in report['delta']['raw_domains_changed']}**
- Canonical SOT comparison: **{report['sot_comparison']['state']}**
- Downstream refresh domains: **{", ".join(name for name, item in report['downstream_domains'].items() if item['material']) or 'none'}**

## Retained Evidence and Suppression Reasons

{chr(10).join(evidence_lines)}

## Required Output

- Update the current-status section of `audit/AUDIT.md`.
- Add dated detailed Markdown and JSON evidence under `audit/source/`.
- If this is a bootstrap run, create
  `audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.json` with
  `human_review.state=pending` and its matching `_CANDIDATE.md`;
  a maintainer must record the approving reviewer, approval time, and merged
  PR reference before promoting it to the canonical
  `audit/source/IMPLEMENTATION_AUDIT.json`.
- Manual promotion command (maintainer only):
  `python3 tools/ci/source_implementation_audit.py --promote-candidate audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.json --canonical-baseline audit/source/IMPLEMENTATION_AUDIT.json --approval-reviewer <maintainer> --approval-approved-at <ISO-8601> --approval-merged-pr <owner/repository#number>`
- Update `audit/README.md` only to point to the latest snapshot.
- Review generated per-module artifacts under
  `ai_context/developer_llm_wiki/modules/<module>/`:
  `module_summary.md`, `module_evidence.json`, `module_gap_report.md`, and
  `doxygen_evidence.json`. No module artifact implies execution or acceptance.
- Keep root `AUDIT.md` as a navigation pointer.
- Distinguish source presence, CMake registration, test/benchmark presence,
  execution evidence, coverage, acceptance, and human sign-off.
- Include `{ISSUE_MARKER}` in the PR body so the audit excludes its own
  generated issue and PR from future drift inputs.
- Treat marker hits as candidates until source/context inspection confirms a gap.
- Cite exact Actions run, artifact, file SHA-256, and source SHA for every
  test/benchmark/coverage statement.
- Suppress stale or mismatched-SHA evidence and represent unavailable evidence
  explicitly rather than reusing an older pass.
- Treat `ROADMAP.md` and `FUTURE_ENHANCEMENTS.md` as planned/target state only;
  never classify a roadmap claim as implemented.
- Model transitions in order: `planned` -> `implemented_in_source` ->
  `execution_verified` -> `accepted` -> `released_documented`.
- `README.md` and `CHANGELOG.md` may receive actual/current/released statements
  only when source and retained test/benchmark/coverage evidence support the
  transition and human acceptance has been recorded.
- Do not claim security, release, benchmark, certification, or GA readiness
  without retained execution evidence.
- Use `.github/pull_request_template.md` without omitting or reordering its
  required headings/checklists; choose an active Target Version and open the PR
  as a draft. Follow its AI-assisted PR-report instruction and use
  `.github/copilot/PR_AI_REPORT_TEMPLATE.md`.
- Keep raw `ai_working/`, issue/PR, and retained Actions inputs immutable; only
  derived developer-documentation artifacts may be proposed.
- Route deltas into development status, documentation, and research targets;
  Doxygen/docs/compendium are aggregates, not independent implementation proof.

## Reproduction

```bash
{reproduction}
```

## Acceptance Criteria / Copilot Tasks

- [ ] Audit the exact source revision and changed modules shown above; do not
  infer implementation state from developer documentation.
- [ ] Compare the source-derived state with the previous audit and classify any
  developer-documentation contradictions as downstream drift.
- [ ] Review every claim-scoped README/CHANGELOG/ROADMAP candidate with the
  documented temporal scope; README is current availability, CHANGELOG is
  historical release, and roadmap/future text is planned target state.
- [ ] Every material claim cites a source path and line/symbol or retained evidence.
- [ ] `audit/AUDIT.md` and `audit/source/` are updated without duplicate SOT content.
- [ ] Generated reports include AI provenance and pending human review.
- [ ] Focused scanner/workflow, metadata, link, and workflow-lint checks pass.
- [ ] The PR references this issue and targets `develop`.
- [ ] The PR body contains the stable source-audit marker so its issue/PR
  metadata is not fed back into a future audit.
- [ ] No workflow or PR auto-merges, approves, or promotes the change.

## Stop Conditions

Stop and leave a reportable blocker if required evidence is unavailable, a claim
would expose private content, or the agent cannot distinguish intentional
behavior from a source gap.
"""


def promote_candidate(
    candidate_path: Path,
    canonical_path: Path,
    reviewer: str,
    approved_at: str,
    merged_pr: str,
    repo_root: Path | None = None,
) -> dict[str, Any]:
    try:
        candidate = json.loads(candidate_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditError(f"cannot read audit candidate: {candidate_path}: {exc}") from exc
    if not isinstance(candidate, dict):
        raise AuditError("audit candidate root must be an object")
    if candidate.get("baseline_mode") not in {"bootstrap", "approved"}:
        raise AuditError("candidate has an unsupported baseline mode")
    if (
        candidate.get("human_review", {}).get("state")
        != "pending"
    ):
        raise AuditError("candidate must remain pending before promotion")
    if canonical_path.exists():
        previous = load_baseline(canonical_path)
        if previous is None:
            raise AuditError("canonical baseline could not be loaded")
        if (
            candidate.get("previous_report_fingerprint")
            != previous.get("report_fingerprint")
        ):
            raise AuditError(
                "candidate is not based on the current canonical baseline"
            )
    elif candidate.get("baseline_mode") != "bootstrap":
        raise AuditError(
            "non-bootstrap candidates require an existing canonical baseline"
        )
    if not reviewer.strip():
        raise AuditError("human approval reviewer is required")
    if not approved_at.strip():
        raise AuditError("human approval timestamp is required")
    if not re.fullmatch(r"[^/#\s]+/[^/#\s]+#\d+", merged_pr):
        raise AuditError("merged PR must use owner/repository#number format")

    candidate["baseline_mode"] = "approved"
    candidate["human_review"] = {
        "state": "approved",
        "reviewer": reviewer,
        "approved_at": approved_at,
        "merged_pr": merged_pr,
    }
    if repo_root is not None:
        promotion_sot = inventory_paths(
            repo_root, SOT_FILES, SOT_DIRECTORIES, SOT_PATTERNS
        )
        candidate["sot_inventory"] = promotion_sot
        try:
            promotion_sha = subprocess.run(
                ["git", "rev-parse", "HEAD"],
                cwd=repo_root,
                check=True,
                capture_output=True,
                text=True,
            ).stdout.strip().lower()
        except (OSError, subprocess.CalledProcessError) as exc:
            raise AuditError(
                f"cannot resolve promotion revision in {repo_root}: {exc}"
            ) from exc
        if not re.fullmatch(r"[0-9a-f]{40}", promotion_sha):
            raise AuditError("promotion revision is not a full lowercase SHA")
        candidate["sot_inventory"]["promotion_revision"] = promotion_sha
        candidate["report_fingerprint"] = hashlib.sha256(
            json.dumps(
                {
                    "schema_version": candidate["schema_version"],
                    "source_fingerprint": candidate["source_report_fingerprint"],
                    "execution_semantic_fingerprint": candidate[
                        "execution_evidence"
                    ]["semantic_fingerprint"],
                    "raw_inputs_fingerprint": candidate["raw_inputs"][
                        "fingerprint"
                    ],
                    "sot_fingerprint": promotion_sot["fingerprint"],
                },
                sort_keys=True,
                separators=(",", ":"),
            ).encode("utf-8")
        ).hexdigest()
    canonical_path.parent.mkdir(parents=True, exist_ok=True)
    canonical_path.write_text(
        json.dumps(candidate, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    return candidate


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path.cwd())
    parser.add_argument("--target-branch", default="develop")
    parser.add_argument("--source-sha")
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--execution-evidence", type=Path)
    parser.add_argument("--output-json", type=Path)
    parser.add_argument("--output-md", type=Path)
    parser.add_argument("--issue-body", type=Path)
    parser.add_argument("--run-url", default="local-run")
    parser.add_argument("--github-output", type=Path)
    parser.add_argument(
        "--module-output-dir",
        type=Path,
        help="Optional directory for reviewable per-module developer-wiki evidence.",
    )
    parser.add_argument(
        "--wiki-aggregate-output-dir",
        type=Path,
        help="Optional directory for downstream developer-wiki aggregate artifacts.",
    )
    parser.add_argument("--promote-candidate", type=Path)
    parser.add_argument("--canonical-baseline", type=Path)
    parser.add_argument("--approval-reviewer")
    parser.add_argument("--approval-approved-at")
    parser.add_argument("--approval-merged-pr")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    repo_root = args.repo_root.resolve()
    try:
        if args.promote_candidate:
            if not args.canonical_baseline:
                raise AuditError(
                    "--canonical-baseline is required for candidate promotion"
                )
            promote_candidate(
                args.promote_candidate,
                args.canonical_baseline,
                args.approval_reviewer or "",
                args.approval_approved_at or "",
                args.approval_merged_pr or "",
                repo_root,
            )
            print(
                f"Promoted approved audit candidate: "
                f"{args.canonical_baseline}"
            )
            return 0
        if not args.output_json or not args.output_md:
            raise AuditError(
                "--output-json and --output-md are required for source audit generation"
            )
        source_sha = resolve_source_sha(repo_root, args.source_sha)
        baseline = load_baseline(args.baseline)
        execution = (
            load_execution_evidence(args.execution_evidence)
            if args.execution_evidence
            else None
        )
        report = create_report(
            repo_root,
            args.target_branch,
            source_sha,
            baseline,
            execution,
        )
        args.output_json.parent.mkdir(parents=True, exist_ok=True)
        args.output_md.parent.mkdir(parents=True, exist_ok=True)
        args.output_json.write_text(
            json.dumps(report, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
        args.output_md.write_text(render_markdown(report), encoding="utf-8")
        if args.module_output_dir:
            written_modules = write_module_artifacts(
                report,
                args.module_output_dir.resolve(),
            )
            if args.wiki_aggregate_output_dir:
                write_wiki_aggregate_artifacts(
                    report,
                    args.module_output_dir.resolve(),
                    args.wiki_aggregate_output_dir.resolve(),
                )
            if args.github_output:
                with args.github_output.open("a", encoding="utf-8") as stream:
                    stream.write(
                        f"module_artifact_count={len(written_modules)}\n"
                    )
        if args.issue_body:
            args.issue_body.parent.mkdir(parents=True, exist_ok=True)
            reproduction = (
                "python3 tools/ci/source_implementation_audit.py "
                f"--target-branch {args.target_branch} --source-sha {source_sha} "
                "--execution-evidence /tmp/actions-evidence.json "
                "--output-json /tmp/IMPLEMENTATION_AUDIT_CANDIDATE.json "
                "--output-md /tmp/IMPLEMENTATION_AUDIT_CANDIDATE.md "
                "--issue-body /tmp/source-audit-issue.md"
            )
            if args.baseline:
                reproduction += (
                    f" --baseline {args.baseline.as_posix()}"
                )
            args.issue_body.write_text(
                render_issue_body(report, args.run_url, reproduction),
                encoding="utf-8",
            )
        if args.github_output:
            with args.github_output.open("a", encoding="utf-8") as stream:
                stream.write(f"material_delta={str(report['material_delta']).lower()}\n")
                stream.write(f"report_fingerprint={report['report_fingerprint']}\n")
                stream.write(f"source_sha={source_sha}\n")
                stream.write(f"changed_module_count={report['delta']['changed_module_count']}\n")
                stream.write(f"drifted_module_count={report['delta']['drifted_module_count']}\n")
                stream.write(f"changed_file_count={report['delta']['changed_file_count']}\n")
                stream.write(
                    f"material_domain_count={report['delta']['material_domain_count']}\n"
                )
                stream.write(
                    f"test_evidence_state={report['execution_evidence']['evidence']['tests']['state']}\n"
                )
                stream.write(
                    f"benchmark_evidence_state={report['execution_evidence']['evidence']['benchmarks']['state']}\n"
                )
                stream.write(
                    f"coverage_evidence_state={report['execution_evidence']['evidence']['coverage']['state']}\n"
                )
                stream.write(
                    f"issues_prs_evidence_state={report['execution_evidence']['evidence']['issues_and_prs']['state']}\n"
                )
                stream.write(
                    f"sot_comparison_state={report['sot_comparison']['state']}\n"
                )
                stream.write(f"baseline_mode={report['baseline_mode']}\n")
        print(
            f"Audited {report['summary']['module_count']} modules at {source_sha}; "
            f"material_delta={report['material_delta']}"
        )
    except AuditError as exc:
        print(f"source implementation audit failed: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
