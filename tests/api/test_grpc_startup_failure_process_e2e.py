#!/usr/bin/env python3
"""Verify themis_server fails before readiness on gRPC listener startup errors."""

from __future__ import annotations

import argparse
import json
import os
import socket
import subprocess
import tempfile
from pathlib import Path


READY_MARKERS = (
    "Themis is NOW READY FOR OPERATIONS",
    "ready to serve...",
)


def reserve_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", 0))
        return int(listener.getsockname()[1])


def clean_environment() -> dict[str, str]:
    environment = os.environ.copy()
    for name in list(environment):
        if name.startswith("THEMIS_TOKEN_"):
            environment.pop(name)
    for name in (
        "THEMIS_ENTITY_TENANT_ID",
        "THEMIS_POLICIES_PATH",
        "THEMIS_WAL_GRPC_HOST",
        "THEMIS_WAL_GRPC_PORT",
        "THEMIS_WAL_GRPC_ENABLE_MTLS",
        "THEMIS_WAL_GRPC_ALLOW_INSECURE",
        "THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT",
        "THEMIS_WAL_GRPC_CERT_PATH",
        "THEMIS_WAL_GRPC_KEY_PATH",
        "THEMIS_WAL_GRPC_CA_CERT_PATH",
    ):
        environment.pop(name, None)
    return environment


def server_command(binary: Path, root: Path, name: str) -> list[str]:
    config_path = root / f"{name}-config.json"
    config_path.write_text(
        json.dumps({"features": {"mcp": False}}),
        encoding="utf-8",
    )
    return [
        str(binary),
        "--db",
        str(root / f"{name}-db"),
        "--host",
        "127.0.0.1",
        "--port",
        str(reserve_port()),
        "--threads",
        "2",
        "--config",
        str(config_path),
        "--server-profile",
        "minimal",
        "--allow-stub-hsm",
        "--allow-degraded-build",
    ]


def expect_startup_failure(
    binary: Path,
    root: Path,
    name: str,
    environment: dict[str, str],
    forbidden_log_text: tuple[str, ...] = (),
    required_log_text: str = "",
) -> None:
    completed = subprocess.run(
        server_command(binary, root, name),
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=60,
        check=False,
    )
    if completed.returncode == 0:
        raise RuntimeError(f"{name} unexpectedly started successfully\n{completed.stdout}")
    for marker in READY_MARKERS:
        if marker in completed.stdout:
            raise RuntimeError(f"{name} emitted ready marker {marker!r}\n{completed.stdout}")
    if "configured gRPC services failed to start" not in completed.stdout:
        raise RuntimeError(
            f"{name} did not report the explicit gRPC startup failure\n"
            f"{completed.stdout}"
        )
    if required_log_text and required_log_text not in completed.stdout:
        raise RuntimeError(f"{name} did not report {required_log_text!r}\n{completed.stdout}")
    for text in forbidden_log_text:
        if text and text in completed.stdout:
            raise RuntimeError(f"{name} leaked sensitive path in startup logs\n{completed.stdout}")


def run(args: argparse.Namespace) -> None:
    binary = Path(args.binary).resolve()
    scratch_root = Path(args.scratch_root).resolve()
    scratch_root.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(
        prefix="grpc-startup-failure-e2e-", dir=scratch_root
    ) as temporary_directory:
        root = Path(temporary_directory)
        credential_placeholder = root / "readable-invalid-credential.pem"
        credential_placeholder.write_text("not a PEM credential\n", encoding="utf-8")

        missing_cert = root / "missing-server-cert.pem"
        missing_key = root / "missing-server-key.pem"
        missing_ca = root / "missing-ca.pem"

        def expect_tls_failure(
            name: str,
            cert_path: Path | None,
            key_path: Path | None,
            ca_path: Path | None,
        ) -> None:
            environment = clean_environment()
            environment.update(
                {
                    "THEMIS_WAL_GRPC_HOST": "127.0.0.1",
                    "THEMIS_WAL_GRPC_PORT": str(reserve_port()),
                    "THEMIS_WAL_GRPC_ENABLE_MTLS": "true",
                    "THEMIS_WAL_GRPC_ALLOW_INSECURE": "true",
                    "THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT": "true",
                }
            )
            if cert_path is not None:
                environment["THEMIS_WAL_GRPC_CERT_PATH"] = str(cert_path)
            if key_path is not None:
                environment["THEMIS_WAL_GRPC_KEY_PATH"] = str(key_path)
            if ca_path is not None:
                environment["THEMIS_WAL_GRPC_CA_CERT_PATH"] = str(ca_path)
            expect_startup_failure(
                binary,
                root,
                name,
                environment,
                tuple(
                    str(path)
                    for path in (cert_path, key_path, ca_path)
                    if path is not None and not path.exists()
                ),
                "TLS/mTLS configuration failed (credential details redacted)",
            )

        expect_tls_failure(
            "missing-tls-paths", None, None, None
        )
        expect_tls_failure(
            "unreadable-server-cert",
            missing_cert,
            credential_placeholder,
            credential_placeholder,
        )
        expect_tls_failure(
            "unreadable-server-key",
            credential_placeholder,
            missing_key,
            credential_placeholder,
        )
        expect_tls_failure(
            "unreadable-client-ca",
            credential_placeholder,
            credential_placeholder,
            missing_ca,
        )

        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as occupied:
            occupied.bind(("127.0.0.1", 0))
            occupied.listen()
            occupied_port = int(occupied.getsockname()[1])
            occupied_environment = clean_environment()
            occupied_environment.update(
                {
                    "THEMIS_WAL_GRPC_HOST": "127.0.0.1",
                    "THEMIS_WAL_GRPC_PORT": str(occupied_port),
                    "THEMIS_WAL_GRPC_ENABLE_MTLS": "false",
                    "THEMIS_WAL_GRPC_ALLOW_INSECURE": "true",
                }
            )
            expect_startup_failure(
                binary, root, "occupied-listen-port", occupied_environment
            )

        invalid_port_environment = clean_environment()
        invalid_port_environment.update(
            {
                "THEMIS_WAL_GRPC_HOST": "127.0.0.1",
                "THEMIS_WAL_GRPC_PORT": "70000",
                "THEMIS_WAL_GRPC_ALLOW_INSECURE": "true",
            }
        )
        expect_startup_failure(
            binary, root, "invalid-listen-port", invalid_port_environment
        )

        invalid_tls_mode_environment = clean_environment()
        invalid_tls_mode_environment.update(
            {
                "THEMIS_WAL_GRPC_HOST": "127.0.0.1",
                "THEMIS_WAL_GRPC_PORT": str(reserve_port()),
                "THEMIS_WAL_GRPC_ENABLE_MTLS": "invalid",
                "THEMIS_WAL_GRPC_ALLOW_INSECURE": "true",
            }
        )
        expect_startup_failure(
            binary, root, "invalid-tls-mode", invalid_tls_mode_environment
        )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, help="path to themis_server")
    parser.add_argument(
        "--scratch-root", required=True, help="temporary files parent directory"
    )
    run(parser.parse_args())


if __name__ == "__main__":
    main()
