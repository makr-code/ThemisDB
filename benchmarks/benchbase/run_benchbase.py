#!/usr/bin/env python3
"""Fail-closed orchestration for pinned BenchBase reference workloads."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any
from urllib.parse import parse_qsl, urlsplit
from xml.etree import ElementTree
from xml.sax.saxutils import escape


HERE = Path(__file__).resolve().parent
DEFAULT_PROFILES = HERE / "benchbase_profiles.json"


class BenchBaseError(RuntimeError):
    """Raised when a BenchBase run is not reproducible or admissible."""


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def result_files(output_dir: Path) -> dict[Path, int]:
    if not output_dir.exists():
        return {}
    return {
        path.resolve(): path.stat().st_size
        for path in output_dir.rglob("*")
        if path.is_file()
    }


def load_profiles(path: Path) -> dict[str, Any]:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise BenchBaseError(f"Cannot read profiles {path}: {exc}") from exc
    if payload.get("schema_version") != 1:
        raise BenchBaseError("Unsupported BenchBase profiles schema_version")
    profiles = payload.get("profiles")
    capabilities = payload.get("capabilities")
    if not isinstance(profiles, dict) or not isinstance(capabilities, dict):
        raise BenchBaseError("profiles and capabilities must be JSON objects")
    return payload


def require_capabilities(payload: dict[str, Any]) -> None:
    blocked = capability_blockers(payload)
    if blocked:
        names = ", ".join(blocked)
        raise BenchBaseError(
            f"BenchBase is blocked by unverified ThemisDB capabilities: {names}"
        )
    if payload.get("status") != "verified":
        raise BenchBaseError("BenchBase suite status must be 'verified' before execution")


def capability_blockers(payload: dict[str, Any]) -> list[str]:
    return sorted(
        name
        for name, item in payload["capabilities"].items()
        if item.get("verified") is not True
    )


def _require_positive(name: str, value: int) -> int:
    if isinstance(value, bool) or value <= 0:
        raise argparse.ArgumentTypeError(f"{name} must be a positive integer")
    return value


def validate_jdbc_url(value: str) -> str:
    prefix = "jdbc:postgresql://"
    if not value.startswith(prefix):
        raise BenchBaseError("jdbc-url must start with jdbc:postgresql://")
    parsed = urlsplit(value[len("jdbc:"):])
    forbidden = {key.lower() for key, _ in parse_qsl(parsed.query)}
    if (
        parsed.hostname is None
        or parsed.username is not None
        or parsed.password is not None
        or forbidden.intersection({"user", "username", "password"})
    ):
        raise BenchBaseError("jdbc-url must not embed credentials and must name a host")
    return value


def positive_int(name: str):
    def parse(value: str) -> int:
        try:
            parsed = int(value)
        except ValueError as exc:
            raise argparse.ArgumentTypeError(f"{name} must be an integer") from exc
        return _require_positive(name, parsed)

    return parse


def rate_limit_value(value: str) -> str:
    if value == "unlimited":
        return value
    try:
        parsed = int(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(
            "rate-limit must be 'unlimited' or a positive integer"
        ) from exc
    _require_positive("rate-limit", parsed)
    return value


def render_config(
    template_path: Path,
    *,
    jdbc_url: str,
    username: str,
    password: str,
    batch_size: int,
    scale_factor: int,
    terminals: int,
    measurement_seconds: int,
    rate_limit: str,
) -> str:
    try:
        rendered = template_path.read_text(encoding="utf-8")
    except OSError as exc:
        raise BenchBaseError(f"Cannot read template {template_path}: {exc}") from exc
    replacements = {
        "JDBC_URL": escape(jdbc_url),
        "JDBC_USERNAME": escape(username),
        "JDBC_PASSWORD": escape(password),
        "BATCH_SIZE": str(batch_size),
        "SCALE_FACTOR": str(scale_factor),
        "TERMINALS": str(terminals),
        "MEASUREMENT_SECONDS": str(measurement_seconds),
        "RATE_LIMIT": escape(rate_limit),
    }
    for key, value in replacements.items():
        rendered = rendered.replace(f"{{{{{key}}}}}", value)
    if re.search(r"\{\{[^{}]+\}\}", rendered):
        raise BenchBaseError("Template contains unresolved placeholders")

    # Ensure the rendered, escaped configuration is valid XML before execution.
    try:
        document = ElementTree.fromstring(rendered)
    except ElementTree.ParseError as exc:
        raise BenchBaseError(f"Rendered config is not valid XML: {exc}") from exc
    if document.findtext("type") != "POSTGRES":
        raise BenchBaseError("Rendered config type must be POSTGRES")
    if document.findtext("driver") != "org.postgresql.Driver":
        raise BenchBaseError("Rendered config must use org.postgresql.Driver")
    return rendered


def build_command(
    *,
    java: str,
    jar: Path,
    benchmark: str,
    config: Path,
    create: bool,
    load: bool,
    execute: bool,
) -> list[str]:
    return [
        java,
        "-jar",
        str(jar),
        "-b",
        benchmark,
        "-c",
        str(config),
        f"--create={'true' if create else 'false'}",
        f"--load={'true' if load else 'false'}",
        f"--execute={'true' if execute else 'false'}",
    ]


def run(args: argparse.Namespace) -> int:
    payload = load_profiles(args.profiles)
    args.jdbc_url = validate_jdbc_url(args.jdbc_url)
    profile = payload["profiles"].get(args.workload)
    if profile is None:
        raise BenchBaseError(f"Unsupported workload: {args.workload}")

    template_path = args.profiles.parent / profile["template"]
    template_path = template_path.resolve()
    try:
        template_path.relative_to(args.profiles.parent.resolve())
    except ValueError as exc:
        raise BenchBaseError("Profile template escapes the BenchBase directory") from exc

    if args.password_env not in os.environ and not args.plan_only:
        raise BenchBaseError(f"Password environment variable is not set: {args.password_env}")
    password = os.environ.get(args.password_env, "<redacted>")
    args.batch_size = _require_positive("batch-size", args.batch_size)
    args.scale_factor = _require_positive("scale-factor", args.scale_factor)
    args.terminals = _require_positive("terminals", args.terminals)
    args.measurement_seconds = _require_positive(
        "measurement-seconds", args.measurement_seconds
    )
    args.rate_limit = rate_limit_value(args.rate_limit)
    rendered = render_config(
        template_path,
        jdbc_url=args.jdbc_url,
        username=args.username,
        password=password,
        batch_size=args.batch_size,
        scale_factor=args.scale_factor,
        terminals=args.terminals,
        measurement_seconds=args.measurement_seconds,
        rate_limit=args.rate_limit,
    )
    rendered_document = ElementTree.fromstring(rendered)
    transaction_names = [
        node.findtext("name")
        for node in rendered_document.findall("./transactiontypes/transactiontype")
    ]
    if (
        rendered_document.findtext("isolation") != profile["isolation"]
        or transaction_names != profile["transactions"]
    ):
        raise BenchBaseError("Rendered workload does not match the pinned profile")
    try:
        require_capabilities(payload)
    except BenchBaseError:
        if not args.plan_only:
            raise

    if args.plan_only:
        placeholder_config = args.output_dir / f"{args.workload}.xml"
        command = build_command(
            java=args.java,
            jar=args.jar,
            benchmark=args.workload,
            config=placeholder_config,
            create=True,
            load=True,
            execute=True,
        )
        print(
            json.dumps(
                {
                    "workload": args.workload,
                    "status": payload.get("status"),
                    "execution_admitted": not capability_blockers(payload)
                    and payload.get("status") == "verified",
                    "blocked_capabilities": capability_blockers(payload),
                    "command": command,
                },
                indent=2,
            )
        )
        return 0

    if not args.jar.is_file():
        raise BenchBaseError(f"BenchBase JAR does not exist: {args.jar}")
    if not re.fullmatch(r"[0-9a-fA-F]{64}", args.expected_jar_sha256):
        raise BenchBaseError("expected-jar-sha256 must contain 64 hexadecimal digits")
    if not args.benchbase_revision.strip():
        raise BenchBaseError("benchbase-revision must be nonempty")
    actual_jar_hash = sha256_file(args.jar)
    if actual_jar_hash != args.expected_jar_sha256.lower():
        raise BenchBaseError("BenchBase JAR SHA-256 does not match the pinned value")
    if shutil.which(args.java) is None and not Path(args.java).is_file():
        raise BenchBaseError(f"Java runtime is unavailable: {args.java}")

    args.output_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = args.output_dir / f"{args.workload}-run-manifest.json"
    stdout_path = args.output_dir / f"{args.workload}-benchbase.stdout.log"
    stderr_path = args.output_dir / f"{args.workload}-benchbase.stderr.log"
    if (
        any(path.exists() for path in (manifest_path, stdout_path, stderr_path))
        and not args.overwrite
    ):
        raise BenchBaseError(f"Refusing to overwrite existing run outputs in {args.output_dir}")
    before_results = result_files(args.output_dir)
    temporary = tempfile.NamedTemporaryFile(
        prefix=f".{args.workload}-",
        suffix=".xml",
        dir=args.output_dir,
        mode="w",
        encoding="utf-8",
        delete=False,
    )
    config_path = Path(temporary.name)
    try:
        temporary.write(rendered)
        temporary.close()
        command = build_command(
            java=args.java,
            jar=args.jar,
            benchmark=args.workload,
            config=config_path,
            create=True,
            load=True,
            execute=True,
        )
        try:
            completed = subprocess.run(
                command,
                cwd=args.output_dir,
                check=False,
                capture_output=True,
                text=True,
            )
        except OSError as exc:
            raise BenchBaseError(f"Cannot start BenchBase: {exc}") from exc
    finally:
        temporary.close()
        config_path.unlink(missing_ok=True)
    stdout_path.write_text(completed.stdout, encoding="utf-8")
    stderr_path.write_text(completed.stderr, encoding="utf-8")
    if completed.returncode != 0:
        raise BenchBaseError(
            f"BenchBase failed with exit code {completed.returncode}: "
            f"{completed.stderr.strip()} (logs retained in {args.output_dir})"
        )
    produced_results = {
        path: size
        for path, size in result_files(args.output_dir).items()
        if path not in before_results or size != before_results[path]
    }
    workload_results = {
        path: size
        for path, size in produced_results.items()
        if path not in {stdout_path.resolve(), stderr_path.resolve()}
    }
    if not workload_results:
        raise BenchBaseError("BenchBase completed without producing or updating results")
    artifacts = [
        {
            "path": str(path.relative_to(args.output_dir.resolve())),
            "sha256": sha256_file(path),
            "bytes": size,
        }
        for path, size in sorted(produced_results.items())
    ]

    manifest = {
        "schema_version": 1,
        "workload": args.workload,
        "status": "completed",
        "benchbase_revision": args.benchbase_revision,
        "benchbase_jar_sha256": actual_jar_hash,
        "profiles_sha256": sha256_file(args.profiles),
        "template_sha256": sha256_file(template_path),
        "jdbc_url": args.jdbc_url,
        "username": args.username,
        "scale_factor": args.scale_factor,
        "terminals": args.terminals,
        "measurement_seconds": args.measurement_seconds,
        "rate_limit": args.rate_limit,
        "batch_size": args.batch_size,
        "isolation": profile["isolation"],
        "transactions": profile["transactions"],
        "artifacts": artifacts,
        "platform": platform.platform(),
        "command": command,
    }
    manifest_path.write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    return 0


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser(
        description="Run fail-closed, pinned BenchBase workloads against ThemisDB."
    )
    result.add_argument("workload", choices=("tpcc", "ycsb", "smallbank"))
    result.add_argument("--profiles", type=Path, default=DEFAULT_PROFILES)
    result.add_argument("--jar", type=Path, default=Path("benchbase.jar"))
    result.add_argument("--expected-jar-sha256", default="")
    result.add_argument("--benchbase-revision", default="")
    result.add_argument("--jdbc-url", required=True)
    result.add_argument("--username", required=True)
    result.add_argument("--password-env", default="THEMIS_BENCHBASE_PASSWORD")
    result.add_argument("--java", default="java")
    result.add_argument("--batch-size", type=positive_int("batch-size"), default=128)
    result.add_argument("--scale-factor", type=positive_int("scale-factor"), default=1)
    result.add_argument("--terminals", type=positive_int("terminals"), default=1)
    result.add_argument(
        "--measurement-seconds",
        type=positive_int("measurement-seconds"),
        default=60,
    )
    result.add_argument("--rate-limit", type=rate_limit_value, default="unlimited")
    result.add_argument("--output-dir", type=Path, default=Path("benchbase-results"))
    result.add_argument("--plan-only", action="store_true")
    result.add_argument("--overwrite", action="store_true")
    return result


def main() -> int:
    try:
        return run(parser().parse_args())
    except BenchBaseError as exc:
        print(f"benchbase: error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
