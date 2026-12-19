"""Verify MCP HTTP SDK and custom WebSocket access through the server process."""

import argparse
import asyncio
import base64
from contextlib import contextmanager, ExitStack
from datetime import datetime, timedelta, timezone
import http.client
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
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
import threading
import time


@contextmanager
def local_jwt_authority():
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding, rsa

    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    public = key.public_key().public_numbers()

    def b64(data):
        return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")

    def integer(value):
        return b64(value.to_bytes((value.bit_length() + 7) // 8, "big"))

    document = json.dumps({"keys": [{
        "kty": "RSA", "kid": "process-test", "use": "sig", "alg": "RS256",
        "n": integer(public.n), "e": integer(public.e),
    }]}).encode("utf-8")

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path != "/jwks":
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(document)))
            self.end_headers()
            self.wfile.write(document)

        def log_message(self, format, *args):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever)
    thread.start()
    try:
        now = int(time.time())
        payload = {
            "sub": "admin", "iss": "mcp-process-test",
            "aud": "themis-process-test", "exp": now + 600,
            "iat": now, "jti": "mcp-process-unscoped", "scope": "admin",
        }
        header = b64(json.dumps({"alg": "RS256", "kid": "process-test"}).encode())
        def sign(claims):
            body = b64(json.dumps(claims).encode())
            signature = key.sign(
                f"{header}.{body}".encode("ascii"), padding.PKCS1v15(), hashes.SHA256())
            return f"{header}.{body}.{b64(signature)}"

        token = sign(payload)
        tenant_token = sign({**payload, "scope": "admin data:read data:write",
                             "tenant_id": "tenant-alpha",
                             "jti": "mcp-process-alpha"})
        other_tenant_token = sign({**payload, "scope": "admin data:read data:write",
                                   "tenant_id": "tenant-beta",
                                   "jti": "mcp-process-beta"})
        altered_body = b64(json.dumps({**payload, "sub": "forged"}).encode())
        forged = f"{header}.{altered_body}.{token.rsplit('.', 1)[1]}"
        yield (f"http://127.0.0.1:{server.server_port}/jwks", token, forged,
               tenant_token, other_tenant_token)
    finally:
        server.shutdown()
        server.server_close()
        thread.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--tls", action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--mcp-disabled", action="store_true")
    mode.add_argument("--transport-only", action="store_true")
    mode.add_argument("--tenant-gates-only", action="store_true")
    mode.add_argument("--combined-e2e", action="store_true")
    parser.add_argument("--scratch-root")
    args = parser.parse_args()
    if not args.mcp_disabled and not args.tenant_gates_only:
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
        from mcp import MCPError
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
    with tempfile.TemporaryDirectory(
        prefix="themis-mcp-process-", dir=args.scratch_root
    ) as directory:
        root = Path(directory)
        config = root / "config.json"
        settings = {
            "features": {"mcp": not args.mcp_disabled},
            "vector_index": {"scoped_collections": []},
        }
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
        policies = root / "policies.json"
        policies.write_text(json.dumps({"policies": [{
            "id": "readonly-users",
            "subjects": ["readonly"],
            "actions": ["read"],
            "resources": ["users"],
            "effect": "allow",
        }]}), encoding="utf-8")
        environment = os.environ.copy()
        for name in (
            "THEMIS_ENTITY_TENANT_ID",
            "THEMIS_ENTITY_TRUSTED_SINGLE_TENANT",
            "THEMIS_TOKEN_ADMIN_TENANT",
            "THEMIS_TOKEN_READONLY_TENANT",
            "THEMIS_TOKEN_ANALYST_TENANT",
            "THEMIS_TOKEN_RAG_TENANT",
            "THEMIS_JWT_JWKS_URL",
            "THEMIS_JWT_EXPECTED_ISSUER",
            "THEMIS_JWT_EXPECTED_AUDIENCE",
            "THEMIS_JWT_TENANT_CLAIM",
            "THEMIS_OPA_ENDPOINT_URL",
        ):
            environment.pop(name, None)
        environment["THEMIS_TOKEN_ADMIN"] = "mcp-process-test-token"
        environment["THEMIS_TOKEN_READONLY"] = "mcp-process-readonly-token"
        environment["THEMIS_TOKEN_ANALYST"] = "mcp-process-analyst-token"
        environment["THEMIS_TOKEN_RAG"] = "mcp-process-tenant-token"
        environment["THEMIS_TOKEN_RAG_TENANT"] = "tenant-process-test"
        environment["THEMIS_CORS_ALLOWED_ORIGINS"] = "https://mcp-client.example"
        environment["THEMIS_POLICIES_PATH"] = str(policies)
        if args.tenant_gates_only or args.combined_e2e:
            policies.write_text(json.dumps({"policies": [
                {
                    "id": "admin-users",
                    "subjects": ["admin"],
                    "actions": ["read", "write"],
                    "resources": ["collection:users"],
                    "effect": "allow",
                },
                {
                    "id": "admin-read-orders",
                    "subjects": ["admin"],
                    "actions": ["read"],
                    "resources": ["collection:orders"],
                    "effect": "allow",
                },
            ]}), encoding="utf-8")
            environment["THEMIS_ENTITY_TENANT_ID"] = "tenant-alpha"
            environment["THEMIS_TOKEN_ADMIN_TENANT"] = "tenant-alpha"
            environment["THEMIS_TOKEN_READONLY_TENANT"] = "tenant-beta"
            environment["THEMIS_TOKEN_ANALYST_TENANT"] = "tenant-alpha"
            environment.pop("THEMIS_TOKEN_RAG_TENANT", None)

        for case, scoped_collections, expected_error in (
            (
                "non-array",
                {"collection": "docs"},
                "vector_index.scoped_collections must be an array",
            ),
            (
                "non-empty",
                [{}],
                "scoped-vector gRPC host integration is unavailable",
            ),
        ):
            rejected_settings = {
                **settings,
                "vector_index": {"scoped_collections": scoped_collections},
            }
            config.write_text(json.dumps(rejected_settings), encoding="utf-8")
            rejected = subprocess.run(
                [os.path.abspath(args.binary), "--db",
                 str(root / f"rejected-scoped-{case}-db"),
                 "--host", host, "--port", str(port), "--threads", "2",
                 "--config", str(config), "--server-profile", "minimal",
                 "--allow-stub-hsm", "--allow-degraded-build"],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                env=environment,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=30,
            )
            if rejected.returncode != 1 or expected_error not in rejected.stdout:
                raise RuntimeError(
                    f"server did not reject {case} scoped_collections "
                    f"(exit {rejected.returncode}):\n{rejected.stdout[-12000:]}"
                )
        config.write_text(json.dumps(settings), encoding="utf-8")

        with ExitStack() as stack, (root / "server.log").open("w+", encoding="utf-8") as log:
            mcp_jwt = None
            if args.combined_e2e:
                (jwks_url, mcp_jwt, forged_jwt, tenant_jwt,
                 other_tenant_jwt) = stack.enter_context(local_jwt_authority())
                environment["THEMIS_JWT_JWKS_URL"] = jwks_url
                environment["THEMIS_JWT_EXPECTED_ISSUER"] = "mcp-process-test"
                environment["THEMIS_JWT_EXPECTED_AUDIENCE"] = "themis-process-test"
                environment["NO_PROXY"] = "127.0.0.1,127.0.0.2,localhost"
                environment["no_proxy"] = environment["NO_PROXY"]
            def start_server():
                return subprocess.Popen(
                    [os.path.abspath(args.binary), "--db", str(root / "db"),
                     "--host", host, "--port", str(port), "--threads", "2",
                     "--config", str(config), "--server-profile", "minimal",
                     "--allow-stub-hsm", "--allow-degraded-build"],
                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                    env=environment,
                )

            def wait_for_server(child):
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

            child = start_server()
            try:
                wait_for_server(child)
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

                if args.tenant_gates_only or args.combined_e2e:
                    connection_type = (
                        http.client.HTTPSConnection if context
                        else http.client.HTTPConnection
                    )
                    connection_options = {"context": context} if context else {}

                    def request(method, path, token=None, body=None, headers=None):
                        client = connection_type(host, port, timeout=20, **connection_options)
                        request_headers = dict(headers or {})
                        if token:
                            request_headers["Authorization"] = f"Bearer {token}"
                        if body is not None:
                            request_headers.setdefault("Content-Type", "application/json")
                        try:
                            client.request(method, path, body=body, headers=request_headers)
                            response = client.getresponse()
                            return response.status, response.read().decode("utf-8", "replace")
                        finally:
                            client.close()

                    admin_token = "mcp-process-test-token"
                    readonly_token = "mcp-process-readonly-token"
                    analyst_token = "mcp-process-analyst-token"
                    missing_tenant_token = "mcp-process-tenant-token"
                    status, body = request("GET", "/entities/users:absent", admin_token)
                    assert status == 404, (status, body)
                    mutation = json.dumps({"blob": json.dumps({"name": "protected"})})
                    status, body = request(
                        "PUT", "/entities/users:present", admin_token, mutation)
                    assert status == 201, (status, body)
                    status, body = request("GET", "/entities/users:present", admin_token)
                    assert status == 200 and "protected" in body, (status, body)

                    async def verify_unscoped_mcp():
                        async with httpx2.AsyncClient(
                            headers={"Authorization": f"Bearer {mcp_jwt}"},
                            timeout=60, trust_env=False, verify=context or True,
                        ) as client:
                            async with streamable_http_client(
                                f"{'https' if context else 'http'}://{host}:{port}/mcp",
                                http_client=client,
                            ) as (read, write):
                                async with ClientSession(read, write, read_timeout_seconds=60) as session:
                                    discovery = await session.discover()
                                    assert "2026-07-28" in discovery.supported_versions
                                    assert not (await session.list_tools()).tools
                                    try:
                                        await session.call_tool(
                                            "put_entity",
                                            {"collection": "users", "key": "present",
                                             "value": {"name": "blocked"}},
                                        )
                                    except MCPError as error:
                                        assert error.code == -32602
                                        assert error.message == "Tool not found: put_entity"
                                    else:
                                        raise AssertionError("Disabled MCP entity write was callable")

                            denied = await client.get(
                                f"{'https' if context else 'http'}://{host}:{port}/entities/users:present")
                            assert denied.status_code == 403
                            assert "protected" not in denied.text

                        ws_url = f"{'wss' if context else 'ws'}://{host}:{port}/mcp/ws"
                        try:
                            async with connect(
                                ws_url, additional_headers={
                                    "Authorization": f"Bearer {forged_jwt}"},
                                ssl=context, origin="https://mcp-client.example",
                                proxy=None, open_timeout=10,
                            ):
                                raise AssertionError("Forged JWT was accepted by MCP WebSocket")
                        except InvalidStatus as error:
                            assert error.response.status_code in (401, 403)

                        async with connect(
                            ws_url, additional_headers={
                                "Authorization": f"Bearer {mcp_jwt}"},
                            ssl=context, origin="https://mcp-client.example",
                            proxy=None, open_timeout=10, close_timeout=10,
                        ) as websocket:
                            meta = {
                                "io.modelcontextprotocol/protocolVersion": "2026-07-28",
                                "io.modelcontextprotocol/clientInfo": {
                                    "name": "ThemisDB-combined-test", "version": "1.0",
                                },
                                "io.modelcontextprotocol/clientCapabilities": {},
                            }
                            await websocket.send(json.dumps({
                                "jsonrpc": "2.0", "id": "combined-discovery",
                                "method": "server/discover", "params": {"_meta": meta},
                            }))
                            result = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                            assert result["id"] == "combined-discovery"
                            assert result["result"]["resultType"] == "complete"
                            await websocket.send(json.dumps({
                                "jsonrpc": "2.0", "id": "combined-write",
                                "method": "tools/call",
                                "params": {
                                    "_meta": meta, "name": "put_entity",
                                    "arguments": {
                                        "collection": "users", "key": "present",
                                        "value": {"name": "blocked"},
                                    },
                                },
                            }))
                            result = JSONRPCError.model_validate(
                                json.loads(await asyncio.wait_for(websocket.recv(), 20)))
                            assert result.id == "combined-write"
                            assert result.error.code == -32602
                            assert result.error.message == "Tool not found: put_entity"

                    if args.combined_e2e:
                        status, body = request(
                            "POST", "/mcp", forged_jwt,
                            json.dumps({"jsonrpc": "2.0", "id": 1,
                                        "method": "server/discover"}))
                        assert status in (401, 403), (status, body)
                        asyncio.run(verify_unscoped_mcp())
                        status, body = request("GET", "/entities/users:present", admin_token)
                        assert status == 200 and "protected" in body and "blocked" not in body, (
                            status, body)
                    mcp_request = {
                        "jsonrpc": "2.0", "id": "blocked-entity-write",
                        "method": "tools/call",
                        "params": {
                            "_meta": {
                                "io.modelcontextprotocol/protocolVersion": "2026-07-28",
                                "io.modelcontextprotocol/clientCapabilities": {},
                            },
                            "name": "put_entity",
                            "arguments": {
                                "collection": "users", "key": "present",
                                "value": {"name": "blocked"},
                            },
                        },
                    }

                    async def verify_tenant_jwt_websocket():
                        ws_url = f"{'wss' if context else 'ws'}://{host}:{port}/mcp/ws"
                        try:
                            async with connect(
                                ws_url, additional_headers={
                                    "Authorization": f"Bearer {tenant_jwt}"},
                                ssl=context, origin="https://mcp-client.example",
                                proxy=None, open_timeout=10,
                            ):
                                raise AssertionError("Tenant JWT was accepted by MCP WebSocket")
                        except InvalidStatus as error:
                            assert error.response.status_code == 403

                    def verify_tenant_jwt():
                        status, body = request("GET", "/entities/users:present", tenant_jwt)
                        assert status == 200 and "protected" in body, (status, body)
                        status, body = request(
                            "GET", "/entities/users:present", other_tenant_jwt)
                        assert status == 403 and "tenant" in body.lower(), (status, body)
                        assert "protected" not in body
                        status, body = request(
                            "GET", "/entities/users:present", other_tenant_jwt,
                            headers={"X-Tenant-ID": "tenant-alpha"})
                        assert status == 403 and "Tenant mismatch" in body, (status, body)
                        assert "protected" not in body
                        status, body = request(
                            "POST", "/mcp", tenant_jwt, json.dumps(mcp_request),
                            {
                                "Accept": "application/json, text/event-stream",
                                "MCP-Protocol-Version": "2026-07-28",
                                "Mcp-Method": "tools/call",
                                "Mcp-Name": "put_entity",
                            })
                        assert status == 403 and (
                            json.loads(body)["message"]
                            == "Tenant-scoped identities are not supported by MCP tools"
                        ), (status, body)
                        asyncio.run(verify_tenant_jwt_websocket())

                    if args.combined_e2e:
                        verify_tenant_jwt()
                    status, body = request(
                        "POST", "/mcp", admin_token, json.dumps(mcp_request),
                        {
                            "Accept": "application/json, text/event-stream",
                            "MCP-Protocol-Version": "2026-07-28",
                            "Mcp-Method": "tools/call",
                            "Mcp-Name": "put_entity",
                        })
                    assert status == 403 and (
                        json.loads(body)["message"]
                        == "Tenant-scoped identities are not supported by MCP tools"
                    ), (status, body)
                    status, body = request("GET", "/entities/users:present", admin_token)
                    assert status == 200 and "protected" in body and "blocked" not in body, (
                        status, body)

                    raw_socket = socket.create_connection((host, port), timeout=10)
                    if context:
                        raw_socket = context.wrap_socket(raw_socket, server_hostname=host)
                    with raw_socket as websocket:
                        websocket.sendall((
                            f"GET /mcp/ws HTTP/1.1\r\nHost: {host}:{port}\r\n"
                            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Version: 13\r\n"
                            f"Sec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\n"
                            f"Authorization: Bearer {admin_token}\r\n"
                            "Origin: https://mcp-client.example\r\n\r\n"
                        ).encode("ascii"))
                        response = bytearray()
                        while b"\r\n\r\n" not in response:
                            chunk = websocket.recv(4096)
                            if not chunk:
                                raise AssertionError("MCP WebSocket closed without an HTTP response")
                            response.extend(chunk)
                        status_line = bytes(response).split(b"\r\n", 1)[0]
                        assert status_line.split()[1] == b"403", status_line

                    status, body = request(
                        "GET", "/entities/users:present", readonly_token,
                        headers={"X-Tenant-ID": "tenant-alpha"})
                    assert status == 403 and "Tenant mismatch" in body, (status, body)
                    assert "protected" not in body
                    status, body = request(
                        "GET", "/entities/users:present", missing_tenant_token)
                    assert status == 403 and "tenant" in body.lower(), (status, body)
                    status, body = request("GET", "/entities/users:present", analyst_token)
                    assert status == 403 and "Collection policy" in body, (status, body)
                    assert "protected" not in body
                    status, body = request("GET", "/entities/users-private:absent", admin_token)
                    assert status == 403 and "Collection policy" in body, (status, body)
                    status, body = request("GET", "/entities/users:absent")
                    assert status == 401, (status, body)

                    mutation = json.dumps({"blob": json.dumps({"name": "blocked"})})
                    status, body = request(
                        "PUT", "/entities/users:present", readonly_token, mutation)
                    assert status == 403, (status, body)
                    status, body = request("GET", "/entities/users:present", admin_token)
                    assert status == 200 and "protected" in body and "blocked" not in body, (
                        status, body)
                    status, body = request(
                        "PUT", "/entities/orders:absent", admin_token, mutation)
                    assert status == 403 and "Collection policy" in body, (status, body)
                    status, body = request("GET", "/entities/orders:absent", admin_token)
                    assert status == 404, (status, body)
                    batch = json.dumps({"operations": [
                        {"op": "put", "key": "users:batch-allowed",
                         "blob": json.dumps({"name": "must-not-persist"})},
                        {"op": "put", "key": "orders:batch-blocked",
                         "blob": json.dumps({"name": "must-not-persist"})},
                    ]})
                    status, body = request("POST", "/entities/batch", admin_token, batch)
                    assert status == 403 and "Collection policy" in body, (status, body)
                    for key in ("users:batch-allowed", "orders:batch-blocked"):
                        status, body = request("GET", f"/entities/{key}", admin_token)
                        assert status == 404, (status, body)
                    status, body = request(
                        "POST", "/v2/documents", admin_token,
                        '{"_key":"raw-import-key","name":"blocked"}\n',
                        {"Content-Type": "application/x-ndjson"})
                    assert status == 403, (status, body)

                    child.terminate()
                    child.wait(timeout=15)
                    child = start_server()
                    wait_for_server(child)
                    status, body = request("GET", "/entities/users:present", admin_token)
                    assert status == 200 and "protected" in body and "blocked" not in body, (
                        status, body)
                    if args.combined_e2e:
                        asyncio.run(verify_unscoped_mcp())
                        verify_tenant_jwt()
                        status, body = request("GET", "/entities/users:present", admin_token)
                        assert status == 200 and "protected" in body and "blocked" not in body, (
                            status, body)
                    for key in ("users:batch-allowed", "orders:batch-blocked"):
                        status, body = request("GET", f"/entities/{key}", admin_token)
                        assert status == 404, (status, body)
                    status, body = request(
                        "POST", "/mcp", admin_token, json.dumps(mcp_request),
                        {
                            "Accept": "application/json, text/event-stream",
                            "MCP-Protocol-Version": "2026-07-28",
                            "Mcp-Method": "tools/call",
                            "Mcp-Name": "put_entity",
                        })
                    assert status == 403 and (
                        json.loads(body)["message"]
                        == "Tenant-scoped identities are not supported by MCP tools"
                    ), (status, body)
                    print("Server process single-tenant gates and restart persistence passed")
                    return 0

                if args.mcp_disabled:
                    connection_type = (
                        http.client.HTTPSConnection if context
                        else http.client.HTTPConnection
                    )
                    connection_options = {"context": context} if context else {}
                    client = connection_type(
                        host, port, timeout=10, **connection_options)
                    try:
                        client.request(
                                "POST", "/mcp",
                                body=json.dumps({
                                    "jsonrpc": "2.0", "id": 1,
                                    "method": "server/discover",
                                }),
                                headers={
                                    "Authorization": "Bearer mcp-process-test-token",
                                    "Content-Type": "application/json",
                                    "Accept": "application/json, text/event-stream",
                                },
                        )
                        response = client.getresponse()
                        assert response.status == 404, (
                                response.status, response.read().decode("utf-8", "replace"))
                        response.read()
                    finally:
                        client.close()

                    raw_socket = socket.create_connection((host, port), timeout=10)
                    if context:
                        raw_socket = context.wrap_socket(raw_socket, server_hostname=host)
                    with raw_socket as websocket:
                        websocket.sendall((
                                f"GET /mcp/ws HTTP/1.1\r\n"
                                f"Host: {host}:{port}\r\n"
                                "Upgrade: websocket\r\n"
                                "Connection: Upgrade\r\n"
                                f"Sec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\n"
                                "Sec-WebSocket-Version: 13\r\n"
                                "Authorization: Bearer mcp-process-test-token\r\n"
                                "Origin: https://mcp-client.example\r\n\r\n"
                        ).encode("ascii"))
                        response = bytearray()
                        while b"\r\n\r\n" not in response:
                                chunk = websocket.recv(4096)
                                if not chunk:
                                    raise AssertionError(
                                        "MCP WebSocket endpoint closed without an HTTP response")
                                response.extend(chunk)
                        status_line = bytes(response).split(b"\r\n", 1)[0]
                        assert status_line.split()[1] != b"101", status_line
                    return 0

                async def probe():
                    disabled_tools = {
                        "put_entity", "get_entity", "delete_entity",
                        "create_index", "drop_index", "list_indexes",
                        "vector_index_list", "query", "get_stats", "semantic_search",
                        "kg_neighbours", "database_query_with_llm",
                    }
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

                        legacy_initialize = await client.post(
                            f"{'https' if context else 'http'}://{host}:{port}/mcp",
                            content=json.dumps({
                                "jsonrpc": "2.0", "id": "process-http-initialize",
                                "method": "initialize",
                                "params": {"clientInfo": {"name": "legacy-client"}},
                            }),
                            headers={"Content-Type": "application/json",
                                     "Accept": "application/json, text/event-stream"},
                        )
                        assert legacy_initialize.status_code == 404
                        initialize_error = legacy_initialize.json()
                        assert initialize_error["error"]["code"] == -32601
                        assert initialize_error["error"]["data"]["supported"] == [
                            "2026-07-28"]

                        unsupported_version = "2025-11-25"
                        version_mismatch = await client.post(
                            f"{'https' if context else 'http'}://{host}:{port}/mcp",
                            content=json.dumps({
                                "jsonrpc": "2.0", "id": "process-http-version",
                                "method": "ping",
                                "params": {"_meta": {
                                    "io.modelcontextprotocol/protocolVersion":
                                        unsupported_version,
                                    "io.modelcontextprotocol/clientCapabilities": {},
                                }},
                            }),
                            headers={
                                "Content-Type": "application/json",
                                "Accept": "application/json, text/event-stream",
                                "MCP-Protocol-Version": unsupported_version,
                                "Mcp-Method": "ping",
                            },
                        )
                        assert version_mismatch.status_code == 400
                        version_error = version_mismatch.json()
                        assert version_error["error"]["code"] == -32022
                        assert version_error["error"]["data"]["supported"] == [
                            "2026-07-28"]
                        assert version_error["error"]["data"]["requested"] == (
                            unsupported_version)

                        async with streamable_http_client(
                            f"{'https' if context else 'http'}://{host}:{port}/mcp",
                            http_client=client,
                        ) as (read, write):
                            async with ClientSession(read, write, read_timeout_seconds=60) as session:
                                discovery = await session.discover()
                                assert "2026-07-28" in discovery.supported_versions
                                tools = {tool.name for tool in (await session.list_tools()).tools}
                                assert not tools
                                assert not (await session.list_resources()).resources
                                assert not (await session.list_prompts()).prompts
                                try:
                                    await session.read_resource("metadata://database")
                                except MCPError as error:
                                    assert error.code == -32602
                                else:
                                    raise AssertionError("MCP resource was callable")
                                for name in sorted(disabled_tools):
                                    try:
                                        await session.call_tool(name, {})
                                    except MCPError as error:
                                        assert error.code == -32602
                                        assert error.message == f"Tool not found: {name}"
                                    else:
                                        raise AssertionError(f"Disabled MCP tool was callable: {name}")
                                async with listen(session, prompts_list_changed=True) as subscription:
                                    assert subscription.honored.prompts_list_changed
                                await session.send_ping()

                    base_url = f"{'https' if context else 'http'}://{host}:{port}"
                    admin = {"Authorization": "Bearer mcp-process-test-token"}

                    if not args.transport_only:
                        async with httpx2.AsyncClient(
                            timeout=20, trust_env=False, verify=context or True,
                        ) as client:
                            for key, name in (("users:alice", "Alice"),
                                              ("users-private:alice", "Private")):
                                mutation = await client.put(
                                    f"{base_url}/entities/{key}",
                                    headers=admin,
                                    json={"key": key, "blob": json.dumps({"name": name})},
                                )
                                assert mutation.status_code == 503, mutation.text
                                assert "Entity mutation side effects are unavailable" in (
                                    mutation.json()["message"])
                                present = await client.get(
                                    f"{base_url}/entities/{key}", headers=admin)
                                assert present.status_code == 404, present.text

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

                        await websocket.send(json.dumps({
                            "jsonrpc": "2.0", "id": "process-ws-initialize",
                            "method": "initialize",
                            "params": {"clientInfo": {"name": "legacy-client"}},
                        }))
                        response = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                        assert response["id"] == "process-ws-initialize"
                        assert response["error"]["code"] == -32601
                        assert response["error"]["data"]["supported"] == ["2026-07-28"]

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
                            ("process-ws-resources", "resources/list", {}),
                            ("process-ws-prompts", "prompts/list", {}),
                            ("process-ws-stats", "tools/call",
                             {"name": "get_stats", "arguments": {}}),
                            ("process-ws-resource-read", "resources/read",
                             {"uri": "metadata://database"}),
                            ("process-ws-prompt-get", "prompts/get",
                             {"name": "simple_query", "arguments": {"query": "RETURN 1"}}),
                        ):
                            await websocket.send(json.dumps({
                                "jsonrpc": "2.0", "id": request_id, "method": method,
                                "params": {"_meta": meta, **params},
                            }))
                            response = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                            assert response["id"] == request_id
                            if method in {"tools/list", "resources/list", "prompts/list"}:
                                assert response["result"]["resultType"] == "complete"
                                assert not response["result"][{
                                    "tools/list": "tools",
                                    "resources/list": "resources",
                                    "prompts/list": "prompts",
                                }[method]]
                            else:
                                assert response["error"]["code"] == -32602

                        for name in sorted(disabled_tools):
                            await websocket.send(json.dumps({
                                "jsonrpc": "2.0", "id": name, "method": "tools/call",
                                "params": {"_meta": meta, "name": name, "arguments": {}},
                            }))
                            response = JSONRPCError.model_validate(
                                json.loads(await asyncio.wait_for(websocket.recv(), 20)))
                            assert response.id == name
                            assert response.error.code == -32602
                            assert response.error.message == f"Tool not found: {name}"

                        await websocket.send(json.dumps({
                            "jsonrpc": "2.0", "id": "process-ws-approval",
                            "method": "tools/call",
                            "params": {
                                "_meta": meta, "name": "query",
                                "arguments": {
                                    "query": "FOR x IN users REMOVE x IN users",
                                },
                            },
                        }))
                        response = json.loads(await asyncio.wait_for(websocket.recv(), 20))
                        assert response["id"] == "process-ws-approval"
                        assert response["error"]["code"] == -32602, response

                    async def verify_entities():
                        async with httpx2.AsyncClient(
                            timeout=20, trust_env=False, verify=context or True,
                        ) as entity_client:
                            readonly = {"Authorization": "Bearer mcp-process-readonly-token"}
                            analyst = {"Authorization": "Bearer mcp-process-analyst-token"}
                            policy_allowed_but_missing = await entity_client.get(
                                f"{base_url}/entities/users:alice", headers=readonly)
                            assert policy_allowed_but_missing.status_code == 404, (
                                policy_allowed_but_missing.text)
                            sibling = await entity_client.get(
                                f"{base_url}/entities/users-private:alice", headers=readonly)
                            assert sibling.status_code == 403, sibling.text
                            assert "Private" not in sibling.text
                            no_grant = await entity_client.get(
                                f"{base_url}/entities/users:alice", headers=analyst)
                            assert no_grant.status_code == 403, no_grant.text
                            assert "Alice" not in no_grant.text
                            bypass = await entity_client.get(
                                f"{base_url}/entities/users-private:alice", headers=admin)
                            assert bypass.status_code == 404, bypass.text

                            async with httpx2.AsyncClient(
                                headers=admin, timeout=60, trust_env=False,
                                verify=context or True,
                            ) as mcp_client:
                                async with streamable_http_client(
                                    f"{base_url}/mcp", http_client=mcp_client,
                                ) as (read, write):
                                    async with ClientSession(
                                        read, write, read_timeout_seconds=60,
                                    ) as session:
                                        await session.discover()
                                        try:
                                            await session.call_tool(
                                                "query",
                                                {"query": "FOR x IN users REMOVE x IN users"},
                                            )
                                        except MCPError as error:
                                            assert error.code == -32602
                                        else:
                                            raise AssertionError("MCP query was callable")
                            still_absent = await entity_client.get(
                                f"{base_url}/entities/users:alice", headers=admin)
                            assert still_absent.status_code == 404, still_absent.text

                            alias_url = f"{base_url}/entities/tenant_61_users:alice"
                            for response in (
                                await entity_client.get(alias_url, headers=admin),
                                await entity_client.put(
                                    alias_url, headers=admin,
                                    json={"blob": json.dumps({"name": "blocked"})}),
                                await entity_client.delete(alias_url, headers=admin),
                            ):
                                assert response.status_code == 400, response.text
                                assert "Reserved tenant table name" in response.text
                            bulk = await entity_client.post(
                                f"{base_url}/v2/documents",
                                headers={**admin, "Content-Type": "application/x-ndjson"},
                                content=(
                                    '{"_key":"rel:tenant_61_users:alice"}\n'
                                    '{"_key":"tenant:a:vector:alice"}\n'
                                    '{"_key":"plain-document"}\n'
                                ),
                            )
                            assert bulk.status_code == 207, bulk.text
                            bulk_result = bulk.json()
                            assert bulk_result["total"] == 3
                            assert bulk_result["inserted"] == 1
                            assert bulk_result["error_count"] == 2

                        async with httpx2.AsyncClient(
                            headers={"Authorization": "Bearer mcp-process-tenant-token"},
                            timeout=20, trust_env=False, verify=context or True,
                        ) as tenant_client:
                            entity_response = await tenant_client.get(
                                f"{'https' if context else 'http'}://{host}:{port}/entities/users:private")
                            assert entity_response.status_code == 403, entity_response.text
                            assert "Tenant collection policy denied" in entity_response.text

                    if not args.transport_only:
                        await verify_entities()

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
                if args.transport_only:
                    print("Server process MCP transport-only probes passed; entity checks excluded")
                else:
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
            if invalid.returncode != 1 or "TLS enabled but cert/key paths not configured" not in invalid.stdout:
                raise RuntimeError(
                    f"server did not cleanly reject missing TLS key "
                    f"(exit {invalid.returncode}):\n{invalid.stdout[-12000:]}"
                )
            print("Server process rejected missing TLS key")
    return 0


if __name__ == "__main__":
    sys.exit(main())
