#!/usr/bin/env python3
"""Exercise the gRPC query service through a real themis_server process."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path


def find_openssl() -> str:
    candidates = [
        shutil.which("openssl"),
        r"C:\Program Files\Git\usr\bin\openssl.exe",
        r"C:\Program Files\Git\ucrt64\bin\openssl.exe",
    ]
    for candidate in candidates:
        if candidate and Path(candidate).is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    raise RuntimeError(
        "OpenSSL is required for the gRPC mTLS process E2E; searched PATH and "
        r"C:\Program Files\Git\usr\bin\openssl.exe and "
        r"C:\Program Files\Git\ucrt64\bin\openssl.exe. Install or expose OpenSSL "
        "before running this test"
    )


def generate_mtls_credentials(openssl: str, root: Path) -> tuple[Path, Path, Path]:
    ca_key = root / "ca-key.pem"
    ca_cert = root / "ca-cert.pem"
    server_key = root / "server-key.pem"
    server_csr = root / "server.csr"
    server_cert = root / "server-cert.pem"
    client_key = root / "client-key.pem"
    client_csr = root / "client.csr"
    client_cert = root / "client-cert.pem"
    server_extensions = root / "server-extensions.cnf"
    client_extensions = root / "client-extensions.cnf"

    server_extensions.write_text(
        "[server_cert]\n"
        "basicConstraints=critical,CA:FALSE\n"
        "keyUsage=critical,digitalSignature,keyEncipherment\n"
        "extendedKeyUsage=serverAuth\n"
        "subjectAltName=DNS:localhost,IP:127.0.0.1\n",
        encoding="utf-8",
    )
    client_extensions.write_text(
        "[client_cert]\n"
        "basicConstraints=critical,CA:FALSE\n"
        "keyUsage=critical,digitalSignature,keyEncipherment\n"
        "extendedKeyUsage=clientAuth\n",
        encoding="utf-8",
    )

    commands = [
        [
            "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256",
            "-days", "2", "-keyout", str(ca_key), "-out", str(ca_cert),
            "-subj", "/CN=ThemisDB gRPC Process E2E CA",
        ],
        [
            "req", "-new", "-newkey", "rsa:2048", "-nodes", "-sha256",
            "-keyout", str(server_key), "-out", str(server_csr),
            "-subj", "/CN=localhost",
        ],
        [
            "x509", "-req", "-in", str(server_csr), "-CA", str(ca_cert),
            "-CAkey", str(ca_key), "-CAcreateserial", "-out", str(server_cert),
            "-days", "2", "-sha256", "-extfile", str(server_extensions),
            "-extensions", "server_cert",
        ],
        [
            "req", "-new", "-newkey", "rsa:2048", "-nodes", "-sha256",
            "-keyout", str(client_key), "-out", str(client_csr),
            "-subj", "/CN=themisdb-grpc-process-client",
        ],
        [
            "x509", "-req", "-in", str(client_csr), "-CA", str(ca_cert),
            "-CAkey", str(ca_key), "-CAserial", str(root / "ca-cert.srl"),
            "-out", str(client_cert), "-days", "2", "-sha256",
            "-extfile", str(client_extensions), "-extensions", "client_cert",
        ],
        ["verify", "-CAfile", str(ca_cert), str(server_cert), str(client_cert)],
    ]
    for command in commands:
        completed = subprocess.run(
            [openssl, *command],
            capture_output=True,
            text=True,
            timeout=120,
            check=False,
        )
        if completed.returncode != 0:
            raise RuntimeError(
                "OpenSSL failed while generating gRPC mTLS process E2E credentials\n"
                f"command: {command[0]}\nstdout:\n{completed.stdout}\n"
                f"stderr:\n{completed.stderr}"
            )
    return server_cert, server_key, ca_cert


def reserve_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", 0))
        return int(listener.getsockname()[1])


def wait_for_port(process: subprocess.Popen[bytes], port: int, log_path: Path) -> None:
    deadline = time.monotonic() + 90
    while time.monotonic() < deadline:
        return_code = process.poll()
        if return_code is not None:
            log = log_path.read_text(encoding="utf-8", errors="replace")
            raise RuntimeError(f"themis_server exited with {return_code}\n{log}")
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=1):
                return
        except OSError:
            time.sleep(0.2)
    log = log_path.read_text(encoding="utf-8", errors="replace")
    raise TimeoutError(f"themis_server did not open port {port}\n{log}")


def wait_for_http_ready(
    process: subprocess.Popen[bytes], port: int, log_path: Path
) -> None:
    deadline = time.monotonic() + 90
    last_error = "readiness endpoint did not respond"
    while time.monotonic() < deadline:
        return_code = process.poll()
        if return_code is not None:
            log = log_path.read_text(encoding="utf-8", errors="replace")
            raise RuntimeError(f"themis_server exited with {return_code}\n{log}")
        try:
            with urllib.request.urlopen(
                f"http://127.0.0.1:{port}/health/ready",
                timeout=2,
            ) as response:
                if response.status == 200:
                    return
                last_error = f"readiness endpoint returned HTTP {response.status}"
        except (OSError, TimeoutError, urllib.error.URLError) as error:
            last_error = str(error)
        time.sleep(0.2)
    log = log_path.read_text(encoding="utf-8", errors="replace")
    raise TimeoutError(
        f"themis_server did not become ready on port {port}: {last_error}\n{log}"
    )


def run(args: argparse.Namespace) -> None:
    scratch_root = Path(args.scratch_root).resolve()
    scratch_root.mkdir(parents=True, exist_ok=True)
    http_port = reserve_port()
    grpc_port = reserve_port()
    while grpc_port == http_port:
        grpc_port = reserve_port()

    environment = os.environ.copy()
    for name in list(environment):
        if name.startswith("THEMIS_TOKEN_"):
            environment.pop(name)
    for name in (
        "THEMIS_ENTITY_TENANT_ID",
        "THEMIS_POLICIES_PATH",
        "THEMIS_JWT_JWKS_URL",
        "THEMIS_JWT_EXPECTED_ISSUER",
        "THEMIS_JWT_EXPECTED_AUDIENCE",
        "THEMIS_WAL_GRPC_CERT_PATH",
        "THEMIS_WAL_GRPC_KEY_PATH",
        "THEMIS_WAL_GRPC_CA_CERT_PATH",
        "THEMIS_GRPC_PROCESS_TLS_CA",
        "THEMIS_GRPC_PROCESS_TLS_CLIENT_CERT",
        "THEMIS_GRPC_PROCESS_TLS_CLIENT_KEY",
    ):
        environment.pop(name, None)

    admin_token = "grpc-process-e2e-admin"
    read_token = "grpc-process-e2e-reader"
    entity_tenant = "grpc-process-e2e-tenant"
    collection = "grpc_process_e2e"
    resource = (
        "tenant-collection:v1:"
        + entity_tenant.encode("utf-8").hex()
        + ":"
        + collection.encode("utf-8").hex()
    )
    environment.update(
        {
            "THEMIS_TOKEN_ADMIN": admin_token,
            "THEMIS_TOKEN_READONLY": read_token,
            "THEMIS_TOKEN_READONLY_TENANT": entity_tenant,
            "THEMIS_ENTITY_TENANT_ID": entity_tenant,
            "THEMIS_WAL_GRPC_HOST": "127.0.0.1",
            "THEMIS_WAL_GRPC_PORT": str(grpc_port),
            "THEMIS_WAL_GRPC_ENABLE_MTLS": "true",
            "THEMIS_WAL_GRPC_ALLOW_INSECURE": "false",
            "THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT": "true",
            "THEMIS_GRPC_PROCESS_ENDPOINT": f"127.0.0.1:{grpc_port}",
            "THEMIS_GRPC_PROCESS_ADMIN_TOKEN": admin_token,
            "THEMIS_GRPC_PROCESS_READ_TOKEN": read_token,
        }
    )

    with tempfile.TemporaryDirectory(
        prefix="grpc-query-process-e2e-", dir=scratch_root
    ) as temporary_directory:
        root = Path(temporary_directory)
        db_path = root / "db"
        environment["THEMIS_GRPC_PROCESS_DB_PATH"] = str(db_path)
        environment["THEMIS_GRPC_PROCESS_ANN_BACKEND"] = args.ann_backend
        server_cert, server_key, ca_cert = generate_mtls_credentials(
            find_openssl(), root
        )
        environment.update(
            {
                "THEMIS_WAL_GRPC_CERT_PATH": str(server_cert),
                "THEMIS_WAL_GRPC_KEY_PATH": str(server_key),
                "THEMIS_WAL_GRPC_CA_CERT_PATH": str(ca_cert),
                "THEMIS_GRPC_PROCESS_TLS_CA": str(ca_cert),
                "THEMIS_GRPC_PROCESS_TLS_CLIENT_CERT": str(
                    root / "client-cert.pem"
                ),
                "THEMIS_GRPC_PROCESS_TLS_CLIENT_KEY": str(
                    root / "client-key.pem"
                ),
            }
        )

        generation_contract = {
            "embedding_model_id": "process-e2e-embedding",
            "embedding_model_hash": "process-e2e-embedding-hash",
            "embedding_dim": 1,
            "chunking_profile_id": "process-e2e-chunking",
            "chunking_profile_hash": "process-e2e-chunking-hash",
            "index_schema_version": "2.0",
            "ann_backend": args.ann_backend,
        }

        def scoped_config() -> dict[str, object]:
            return {
                "features": {"mcp": False},
                "vector_index": {
                    "dimension": 1,
                    "metric": "COSINE",
                    "scoped_collections": [
                        {
                            "collection": collection,
                            "logical_index_name": "grpc_process_e2e_vectors",
                            **generation_contract,
                        }
                    ],
                },
            }

        def server_command(config: Path, database: Path) -> list[str]:
            return [
                os.path.abspath(args.binary),
                "--db",
                str(database),
                "--host",
                "127.0.0.1",
                "--port",
                str(http_port),
                "--threads",
                "2",
                "--config",
                str(config),
                "--server-profile",
                "minimal",
                "--allow-stub-hsm",
                "--allow-degraded-build",
            ]

        def expect_rejected_before_database_mutation(
            name: str, config: dict[str, object]
        ) -> None:
            invalid_db_path = root / f"invalid-{name}-db"
            invalid_config_path = root / f"invalid-{name}-config.json"
            invalid_log_path = root / f"invalid-{name}-server.log"
            invalid_config_path.write_text(
                json.dumps(config), encoding="utf-8"
            )
            completed = subprocess.run(
                server_command(invalid_config_path, invalid_db_path),
                env=environment,
                capture_output=True,
                text=True,
                timeout=120,
                check=False,
            )
            invalid_log_path.write_text(
                completed.stdout + completed.stderr, encoding="utf-8"
            )
            if completed.returncode == 0:
                raise RuntimeError(
                    f"invalid scoped vector config {name!r} unexpectedly started"
                )
            if invalid_db_path.exists():
                raise RuntimeError(
                    f"invalid scoped vector config {name!r} mutated database path\n"
                    f"{invalid_log_path.read_text(encoding='utf-8', errors='replace')}"
                )

        incomplete = scoped_config()
        del incomplete["vector_index"]["scoped_collections"][0][
            "embedding_model_hash"
        ]
        expect_rejected_before_database_mutation("incomplete", incomplete)

        dimension_mismatch = scoped_config()
        dimension_mismatch["vector_index"]["scoped_collections"][0][
            "embedding_dim"
        ] = 2
        expect_rejected_before_database_mutation(
            "dimension-mismatch", dimension_mismatch
        )

        backend_mismatch = scoped_config()
        backend_mismatch["vector_index"]["scoped_collections"][0][
            "ann_backend"
        ] = "hnsw" if args.ann_backend == "brute-force" else "brute-force"
        expect_rejected_before_database_mutation(
            "backend-mismatch", backend_mismatch
        )

        config_path = root / "server-config.json"
        config_path.write_text(
            json.dumps(scoped_config()), encoding="utf-8"
        )
        policies_path = root / "policies.json"
        policies_path.write_text(
            '{"policies":[{"id":"grpc-process-reader-docs",'
            '"subjects":["readonly"],"actions":["read"],'
            f'"resources":["{resource}"],"effect":"allow"}}]}}',
            encoding="utf-8",
        )
        environment["THEMIS_POLICIES_PATH"] = str(policies_path)
        log_path = root / "server.log"
        command = server_command(config_path, db_path)

        seed = subprocess.run(
            [
                os.path.abspath(args.client),
                "--gtest_filter=GrpcMainServerProcessE2E.PrepareCollectionFullTextIndex",
            ],
            cwd=Path(args.client).resolve().parent,
            env=environment,
            capture_output=True,
            text=True,
            timeout=120,
            check=False,
        )
        if seed.returncode != 0:
            raise RuntimeError(
                "gRPC process test index preparation failed\n"
                f"stdout:\n{seed.stdout}\nstderr:\n{seed.stderr}"
            )

        with log_path.open("w+", encoding="utf-8") as log:
            process = subprocess.Popen(
                command,
                stdin=subprocess.DEVNULL,
                stdout=log,
                stderr=subprocess.STDOUT,
                env=environment,
            )
            try:
                wait_for_port(process, http_port, log_path)
                wait_for_port(process, grpc_port, log_path)
                wait_for_http_ready(process, http_port, log_path)
                try:
                    with urllib.request.urlopen(
                        f"http://127.0.0.1:{http_port}/api/capabilities",
                        timeout=15,
                    ) as capability_response:
                        capabilities = json.loads(
                            capability_response.read().decode("utf-8")
                        )
                except (OSError, TimeoutError, urllib.error.URLError) as error:
                    log = log_path.read_text(encoding="utf-8", errors="replace")
                    raise RuntimeError(
                        f"server capabilities request failed: {error}\n{log}"
                    ) from error
                devdb_mcp = capabilities.get("devdb_mcp")
                if devdb_mcp != {
                    "contract_version": 1,
                    "read_tools_version": 1,
                    "provider_name": "themisdb-devdb-readonly",
                    "database_schema_version": 1,
                    "embedding_generation": (
                        "not-used-for-read-only-snapshot-tools"
                    ),
                }:
                    raise RuntimeError(
                        "server advertised an incompatible DevDB MCP contract: "
                        f"{devdb_mcp!r}"
                    )
                result = subprocess.run(
                    [
                        os.path.abspath(args.client),
                        "--gtest_filter="
                        "GrpcMainServerProcessE2E.AuthenticatedAqlReadAndScopedVectorHit",
                    ],
                    cwd=Path(args.client).resolve().parent,
                    env=environment,
                    capture_output=True,
                    text=True,
                    timeout=90,
                    check=False,
                )
                if result.returncode != 0:
                    log_text = log_path.read_text(encoding="utf-8", errors="replace")
                    raise RuntimeError(
                        "gRPC process test failed\n"
                        f"client stdout:\n{result.stdout}\n"
                        f"client stderr:\n{result.stderr}\n"
                        f"server log:\n{log_text}"
                    )
                print(result.stdout, end="")
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=10)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, help="path to themis_server")
    parser.add_argument("--client", required=True, help="path to focused gRPC test binary")
    parser.add_argument("--scratch-root", required=True, help="temporary files parent directory")
    parser.add_argument(
        "--ann-backend",
        required=True,
        choices=("hnsw", "brute-force"),
        help="ANN backend compiled into themis_server",
    )
    run(parser.parse_args())


if __name__ == "__main__":
    main()
