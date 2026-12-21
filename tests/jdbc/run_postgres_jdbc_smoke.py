#!/usr/bin/env python3
"""Run a pinned upstream PostgreSQL JDBC smoke against the real Session."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path
from urllib.parse import parse_qsl, urlsplit


HERE = Path(__file__).resolve().parent
SOURCE = HERE / "PostgresJdbcSmoke.java"
REPOSITORY_ROOT = HERE.parents[1]
EXPECTED_SERVER_IDENTITY = "ThemisDB"
SAFE_QUERY_KEYS = {
    "applicationname",
    "binarytransfer",
    "binarytransferenable",
    "connecttimeout",
    "preparethreshold",
    "sockettimeout",
    "sslmode",
    "tcpkeepalive",
    "targetservertype",
}


class JdbcSmokeError(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def executable(program: str) -> str:
    located = shutil.which(program)
    if located:
        return located
    if Path(program).is_file():
        return str(Path(program).resolve())
    raise JdbcSmokeError(f"Executable is unavailable: {program}")


def _canonical_query_key(key: str) -> str:
    return re.sub(r"[^a-z0-9]", "", key.lower())


def jdbc_endpoint(value: str) -> dict[str, str | int]:
    prefix = "jdbc:postgresql://"
    if not value.startswith(prefix):
        raise JdbcSmokeError("jdbc-url must start with jdbc:postgresql://")
    parsed = urlsplit(value[len("jdbc:"):])
    try:
        port = parsed.port
    except ValueError as exc:
        raise JdbcSmokeError(f"jdbc-url has an invalid port: {exc}") from exc
    query_keys = [_canonical_query_key(key) for key, _ in parse_qsl(parsed.query)]
    credential_keys = {
        "auth",
        "credential",
        "credentials",
        "passwd",
        "password",
        "pwd",
        "secret",
        "sslkey",
        "sslkeypass",
        "sslkeypassword",
        "sslkeypassphrase",
        "sslpass",
        "sslpassword",
        "sslpassphrase",
        "token",
        "user",
        "username",
    }
    if any(
        key in credential_keys or "password" in key or "secret" in key or
        key.endswith("token")
        for key in query_keys
    ):
        raise JdbcSmokeError("jdbc-url must not contain credential-bearing properties")
    unsupported = sorted(set(query_keys) - SAFE_QUERY_KEYS)
    if (
        parsed.hostname is None
        or not parsed.hostname
        or parsed.username is not None
        or parsed.password is not None
        or parsed.fragment
        or unsupported
    ):
        raise JdbcSmokeError(
            "jdbc-url must name a host and use only reviewed non-secret properties"
        )
    host = parsed.hostname
    rendered_host = f"[{host}]" if ":" in host else host
    port = port or 5432
    endpoint = f"{prefix}{rendered_host}:{port}"
    endpoint += parsed.path
    return {
        "endpoint": endpoint,
        "host": host,
        "port": port,
        "database": parsed.path.lstrip("/"),
    }


def validate_jdbc_url(value: str) -> str:
    jdbc_endpoint(value)
    return value


def validate_driver(jar: Path, expected_sha: str, revision: str) -> str:
    if not jar.is_file():
        raise JdbcSmokeError(f"PostgreSQL JDBC JAR does not exist: {jar}")
    if not re.fullmatch(r"[0-9a-fA-F]{64}", expected_sha):
        raise JdbcSmokeError("expected-driver-sha256 must be 64 hexadecimal digits")
    if not revision.strip():
        raise JdbcSmokeError("driver-revision must be nonempty")
    actual = sha256_file(jar)
    if actual != expected_sha.lower():
        raise JdbcSmokeError("PostgreSQL JDBC JAR SHA-256 does not match")
    try:
        with zipfile.ZipFile(jar) as archive:
            if "org/postgresql/Driver.class" not in archive.namelist():
                raise JdbcSmokeError("JAR does not contain org.postgresql.Driver")
    except zipfile.BadZipFile as exc:
        raise JdbcSmokeError("PostgreSQL JDBC artifact is not a readable JAR") from exc
    return actual


def checkout_revision() -> str:
    completed = subprocess.run(
        ["git", "-C", str(REPOSITORY_ROOT), "rev-parse", "HEAD"],
        check=False,
        capture_output=True,
        text=True,
    )
    if completed.returncode != 0:
        raise JdbcSmokeError("Cannot determine the current ThemisDB checkout revision")
    revision = completed.stdout.strip().lower()
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise JdbcSmokeError("Current ThemisDB checkout revision is not a full SHA")
    return revision


def validate_server_identity(args: argparse.Namespace) -> dict[str, str]:
    if args.listener_fixture:
        return {}
    required = (
        args.server_binary,
        args.server_config,
        args.expected_server_sha256,
        args.expected_server_config_sha256,
        args.server_source_revision,
    )
    if any(value is None or not str(value).strip() for value in required):
        raise JdbcSmokeError(
            "Direct server JDBC smoke requires server binary/config, expected "
            "hashes and a source revision"
        )
    assert args.server_binary is not None
    assert args.server_config is not None
    if not args.server_binary.is_file():
        raise JdbcSmokeError("ThemisDB server binary does not exist")
    if not args.server_config.is_file():
        raise JdbcSmokeError("ThemisDB server config does not exist")
    for name, expected in (
        ("server", args.expected_server_sha256),
        ("server config", args.expected_server_config_sha256),
    ):
        if not re.fullmatch(r"[0-9a-fA-F]{64}", expected or ""):
            raise JdbcSmokeError(f"{name} SHA-256 must contain 64 hexadecimal digits")
    server_sha = sha256_file(args.server_binary)
    config_sha = sha256_file(args.server_config)
    if server_sha != args.expected_server_sha256.lower():
        raise JdbcSmokeError("ThemisDB server binary SHA-256 does not match")
    if config_sha != args.expected_server_config_sha256.lower():
        raise JdbcSmokeError("ThemisDB server config SHA-256 does not match")
    revision = checkout_revision()
    if revision != args.server_source_revision.lower():
        raise JdbcSmokeError(
            "ThemisDB server source revision does not match the checkout HEAD"
        )
    return {
        "server_binary_sha256": server_sha,
        "server_config_sha256": config_sha,
        "server_source_revision": revision,
    }


def terminate_fixture(process: subprocess.Popen[str]) -> None:
    if process.poll() is not None:
        return
    try:
        process.communicate(input="stop\n", timeout=10)
    except subprocess.TimeoutExpired:
        process.terminate()
        process.wait(timeout=10)


def run(args: argparse.Namespace) -> int:
    java = executable(args.java)
    javac = executable(args.javac)
    driver_sha = validate_driver(
        args.driver_jar, args.expected_driver_sha256, args.driver_revision
    )
    server_identity = validate_server_identity(args)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    stdout_path = args.output_dir / "jdbc-smoke.stdout.log"
    stderr_path = args.output_dir / "jdbc-smoke.stderr.log"
    manifest_path = args.output_dir / "jdbc-smoke-manifest.json"
    if (
        any(path.exists() for path in (stdout_path, stderr_path, manifest_path))
        and not args.overwrite
    ):
        raise JdbcSmokeError(f"Refusing to overwrite existing outputs in {args.output_dir}")

    fixture: subprocess.Popen[str] | None = None
    jdbc_url = args.jdbc_url
    fixture_output = ""
    try:
        if args.listener_fixture:
            fixture = subprocess.Popen(
                [str(args.listener_fixture.resolve())],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            assert fixture.stdout is not None
            deadline = time.monotonic() + args.startup_timeout
            port = None
            while time.monotonic() < deadline and port is None:
                line = fixture.stdout.readline()
                fixture_output += line
                if line.startswith("JDBC_FIXTURE_PORT="):
                    port = int(line.split("=", 1)[1])
                elif fixture.poll() is not None:
                    stderr = fixture.stderr.read() if fixture.stderr else ""
                    raise JdbcSmokeError(
                        f"JDBC listener fixture exited before readiness: {stderr}"
                    )
            if port is None:
                raise JdbcSmokeError("JDBC listener fixture did not become ready")
            jdbc_url = (
                f"jdbc:postgresql://127.0.0.1:{port}/jdbc_smoke?"
                "sslmode=prefer&prepareThreshold=1&binaryTransfer=true&"
                "binaryTransferEnable=16,20,21,23,25,700,701,1043,1082,1114,1700"
            )
        jdbc_url = validate_jdbc_url(jdbc_url)
        endpoint = jdbc_endpoint(jdbc_url)

        with tempfile.TemporaryDirectory(prefix="themis-jdbc-smoke-") as temporary:
            classes = Path(temporary)
            compile_command = [
                javac,
                "-encoding",
                "UTF-8",
                "-cp",
                str(args.driver_jar),
                "-d",
                str(classes),
                str(SOURCE),
            ]
            compiled = subprocess.run(
                compile_command,
                check=False,
                capture_output=True,
                text=True,
            )
            if compiled.returncode != 0:
                stdout_path.write_text(compiled.stdout, encoding="utf-8")
                stderr_path.write_text(compiled.stderr, encoding="utf-8")
                raise JdbcSmokeError(
                    f"JDBC harness compilation failed; logs retained in {args.output_dir}"
                )
            command = [
                java,
                "-cp",
                os.pathsep.join((str(classes), str(args.driver_jar))),
                "PostgresJdbcSmoke",
                jdbc_url,
                args.username,
                EXPECTED_SERVER_IDENTITY,
            ]
            if args.server_source_revision:
                command.append(args.server_source_revision.lower())
            completed = subprocess.run(
                command,
                check=False,
                capture_output=True,
                text=True,
                timeout=args.timeout,
            )
        stdout_path.write_text(
            fixture_output + completed.stdout,
            encoding="utf-8",
        )
        stderr_path.write_text(completed.stderr, encoding="utf-8")
        if completed.returncode != 0:
            raise JdbcSmokeError(
                f"JDBC smoke failed with exit code {completed.returncode}; "
                f"logs retained in {args.output_dir}"
            )
        if "JDBC_SMOKE_OK" not in completed.stdout:
            raise JdbcSmokeError(
                "JDBC process exited without the required success marker"
            )
        identity_lines = [
            line.removeprefix("JDBC_SERVER_IDENTITY=")
            for line in completed.stdout.splitlines()
            if line.startswith("JDBC_SERVER_IDENTITY=")
        ]
        if len(identity_lines) != 1 or EXPECTED_SERVER_IDENTITY not in identity_lines[0]:
            raise JdbcSmokeError(
                "JDBC process did not return the expected ThemisDB server identity"
            )
        manifest = {
            "schema_version": 2,
            "status": "passed",
            "scope": "bounded PostgreSQL JDBC interoperability smoke",
            "driver_revision": args.driver_revision,
            "driver_sha256": driver_sha,
            "endpoint": endpoint["endpoint"],
            "host": endpoint["host"],
            "port": endpoint["port"],
            "username": args.username,
            "java_source_sha256": sha256_file(SOURCE),
            "runner_source_sha256": sha256_file(Path(__file__).resolve()),
            "expected_server_identity": EXPECTED_SERVER_IDENTITY,
            "server_identity": identity_lines[0],
            "command_marker": "JDBC_SMOKE_OK",
            **server_identity,
        }
        manifest_path.write_text(
            json.dumps(manifest, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        return 0
    finally:
        if fixture is not None:
            terminate_fixture(fixture)


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser(
        description="Run a fail-closed pinned PostgreSQL JDBC smoke."
    )
    target = result.add_mutually_exclusive_group(required=True)
    target.add_argument("--listener-fixture", type=Path)
    target.add_argument("--jdbc-url")
    result.add_argument("--server-binary", type=Path)
    result.add_argument("--server-config", type=Path)
    result.add_argument("--expected-server-sha256")
    result.add_argument("--expected-server-config-sha256")
    result.add_argument("--server-source-revision")
    result.add_argument("--driver-jar", type=Path, required=True)
    result.add_argument("--expected-driver-sha256", required=True)
    result.add_argument("--driver-revision", required=True)
    result.add_argument("--java", default="java")
    result.add_argument("--javac", default="javac")
    result.add_argument("--username", default="jdbc_smoke")
    result.add_argument("--startup-timeout", type=int, default=30)
    result.add_argument("--timeout", type=int, default=60)
    result.add_argument(
        "--output-dir",
        type=Path,
        default=Path("postgres-jdbc-smoke-results"),
    )
    result.add_argument(
        "--overwrite",
        action="store_true",
        help="Explicitly replace prior smoke logs and manifest",
    )
    return result


def main() -> int:
    try:
        return run(parser().parse_args())
    except (JdbcSmokeError, subprocess.TimeoutExpired) as exc:
        print(f"jdbc-smoke: error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
