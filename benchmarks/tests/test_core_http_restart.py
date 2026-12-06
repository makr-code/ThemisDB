import contextlib
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import threading
import types
import unittest
from unittest.mock import Mock, patch
import uuid

import httpx

from benchmarks import core_http_restart as runner
from benchmarks.windows_private_console import _Console, _send_checked_ctrl_c


class ConsoleSafetyTests(unittest.TestCase):
    def console(self, snapshots=None):
        console = Mock()
        console.members.side_effect = snapshots or [[11, 22]] * 3
        return console

    def test_only_exact_owned_pair_permits_console_broadcast(self):
        console, identity = self.console(), Mock()
        evidence = _send_checked_ctrl_c(console, 11, 22, identity)
        self.assertTrue(evidence["event_sent"])
        self.assertEqual(len(evidence["members_before"]), 3)
        console.generate_ctrl_c.assert_called_once_with()
        console.detach.assert_called_once_with()
        self.assertEqual(identity.call_count, 2)

    def test_unexpected_or_changed_membership_never_sends(self):
        for rejected in ([11, 22, 33], [11], [22], [], [11, 11], [11, 33]):
            for position in range(3):
                with self.subTest(rejected=rejected, position=position):
                    console = self.console([[11, 22]] * position + [rejected])
                    with self.assertRaises(RuntimeError):
                        _send_checked_ctrl_c(console, 11, 22, Mock())
                    console.generate_ctrl_c.assert_not_called()
                    console.detach.assert_called_once_with()

    def test_detached_identity_and_attachment_failures_never_send(self):
        for operation in ("require_detached", "attach", "ignore_ctrl_c", "members"):
            with self.subTest(operation=operation):
                console = self.console()
                getattr(console, operation).side_effect = OSError("denied")
                with self.assertRaises(OSError):
                    _send_checked_ctrl_c(console, 11, 22, Mock())
                console.generate_ctrl_c.assert_not_called()
        for position in (0, 1):
            console, identity = self.console(), Mock()
            identity.side_effect = [None] * position + [RuntimeError("PID reused")]
            with self.assertRaises(RuntimeError):
                _send_checked_ctrl_c(console, 11, 22, identity)
            console.generate_ctrl_c.assert_not_called()

    def test_overflow_and_empty_api_results_fail_closed(self):
        console = object.__new__(_Console)
        console.dword = ctypes.c_uint32
        console.api = Mock()
        console.api.GetConsoleProcessList.return_value = 65
        with self.assertRaisesRegex(RuntimeError, "overflow"):
            console.members()
        console.api.GetConsoleProcessList.return_value = 0
        with patch.object(console, "_checked", side_effect=OSError("API failure")):
            with self.assertRaises(OSError):
                console.members()

    def test_ctrl_c_is_console_scoped_not_process_group_scoped(self):
        console = object.__new__(_Console)
        console.api = Mock()
        console.generate_ctrl_c()
        console.api.GenerateConsoleCtrlEvent.assert_called_once_with(0, 0)


