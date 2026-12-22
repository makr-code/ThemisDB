#!/usr/bin/env python3
"""Plan the smallest safe build and test scope for a Git change set."""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable


DEFAULT_BUILD_DIR = Path(r"F:\CopilotSessionBuilds\ThemisDB")
CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".ipp", ".tpp"}
AGGREGATE_TARGETS = {"themis_tests", "themis_tests_critical"}
TARGET_PATTERN = re.compile(
    r"(?:^|[/\\])CMakeFiles[/\\]([^/\\]+)\.dir(?:[/\\]|$)"
)
RELEASE_GATE_PREFIXES = (
    "CMakeLists.txt",
    "CMakePresets.json",
    "cmake/",
    "vcpkg.json",
    "vcpkg-configuration.json",
)


@dataclass(frozen=True)
class ScopePlan:
    changed_paths: list[str]
    modules: list[str]
    build_targets: list[str]
    ctest_names: list[str]
    documentation_checks: list[str]
    requires_configure: bool
    release_gate_required: bool
    warnings: list[str]


def run(command: list[str], cwd: Path) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        command,
        cwd=cwd,
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"{' '.join(command)} failed: {detail}")
    return result


def git_changed_paths(repository_root: Path, base: str | None) -> list[str]:
    if base:
        result = run(
            ["git", "diff", "--name-only", "--diff-filter=ACMRTUXB", "-z", f"{base}...HEAD"],
            repository_root,
        )
    else:
        result = run(
            [
                "git",
                "status",
                "--short",
                "--untracked-files=all",
                "-z",
            ],
            repository_root,
        )
        parsed: list[str] = []
        for record in result.stdout.split("\0"):
            if not record:
                continue
            status = record[:2]
            path = record[3:]
            if " -> " in path:
                path = path.rsplit(" -> ", 1)[1]
            if status.strip():
                parsed.append(path)
        return sorted(set(path.replace("\\", "/") for path in parsed))

    return sorted(
        set(path.replace("\\", "/") for path in result.stdout.split("\0") if path)
    )


def module_for(path: str) -> str | None:
    parts = Path(path).parts
    if len(parts) >= 2 and parts[0] in {"src", "include", "tests", "benchmarks"}:
        if Path(parts[1]).suffix:
            return None
        return parts[1]
    return None


def normalized(path: str | Path, repository_root: Path) -> str:
    candidate = Path(path)
    if not candidate.is_absolute():
        candidate = repository_root / candidate
    return os.path.normcase(os.path.realpath(candidate))


def targets_from_compilation_database(
    compile_commands: Path, repository_root: Path, changed_paths: Iterable[str]
) -> dict[str, set[str]]:
    if not compile_commands.is_file():
        return {}
    entries = json.loads(compile_commands.read_text(encoding="utf-8"))
    if not isinstance(entries, list):
        raise ValueError(f"{compile_commands} must contain a JSON array")

    wanted = {
        normalized(path, repository_root)
        for path in changed_paths
        if Path(path).suffix.lower() in CPP_SUFFIXES
    }
    targets: dict[str, set[str]] = {}
    for entry in entries:
        source = entry.get("file")
        if not isinstance(source, str):
            continue
        directory = Path(entry.get("directory", repository_root))
        source_path = Path(source)
        if not source_path.is_absolute():
            source_path = directory / source_path
        source_key = normalized(source_path, repository_root)
        if source_key not in wanted:
            continue
        command = str(entry.get("command", ""))
        output = str(entry.get("output", ""))
        match = TARGET_PATTERN.search(output) or TARGET_PATTERN.search(command)
        if match:
            targets.setdefault(source_key, set()).add(match.group(1))
    return targets


def available_targets(build_dir: Path) -> set[str]:
    if not (build_dir / "build.ninja").is_file():
        return set()
    result = run(["ninja", "-C", str(build_dir), "-t", "targets", "all"], build_dir)
    return {
        line.split(":", 1)[0].strip()
        for line in result.stdout.splitlines()
        if ":" in line and " " not in line.split(":", 1)[0].strip()
    }


def ctest_inventory(build_dir: Path) -> list[dict[str, object]]:
    if not (build_dir / "CTestTestfile.cmake").is_file():
        return []
    result = run(
        ["ctest", "--test-dir", str(build_dir), "--show-only=json-v1"],
        build_dir,
    )
    payload = json.loads(result.stdout)
    tests = payload.get("tests", [])
    if not isinstance(tests, list):
        raise ValueError("CTest inventory does not contain a tests array")
    return tests


def ctest_target(test: dict[str, object]) -> str | None:
    command = test.get("command")
    if not isinstance(command, list):
        return None
    for index, argument in enumerate(command):
        if str(argument).startswith("-DTARGET_NAME="):
            return str(argument).split("=", 1)[1]
        if argument == "-DTARGET_NAME" and index + 1 < len(command):
            return str(command[index + 1])
    return None


def ctest_labels(test: dict[str, object]) -> set[str]:
    labels: set[str] = set()
    for item in test.get("properties", []):
        if item.get("name") != "LABELS":
            continue
        value = item.get("value", [])
        if isinstance(value, list):
            labels.update(str(label) for label in value)
        elif isinstance(value, str):
            labels.add(value)
    return labels


