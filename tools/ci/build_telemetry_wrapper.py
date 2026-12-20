#!/usr/bin/env python3
"""Execute a build command and emit bounded GitHub Actions telemetry."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any


def load_real_command(command: str) -> str:
    runner_temp = os.environ.get("RUNNER_TEMP", "")
    config_path = Path(runner_temp) / "themis-build-telemetry" / "bin" / "real_commands.json"
    config = json.loads(config_path.read_text(encoding="utf-8"))
    real = config.get(command)
    if not real:
        raise SystemExit(f"build telemetry has no real command for {command}")
    return real


def cache_stats() -> dict[str, Any]:
    sccache = shutil.which("sccache")
    if not sccache:
        return {}
    result = subprocess.run(
        [sccache, "--show-stats", "--stats-format=json"],
        check=False,
        text=True,
        capture_output=True,
    )
    if result.returncode != 0:
        return {}
    try:
        payload = json.loads(result.stdout)
        stats = payload.get("stats", {})
        return {
            "requests": stats.get("compile_requests", 0),
            "hits": stats.get("cache_hits", {}).get("counts", {}).get("C/C++", 0),
            "misses": stats.get("cache_misses", {}).get("counts", {}).get("C/C++", 0),
            "cache_size": payload.get("cache_size", 0),
        }
    except (json.JSONDecodeError, AttributeError):
        return {}


def append_summary(record: dict[str, Any]) -> None:
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if not summary:
        return
    args = " ".join(record["args"])
    if len(args) > 240:
        args = args[:237] + "..."
    line = (
        f"| `{record['command']}` | {record['duration_seconds']:.3f}s | "
        f"{record['exit_code']} | `{record['working_directory']}` | `{args}` |\n"
    )
    with open(summary, "a", encoding="utf-8") as stream:
        if not Path(summary).exists() or Path(summary).stat().st_size == 0:
            stream.write("## Build telemetry\n\n")
        stream.write(
            "| Command | Duration | Exit | Directory | Arguments |\n"
            "|---|---:|---:|---|---|\n"
            if Path(summary).stat().st_size < 64
            else ""
        )
        stream.write(line)
        if record.get("cache"):
            cache = record["cache"]
            stream.write(
                f"\n- Compiler cache: {cache.get('hits', 0)} hits / "
                f"{cache.get('misses', 0)} misses, "
                f"{cache.get('requests', 0)} requests.\n"
            )


def main() -> int:
    if len(sys.argv) < 2:
        raise SystemExit("usage: build_telemetry_wrapper.py <command> [args...]")
    command = sys.argv[1]
    arguments = sys.argv[2:]
    real_command = load_real_command(command)
    started = time.monotonic()
    result = subprocess.run([real_command, *arguments], check=False)
    duration = time.monotonic() - started
    record = {
        "command": command,
        "args": arguments,
        "working_directory": str(Path.cwd()),
        "duration_seconds": round(duration, 3),
        "exit_code": result.returncode,
        "started_at_unix": round(time.time() - duration, 3),
    }
    if command == "cmake" and ("--build" in arguments):
        record["cache"] = cache_stats()

    runner_temp = Path(os.environ.get("RUNNER_TEMP", "."))
    log_path = runner_temp / "themis-build-telemetry" / "commands.jsonl"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("a", encoding="utf-8") as stream:
        stream.write(json.dumps(record, sort_keys=True) + "\n")
    append_summary(record)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
