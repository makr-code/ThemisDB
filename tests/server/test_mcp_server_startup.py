"""Verify MCP HTTP SDK and custom WebSocket access through the server process."""

import argparse
import asyncio
from datetime import datetime, timedelta, timezone
from importlib import metadata
import ipaddress
import json
import os
from pathlib import Path
import socket
import ssl
import subprocess
import sys
import tempfile
import time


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
    try:
        version = metadata.version("websockets")
    except metadata.PackageNotFoundError:
        print("SKIP: install tests/server/requirements-mcp-sdk.txt")
        return 77
    if version != "15.0.1":
        print(f"SKIP: websockets 15.0.1 required, found {version}")
        return 77

    import httpx2
    from mcp.client.session import ClientSession
    from mcp.client.streamable_http import streamable_http_client
    from mcp.client.subscriptions import listen
    from mcp.types import JSONRPCError
    from websockets.asyncio.client import connect
    from websockets.exceptions import ConnectionClosedError, InvalidStatus

    host = "127.0.0.2" if args.tls else "127.0.0.1"
    with socket.socket() as reservation:
        reservation.bind((host, 0))
        port = reservation.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix="themis-mcp-process-") as directory:
        root = Path(directory)
        config = root / "config.json"
        settings = {"features": {"mcp": True}}
        certificate = None
        if args.tls:
            from cryptography import x509
            from cryptography.hazmat.primitives import hashes, serialization
            from cryptography.hazmat.primitives.asymmetric import rsa
            from cryptography.x509.oid import NameOID

            key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
            name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, host)])
            now = datetime.now(timezone.utc)
            cert = (
                x509.CertificateBuilder()
                .subject_name(name)
                .issuer_name(name)
                .public_key(key.public_key())
                .serial_number(x509.random_serial_number())
                .not_valid_before(now - timedelta(minutes=1))
                .not_valid_after(now + timedelta(hours=1))
                .add_extension(x509.SubjectAlternativeName(
                    [x509.IPAddress(ipaddress.ip_address(host))]), critical=False)
                .sign(key, hashes.SHA256())
            )
            certificate = root / "server-cert.pem"
            private_key = root / "server-key.pem"
            certificate.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
            private_key.write_bytes(key.private_bytes(
                serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                serialization.NoEncryption()))
            settings["server"] = {
                "enable_tls": True,
                "tls_cert_path": str(certificate),
                "tls_key_path": str(private_key),
                "tls_min_version": "TLSv1.2",
            }
        config.write_text(json.dumps(settings), encoding="utf-8")
        environment = os.environ.copy()
        environment["THEMIS_TOKEN_ADMIN"] = "mcp-process-test-token"
        environment["THEMIS_CORS_ALLOWED_ORIGINS"] = "https://mcp-client.example"
        with (root / "server.log").open("w+", encoding="utf-8") as log:
            child = subprocess.Popen(
                [os.path.abspath(args.binary), "--db", str(root / "db"),
                 "--host", host, "--port", str(port), "--threads", "2",
                 "--config", str(config), "--server-profile", "minimal",
                 "--allow-stub-hsm", "--allow-degraded-build"],
                stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                env=environment,
            )
            try:
                deadline = time.monotonic() + 90
                while True:
                    if child.poll() is not None:
                        raise RuntimeError(f"server exited with {child.returncode}")
                    if time.monotonic() >= deadline:
                        raise TimeoutError("server did not start listening")
                    try:
                        with socket.create_connection((host, port), timeout=1):
                            break
                    except OSError:
                        time.sleep(0.2)

                context = ssl.create_default_context(cafile=str(certificate)) if certificate else None
                if context:
                    for version in (ssl.TLSVersion.TLSv1_2, ssl.TLSVersion.TLSv1_3):
                        version_context = ssl.create_default_context(cafile=str(certificate))
                        version_context.minimum_version = version
                        version_context.maximum_version = version
                        with socket.create_connection((host, port), timeout=10) as raw:
                            with version_context.wrap_socket(raw, server_hostname=host) as stream:
                                assert stream.version() == {
                                    ssl.TLSVersion.TLSv1_2: "TLSv1.2",
                                    ssl.TLSVersion.TLSv1_3: "TLSv1.3",
                                }[version]

                async def probe():
                    async with httpx2.AsyncClient(
                        headers={"Authorization": "Bearer mcp-process-test-token"},
                        timeout=60, trust_env=False, verify=context or True,
                    ) as client:
                        for payload, code in (
                            ("{", -32700),
                            ('{"id":1e9999}', -32700),
                            ('{"jsonrpc":"1.0","method":"ping"}', -32600),
                        ):
                            malformed = await client.post(
                                f"{'https' if context else 'http'}://{host}:{port}/mcp",
                                content=payload,
                                headers={"Content-Type": "application/json",
                                         "Accept": "application/json, text/event-stream"},
                            )
                            assert malformed.status_code == 400
                            error = JSONRPCError.model_validate(malformed.json())
                            assert error.id is None and error.error.code == code

                        async with streamable_http_client(
                            f"{'https' if context else 'http'}://{host}:{port}/mcp",
                            http_client=client,
                        ) as (read, write):
                            async with ClientSession(read, write, read_timeout_seconds=60) as session:
                                discovery = await session.discover()
                                assert "2026-07-28" in discovery.supported_versions
                                assert (await session.list_tools()).tools
                                result = await session.call_tool("get_stats", {})
                                assert result.content and not result.is_error
                                async with listen(session, prompts_list_changed=True) as subscription:
                                    assert subscription.honored.prompts_list_changed
                                await session.send_ping()

                    ws_url = f"{'wss' if context else 'ws'}://{host}:{port}/mcp/ws"
                    headers = {"Authorization": "Bearer mcp-process-test-token"}
                    async with connect(
                        ws_url, additional_headers=headers, ssl=context,
                        origin="https://mcp-client.example",
                        proxy=None, open_timeout=10, close_timeout=10,
                    ) as websocket:
                        for payload in ("{", '{"id":1e9999}'):
                            await websocket.send(payload)
                            error = JSONRPCError.model_validate(
                                json.loads(await asyncio.wait_for(websocket.recv(), 20)))
                            assert error.id is None and error.error.code == -32700
                        await websocket.send('{"jsonrpc":"2.0","id":{},"method":"ping"}')
                        error = JSONRPCError.model_validate(
                            json.loads(await asyncio.wait_for(websocket.recv(), 20)))
                        assert error.id is None and error.error.code == -32600

                        request = {
                            "jsonrpc": "2.0",
                            "id": "process-ws-discovery",
                            "method": "server/discover",
                            "params": {"_meta": {
                                "io.modelcontextprotocol/protocolVersion": "2026-07-28",
                                "io.modelcontextprotocol/clientInfo": {
                                    "name": "ThemisDB-process-test", "version": "1.0",
                                },
                                "io.modelcontextprotocol/clientCapabilities": {},
                            }},
                        }
                        await websocket.send(json.dumps(request))
                        response = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                        assert response["id"] == request["id"]
                        assert response["result"]["resultType"] == "complete"

                        meta = request["params"]["_meta"]
                        await websocket.send(json.dumps({
                            "jsonrpc": "2.0", "method": "notifications/initialized",
                            "params": {"_meta": meta},
                        }))
                        await websocket.send(json.dumps({
                            "jsonrpc": "2.0", "method": "notifications/initialized",
                        }))
                        for request_id, method, params in (
                            ("process-ws-tools", "tools/list", {}),
                            ("process-ws-stats", "tools/call",
                             {"name": "get_stats", "arguments": {}}),
                        ):
                            await websocket.send(json.dumps({
                                "jsonrpc": "2.0", "id": request_id, "method": method,
                                "params": {"_meta": meta, **params},
                            }))
                            response = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                            assert response["id"] == request_id
                            result = response["result"]
                            assert result["resultType"] == "complete"
                            if method == "tools/list":
                                assert any(tool["name"] == "get_stats" for tool in result["tools"])
                            else:
                                assert result["content"] and not result["isError"]

                    for denied_headers, origin, expected_status in (
                        ({}, None, 401),
                        (headers, "https://untrusted.example", 403),
                    ):
                        try:
                            async with connect(
                                ws_url, additional_headers=denied_headers, origin=origin,
                                ssl=context, proxy=None, open_timeout=10,
                            ):
                                raise AssertionError("Unauthorized WebSocket was accepted")
                        except InvalidStatus as error:
                            assert error.response.status_code == expected_status

                    if context:
                        for tls_context, server_hostname in (
                            (ssl.create_default_context(), host),
                            (context, "wrong-host.invalid"),
                        ):
                            try:
                                async with connect(
                                    ws_url, additional_headers=headers, ssl=tls_context,
                                    server_hostname=server_hostname, proxy=None,
                                    open_timeout=10,
                                ):
                                    raise AssertionError("Invalid WSS certificate was accepted")
                            except ssl.SSLCertVerificationError:
                                pass

                    async with connect(
                        ws_url, additional_headers=headers, ssl=context,
                        origin="https://mcp-client.example",
                        proxy=None, open_timeout=10, close_timeout=10,
                    ) as websocket:
                        await websocket.send("x" * (1024 * 1024 + 1))
                        try:
                            await asyncio.wait_for(websocket.recv(), 10)
                            raise AssertionError("Oversized WebSocket message was accepted")
                        except ConnectionClosedError as error:
                            assert error.code == 1009, error

                asyncio.run(probe())

                stalled = []
                try:
                    for _ in range(2):
                        stream = socket.create_connection((host, port), timeout=20)
                        if context:
                            stream = context.wrap_socket(stream, server_hostname=host)
                        stream.settimeout(20)
                        stalled.append(stream)
                        stream.sendall((
                            f"GET /mcp/ws HTTP/1.1\r\nHost: {host}:{port}\r\n"
                            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Version: 13\r\n"
                            "Sec-WebSocket-Key: dGhlbWlzLW1jcC10ZXN0IQ==\r\n"
                            "Authorization: Bearer mcp-process-test-token\r\n\r\n"
                        ).encode("ascii"))
                        response = b""
                        while b"\r\n\r\n" not in response:
                            chunk = stream.recv(4096)
                            if not chunk:
                                raise RuntimeError("WebSocket handshake closed early")
                            response += chunk
                        assert response.startswith(b"HTTP/1.1 101 "), response

                    for stream in stalled:
                        stream.sendall(b"\x82\x81\x00\x00\x00\x00x")
                    for stream in stalled:
                        frame = b""
                        while len(frame) < 4:
                            chunk = stream.recv(4 - len(frame))
                            if not chunk:
                                raise RuntimeError("WebSocket closed without a close frame")
                            frame += chunk
                        assert frame == b"\x88\x02\x03\xeb", frame

                    with httpx2.Client(timeout=20, trust_env=False,
                                       verify=context or True) as client:
                        assert client.get(
                            f"{'https' if context else 'http'}://{host}:{port}/health"
                        ).status_code == 200
                    for stream in stalled:
                        stream.settimeout(8)
                        started = time.monotonic()
                        try:
                            closed = stream.recv(1)
                        except (ConnectionResetError, ssl.SSLError):
                            closed = b""
                        assert not closed, "server did not close the stalled WebSocket"
                        assert time.monotonic() - started < 8
                finally:
                    for stream in stalled:
                        stream.close()
                print("Server process MCP HTTP SDK and custom WebSocket probes passed")
            except Exception:
                log.flush()
                log.seek(0)
                print(log.read()[-12000:], file=sys.stderr)
                raise
            finally:
                if child.poll() is None:
                    child.terminate()
                    try:
                        child.wait(timeout=15)
                    except subprocess.TimeoutExpired:
                        child.kill()
                        child.wait(timeout=15)
        if args.tls:
            settings["server"]["tls_key_path"] = ""
            config.write_text(json.dumps(settings), encoding="utf-8")
            invalid = subprocess.run(
                [os.path.abspath(args.binary), "--db", str(root / "invalid-db"),
                 "--host", host, "--port", str(port), "--threads", "2",
                 "--config", str(config), "--server-profile", "minimal",
                 "--allow-stub-hsm", "--allow-degraded-build"],
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                env=environment, text=True, encoding="utf-8", errors="replace", timeout=90,
            )
            if invalid.returncode == 0 or "TLS enabled but cert/key paths not configured" not in invalid.stdout:
                raise RuntimeError(f"server did not reject missing TLS key:\n{invalid.stdout[-12000:]}")
            print("Server process rejected missing TLS key")
    return 0


if __name__ == "__main__":
    sys.exit(main())
