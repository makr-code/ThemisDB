#!/usr/bin/env python3
"""Select and run bounded deterministic smoke tests for changed parser targets."""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
TARGET_CORPORA = {
    "aql_parser": "aql",
    "http_parser": "http",
    "wire_protocol_parser": "wire_protocol",
    "postgres_importer": "importer",
}
REQUIRED_SEEDS = {
    "aql_parser": {"seed_select.aql", "seed_traversal_depth_overflow.aql"},
    "http_parser": {"seed_get.http"},
    "wire_protocol_parser": {
        "seed_invalid_magic.bin",
        "seed_oversized_length.bin",
        "seed_ping.bin",
        "seed_ping_checksum.bin",
    },
    "postgres_importer": {
        "seed_copy_row.bin",
        "seed_create_table.sql",
        "seed_full_dump.sql",
        "seed_insert_values.sql",
        "seed_utf8_copy.sql",
    },
}


def affected_targets(paths: list[str]) -> list[str]:
    """Return parser harnesses affected by repository-relative changed paths."""
    targets: set[str] = set()
    for path in paths:
        normalized = path.replace("\\", "/")
        if normalized.startswith("./"):
            normalized = normalized[2:]
        if normalized in (
            "fuzz/CMakeLists.txt",
            "CMakeLists.txt",
            "cmake/CMakeLists.txt",
            "cmake/ModularBuild.cmake",
            "tools/ci/fuzz_smoke.py",
            ".github/workflows/security-fuzzing.yml",
        ):
            targets.update(TARGET_CORPORA)
            continue
        if (
            normalized.startswith(("src/aql/", "include/aql/", "tests/aql/"))
            or normalized.startswith(("src/query/aql_parser", "include/query/aql_parser"))
            or normalized.startswith("tests/query/aql_parser")
            or normalized.startswith("fuzz/corpus/aql/")
            or normalized == "fuzz/harnesses/aql_parser_harness.cpp"
        ):
            targets.add("aql_parser")
        if (
            normalized.startswith(("src/server/http", "include/server/http", "tests/server/http"))
            or normalized.startswith(
                (
                    "src/api/http",
                    "include/api/http",
                    "tests/network/http",
                    "tests/network/test_http",
                    "tests/integration/test_http",
                )
            )
            or normalized.startswith("fuzz/corpus/http/")
            or normalized == "fuzz/harnesses/http_parser_harness.cpp"
        ):
            targets.add("http_parser")
        if (
            normalized.startswith(
                (
                    "src/network/wire_protocol",
                    "src/network/websocket_binary_frame_parser",
                    "include/network/wire_protocol",
                )
            )
            or normalized.startswith("include/themis/network/wire_protocol")
            or normalized.startswith("src/themis/wire_protocol")
            or normalized.startswith(("tests/network/test_wire_protocol", "tests/themis/test_themis_wire_protocol"))
            or normalized.startswith("fuzz/corpus/wire_protocol/")
            or normalized == "fuzz/harnesses/wire_protocol_parser_harness.cpp"
        ):
            targets.add("wire_protocol_parser")
        if (
            normalized.startswith(("src/importers/", "include/importers/", "tests/importers/"))
            or normalized.startswith("fuzz/corpus/importer/")
            or normalized == "fuzz/harnesses/postgres_importer_harness.cpp"
        ):
            targets.add("postgres_importer")
    return sorted(targets)


