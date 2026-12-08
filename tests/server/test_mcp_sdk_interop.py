"""Exercise MCP SDK interoperability against the network test server."""

import argparse
import asyncio
from collections import deque
from importlib import metadata
import os
import queue
import ssl
import subprocess
import sys
import threading


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--tls", action="store_true")
    args = parser.parse_args()

    try:
        version = metadata.version("mcp")
    except metadata.PackageNotFoundError:
        print("SKIP: install tests/server/requirements-mcp-sdk.txt")
        return 77
    if version != "2.3.0":
        print(f"SKIP: MCP SDK 2.3.0 required, found {version}")
        return 77

    import httpx2
    from mcp.client.session import ClientSession
    from mcp.client.streamable_http import streamable_http_client
    from mcp.client.subscriptions import PromptsListChanged, listen
    from mcp import MCPError

    fixture = "McpTlsNetworkTest.DISABLED_SdkProbeTls" if args.tls else "McpNetworkTest.DISABLED_SdkProbe"
    child = subprocess.Popen(
        [os.path.abspath(args.binary), "--gtest_also_run_disabled_tests",
         f"--gtest_filter={fixture}"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        text=True, encoding="utf-8", errors="replace", bufsize=1,
    )
    ports = queue.Queue()
    certificates = queue.Queue()
    logs = deque(maxlen=50)

    def consume_output():
        for line in child.stdout:
            logs.append(line.rstrip())
            if line.startswith("MCP_SDK_PORT="):
                ports.put(int(line.strip().split("=", 1)[1]))
            elif line.startswith("MCP_SDK_CERT="):
                certificates.put(line.strip().split("=", 1)[1])
        ports.put(None)
        certificates.put(None)

    reader = threading.Thread(target=consume_output, daemon=True)
    reader.start()

    async def probe(port, certificate):
        context = ssl.create_default_context(cafile=certificate) if certificate else None
        if context:
            untrusted = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            for url, verify in (
                (f"https://localhost:{port}/mcp", untrusted),
                (f"https://127.0.0.1:{port}/mcp", context),
            ):
                async with httpx2.AsyncClient(verify=verify, timeout=60, trust_env=False) as client:
                    try:
                        await client.get(url)
                    except httpx2.ConnectError:
                        pass
                    else:
                        raise RuntimeError("TLS accepted an untrusted certificate or wrong hostname")
        async with httpx2.AsyncClient(
            headers={"Authorization": "Bearer mcp-network-admin-token"},
            timeout=60, trust_env=False, verify=context or True,
        ) as client:
            async with streamable_http_client(
                f"{'https://localhost' if certificate else 'http://127.0.0.1'}:{port}/mcp",
                http_client=client,
            ) as (read, write):
                async with ClientSession(read, write, read_timeout_seconds=60) as session:
                    discovery = await session.discover()
                    assert "2026-07-28" in discovery.supported_versions
                    assert not (await session.list_tools()).tools
                    assert not (await session.list_resources()).resources
                    assert not (await session.list_prompts()).prompts
                    await session.send_ping()
                    for call in (
                        session.call_tool("get_stats", {}),
                        session.get_prompt("simple_query", {"node_type": "User"}),
                        session.read_resource("examples://queries"),
                    ):
                        try:
                            await call
                        except MCPError as exc:
                            assert exc.code == -32602
                        else:
                            raise AssertionError("network handler unexpectedly available")
                    async with listen(
                        session, prompts_list_changed=True,
                        resource_subscriptions=["file:///unsupported"],
                    ) as subscription:
                        assert subscription.honored.prompts_list_changed
                        assert not subscription.honored.resource_subscriptions
                        child.stdin.write("prompt\n")
                        child.stdin.flush()
                        event = await asyncio.wait_for(anext(subscription), timeout=60)
                        assert isinstance(event, PromptsListChanged), event
                    await session.send_ping()

    try:
        port = ports.get(timeout=45)
        if port is None:
            raise RuntimeError("SDK test server exited before listening")
        certificate = certificates.get(timeout=45) if args.tls else None
        if args.tls and not certificate:
            raise RuntimeError("TLS SDK test server did not provide its certificate")
        asyncio.run(probe(port, certificate))
        child.stdin.write("stop\n")
        child.stdin.flush()
        if child.wait(timeout=45) != 0:
            raise RuntimeError(f"SDK test server exited with {child.returncode}")
        print("MCP SDK discovery, handler gates, subscription and cancellation passed")
        return 0
    except Exception:
        print("\n".join(logs), file=sys.stderr)
        raise
    finally:
        if child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=10)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait(timeout=10)
        reader.join(timeout=5)


if __name__ == "__main__":
    sys.exit(main())
