#!/usr/bin/env python3
"""Exercise the gRPC query service through a real themis_server process."""

from __future__ import annotations

import argparse
import os
import socket
import subprocess
import tempfile
import time
from pathlib import Path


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
            "THEMIS_WAL_GRPC_ENABLE_MTLS": "false",
            "THEMIS_WAL_GRPC_ALLOW_INSECURE": "true",
            "THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT": "false",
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
        config_path = root / "server-config.json"
        config_path.write_text(
            '{"features":{"mcp":false},"vector_index":{'
            '"object_name":"grpc-process-global","dimension":1,"metric":"L2",'
            '"scoped_collections":[{"collection":"grpc_process_e2e",'
            '"logical_index_name":"grpc-process-vectors"}]}}',
            encoding="utf-8",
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
        command = [
            os.path.abspath(args.binary),
            "--db",
            str(db_path),
            "--host",
            "127.0.0.1",
            "--port",
            str(http_port),
            "--threads",
            "2",
            "--config",
            str(config_path),
            "--server-profile",
            "minimal",
            "--allow-stub-hsm",
            "--allow-degraded-build",
        ]

        seed = subprocess.run(
            [
                os.path.abspath(args.client),
                "--gtest_filter=GrpcMainServerProcessE2E.PrepareCollectionFullTextIndex",
            ],
            cwd=Path(args.client).resolve().parent,
            env=environment,
            capture_output=True,
            text=True,
            timeout=30,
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
                result = subprocess.run(
                    [
                        os.path.abspath(args.client),
                        "--gtest_filter="
                        "GrpcMainServerProcessE2E.AuthenticatedAqlReadAndScopedVectorSearch",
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
    run(parser.parse_args())


if __name__ == "__main__":
    main()
