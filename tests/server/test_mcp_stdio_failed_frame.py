"""Windows subprocess regressions for MCP stdio output and EOF."""

import argparse
import ctypes
from ctypes import wintypes
import json
import os
import queue
import subprocess
import sys
import threading
import time
import uuid


def main():
    if sys.platform != "win32":
        raise SystemExit("Windows only")
    import msvcrt

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    parser.add_argument(
        "--case",
        choices=(
            "partial", "normal", "concurrent", "overflow", "unsupported",
            "console", "disk", "generation",
        ),
        default="partial",
    )
    args = parser.parse_args()
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.CreateEventW.restype = wintypes.HANDLE
    kernel.SetEvent.argtypes = [wintypes.HANDLE]
    kernel.SetEvent.restype = wintypes.BOOL
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.PeekNamedPipe.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
        ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p,
    ]
    kernel.PeekNamedPipe.restype = wintypes.BOOL
    kernel.GetNamedPipeInfo.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p, ctypes.POINTER(wintypes.DWORD),
        ctypes.c_void_p, ctypes.c_void_p,
    ]
    kernel.GetNamedPipeInfo.restype = wintypes.BOOL

    def checked(value):
        if not value:
            raise ctypes.WinError(ctypes.get_last_error())
        return value

    suffix = f"{os.getpid()}-{uuid.uuid4()}"
    name = f"Local\\ThemisMcpFailedFrame-{suffix}"
    stop_name = f"Local\\ThemisMcpStopFrame-{suffix}"
    event = checked(kernel.CreateEventW(None, True, False, name))
    stop_event = checked(kernel.CreateEventW(None, True, False, stop_name))
    child = None
    thread = None
    try:
        env = os.environ.copy()
        env["THEMIS_MCP_WRITE_EVENT"] = name
        env["THEMIS_MCP_STOP_EVENT"] = stop_name
        test = {
            "partial": "DISABLED_FailedFramePoisonsOutput",
            "normal": "DISABLED_NormalFramesAndEof",
            "concurrent": "DISABLED_ConcurrentFrames",
            "overflow": "DISABLED_QueueOverflowPoisonsOutput",
            "unsupported": "DISABLED_UnsupportedStdoutHandleFailsStart",
            "console": "DISABLED_ConsoleStdoutHandleStarts",
            "disk": "DISABLED_DiskStdoutHandleStarts",
            "generation": "DISABLED_StaleGenerationIsDiscarded",
        }[args.case]
        child = subprocess.Popen(
            [os.path.abspath(args.binary), "--gtest_also_run_disabled_tests",
             "--gtest_filter=McpStdioBackpressureProbe." + test],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            bufsize=0, env=env,
        )
        messages = queue.Queue()

        def read_stderr():
            for line in iter(child.stderr.readline, b""):
                messages.put(line.rstrip())
            messages.put(None)

        thread = threading.Thread(target=read_stderr)
        thread.start()
        deadline = time.monotonic() + 90

        def wait_marker(marker):
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"waiting for {marker!r}")
                try:
                    line = messages.get(timeout=remaining)
                except queue.Empty as exc:
                    raise TimeoutError(f"waiting for {marker!r}") from exc
                if line is None:
                    raise RuntimeError(f"child exited before {marker!r}")
                if line == marker:
                    return

        def wait_any_marker(markers):
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"waiting for any of {markers!r}")
                try:
                    line = messages.get(timeout=remaining)
                except queue.Empty as exc:
                    raise TimeoutError(f"waiting for any of {markers!r}") from exc
                if line is None:
                    raise RuntimeError(f"child exited before any of {markers!r}")
                if line in markers:
                    return line
                if b"TIMEOUT" in line:
                    raise RuntimeError(line.decode(errors="replace"))

        wait_marker(b"READY")
        if args.case in ("console", "disk"):
            if args.case == "console":
                marker = wait_any_marker({b"CONSOLE_ACCEPTED", b"CONSOLE_UNAVAILABLE"})
            else:
                wait_marker(b"DISK_ACCEPTED")
                marker = b"DISK_ACCEPTED"
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            if marker == b"CONSOLE_UNAVAILABLE":
                print("SKIP: CONOUT$ is unavailable in this process")
            else:
                print(f"PASS: {args.case} stdout handle is accepted")
            return

        handle = wintypes.HANDLE(msvcrt.get_osfhandle(child.stdout.fileno()))
        capacity = wintypes.DWORD()
        checked(kernel.GetNamedPipeInfo(handle, None, ctypes.byref(capacity), None, None))
        if capacity.value == 0:
            raise RuntimeError("stdout pipe has no reported buffer capacity")

        def available():
            count = wintypes.DWORD()
            checked(kernel.PeekNamedPipe(handle, None, 0, None, ctypes.byref(count), None))
            return count.value

        while available():
            os.read(child.stdout.fileno(), available())
        if args.case == "unsupported":
            wait_marker(b"UNSUPPORTED_REJECTED")
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            print("PASS: unsupported stdout handle is rejected and valid pipe output recovers")
            return
        if args.case == "overflow":
            checked(kernel.SetEvent(event))
            wait_marker(b"QUEUE_OVERFLOW_REJECTED")
            wait_marker(b"POISON_CHECKED")
            child.stdout.close()
            child.stdout = None
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            print("PASS: queue overflow rejects output and permanently poisons the stream")
            return
        if args.case == "generation":
            checked(kernel.SetEvent(event))
            wait_marker(b"GENERATION_QUEUED")
            output = bytearray()
            while b"\n" not in output:
                count = available()
                if count:
                    output.extend(os.read(child.stdout.fileno(), count))
                elif time.monotonic() >= deadline or child.poll() is not None:
                    raise TimeoutError("current generation frame was not written")
                else:
                    time.sleep(0.01)
            if output != b'{"id":2}\n' or available():
                raise AssertionError(f"stale or corrupted generation frame: {output!r}")
            checked(kernel.SetEvent(stop_event))
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            print("PASS: stale generation frame discarded after restart")
            return
        if args.case == "concurrent":
            checked(kernel.SetEvent(event))
            output = bytearray()
            expected_frames = 8 * 40
            while output.count(b"\n") < expected_frames:
                count = available()
                if count:
                    output.extend(os.read(child.stdout.fileno(), count))
                elif time.monotonic() >= deadline or child.poll() is not None:
                    complete_frames = output.count(b"\n")
                    raise TimeoutError(
                        f"only {complete_frames} concurrent frames were received")
                else:
                    time.sleep(0.01)
            responses = [json.loads(line) for line in output.splitlines()]
            ids = [response["id"] for response in responses]
            if len(responses) != expected_frames or set(ids) != set(range(expected_frames)):
                raise AssertionError(f"unexpected concurrent frame IDs: {ids!r}")
            if any(response.get("payload") != "x" * 4096 for response in responses):
                raise AssertionError("concurrent frame payload was corrupted")
            checked(kernel.SetEvent(stop_event))
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            print(f"PASS: {expected_frames} concurrent complete stdout frames")
            return
        if args.case == "normal":
            child.stdin.write(b'{"id":1}\n{"id":2}\n')
            child.stdin.close()
            child.stdin = None
            wait_marker(b"EOF")
            output = bytearray()
            while output.count(b"\n") < 2:
                count = available()
                if count:
                    output.extend(os.read(child.stdout.fileno(), count))
                elif time.monotonic() >= deadline or child.poll() is not None:
                    raise TimeoutError("two complete stdout frames were not written")
                else:
                    time.sleep(0.01)
            lines = output.splitlines()
            if [json.loads(line) for line in lines] != [
                {"id": 1, "result": "ok"}, {"id": 2, "result": "ok"}
            ]:
                raise AssertionError(f"unexpected frames: {output!r}")
            checked(kernel.SetEvent(event))
            result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
            if result:
                raise RuntimeError(f"child exited with {result}")
            print("PASS: two complete stdout frames and stdin EOF")
            return
        checked(kernel.SetEvent(event))
        while available() < capacity.value:
            if time.monotonic() >= deadline or child.poll() is not None:
                raise TimeoutError("child did not fill stdout")
            time.sleep(0.01)
        prefix = os.read(child.stdout.fileno(), min(capacity.value, 256))
        if not prefix.startswith(b'{"id":1,'):
            raise AssertionError(f"unexpected partial frame: {prefix[:80]!r}")
        if b"\n" in prefix:
            raise AssertionError("frame unexpectedly completed")
        child.stdout.close()
        child.stdout = None
        checked(kernel.SetEvent(stop_event))
        wait_marker(b"WRITE_FAILED")
        wait_marker(b"POISON_CHECKED")
        result = child.wait(timeout=max(0.1, deadline - time.monotonic()))
        if result:
            raise RuntimeError(f"child exited with {result}")
        print(f"PASS: partial frame on {capacity.value}-byte pipe; output remains poisoned")
    finally:
        if child is not None:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)
            if thread is not None:
                thread.join(timeout=5)
            for stream in (child.stdin, child.stdout, child.stderr):
                if stream is not None and not stream.closed:
                    stream.close()
        kernel.CloseHandle(event)
        kernel.CloseHandle(stop_event)


if __name__ == "__main__":
    main()
