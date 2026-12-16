#!/usr/bin/env python3
"""Fail-closed request and manifest checks for the DevDB VSIX workflow."""

import json
import os
from pathlib import Path
import re
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[2]
EXTENSION = ROOT / "tools" / "themisdb-devdb-vscode"
VERSION = re.compile(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\Z")


def validate_request(env):
    if env.get("EVENT_NAME") not in ("schedule", "workflow_dispatch"):
        raise ValueError("Only the nightly schedule and manual dispatches are allowed")
    if env.get("REPOSITORY") != "makr-code/ThemisDB":
        raise ValueError("Publishing is restricted to makr-code/ThemisDB")
    if env.get("REF") != "refs/heads/develop":
        raise ValueError("Publishing is restricted to refs/heads/develop")


def validate_manifest(manifest, env):
    if manifest.get("publisher") != "makr-code":
        raise ValueError("Extension publisher must be makr-code; verify Marketplace ownership")
    if not isinstance(manifest.get("name"), str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]*", manifest["name"]):
        raise ValueError("Invalid extension name")
    version = manifest.get("version")
    if not isinstance(version, str) or not VERSION.fullmatch(version):
        raise ValueError("Extension version must be a stable MAJOR.MINOR.PATCH")


def read_source(env):
    manifest_path = EXTENSION / "package.json"
    if not manifest_path.is_file() or not (EXTENSION / "package-lock.json").is_file():
        raise ValueError("DevDB extension prerequisite missing: integrate package.json and package-lock.json into develop first")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    validate_manifest(manifest, env)
    if not all(manifest.get("scripts", {}).get(script) for script in ("build", "test")):
        raise ValueError("DevDB extension must provide build and focused test scripts")
    return manifest


def validate_artifact(path, env):
    source = read_source(env)
    with zipfile.ZipFile(path) as archive:
        if archive.namelist().count("extension/package.json") != 1:
            raise ValueError("VSIX must contain exactly one extension/package.json")
        packaged = json.loads(archive.read("extension/package.json"))
    validate_manifest(packaged, env)
    if any(packaged.get(key) != source.get(key) for key in ("publisher", "name", "version")):
        raise ValueError("VSIX identity differs from checked source")


def marketplace_version(source_version, run_number, run_attempt):
    match = VERSION.fullmatch(source_version) if isinstance(source_version, str) else None
    try:
        run = int(run_number)
        attempt = int(run_attempt)
    except (TypeError, ValueError) as exc:
        raise ValueError("GitHub run number and attempt must be positive integers") from exc
    if match is None:
        raise ValueError("Extension source version must be stable MAJOR.MINOR.PATCH")
    if run < 1 or attempt < 1 or attempt > 999:
        raise ValueError("GitHub run number must be positive and attempt must be 1..999")
    major, minor, base_patch = (int(value) for value in match.groups())
    patch = run * 1_000_000 + base_patch * 1_000 + attempt
    return f"{major}.{minor}.{patch}"


def prepare_version(env):
    manifest_path = EXTENSION / "package.json"
    lock_path = EXTENSION / "package-lock.json"
    if not manifest_path.is_file() or not lock_path.is_file():
        raise ValueError("Cannot prepare Marketplace version without package manifests")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    version = marketplace_version(
        manifest.get("version"), env.get("RUN_NUMBER"), env.get("RUN_ATTEMPT")
    )
    manifest["version"] = version
    lock["version"] = version
    root_package = lock.get("packages", {}).get("")
    if not isinstance(root_package, dict):
        raise ValueError("package-lock.json is missing its root package record")
    root_package["version"] = version
    manifest_path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    lock_path.write_text(json.dumps(lock, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return version


def main():
    command = sys.argv[1]
    if command == "request":
        validate_request(os.environ)
    elif command == "source":
        read_source(os.environ)
    elif command == "artifact":
        validate_artifact(sys.argv[2], os.environ)
    elif command == "prepare-version":
        print(prepare_version(os.environ))
    else:
        raise ValueError("Unknown validation command")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, IndexError, zipfile.BadZipFile) as exc:
        print(f"DevDB release validation failed: {exc}", file=sys.stderr)
        sys.exit(1)