def run_smoke(targets: list[str]) -> int:
    log_path = ROOT / "build-fuzz" / "fuzz-smoke-results.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)

    with log_path.open("w", encoding="utf-8") as log:
        def record(message: str, *, error: bool = False) -> None:
            print(message, file=sys.stderr if error else sys.stdout)
            log.write(message + "\n")
            log.flush()

        record(f"Selected parser targets: {', '.join(targets)}")
        for target in targets:
            corpus = ROOT / "fuzz" / "corpus" / TARGET_CORPORA[target]
            binary = ROOT / "build-fuzz" / "fuzz" / "bin" / f"{target}_harness"
            if not binary.is_file():
                record(f"ERROR: selected harness missing: {binary}", error=True)
                return 1
            if not corpus.is_dir():
                record(f"ERROR: selected corpus missing: {corpus}", error=True)
                return 1
            seeds = sorted(path for path in corpus.iterdir() if path.is_file())
            missing = REQUIRED_SEEDS[target] - {seed.name for seed in seeds}
            if missing:
                record(
                    f"ERROR: required corpus seeds missing for {target}: "
                    f"{sorted(missing)}",
                    error=True,
                )
                return 1
            if not seeds:
                record(f"ERROR: empty corpus for {target}: {corpus}", error=True)
                return 1

            record(
                f"START {target}: {len(seeds)} seed(s), parser budget=300s"
            )
            deadline = time.monotonic() + 300
            for seed in seeds:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    record(
                        f"FAIL {target}: exceeded its 300-second parser budget",
                        error=True,
                    )
                    return 1
                try:
                    result = subprocess.run(
                        [str(binary), str(seed)],
                        cwd=ROOT,
                        capture_output=True,
                        text=True,
                        errors="replace",
                        timeout=remaining,
                        check=False,
                    )
                except subprocess.TimeoutExpired as exc:
                    partial_output = ""
                    for captured in (exc.stdout, exc.stderr):
                        if isinstance(captured, bytes):
                            partial_output += captured.decode(
                                "utf-8", errors="replace"
                            )
                        elif captured:
                            partial_output += captured
                    if partial_output:
                        record(f"OUTPUT before timeout {target}/{seed.name}:")
                        record(partial_output.rstrip())
                    record(
                        f"FAIL {target}/{seed.name}: timed out",
                        error=True,
                    )
                    return 1
                except OSError as exc:
                    record(
                        f"FAIL {target}/{seed.name}: unable to execute harness: "
                        f"{exc}",
                        error=True,
                    )
                    return 1
                output = result.stdout + result.stderr
                if output:
                    record(f"OUTPUT {target}/{seed.name}:")
                    record(output.rstrip())
                if result.returncode != 0:
                    record(
                        f"FAIL {target}/{seed.name}: exit {result.returncode}",
                        error=True,
                    )
                    return 1
                if (
                    "AddressSanitizer" in output
                    or "UndefinedBehaviorSanitizer" in output
                    or "runtime error:" in output
                ):
                    record(
                        f"FAIL {target}/{seed.name}: sanitizer diagnostic",
                        error=True,
                    )
                    return 1
                record(f"PASS {target}/{seed.name}")
            record(f"PASS target {target}")
        record(
            "PASS: deterministic parser smoke completed for "
            + ", ".join(targets)
        )
    return 0


