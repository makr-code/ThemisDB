#!/usr/bin/env python3
"""Verify PITR atomicity by killing a worker before and after durable commit."""

from __future__ import annotations

import argparse
import queue
import shutil
import subprocess
import tempfile
import threading
from pathlib import Path


def read_lines(process: subprocess.Popen[str], output: queue.Queue[str | None]) -> None:
    assert process.stdout is not None
    for line in process.stdout:
        output.put(line.strip())
    output.put(None)


def run(worker: Path, database: Path, command: str, marker: str, expected: str) -> None:
    process = subprocess.Popen(
        [str(worker), command, str(database)],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    output: queue.Queue[str | None] = queue.Queue()
    reader = threading.Thread(
        target=read_lines, args=(process, output), daemon=True
    )
    reader.start()
    try:
        line = output.get(timeout=30)
        if line != marker:
            raise RuntimeError(f"unexpected worker marker: {line!r}")
        if process.poll() is not None:
            raise RuntimeError("worker exited before forced crash")
        process.kill()
        process.wait(timeout=15)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=15)
        reader.join(timeout=15)
    verify = subprocess.run(
        [str(worker), "verify", str(database), expected],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    if verify.returncode != 0 or verify.stdout.strip() != f"VERIFIED {expected}":
        raise RuntimeError(
            f"verification failed: {verify.stdout}{verify.stderr}"
        )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", type=Path, required=True)
    args = parser.parse_args()
    worker = args.worker.resolve()
    workspace = Path(tempfile.mkdtemp(prefix="themis-pitr-crash-"))
    try:
        for scenario, marker, expected in (
            ("restore-uncommitted", "PAUSED_BEFORE_COMMIT", "new"),
            ("restore-committed", "COMMITTED", "old"),
        ):
            database = workspace / scenario
            prepared = subprocess.run(
                [str(worker), "prepare", str(database)],
                capture_output=True,
                text=True,
                timeout=30,
                check=False,
            )
            if prepared.returncode != 0 or prepared.stdout.strip() != "PREPARED":
                raise RuntimeError(
                    f"prepare failed: {prepared.stdout}{prepared.stderr}"
                )
            run(worker, database, scenario, marker, expected)
    finally:
        shutil.rmtree(workspace, ignore_errors=True)
    print("PASS: PITR pre-commit crash and post-commit restart boundaries")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
