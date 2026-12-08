"""Verify bounded Windows stdio shutdown under output backpressure.

Run with --binary pointing to a GTest executable containing
McpStdioBackpressureProbe.DISABLED_BlockedStdout. This is a manual regression
probe that runs in a child process with real pipes. A concurrent start may be
idempotent or rejected if the broker becomes terminal. On timeout, the parent
terminates only that child.
"""

import argparse
import ctypes
from ctypes import wintypes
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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    args = parser.parse_args()

    import msvcrt

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.CreateEventW.restype = wintypes.HANDLE
    kernel.SetEvent.argtypes = [wintypes.HANDLE]
    kernel.SetEvent.restype = wintypes.BOOL
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.restype = wintypes.BOOL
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
    write_name = f"Local\\ThemisMcpWrite-{suffix}"
    stop_name = f"Local\\ThemisMcpStop-{suffix}"
    events = []
    child = None
    stderr_thread = None
    try:
        for name in (write_name, stop_name):
            events.append(checked(kernel.CreateEventW(None, True, False, name)))
        env = os.environ.copy()
        env["THEMIS_MCP_WRITE_EVENT"] = write_name
        env["THEMIS_MCP_STOP_EVENT"] = stop_name
        child = subprocess.Popen(
            [os.path.abspath(args.binary), "--gtest_also_run_disabled_tests",
             "--gtest_filter=McpStdioBackpressureProbe.DISABLED_BlockedStdout"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            bufsize=0, env=env,
        )
        messages = queue.Queue()

        def read_stderr():
            for line in iter(child.stderr.readline, b""):
                messages.put(line.rstrip())
            messages.put(None)

        stderr_thread = threading.Thread(target=read_stderr, daemon=True)
        stderr_thread.start()
        deadline = time.monotonic() + 30
        pending_messages = set()

        def child_failure(expected):
            child.wait(timeout=2)
            output = child.stdout.read().decode(errors="replace") if child.stdout else ""
            return RuntimeError(
                f"child exited with {child.returncode} before {expected!r}; "
                f"stderr={pending_messages!r}; stdout={output}")

        def wait_markers(markers, timeout):
            pending = set(markers)
            end = min(deadline, time.monotonic() + timeout)
            while pending:
                pending -= pending_messages
                pending_messages.difference_update(markers)
                if not pending:
                    return
                remaining = end - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"waiting for {pending!r}")
                try:
                    line = messages.get(timeout=remaining)
                except queue.Empty as exc:
                    raise TimeoutError(
                        f"waiting for {pending!r}; observed {pending_messages!r}"
                    ) from exc
                if line is None:
                    raise child_failure(pending)
                if b"TIMEOUT" in line:
                    raise RuntimeError(line.decode(errors="replace"))
                if line in pending:
                    pending.remove(line)
                else:
                    pending_messages.add(line)

        def wait_any_marker(markers, timeout):
            end = min(deadline, time.monotonic() + timeout)
            while True:
                ready = pending_messages.intersection(markers)
                if ready:
                    marker = ready.pop()
                    pending_messages.remove(marker)
                    return marker
                remaining = end - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"waiting for any of {markers!r}")
                try:
                    line = messages.get(timeout=remaining)
                except queue.Empty as exc:
                    raise TimeoutError(f"waiting for any of {markers!r}") from exc
                if line is None:
                    raise child_failure(markers)
                if line in markers:
                    return line
                if b"TIMEOUT" in line:
                    raise RuntimeError(line.decode(errors="replace"))
                pending_messages.add(line)

        child.stdin.write(b'{"id":1}\n')
        child.stdin.flush()
        wait_markers({b"HANDLER_ENTERED"}, 10)
        handle = wintypes.HANDLE(msvcrt.get_osfhandle(child.stdout.fileno()))
        capacity = wintypes.DWORD()
        checked(kernel.GetNamedPipeInfo(handle, None, ctypes.byref(capacity), None, None))
        if not capacity.value:
            raise RuntimeError("stdout pipe has no reported buffer capacity")

        def available():
            count = wintypes.DWORD()
            checked(kernel.PeekNamedPipe(handle, None, 0, None, ctypes.byref(count), None))
            return count.value

        # Drain only startup logs; the child is still waiting to emit the response.
        while available():
            os.read(child.stdout.fileno(), available())
        checked(kernel.SetEvent(events[0]))
        while available() < capacity.value:
            if time.monotonic() >= deadline or child.poll() is not None:
                raise TimeoutError("child did not fill stdout")
            time.sleep(0.01)

        frame_start = b'{"id":1,"payload":"'
        prefix = os.read(child.stdout.fileno(), min(capacity.value, 256))
        if not prefix.startswith(frame_start) or any(
            byte != ord("x") for byte in prefix[len(frame_start):]
        ):
            raise AssertionError(f"unexpected partial frame: {prefix[:100]!r}")
        while available() < capacity.value:
            if time.monotonic() >= deadline or child.poll() is not None:
                raise TimeoutError("child did not refill stdout")
            time.sleep(0.01)

        checked(kernel.SetEvent(events[1]))
        wait_markers({b"START_BEGIN", b"STOP_BEGIN"}, 5)
        wait_markers({b"STOP_RETURN"}, 2)
        wait_any_marker({b"START_RETURN", b"START_REJECTED"}, 2)
        wait_markers({b"DRAIN_READY"}, 2)
        # The lifecycle calls must finish before the parent drains stdout.
        remaining = os.read(child.stdout.fileno(), available())
        if any(byte != ord("x") for byte in remaining):
            raise AssertionError(f"interleaved or concatenated frame: {remaining[:100]!r}")
        checked(kernel.SetEvent(events[0]))
        child.stdout.close()
        child.stdout = None
        child.stdin.close()
        result = child.wait(timeout=5)
        if result:
            raise RuntimeError(f"child exited with {result}")
        print(f"PASS: stop and concurrent start completed with stdout full "
              f"({capacity.value} bytes)")
    finally:
        if child is not None:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)
            if stderr_thread is not None:
                stderr_thread.join(timeout=5)
            for stream in (child.stdin, child.stdout, child.stderr):
                if stream is not None and not stream.closed:
                    stream.close()
        for handle in events:
            kernel.CloseHandle(handle)


if __name__ == "__main__":
    main()