def documentation_checks(paths: Iterable[str]) -> list[str]:
    checks: set[str] = set()
    for path in paths:
        lowered = path.lower()
        if lowered.endswith(".md"):
            checks.add("doc-metadata")
            checks.add("primary-doc-structure")
        if lowered.startswith("ai_context/developer_llm_wiki/"):
            checks.add("wiki-generated-output")
        if (
            lowered.startswith(".github/copilot")
            or lowered == ".github/copilot-instructions.md"
            or lowered.startswith("ai_context/copilot")
            or lowered == "documentation_governance.md"
            or lowered == "claude.md"
        ):
            checks.add("wiki-sync")
        if lowered.startswith("scripts/") and lowered.endswith(".py"):
            checks.add("python-syntax")
        if lowered.startswith("tools/") and lowered.endswith(".py"):
            checks.add("python-syntax")
    return sorted(checks)


def build_plan(
    repository_root: Path,
    build_dir: Path,
    paths: list[str],
    *,
    max_tests: int,
) -> ScopePlan:
    modules = sorted({module for path in paths if (module := module_for(path))})
    target_map = targets_from_compilation_database(
        build_dir / "compile_commands.json", repository_root, paths
    )
    available = available_targets(build_dir)
    build_targets = {
        target
        for targets in target_map.values()
        for target in targets
        if target not in AGGREGATE_TARGETS
    }

    inventory = ctest_inventory(build_dir)
    direct_tests: set[str] = set()
    focused_tests_by_module: set[str] = set()
    for test in inventory:
        target = ctest_target(test)
        if target and target in build_targets:
            direct_tests.add(str(test["name"]))
        labels = ctest_labels(test)
        if "kind:focused" not in labels:
            continue
        if any(f"module:{module}" in labels for module in modules):
            focused_tests_by_module.add(str(test["name"]))

    ctest_names = sorted(direct_tests)
    if not direct_tests:
        ctest_names = sorted(focused_tests_by_module)

    warnings: list[str] = []
    source_modules = sorted(
        module
        for module in modules
        if any(path.startswith((f"src/{module}/", f"include/{module}/")) for path in paths)
    )
    for module in source_modules:
        target = f"themis_{module}"
        if target in available and target not in build_targets:
            build_targets.add(target)

    missing_targets = sorted(target for target in build_targets if target not in available)
    if missing_targets:
        warnings.append(
            "configured target not available: " + ", ".join(missing_targets)
        )

    if len(ctest_names) > max_tests:
        raise ValueError(
            f"scope requires {len(ctest_names)} focused CTests; "
            f"split the change batch or raise --max-tests above {max_tests}"
        )

    changed_sources = {
        path for path in paths if Path(path).suffix.lower() in CPP_SUFFIXES
    }
    if changed_sources and not build_targets:
        warnings.append(
            "no exact build target derived; split or configure the C++ scope before validation"
        )

    requires_configure = any(
        path == "CMakeLists.txt"
        or path.startswith(("cmake/", "tests/CMakeLists.txt"))
        or path.endswith("/CMakeLists.txt")
        for path in paths
    )
    release_gate_required = requires_configure or any(
        path.startswith(RELEASE_GATE_PREFIXES) for path in paths
    )

    return ScopePlan(
        changed_paths=paths,
        modules=modules,
        build_targets=sorted(build_targets),
        ctest_names=ctest_names,
        documentation_checks=documentation_checks(paths),
        requires_configure=requires_configure,
        release_gate_required=release_gate_required,
        warnings=sorted(warnings),
    )


def parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
    )
    parser.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR)
    parser.add_argument("--base", help="Optional Git base; default is current worktree.")
    parser.add_argument("--changed-file-list", type=Path)
    parser.add_argument("--max-tests", type=int, default=20)
    parser.add_argument("--json", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = parser().parse_args(argv)
    root = args.repo_root.resolve()
    build_dir = args.build_dir.resolve()
    paths = (
        sorted(
            line.strip().replace("\\", "/")
            for line in args.changed_file_list.read_text(encoding="utf-8").splitlines()
            if line.strip()
        )
        if args.changed_file_list
        else git_changed_paths(root, args.base)
    )
    if not paths:
        plan = ScopePlan([], [], [], [], [], False, False, ["no changed paths"])
    else:
        plan = build_plan(root, build_dir, paths, max_tests=args.max_tests)

    if args.json:
        print(json.dumps(asdict(plan), indent=2))
    else:
        print("Changed paths:", len(plan.changed_paths))
        print("Modules:", ", ".join(plan.modules) or "<none>")
        print("Build targets:", ", ".join(plan.build_targets) or "<none>")
        print("Focused CTests:", ", ".join(plan.ctest_names) or "<none>")
        print("Documentation checks:", ", ".join(plan.documentation_checks) or "<none>")
        print("Configure required:", str(plan.requires_configure).lower())
        print("Release gate required:", str(plan.release_gate_required).lower())
        for warning in plan.warnings:
            print(f"WARNING: {warning}", file=sys.stderr)
    return 0 if not plan.warnings else 2


if __name__ == "__main__":
    raise SystemExit(main())
