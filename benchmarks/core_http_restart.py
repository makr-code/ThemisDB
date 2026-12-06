#!/usr/bin/env python3
"""Explicitly opt-in, private Windows clean-restart HTTP persistence check.

Not a benchmark, crash-recovery test, fsync test or ACID proof.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import ipaddress
import json
import math
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import sys
import threading
import time
import uuid

import httpx
import psutil

HANDLER_MESSAGE = "Received shutdown signal, initiating graceful shutdown..."
COMPLETE_MESSAGE = "Shutdown complete. All data saved."
RETENTION_WORKER_START_MESSAGE = "Retention worker started (interval: 1h)"


def _retention_worker_start_evidence(stdout, stderr, generation):
    if RETENTION_WORKER_START_MESSAGE not in stdout + stderr:
        raise RuntimeError(
            "Retention worker was not confirmed started for "
            f"server generation {generation}")
    return {"retention_worker_start_message": RETENTION_WORKER_START_MESSAGE}


def _port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def _verify_listeners(process, ports):
    if not process.is_running():
        raise RuntimeError("Owned server exited")
    listeners = [connection for connection in process.net_connections("tcp")
                 if connection.status == psutil.CONN_LISTEN and connection.laddr]
    if any(not ipaddress.ip_address(item.laddr.ip).is_loopback for item in listeners):
        raise RuntimeError("Owned server has a non-loopback listener")
    if not set(ports).issubset({item.laddr.port for item in listeners}):
        return False
    return True


def _read(client, key, expected):
    response = client.get(f"/entities/{key}")
    if expected is None:
        if response.status_code != 404:
            raise RuntimeError(f"Expected HTTP 404 for owned key {key}; got {response.status_code}")
        return
    response.raise_for_status()
    try:
        payload = response.json()
        matches = (
            response.status_code == 200 and isinstance(payload, dict)
            and payload.get("key") == key
            and json.dumps(json.loads(payload["blob"]), sort_keys=True, ensure_ascii=True)
            == json.dumps(expected, sort_keys=True, ensure_ascii=True))
    except (ValueError, KeyError, TypeError):
        matches = False
    if not matches:
        raise RuntimeError(f"Exact restart readback mismatch for owned key {key}")


def _exit_proof(returncode, stdout, stderr):
    if (returncode != 0 or HANDLER_MESSAGE not in stderr
            or COMPLETE_MESSAGE not in stdout + stderr):
        raise RuntimeError("Missing signal-handler log, shutdown-complete log or normal exit 0")
    return {"exit_code": returncode, "handler_message": HANDLER_MESSAGE,
            "completion_message": COMPLETE_MESSAGE}


def _begin_open_transaction(client, operations=None):
    request = {} if operations is None else {"operations": operations}
    response = client.post("/transaction/begin", json=request)
    response.raise_for_status()
    payload = response.json()
    if (response.status_code != 200 or not isinstance(payload, dict)
            or payload.get("status") != "active"
            or type(payload.get("transaction_id")) is not int
            or payload["transaction_id"] <= 0):
        raise RuntimeError("HTTP begin did not return an active transaction ID")
    if operations is not None and payload.get("staged") != len(operations):
        raise RuntimeError("HTTP begin did not report all initial operations as staged")
    return payload["transaction_id"]


def _transaction_stats(client):
    response = client.get("/transaction/stats")
    response.raise_for_status()
    payload = response.json()
    if (not isinstance(payload, dict) or
            any(type(payload.get(key)) is not int or payload[key] < 0
                for key in ("active_count", "total_aborted", "total_committed"))):
        raise RuntimeError("HTTP transaction stats have an invalid shape")
    return payload


def _verify_http_rollback(client):
    before = _transaction_stats(client)
    transaction_id = _begin_open_transaction(client)
    if transaction_id >= (1 << 64) - 1:
        raise RuntimeError("Cannot safely form an unused transaction ID")
    unknown = client.post("/transaction/rollback", json={"transaction_id": transaction_id + 1})
    unknown_payload = unknown.json()
    if (unknown.status_code != 404 or not isinstance(unknown_payload, dict)
            or unknown_payload.get("rollback_outcome") != "not_found"):
        raise RuntimeError(f"Unexpected unknown-transaction outcome: {unknown.status_code}")
    after_unknown = _transaction_stats(client)
    if (after_unknown["active_count"] != before["active_count"] + 1
            or after_unknown["total_aborted"] != before["total_aborted"]):
        raise RuntimeError("Unknown rollback changed the active session or abort count")
    request = {"transaction_id": transaction_id}
    for expected_status, expected_outcome in ((200, "rolled_back"), (409, "already_completed")):
        response = client.post("/transaction/rollback", json=request)
        payload = response.json()
        if (response.status_code != expected_status or not isinstance(payload, dict)
                or payload.get("status") != expected_outcome
                or payload.get("rollback_outcome") != expected_outcome):
            raise RuntimeError(f"Unexpected HTTP rollback outcome: {response.status_code}")
    after = _transaction_stats(client)
    if (after["active_count"] != before["active_count"]
            or after["total_aborted"] != before["total_aborted"] + 1):
        raise RuntimeError("HTTP rollback did not publish exactly one abort")
    return {"transaction_id": transaction_id, "unknown_status": 404,
            "first_status": 200, "repeat_status": 409,
            "active_count_before": before["active_count"],
            "active_count_after": after["active_count"],
            "total_aborted_before": before["total_aborted"],
            "total_aborted_after": after["total_aborted"]}


def _verify_competing_http_decisions(client):
    before = _transaction_stats(client)
    transaction_id = _begin_open_transaction(client)
    barrier = threading.Barrier(2, timeout=10)

    def decide(operation):
        barrier.wait()
        return client.post(f"/transaction/{operation}", json={"transaction_id": transaction_id})

    with ThreadPoolExecutor(max_workers=2) as executor:
        commit = executor.submit(decide, "commit")
        rollback = executor.submit(decide, "rollback")
        commit_response, rollback_response = commit.result(), rollback.result()
    commit_body, rollback_body = commit_response.json(), rollback_response.json()
    if not isinstance(commit_body, dict) or not isinstance(rollback_body, dict):
        raise RuntimeError("Invalid competing-decision response")
    committed = (commit_response.status_code == 200 and commit_body.get("status") == "committed"
                 and rollback_response.status_code == 409
                 and rollback_body.get("rollback_outcome") in
                 ("competing_decision", "already_completed"))
    rolled_back = (rollback_response.status_code == 200
                   and rollback_body.get("rollback_outcome") == "rolled_back"
                   and commit_response.status_code == 500 and commit_body.get("status") == "failed")
    if committed == rolled_back:
        raise RuntimeError("Competing HTTP decisions did not produce exactly one winner")
    after = _transaction_stats(client)
    if (after["active_count"] != before["active_count"]
            or after["total_committed"] != before["total_committed"] + int(committed)
            or after["total_aborted"] != before["total_aborted"] + int(rolled_back)):
        raise RuntimeError("Competing HTTP decisions published inconsistent counters")
    return {"transaction_id": transaction_id, "commit_status": commit_response.status_code,
            "rollback_status": rollback_response.status_code,
            "rollback_outcome": rollback_body.get("rollback_outcome"),
            "winner": "commit" if committed else "rollback",
            "committed_before": before["total_committed"],
            "committed_after": after["total_committed"],
            "aborted_before": before["total_aborted"],
            "aborted_after": after["total_aborted"]}


def _force_stop_owned(process, executable, created):
    observed = psutil.Process(process.pid)
    if (created is None or observed.create_time() != created
            or observed.ppid() != os.getpid()
            or Path(observed.exe()).resolve() != Path(executable).resolve()):
        raise RuntimeError("Owned-process identity mismatch; refusing forced cleanup")
    subprocess.run(
        [str(Path(os.environ["SYSTEMROOT"]) / "System32" / "WindowsPowerShell" /
             "v1.0" / "powershell.exe"), "-NoProfile", "-NonInteractive",
         "-Command", f"Stop-Process -Id {process.pid} -ErrorAction Stop"],
        check=True, stdin=subprocess.DEVNULL, capture_output=True)


class _OwnedServer:
    def __init__(self, directory, executable, config, environment, ports, token,
                 startup_timeout, shutdown_timeout, enable_retention_worker=False):
        self.directory, self.executable, self.config = directory, executable, config
        self.environment, self.ports, self.token = environment, ports, token
        self.startup_timeout, self.shutdown_timeout = startup_timeout, shutdown_timeout
        self.enable_retention_worker = enable_retention_worker
        self.process = None
        self.created = None
        self.streams = []
        self.index = 0

    def start(self):
        if self.process is not None and self.process.poll() is None:
            raise RuntimeError("Previous owned server is still running")
        self.index += 1
        self.stdout = self.directory / f"server-{self.index}.stdout.log"
        self.stderr = self.directory / f"server-{self.index}.stderr.log"
        self.streams = [self.stdout.open("wb"), self.stderr.open("wb")]
        self.created = None
        self.process = subprocess.Popen(
            [str(self.executable), "--config", str(self.config),
             "--server-profile", "minimal", "--host", "127.0.0.1",
             "--port", str(self.ports[0]), "--threads", "2"],
            cwd=self.directory, env=self.environment, stdin=subprocess.DEVNULL,
            stdout=self.streams[0], stderr=self.streams[1],
            creationflags=subprocess.CREATE_NEW_CONSOLE,
        )
        observed = psutil.Process(self.process.pid)
        self.created = observed.create_time()
        deadline = time.monotonic() + self.startup_timeout
        with httpx.Client(base_url=f"http://127.0.0.1:{self.ports[0]}",
                          trust_env=False, timeout=2) as client:
            while time.monotonic() < deadline:
                if self.process.poll() is not None:
                    raise RuntimeError(f"Owned server exited at startup: {self.process.returncode}")
                if _verify_listeners(observed, self.ports[:2]):
                    try:
                        if client.get("/health").status_code == 200:
                            statuses = [client.get("/config").status_code,
                                        client.get("/config", headers={
                                            "Authorization": f"Bearer {self.token}"
                                        }).status_code]
                            if statuses != [401, 200]:
                                raise RuntimeError("Temporary authentication preflight failed")
                            proof = {"pid": self.process.pid,
                                     "created": self.created,
                                     "auth_http_statuses": statuses}
                            if self.enable_retention_worker:
                                proof.update(_retention_worker_start_evidence(
                                    self.stdout.read_text(errors="replace"),
                                    self.stderr.read_text(errors="replace"),
                                    self.index))
                            return proof
                    except httpx.TransportError:
                        pass
                time.sleep(0.1)
        raise RuntimeError("Owned server readiness timeout")

    def stop(self):
        if self.process is None or self.process.poll() is not None:
            raise RuntimeError("Owned server exited before controlled stop")
        helper = subprocess.Popen(
            [sys.executable, str(Path(__file__).with_name("windows_private_console.py")),
             str(self.process.pid), str(os.getpid()),
             str(psutil.Process(self.process.pid).create_time()), str(self.executable)],
            cwd=self.directory, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, creationflags=subprocess.DETACHED_PROCESS,
        )
        try:
            helper_created = psutil.Process(helper.pid).create_time()
        except psutil.NoSuchProcess:
            helper_created = None
        try:
            output, error = helper.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            _force_stop_owned(helper, sys.executable, helper_created)
            helper.communicate()
            raise RuntimeError("Owned console helper timed out; restart forbidden") from None
        if helper.returncode != 0:
            raise RuntimeError(f"Console helper refused stop: {output.decode(errors='replace')}"
                               f" {error.decode(errors='replace')}")
        evidence = json.loads(output)
        expected = {self.process.pid, helper.pid}
        snapshots = evidence.get("members_before", [])
        if (evidence.get("event_sent") is not True
                or evidence.get("server_pid") != self.process.pid
                or evidence.get("helper_pid") != helper.pid or len(snapshots) != 3
                or any(len(members) != 2 or set(members) != expected for members in snapshots)):
            raise RuntimeError("Console helper returned incomplete isolation evidence")
        try:
            code = self.process.wait(timeout=self.shutdown_timeout)
        except subprocess.TimeoutExpired:
            raise RuntimeError("Owned server did not exit cleanly before deadline; restart forbidden") from None
        self._close_streams()
        proof = _exit_proof(code, self.stdout.read_text(errors="replace"),
                            self.stderr.read_text(errors="replace"))
        proof["console"] = evidence
        return proof

    def _close_streams(self):
        for stream in self.streams:
            stream.close()
        self.streams = []

    def dispose(self):
        # Failure cleanup only, NEVER a restart boundary.
        forced = False
        try:
            if self.process is not None and self.process.poll() is None:
                forced = True
                _force_stop_owned(self.process, self.executable, self.created)
                self.process.wait(timeout=15)
        finally:
            self._close_streams()
        return forced


def run_check(source, scratch_parent, *, allow_private_windows_restart=False,
              startup_timeout=60, shutdown_timeout=65,
              active_transaction_at_first_stop=False,
              enable_retention_worker=False):
    if not allow_private_windows_restart:
        raise ValueError("Explicit --allow-private-windows-restart opt-in is required")
    if sys.platform != "win32":
        raise RuntimeError("This check is Windows-only; no Linux stop/restart contract is implemented")
    for timeout in (startup_timeout, shutdown_timeout):
        if (isinstance(timeout, bool) or not isinstance(timeout, (int, float))
                or not math.isfinite(timeout) or timeout <= 0):
            raise ValueError("Timeouts must be finite and positive")
    source = Path(source).resolve(strict=True)
    scratch_parent = Path(scratch_parent).resolve(strict=True)
    if not source.is_file() or source.suffix.lower() != ".exe" or not scratch_parent.is_dir():
        raise ValueError("An existing server executable and scratch parent directory are required")
    run_id = uuid.uuid4().hex
    directory = scratch_parent / f"themis-private-restart-{run_id}"
    directory.mkdir()
    owned = None
    try:
        # The server also opens ../logs relative to its working directory.
        # Nest the runtime so both that path and cwd-relative data stay inside
        # our exclusive container, never in the caller's scratch parent.
        runtime = directory / "runtime"
        runtime.mkdir()
        executable = runtime / "themis_server.exe"
        inputs = [source, *source.parent.glob("*.dll")]
        identities = {item: (item.stat().st_size, item.stat().st_mtime_ns) for item in inputs}
        shutil.copy2(source, executable)
        for dll in inputs[1:]:
            shutil.copy2(dll, runtime / dll.name)
        if any((item.stat().st_size, item.stat().st_mtime_ns) != identity
               for item, identity in identities.items()):
            raise RuntimeError("Source executable/DLL changed during copy; refusing mixed runtime")
        ports = []
        while len(ports) < 3:
            candidate = _port()
            if candidate not in ports:
                ports.append(candidate)
        token = secrets.token_urlsafe(32)
        policy = directory / "policies.json"
        policy.write_text(json.dumps([{
            "id": "private-restart-admin",
            "subjects": ["admin"],
            "actions": ["read", "write", "delete"],
            "resources": [f"collection:restart_{run_id}"],
            "effect": "allow",
        }]), encoding="utf-8")
        # Do not inherit caller Themis, proxy, auth, sharding, or path settings.
        environment = {name: value for name, value in os.environ.items()
                       if name.upper() in {"SYSTEMROOT", "WINDIR", "SYSTEMDRIVE",
                                           "COMSPEC", "PROCESSOR_ARCHITECTURE",
                                           "NUMBER_OF_PROCESSORS"}}
        for name in ("USERPROFILE", "HOME", "APPDATA", "LOCALAPPDATA", "PROGRAMDATA",
                     "TEMP", "TMP"):
            environment[name] = str(directory)
        environment.update(
            THEMIS_TOKEN_ADMIN=token, THEMIS_HEALTH_BIND_ADDRESS="127.0.0.1",
            THEMIS_HEALTH_PORT=str(ports[1]), THEMIS_WAL_GRPC_HOST="127.0.0.1",
            THEMIS_WAL_GRPC_PORT=str(ports[2]), THEMIS_RATE_LIMIT_PER_MINUTE="100000",
            THEMIS_WAL_GRPC_ALLOW_INSECURE="false",
            THEMIS_TOKEN_ADMIN_TENANT=run_id, THEMIS_ENTITY_TENANT_ID=run_id,
            THEMIS_POLICIES_PATH=str(policy),
        )
        config = directory / "server.json"
        config_data = {
            "storage": {"rocksdb_path": str(runtime / "db"),
                        "memtable_size_mb": 64, "block_cache_size_mb": 64},
            "server": {"host": "127.0.0.1", "port": ports[0], "worker_threads": 2},
        }
        if enable_retention_worker:
            retention_policies = directory / "retention-policies.yaml"
            retention_policies.write_text("policies: []\n", encoding="utf-8")
            config_data["features"] = {"retention": {
                "enabled": True,
                "interval_hours": 1,
                "policies_path": str(retention_policies),
            }}
        config.write_text(json.dumps(config_data), encoding="utf-8")
        report = {
            "check": "core-http-private-windows-clean-restart",
            "run_id": run_id, "server_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
            "source_executable": str(source), "source_mtime_ns": identities[source][1],
            "binary_provenance": "Caller-supplied binary; this check does not build it "
                                 "or establish source-revision provenance",
            "platform": sys.getwindowsversion().platform_version,
            "http_port": ports[0], "health_port": ports[1],
            "startup_timeout_seconds": startup_timeout,
            "shutdown_timeout_seconds": shutdown_timeout,
            "retention_worker_enabled": enable_retention_worker,
            "limits": "Clean process restart only; no crash, power-loss, fsync, ACID or performance claim",
            "console_isolation": "Private console with checked membership snapshots; "
                                 "not a security boundary against concurrent hostile AttachConsole",
        }
        owned = _OwnedServer(runtime, executable, config, environment, ports, token,
                             startup_timeout, shutdown_timeout, enable_retention_worker)
        report["first_start"] = owned.start()
        values = {f"restart_{run_id}:record": {"run": run_id, "count": 17,
                                             "text": "Persistenz \u00fcber Neustart", "ok": True},
                  f"restart_{run_id}:sentinel": {"run": run_id, "sentinel": True}}
        with httpx.Client(base_url=f"http://127.0.0.1:{ports[0]}",
                          headers={"Authorization": f"Bearer {token}"},
                          trust_env=False, timeout=10) as client:
            for key, value in values.items():
                _read(client, key, None)
                response = client.put(f"/entities/{key}", json={"blob": json.dumps(value)})
                response.raise_for_status()
                _read(client, key, value)
            if active_transaction_at_first_stop:
                report["http_rollback_probe"] = _verify_http_rollback(client)
                report["http_competing_decisions"] = _verify_competing_http_decisions(client)
                staged_key = f"restart_{run_id}:must_rollback"
                report["active_staged_transaction_id"] = _begin_open_transaction(
                    client, [{"type": "put", "table": "users", "key": staged_key,
                              "data": {"run": run_id, "must_not_persist": True}}])
                report["active_staged_key"] = staged_key
                _read(client, staged_key, None)
                report["active_count_before_stop"] = _transaction_stats(client)["active_count"]
                if report["active_count_before_stop"] != 1:
                    raise RuntimeError("Expected one active transaction before shutdown")
            report["first_stop"] = owned.stop()
            if enable_retention_worker:
                report["first_stop"]["retention_worker_clean_stop"] = True
            # No restart unless stop returned handler + completion + exit-0 proof.
            report["second_start"] = owned.start()
            if active_transaction_at_first_stop:
                report["active_count_after_restart"] = _transaction_stats(client)["active_count"]
                if report["active_count_after_restart"] != 0:
                    raise RuntimeError("Unexpected active transaction after restart")
                _read(client, report["active_staged_key"], None)
                report["staged_entity_absent_after_restart"] = True
            for key, value in values.items():
                _read(client, key, value)
            report["restart_readback"] = True
            record, sentinel = values
            client.delete(f"/entities/{record}").raise_for_status()
            _read(client, record, None)
            _read(client, sentinel, values[sentinel])
            client.delete(f"/entities/{sentinel}").raise_for_status()
            _read(client, sentinel, None)
            report["owned_keys_deleted_and_absent"] = list(values)
            report["second_stop"] = owned.stop()
            if enable_retention_worker:
                report["second_stop"]["retention_worker_clean_stop"] = True
        report["success"] = True
    finally:
        # Remove private data only after every owned process has exited.
        if owned is not None:
            if owned.dispose() is True:
                print(f"Failure cleanup terminated only owned server PID {owned.process.pid}; "
                      "this is NOT a clean restart result.", file=sys.stderr)
        shutil.rmtree(directory)
    report["private_directory_removed"] = True
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--allow-private-windows-restart", action="store_true",
                        help="Consent to two private server launches and console-scoped Ctrl+C")
    parser.add_argument("--server-exe", required=True, type=Path)
    parser.add_argument("--scratch-parent", type=Path, default=Path.cwd())
    parser.add_argument("--output", required=True, type=Path, help="New success-report path")
    parser.add_argument("--active-transaction-at-first-stop", action="store_true",
                        help="Probe rollback/competing decisions and leave an empty HTTP transaction open")
    parser.add_argument("--enable-retention-worker", action="store_true",
                        help="Start the real retention worker with one-hour interval and no policies")
    arguments = parser.parse_args(argv)
    # Reserve the report before starting a process; never overwrite another run.
    try:
        with arguments.output.open("x", encoding="utf-8") as output:
            try:
                report = run_check(
                    arguments.server_exe, arguments.scratch_parent,
                    allow_private_windows_restart=arguments.allow_private_windows_restart,
                    active_transaction_at_first_stop=arguments.active_transaction_at_first_stop,
                    enable_retention_worker=arguments.enable_retention_worker)
                json.dump(report, output, indent=2)
                output.write("\n")
            except BaseException:
                output.close()
                arguments.output.unlink()
                raise
    except (OSError, ValueError, RuntimeError, httpx.HTTPError, psutil.Error) as exc:
        print(f"Restart check FAILED (no success report): {exc}", file=sys.stderr)
        return 1
    print("Verified private clean restart, exact HTTP readback and owned-data cleanup.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