def run_afl_smoke(targets: list[str], cache_dir: Path) -> int:
    """Run coverage-guided PR fuzzing and retain only successful queue inputs."""
    findings = ROOT / "build-fuzz" / "afl-findings"
    findings.mkdir(parents=True, exist_ok=True)
    for target in targets:
        binary = ROOT / "build-fuzz" / "fuzz" / "bin" / f"{target}_harness"
        corpus = ROOT / "fuzz" / "corpus" / TARGET_CORPORA[target]
        if not binary.is_file() or not corpus.is_dir():
            print(f"ERROR: missing harness or corpus for {target}", file=sys.stderr)
            return 1
        seeds = [p for p in corpus.iterdir() if p.is_file() and not p.is_symlink()]
        if REQUIRED_SEEDS[target] - {p.name for p in seeds}:
            print(f"ERROR: required corpus seeds missing for {target}", file=sys.stderr)
            return 1

        with tempfile.TemporaryDirectory(prefix="parser-fuzz-") as temporary:
            inputs = Path(temporary) / "inputs"
            inputs.mkdir()
            cached = cache_dir / target
            sources = seeds + (
                sorted(cached.iterdir())[:1000] if cached.is_dir() else []
            )
            for source in sources:
                if source.is_symlink() or not source.is_file():
                    continue
                if not 0 < source.stat().st_size <= 65536:
                    print(f"ERROR: invalid corpus input: {source}", file=sys.stderr)
                    return 1
                data = source.read_bytes()
                (inputs / hashlib.sha256(data).hexdigest()).write_bytes(data)
            if not any(inputs.iterdir()):
                print(f"ERROR: empty corpus for {target}", file=sys.stderr)
                return 1
            output = findings / target
            if output.exists():
                shutil.rmtree(output)
            command = [
                "afl-fuzz", "-V", "60", "-G", "65536", "-m", "none",
                "-i", str(inputs), "-o", str(output), "--", str(binary), "@@",
            ]
            print(f"START {target}: 60s AFL++ mutation budget", flush=True)
            try:
                with (findings / f"{target}.log").open("w", encoding="utf-8") as log:
                    result = subprocess.run(
                        command, cwd=ROOT, timeout=100, check=False,
                        stdout=log, stderr=subprocess.STDOUT,
                        env={
                            **os.environ,
                            "AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES": "1",
                            "AFL_NO_UI": "1",
                            "AFL_SKIP_CPUFREQ": "1",
                            "ASAN_OPTIONS": "abort_on_error=1:symbolize=0:detect_leaks=0",
                            "UBSAN_OPTIONS": "halt_on_error=1:abort_on_error=1:print_stacktrace=1",
                        },
                    )
            except (OSError, subprocess.TimeoutExpired) as exc:
                print(f"FAIL {target}: AFL++ execution failed: {exc}", file=sys.stderr)
                return 1
            instance = output / "default"
            for kind in ("crashes", "hangs"):
                directory = instance / kind
                if directory.is_dir() and any(
                    p.is_file() and p.name != "README.txt" for p in directory.iterdir()
                ):
                    print(f"FAIL {target}: AFL++ {kind} found", file=sys.stderr)
                    return 1
            stats = instance / "fuzzer_stats"
            if result.returncode != 0 or not stats.is_file():
                print(f"FAIL {target}: AFL++ exit {result.returncode} or missing stats", file=sys.stderr)
                return 1
            fields = {}
            for line in stats.read_text(encoding="utf-8").splitlines():
                key, separator, value = line.partition(":")
                if separator:
                    fields[key.strip()] = value.strip()
            try:
                elapsed = int(fields["last_update"]) - int(fields["start_time"])
                executions = int(fields["execs_done"])
            except (KeyError, ValueError):
                print(f"FAIL {target}: invalid AFL++ stats", file=sys.stderr)
                return 1
            if elapsed < 55 or executions < 1:
                print(f"FAIL {target}: incomplete AFL++ run", file=sys.stderr)
                return 1
            queue = instance / "queue"
            if not queue.is_dir():
                print(f"FAIL {target}: missing AFL++ queue", file=sys.stderr)
                return 1
            if cached.exists():
                shutil.rmtree(cached)
            cached.mkdir(parents=True)
            for entry in sorted(queue.iterdir())[:1000]:
                if entry.is_symlink() or not entry.is_file() or not 0 < entry.stat().st_size <= 65536:
                    continue
                data = entry.read_bytes()
                (cached / hashlib.sha256(data).hexdigest()).write_bytes(data)
            print(f"PASS {target}: {elapsed}s, {executions} executions", flush=True)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", choices=("targets", "run", "afl-pr"), required=True)
    parser.add_argument("--target", default="changed", choices=("changed", "all", *TARGET_CORPORA))
    parser.add_argument("--changed-files", nargs="*", default=[])
    parser.add_argument("--cache-dir", type=Path, default=ROOT / ".fuzz-cache")
    args = parser.parse_args()
    if args.target == "all":
        targets = list(TARGET_CORPORA)
    elif args.target == "changed":
        targets = affected_targets(args.changed_files)
    else:
        targets = [args.target]
    if args.mode == "targets":
        print("\n".join(targets))
        return 0
    if not targets:
        if args.mode == "afl-pr":
            print("ERROR: no parser target selected.", file=sys.stderr)
            return 1
        print("No parser target affected; no fuzz-smoke work required.")
        return 0
    if args.mode == "afl-pr":
        return run_afl_smoke(targets, args.cache_dir)
    return run_smoke(targets)


if __name__ == "__main__":
    raise SystemExit(main())
