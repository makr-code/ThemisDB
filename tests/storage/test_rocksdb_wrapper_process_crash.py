#!/usr/bin/env python3
"""Kill RocksDBWrapper writers after synchronous acknowledgements and reopen."""

from __future__ import annotations

import argparse
import hashlib
import json
import queue
import shutil
import subprocess
import tempfile
import threading
from dataclasses import asdict, dataclass
from pathlib import Path


APIS = ("direct", "transaction", "batch", "batch-with-index")


@dataclass
class Result:
    api: str
    iteration: int
    acknowledged_values: int
    recovered_values: int


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_lines(process: subprocess.Popen[str], output: queue.Queue[str | None]) -> None:
    assert process.stdout is not None
    for line in process.stdout:
        output.put(line.rstrip("\r\n"))
    output.put(None)


def wait_for_line(
    process: subprocess.Popen[str], output: queue.Queue[str | None], prefix: str
) -> str:
    while True:
        try:
            line = output.get(timeout=30)
        except queue.Empty as exc:
            raise RuntimeError(f"worker timed out waiting for {prefix}") from exc
        if line is None:
            raise RuntimeError(
                f"worker exited before {prefix}; return code={process.wait(timeout=15)}"
            )
        if line.startswith(prefix):
            return line
        if line.startswith(("WRITER_", "COMMIT_", "RECOVERY_", "UNACKNOWLEDGED_")):
            raise RuntimeError(f"worker failed: {line}")


def run_case(worker: Path, workspace: Path, api: str, iteration: int) -> Result:
    database = workspace / api
    acknowledged = (iteration - 1) % 4 + 1
    process = subprocess.Popen(
        [str(worker), "write", api, str(database), str(acknowledged)],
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
    transcript: list[str] = []
    try:
        ready = wait_for_line(process, output, "READY ")
        transcript.append(ready)
        if ready != f"READY {api} SynchronousWal":
            raise RuntimeError(f"unexpected readiness classification: {ready}")
        for sequence in range(1, acknowledged + 1):
            ack = wait_for_line(process, output, f"ACK {sequence} ")
            transcript.append(ack)
            if ack != f"ACK {sequence} Committed":
                raise RuntimeError(f"unexpected synchronous outcome: {ack}")
            if sequence < acknowledged:
                assert process.stdin is not None
                process.stdin.write("continue\n")
                process.stdin.flush()

        if process.poll() is not None:
            raise RuntimeError("writer exited before forced termination")
        process.kill()
        return_code = process.wait(timeout=15)
        if return_code == 0:
            raise RuntimeError("writer exited successfully instead of being killed")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=15)
        if process.stdin is not None:
            process.stdin.close()
        reader.join(timeout=15)
        if reader.is_alive():
            raise RuntimeError("worker output reader did not stop")

    verifier = subprocess.run(
        [str(worker), "verify", api, str(database), str(acknowledged)],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    if verifier.returncode != 0:
        raise RuntimeError(
            f"{api} recovery failed (exit={verifier.returncode}): "
            f"{verifier.stdout}{verifier.stderr}"
        )
    expected = f"VERIFIED {api} {acknowledged}"
    if verifier.stdout.strip() != expected:
        raise RuntimeError(f"unexpected verifier output: {verifier.stdout.strip()}")
    return Result(api, iteration, acknowledged, acknowledged)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", type=Path, required=True)
    parser.add_argument("--iterations", type=int, default=4)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.iterations < 1:
        parser.error("--iterations must be positive")
    worker = args.worker.resolve()
    if not worker.is_file():
        parser.error(f"worker executable does not exist: {worker}")

    results: list[Result] = []
    temporary = Path(tempfile.mkdtemp(prefix="rocksdb-wrapper-crash-"))
    try:
        worker_hash = sha256(worker)
        for iteration in range(1, args.iterations + 1):
            iteration_dir = temporary / f"iteration-{iteration}"
            iteration_dir.mkdir()
            for api in APIS:
                results.append(run_case(worker, iteration_dir, api, iteration))
        if sha256(worker) != worker_hash:
            raise RuntimeError("worker executable changed during the crash run")
    finally:
        shutil.rmtree(temporary)

    report = {
        "status": "passed",
        "scenario": "rocksdb_wrapper_synchronous_ack_process_kill",
        "worker": str(worker),
        "worker_sha256": worker_hash,
        "results": [asdict(result) for result in results],
    }
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(
        f"PASS: {len(results)} forced process crashes; "
        f"Direct/Transaction/Batch/BatchWithIndex outcomes and recovery verified"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
