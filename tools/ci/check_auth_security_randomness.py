#!/usr/bin/env python3
"""Reject non-cryptographic random generators in auth and security production code."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


_NON_CODE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/',
    re.DOTALL,
)
_WEAK_PRNG = re.compile(
    r"\bstd\s*::\s*(?:"
    r"mt19937(?:_64)?|random_device|default_random_engine|minstd_rand0?|"
    r"ranlux(?:24|48)?(?:_base)?|knuth_b"
    r")\b|\b(?:std\s*::\s*)?(?:"
    r"rand|rand_r|srand|random|random_r|srandom|srandom_r|"
    r"drand48|erand48|lrand48|nrand48|mrand48|jrand48|srand48|seed48|lcong48"
    r")\s*\("
)
_SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}


def _blank_non_code(match: re.Match[str]) -> str:
    return "".join("\n" if character == "\n" else " " for character in match.group())


def find_weak_prng_calls(source: str) -> list[tuple[int, str]]:
    """Return line numbers and tokens for non-cryptographic RNG APIs in C++ code."""
    code = _NON_CODE.sub(_blank_non_code, source)
    return [
        (code.count("\n", 0, match.start()) + 1, match.group().strip())
        for match in _WEAK_PRNG.finditer(code)
    ]


def scan_source_tree(root: Path) -> list[tuple[Path, int, str]]:
    """Scan C++ implementation and interface files owned by auth and security."""
    findings: list[tuple[Path, int, str]] = []
    module_roots = (
        root / "src" / "auth",
        root / "src" / "security",
        root / "include" / "auth",
        root / "include" / "security",
    )
    for module_root in module_roots:
        if module_root.is_dir():
            for path in sorted(module_root.rglob("*")):
                if path.is_file() and path.suffix in _SOURCE_SUFFIXES:
                    try:
                        source = path.read_text(encoding="utf-8")
                    except (OSError, UnicodeError) as error:
                        raise RuntimeError(f"unable to read {path}: {error}") from error
                    findings.extend(
                        (path, line, token)
                        for line, token in find_weak_prng_calls(source)
                    )
    return findings


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="repository root (defaults to the root containing this script)",
    )
    args = parser.parse_args()

    try:
        findings = scan_source_tree(args.root.resolve())
    except RuntimeError as error:
        print(error, file=sys.stderr)
        return 2
    for path, line, token in findings:
        print(f"{path}:{line}: forbidden non-cryptographic RNG API: {token}")
    if findings:
        return 1
    print("Auth/security production sources contain no forbidden PRNG APIs.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