class ProofTests(unittest.TestCase):
    def test_retention_start_requires_the_actual_worker_marker(self):
        evidence = runner._retention_worker_start_evidence(
            "", runner.RETENTION_WORKER_START_MESSAGE, 2)
        self.assertEqual(evidence["retention_worker_start_message"],
                         runner.RETENTION_WORKER_START_MESSAGE)
        with self.assertRaisesRegex(RuntimeError, "generation 2"):
            runner._retention_worker_start_evidence(
                "Retention worker disabled", "", 2)

    def test_handler_completion_and_normal_exit_are_all_required(self):
        for code, stdout, stderr in (
            (3221225786, runner.COMPLETE_MESSAGE, runner.HANDLER_MESSAGE),
            (1, runner.COMPLETE_MESSAGE, runner.HANDLER_MESSAGE),
            (0, runner.COMPLETE_MESSAGE, ""),
            (0, "", runner.HANDLER_MESSAGE),
        ):
            with self.subTest(code=code, stdout=stdout, stderr=stderr):
                with self.assertRaises(RuntimeError):
                    runner._exit_proof(code, stdout, stderr)
        self.assertEqual(runner._exit_proof(
            0, runner.COMPLETE_MESSAGE, runner.HANDLER_MESSAGE)["exit_code"], 0)

    def test_readback_requires_exact_key_blob_and_types(self):
        expected = {"n": 1, "text": "\u00fc"}
        invalid = [
            {"key": "other", "blob": json.dumps(expected)},
            {"key": "owned", "blob": json.dumps({"n": True, "text": "\u00fc"})},
            {"key": "owned", "blob": "invalid"},
            {"key": "owned"}, [], {"key": "owned", "blob": "{}"},
        ]
        for payload in invalid:
            with self.subTest(payload=payload):
                client = Mock()
                client.get.return_value = httpx.Response(
                    200, json=payload, request=httpx.Request("GET", "http://localhost"))
                with self.assertRaises(RuntimeError):
                    runner._read(client, "owned", expected)

    def test_nonloopback_listener_is_rejected(self):
        process = Mock()
        process.net_connections.return_value = [
            types.SimpleNamespace(status="LISTEN", laddr=types.SimpleNamespace(
                ip="0.0.0.0", port=12345))]
        with self.assertRaisesRegex(RuntimeError, "non-loopback"):
            runner._verify_listeners(process, [12345])

    def test_begin_requires_active_numeric_transaction_id(self):
        client = Mock()
        for payload in ({}, {"status": "active", "transaction_id": True},
                        {"status": "active", "transaction_id": 0},
                        {"status": "committed", "transaction_id": 1}):
            client.post.return_value = httpx.Response(
                200, json=payload, request=httpx.Request("POST", "http://localhost"))
            with self.subTest(payload=payload), self.assertRaises(RuntimeError):
                runner._begin_open_transaction(client)
        client.post.return_value = httpx.Response(
            200, json={"status": "active", "transaction_id": 12},
            request=httpx.Request("POST", "http://localhost"))
        self.assertEqual(runner._begin_open_transaction(client), 12)

    def test_rollback_probe_rejects_duplicate_abort_publication(self):
        client = Mock()
        request = httpx.Request("POST", "http://localhost")
        client.get.side_effect = [
            httpx.Response(200, json={"active_count": active, "total_aborted": aborted,
                                      "total_committed": 0}, request=request)
            for active, aborted in ((0, 0), (1, 0), (0, 2))]
        client.post.side_effect = [
            httpx.Response(200, json={"status": "active", "transaction_id": 12},
                           request=request),
            httpx.Response(404, json={"status": "not_found",
                                      "rollback_outcome": "not_found"}, request=request),
            httpx.Response(200, json={"status": "rolled_back",
                                      "rollback_outcome": "rolled_back"}, request=request),
            httpx.Response(409, json={"status": "already_completed",
                                      "rollback_outcome": "already_completed"}, request=request),
        ]
        with self.assertRaisesRegex(RuntimeError, "exactly one abort"):
            runner._verify_http_rollback(client)

    def test_competing_decisions_require_one_winner_and_one_counter(self):
        cases = [
            (200, "committed", 409, "already_completed", 1, 0, "commit"),
            (500, "failed", 200, "rolled_back", 0, 1, "rollback"),
            (200, "committed", 200, "rolled_back", 1, 1, None),
            (200, "committed", 409, "competing_decision", 0, 0, None),
        ]
        for commit_code, commit_status, rollback_code, rollback_status, commits, aborts, winner in cases:
            stats = iter([(0, 0), (commits, aborts)])

            def transport(request):
                if request.url.path == "/transaction/stats":
                    committed, aborted = next(stats)
                    return httpx.Response(200, json={"active_count": 0,
                                                      "total_committed": committed,
                                                      "total_aborted": aborted})
                if request.url.path == "/transaction/begin":
                    return httpx.Response(200, json={"status": "active", "transaction_id": 12})
                if request.url.path == "/transaction/commit":
                    return httpx.Response(commit_code, json={"status": commit_status})
                return httpx.Response(rollback_code, json={"rollback_outcome": rollback_status})

            with self.subTest(winner=winner, commits=commits, aborts=aborts), \
                    httpx.Client(transport=httpx.MockTransport(transport),
                                 base_url="http://localhost") as client:
                if winner is None:
                    with self.assertRaises(RuntimeError):
                        runner._verify_competing_http_decisions(client)
                else:
                    self.assertEqual(runner._verify_competing_http_decisions(client)["winner"],
                                     winner)

    def test_stop_timeout_forbids_restart(self):
        owned = runner._OwnedServer(Path.cwd(), Path("unused.exe"), Path("unused.json"),
                                    {}, [12345, 12346], "test", 1, 1)
        owned.process = Mock(pid=11)
        owned.process.poll.return_value = None
        owned.process.wait.side_effect = subprocess.TimeoutExpired("owned", 1)
        helper = Mock(pid=22, returncode=0)
        helper.communicate.return_value = (json.dumps({
            "event_sent": True, "server_pid": 11, "helper_pid": 22,
            "members_before": [[11, 22]] * 3}).encode(), b"")
        with patch.object(runner.subprocess, "Popen", return_value=helper), \
                patch.object(runner.subprocess, "DETACHED_PROCESS", 8, create=True), \
                patch.object(runner.psutil, "Process") as process:
            process.return_value.create_time.return_value = 1
            with self.assertRaisesRegex(RuntimeError, "restart forbidden"):
                owned.stop()

    def test_forced_cleanup_requires_exact_owned_identity(self):
        process = Mock(pid=1234)
        observed = Mock()
        observed.create_time.return_value = 10
        observed.ppid.return_value = os.getpid()
        observed.exe.return_value = str(Path.cwd() / "owned.exe")
        with patch.object(runner.psutil, "Process", return_value=observed), \
                patch.object(runner.subprocess, "run") as run, \
                patch.dict(os.environ, {"SYSTEMROOT": str(Path.cwd())}):
            runner._force_stop_owned(process, Path.cwd() / "owned.exe", 10)
            self.assertEqual(run.call_args.args[0][-1],
                             "Stop-Process -Id 1234 -ErrorAction Stop")
            run.reset_mock()
            for created, parent, executable in (
                    (None, os.getpid(), observed.exe.return_value),
                    (11, os.getpid(), observed.exe.return_value),
                    (10, os.getpid() + 1, observed.exe.return_value),
                    (10, os.getpid(), str(Path.cwd() / "other.exe"))):
                observed.ppid.return_value = parent
                observed.exe.return_value = executable
                with self.subTest(created=created, parent=parent, executable=executable), \
                        self.assertRaisesRegex(RuntimeError, "identity mismatch"):
                    runner._force_stop_owned(process, Path.cwd() / "owned.exe", created)
                run.assert_not_called()


