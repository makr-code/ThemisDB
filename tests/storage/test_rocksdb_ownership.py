#!/usr/bin/env python3

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import tempfile
import threading
import time
from pathlib import Path


MARKER_TIMEOUT_SECONDS = 15


def start_worker(worker: str, mode: str, directory: Path) -> subprocess.Popen[str]:
    process = subprocess.Popen(
        [worker, mode, str(directory), "1"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    return process


def read_marker(
    process: subprocess.Popen[str],
    transcript: list[str],
) -> str:
    assert process.stdout is not None
    deadline = time.monotonic() + MARKER_TIMEOUT_SECONDS
    while time.monotonic() < deadline:
        line = process.stdout.readline()
        if line:
            transcript.append(line)
            line = line.strip()
            if line:
                return line
        if process.poll() is not None:
            break
        time.sleep(0.01)
    raise RuntimeError(
        f"worker did not emit a marker; exit={process.poll()}, "
        f"transcript={transcript!r}"
    )


def probe(worker: str, directory: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [worker, "rocksdb-ownership-probe", str(directory), "1"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=MARKER_TIMEOUT_SECONDS,
        check=False,
    )


def require_conflict(worker: str, directory: Path) -> None:
    result = probe(worker, directory)
    if result.returncode != 10 or "OPEN_FAILED RocksDB ownership lock" not in result.stdout:
        raise RuntimeError(
            f"cross-process ownership conflict was not proven: "
            f"code={result.returncode}, output={result.stdout!r}"
        )


def require_success(worker: str, directory: Path) -> None:
    result = probe(worker, directory)
    if result.returncode != 0 or "OPEN_OK" not in result.stdout:
        raise RuntimeError(
            f"RocksDB directory could not be reopened: "
            f"code={result.returncode}, output={result.stdout!r}"
        )


def create_directory_alias(alias: Path, target: Path) -> None:
    if os.name == "nt":
        result = subprocess.run(
            ["cmd.exe", "/c", "mklink", "/J", str(alias), str(target)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=MARKER_TIMEOUT_SECONDS,
            check=False,
        )
        if result.returncode != 0:
            raise RuntimeError(
                f"could not create RocksDB directory junction: "
                f"code={result.returncode}, output={result.stdout!r}"
            )
        return

    alias.symlink_to(target, target_is_directory=True)


def remove_directory_alias(alias: Path) -> None:
    if os.name == "nt":
        alias.rmdir()
    else:
        alias.unlink()


def exercise(worker: str, directory: Path, crash: bool) -> None:
    holder = start_worker(worker, "rocksdb-ownership-hold", directory)
    transcript: list[str] = []
    try:
        if read_marker(holder, transcript) != "OWNED":
            raise RuntimeError(f"unexpected holder marker: {transcript!r}")
        require_conflict(worker, directory)
        alias = directory.parent / f"{directory.name}-alias"
        create_directory_alias(alias, directory)
        try:
            require_conflict(worker, alias)
        finally:
            remove_directory_alias(alias)

        lock_path = directory / ".themis-rocksdb.lock"
        if not lock_path.is_file():
            raise RuntimeError("permanent RocksDB ownership lock file is missing")

        if crash:
            if holder.poll() is None:
                holder.kill()
            holder.wait(timeout=MARKER_TIMEOUT_SECONDS)
            if holder.returncode is None or holder.returncode == 0:
                raise RuntimeError("holder was not terminated abnormally")
        else:
            assert holder.stdin is not None
            holder.stdin.write("close\n")
            holder.stdin.flush()
            if read_marker(holder, transcript) != "CLOSED":
                raise RuntimeError(f"holder did not close gracefully: {transcript!r}")
            if holder.wait(timeout=MARKER_TIMEOUT_SECONDS) != 0:
                raise RuntimeError(
                    f"holder did not exit successfully: "
                    f"exit={holder.returncode}, transcript={transcript!r}"
                )

        require_success(worker, directory)
        if not lock_path.exists():
            raise RuntimeError("RocksDB ownership lock file was deleted")
    finally:
        if holder.poll() is None:
            if holder.stdin is not None:
                holder.stdin.close()
            try:
                holder.terminate()
                holder.wait(timeout=5)
            except subprocess.TimeoutExpired:
                holder.kill()
                holder.wait(timeout=5)
        if holder.stdout is not None:
            holder.stdout.close()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", required=True)
    args = parser.parse_args()
    worker = str(Path(args.worker).resolve())

    for crash in (False, True):
        root = Path(tempfile.mkdtemp(prefix="themis-rocksdb-ownership-"))
        try:
            directory = root / "db"
            directory.mkdir()
            exercise(worker, directory, crash)
        finally:
            shutil.rmtree(root, ignore_errors=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
