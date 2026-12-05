#!/usr/bin/env python3
"""Cross-process WALStorage ownership and restart regressions."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time


MARKER_TIMEOUT_SECONDS = 15


def start_holder(
    worker: str, directory: Path
) -> tuple[subprocess.Popen[str], queue.Queue[str | None], threading.Thread, list[str]]:
    process = subprocess.Popen(
        [worker, "ownership-hold", str(directory), "1"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    output: queue.Queue[str | None] = queue.Queue()
    transcript: list[str] = []

    def capture_output() -> None:
        assert process.stdout is not None
        try:
            for line in process.stdout:
                line = line.rstrip("\r\n")
                transcript.append(line)
                output.put(line)
        finally:
            output.put(None)

    reader = threading.Thread(
        target=capture_output,
        name="wal-ownership-holder-output",
        daemon=True,
    )
    reader.start()
    return process, output, reader, transcript


def read_holder_marker(
    process: subprocess.Popen[str],
    output: queue.Queue[str | None],
    transcript: list[str],
    expected: str,
    timeout: float = MARKER_TIMEOUT_SECONDS,
) -> None:
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(
                f"timed out waiting for holder marker {expected!r}; "
                f"exit={process.poll()}, output={transcript!r}"
            )
        try:
            line = output.get(timeout=remaining)
        except queue.Empty as error:
            raise RuntimeError(
                f"timed out waiting for holder marker {expected!r}; "
                f"exit={process.poll()}, output={transcript!r}"
            ) from error
        if line is None:
            raise RuntimeError(
                f"holder exited before marker {expected!r}; "
                f"exit={process.poll()}, output={transcript!r}"
            )
        if line == expected:
            return
        # Static initialization may emit logger startup lines before the
        # protocol marker. They are captured as evidence, but only the bounded
        # marker wait determines readiness.


def probe(worker: str, directory: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [worker, "ownership-probe", str(directory), "1"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=15,
        check=False,
    )


def require_owned_conflict(process: subprocess.CompletedProcess[str]) -> None:
    lines = process.stdout.splitlines()
    markers = [
        line for line in lines
        if line.startswith("OPEN_FAILED cannot exclusively lock WAL directory ")
    ]
    if process.returncode != 10 or len(markers) != 1:
        raise RuntimeError(
            f"exclusive ownership conflict was not proven: "
            f"code={process.returncode}, output={process.stdout!r}"
        )


def require_open_success(process: subprocess.CompletedProcess[str]) -> None:
    markers = [
        line for line in process.stdout.splitlines() if line == "OPEN_OK"
    ]
    failure_markers = [
        line for line in process.stdout.splitlines()
        if line.startswith("OPEN_FAILED ")
    ]
    if process.returncode != 0 or markers != ["OPEN_OK"] or failure_markers:
        raise RuntimeError(
            f"open after release did not succeed: code={process.returncode}, "
            f"output={process.stdout!r}"
        )


def stop_holder_after_graceful_close(
    process: subprocess.Popen[str],
    output: queue.Queue[str | None],
    transcript: list[str],
    reader: threading.Thread,
) -> None:
    assert process.stdin is not None
    process.stdin.write("close\n")
    process.stdin.flush()
    read_holder_marker(process, output, transcript, "CLOSED")
    if process.wait(timeout=MARKER_TIMEOUT_SECONDS) != 0:
        raise RuntimeError(
            f"holder did not exit successfully after close; "
            f"exit={process.returncode}, output={transcript!r}"
        )
    reader.join(timeout=MARKER_TIMEOUT_SECONDS)
    if reader.is_alive():
        raise RuntimeError("holder output reader did not stop after child exit")


def terminate_holder(process: subprocess.Popen[str]) -> None:
    if process.poll() is None:
        process.kill()
    process.wait(timeout=MARKER_TIMEOUT_SECONDS)
    if process.returncode is None or process.returncode == 0:
        raise RuntimeError("holder was not terminated abnormally")


def exercise(worker: str, directory: Path, crash: bool) -> None:
    holder, output, reader, transcript = start_holder(worker, directory)
    try:
        read_holder_marker(holder, output, transcript, "OWNED")
        require_owned_conflict(probe(worker, directory))
        lock_path = directory / ".themis-wal.lock"
        if not lock_path.is_file():
            raise RuntimeError("permanent ownership lock file is missing")
        if crash:
            terminate_holder(holder)
            reader.join(timeout=MARKER_TIMEOUT_SECONDS)
            if reader.is_alive():
                raise RuntimeError("crashed holder output reader did not stop")
        else:
            stop_holder_after_graceful_close(
                holder, output, transcript, reader
            )
        require_open_success(probe(worker, directory))
        if not lock_path.exists():
            raise RuntimeError("ownership lock file was deleted on close")
    finally:
        if holder.poll() is None:
            # This Popen represents only the worker created by this harness.
            # Close its input, then terminate and kill this exact child if it
            # does not cooperate; never use process-name or tree-wide kills.
            if holder.stdin is not None:
                holder.stdin.close()
            try:
                holder.terminate()
                holder.wait(timeout=5)
            except subprocess.TimeoutExpired:
                holder.kill()
                holder.wait(timeout=5)
        reader.join(timeout=5)
        if holder.stdout is not None:
            holder.stdout.close()


def exercise_windows_reparse_rejection(worker: str, directory: Path) -> None:
    directory.mkdir(parents=True)
    target = directory / "lock-target"
    target.mkdir()
    lock_path = directory / ".themis-wal.lock"

    # A junction is a Windows reparse point and can be created without the
    # symbolic-link privilege or Developer Mode that std::filesystem symlinks
    # require in many CI accounts.
    created = subprocess.run(
        ["cmd.exe", "/d", "/c", "mklink", "/J", str(lock_path), str(target)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=15,
        check=False,
    )
    if created.returncode != 0 or not lock_path.exists():
        raise RuntimeError(
            f"could not create Windows junction fixture: "
            f"code={created.returncode}, output={created.stdout!r}"
        )

    rejected = probe(worker, directory)
    lines = rejected.stdout.splitlines()
    markers = [
        line for line in lines
        if line.startswith(
            "OPEN_FAILED cannot open WAL ownership lock "
        ) or line.startswith(
            "OPEN_FAILED WAL ownership lock is not a regular "
        )
    ]
    if rejected.returncode != 10 or len(markers) != 1:
        raise RuntimeError(
            f"reparse lock rejection was not proven: "
            f"code={rejected.returncode}, output={rejected.stdout!r}"
        )
    if (directory / "wal_000001.log").exists():
        raise RuntimeError("WAL segment was created while rejecting a reparse lock")
    if not lock_path.exists() or not target.exists():
        raise RuntimeError("reparse rejection modified the fixture")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", required=True)
    args = parser.parse_args()

    worker = str(Path(args.worker).resolve())
    with tempfile.TemporaryDirectory(prefix="themis-wal-ownership-") as root:
        base = Path(root)
        exercise(worker, base / "graceful", crash=False)
        exercise(worker, base / "crash", crash=True)
        if os.name == "nt":
            exercise_windows_reparse_rejection(
                worker, base / "windows-reparse"
            )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"WAL ownership test failed: {error}", file=sys.stderr)
        raise