@contextlib.contextmanager
def workspace():
    directory = Path.cwd() / ("restart-test-" + uuid.uuid4().hex)
    directory.mkdir()
    try:
        yield directory
    finally:
        shutil.rmtree(directory)


class LifecycleTests(unittest.TestCase):
    def exercise(self, directory, stop_error=None, active_transaction=False,
                 enable_retention_worker=False):
        source = directory / "source.exe"
        source.write_bytes(b"test executable never launched")
        server = Mock()
        entities, requests = {}, []
        tx = {"next": 42, "active": set(), "completed": set(), "staged": {},
              "aborted": 0, "committed": 0}
        tx_lock = threading.Lock()
        starts = iter([11, 33])

        def start():
            tx["active"].clear()
            tx["staged"].clear()
            return {"pid": next(starts)}

        server.start.side_effect = start

        def stop():
            requests.append(("STOP", ""))
            if stop_error:
                raise stop_error
            return {"exit_code": 0}

        server.stop.side_effect = stop

        def transport(request):
            key = request.url.path.removeprefix("/entities/")
            requests.append((request.method, key))
            if request.method == "POST" and request.url.path == "/transaction/begin":
                transaction_id = tx["next"]
                tx["next"] += 1
                tx["active"].add(transaction_id)
                body = json.loads(request.content)
                staged = body.get("operations", [])
                tx["staged"][transaction_id] = staged
                return httpx.Response(200, json={"status": "active",
                                                  "transaction_id": transaction_id,
                                                  "staged": len(staged)} if "operations" in body
                                    else {"status": "active",
                                          "transaction_id": transaction_id})
            if request.method == "POST" and request.url.path in (
                    "/transaction/rollback", "/transaction/commit"):
                transaction_id = json.loads(request.content)["transaction_id"]
                with tx_lock:
                    if request.url.path.endswith("/commit"):
                        if transaction_id in tx["active"]:
                            tx["active"].remove(transaction_id)
                            tx["completed"].add(transaction_id)
                            tx["committed"] += 1
                            for operation in tx["staged"].pop(transaction_id, []):
                                entities[f"entity:{operation['table']}:{operation['key']}"] = \
                                    json.dumps(operation.get("data", {}))
                            return httpx.Response(200, json={"status": "committed"})
                        return httpx.Response(500, json={"status": "failed"})
                    if transaction_id in tx["active"]:
                        tx["active"].remove(transaction_id)
                        tx["completed"].add(transaction_id)
                        tx["aborted"] += 1
                        tx["staged"].pop(transaction_id, None)
                        outcome, code = "rolled_back", 200
                    elif transaction_id in tx["completed"]:
                        outcome, code = "already_completed", 409
                    else:
                        outcome, code = "not_found", 404
                return httpx.Response(code, json={"status": outcome, "rollback_outcome": outcome})
            if request.method == "GET" and request.url.path == "/transaction/stats":
                return httpx.Response(200, json={"active_count": len(tx["active"]),
                                                  "total_aborted": tx["aborted"],
                                                  "total_committed": tx["committed"]})
            if request.method == "PUT":
                entities[key] = json.loads(request.content)["blob"]
            if request.method == "DELETE":
                entities.pop(key)
            if request.method == "GET":
                if key not in entities:
                    return httpx.Response(404)
                return httpx.Response(200, json={"key": key, "blob": entities[key]})
            return httpx.Response(200)

        client = httpx.Client(transport=httpx.MockTransport(transport),
                             base_url="http://127.0.0.1")
        configurations = []

        def create_server(*args, **kwargs):
            configuration = json.loads(args[2].read_text(encoding="utf-8"))
            policies_path = configuration.get("features", {}).get(
                "retention", {}).get("policies_path")
            policies = None if policies_path is None else Path(
                policies_path).read_text(encoding="utf-8")
            configurations.append((configuration, policies, args[8]))
            return server

        with contextlib.closing(client), patch.object(runner.sys, "platform", "win32"), \
                patch.object(runner.sys, "getwindowsversion",
                             return_value=types.SimpleNamespace(platform_version=(10, 0, 0)),
                             create=True), \
                patch.object(runner, "_OwnedServer", side_effect=create_server) as factory, \
                patch.object(runner.httpx, "Client", return_value=client), \
                patch.object(runner, "_port", side_effect=[12345, 12346, 12347]):
            if stop_error:
                with self.assertRaisesRegex(RuntimeError, "missing proof"):
                    runner.run_check(source, directory, allow_private_windows_restart=True)
                result = None
            else:
                result = runner.run_check(source, directory, allow_private_windows_restart=True,
                                          active_transaction_at_first_stop=active_transaction,
                                          enable_retention_worker=enable_retention_worker)
            runtime, executable = factory.call_args.args[:2]
            self.assertEqual(runtime.parent.parent, directory)
            self.assertEqual(runtime.name, "runtime")
            self.assertEqual(executable.parent, runtime)
            self.assertNotEqual(runtime.parent, directory)  # ../logs stays private.
        return result, server, entities, requests, configurations

    def test_no_restart_after_failed_stop_and_private_files_removed(self):
        with workspace() as directory:
            _, server, _, _, _ = self.exercise(directory, RuntimeError("missing proof"))
            self.assertEqual(server.start.call_count, 1)
            server.dispose.assert_called_once_with()
            self.assertEqual(list(directory.iterdir()), [directory / "source.exe"])

    def test_only_owned_keys_are_deleted_after_restart(self):
        with workspace() as directory:
            report, server, entities, requests, _ = self.exercise(directory)
            self.assertTrue(report["restart_readback"])
            self.assertTrue(report["private_directory_removed"])
            self.assertEqual(server.start.call_count, 2)
            self.assertEqual(server.stop.call_count, 2)
            self.assertEqual(entities, {})
            deleted = [key for method, key in requests if method == "DELETE"]
            self.assertEqual(deleted, report["owned_keys_deleted_and_absent"])
            self.assertTrue(all(key.startswith("restart_" + report["run_id"] + ":")
                                for method, key in requests if method != "STOP"))

    def test_optional_transaction_is_left_open_at_first_stop(self):
        with workspace() as directory:
            report, server, _, requests, _ = self.exercise(
                directory, active_transaction=True)
            self.assertEqual(report["active_staged_transaction_id"], 44)
            self.assertTrue(report["staged_entity_absent_after_restart"])
            self.assertEqual(report["http_rollback_probe"]["total_aborted_after"], 1)
            self.assertEqual(report["active_count_before_stop"], 1)
            self.assertEqual(report["active_count_after_restart"], 0)
            self.assertEqual(server.stop.call_count, 2)
            before_stop = requests[:requests.index(("STOP", ""))]
            posts = [path for method, path in before_stop
                     if method == "POST" and path.startswith("/transaction/")]
            self.assertEqual(posts[:5], ["/transaction/begin", "/transaction/rollback",
                                        "/transaction/rollback", "/transaction/rollback",
                                        "/transaction/begin"])
            self.assertCountEqual(posts[5:7], ["/transaction/commit", "/transaction/rollback"])
            self.assertEqual(posts[7:], ["/transaction/begin"])

    def test_retention_worker_option_has_private_valid_config_contract(self):
        with workspace() as directory:
            default_report, _, _, _, default_configs = self.exercise(directory)
            self.assertFalse(default_report["retention_worker_enabled"])
            self.assertNotIn("features", default_configs[0][0])
            self.assertFalse(default_configs[0][2])

            directory.joinpath("retention-run").mkdir()
            report, _, _, _, configurations = self.exercise(
                directory / "retention-run", enable_retention_worker=True)
            self.assertTrue(report["retention_worker_enabled"])
            self.assertTrue(report["first_stop"]["retention_worker_clean_stop"])
            self.assertTrue(report["second_stop"]["retention_worker_clean_stop"])
            config, policies, enabled = configurations[0]
            retention = config["features"]["retention"]
            self.assertTrue(enabled)
            self.assertTrue(retention["enabled"])
            self.assertEqual(retention["interval_hours"], 1)
            self.assertEqual(policies, "policies: []\n")
            self.assertTrue(Path(retention["policies_path"]).is_relative_to(
                directory / "retention-run"))

    def test_opt_in_and_platform_fail_before_files_or_processes(self):
        with patch.object(runner.subprocess, "Popen") as process:
            with self.assertRaisesRegex(ValueError, "opt-in"):
                runner.run_check("missing.exe", "missing")
            with patch.object(runner.sys, "platform", "linux"):
                with self.assertRaisesRegex(RuntimeError, "Windows-only"):
                    runner.run_check("missing.exe", "missing",
                                     allow_private_windows_restart=True)
            process.assert_not_called()

    def test_changing_build_input_is_rejected_before_launch(self):
        with workspace() as directory:
            source = directory / "source.exe"
            source.write_bytes(b"before")
            copy = runner.shutil.copy2

            def changing_copy(first, last):
                copy(first, last)
                source.write_bytes(b"changed by concurrent build")

            with patch.object(runner.sys, "platform", "win32"), \
                    patch.object(runner.shutil, "copy2", side_effect=changing_copy), \
                    patch.object(runner, "_OwnedServer") as server:
                with self.assertRaisesRegex(RuntimeError, "changed during copy"):
                    runner.run_check(source, directory, allow_private_windows_restart=True)
                server.assert_not_called()
            self.assertEqual(list(directory.iterdir()), [source])

    def test_cli_never_overwrites_existing_report(self):
        with workspace() as directory:
            output = directory / "report.json"
            output.write_text("existing report", encoding="utf-8")
            with patch.object(runner, "run_check") as run:
                self.assertEqual(runner.main([
                    "--server-exe", "unused.exe", "--output", str(output)]), 1)
                run.assert_not_called()
            self.assertEqual(output.read_text(), "existing report")

    def test_cli_forwards_retention_worker_opt_in(self):
        with workspace() as directory:
            output = directory / "report.json"
            with patch.object(runner, "run_check", return_value={"success": True}) as run:
                self.assertEqual(runner.main([
                    "--server-exe", "unused.exe", "--output", str(output),
                    "--enable-retention-worker"]), 0)
            self.assertTrue(run.call_args.kwargs["enable_retention_worker"])

    def test_failed_cli_removes_reserved_report(self):
        with workspace() as directory:
            output = directory / "report.json"
            with patch.object(runner, "run_check", side_effect=RuntimeError("no proof")):
                self.assertEqual(runner.main([
                    "--server-exe", "unused.exe", "--output", str(output)]), 1)
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
