#!/usr/bin/env python3
"""Generate and verify cross-platform ThemisDB source and binary provenance."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import uuid
from pathlib import Path
from typing import Any, Iterable


SOURCE_MANIFEST_KIND = "themisdb.source-provenance-manifest"
RELEASE_MANIFEST_KIND = "themisdb.release-provenance-manifest"
POLICY_PATH = ".github/source-provenance-policy.json"
LANE_MANIFEST_NAME = "release-build-manifest.json"
PACKAGE_SUFFIXES = (".tar.gz", ".tgz", ".zip", ".deb", ".rpm", ".msi", ".dmg")
SHA256_PATTERN = re.compile(r"^[0-9a-f]{64}$")
SHA1_PATTERN = re.compile(r"^[0-9a-f]{40}$")


class ProvenanceError(RuntimeError):
    """Raised when provenance input is malformed or does not match disk state."""


def read_json(path: Path) -> dict[str, Any]:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise ProvenanceError(f"Cannot read JSON file {path}: {exc}") from exc
    if not isinstance(payload, dict):
        raise ProvenanceError(f"Expected a JSON object in {path}")
    return payload


def write_json(path: Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(payload, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )


def sha256_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def repository_commit(repo_root: Path) -> str:
    try:
        result = subprocess.run(
            ("git", "rev-parse", "HEAD"),
            cwd=repo_root,
            check=True,
            capture_output=True,
            text=True,
        )
    except (OSError, subprocess.CalledProcessError) as exc:
        raise ProvenanceError("Cannot resolve the repository commit") from exc
    commit = result.stdout.strip()
    if not SHA1_PATTERN.fullmatch(commit):
        raise ProvenanceError(f"Invalid repository commit {commit!r}")
    return commit


def tracked_files(repo_root: Path) -> list[str]:
    try:
        result = subprocess.run(
            ("git", "ls-files", "-z"),
            cwd=repo_root,
            check=True,
            capture_output=True,
        )
    except (OSError, subprocess.CalledProcessError) as exc:
        raise ProvenanceError("Cannot enumerate tracked repository files") from exc
    return sorted(
        path.decode("utf-8", errors="strict")
        for path in result.stdout.split(b"\0")
        if path
    )


def load_policy(repo_root: Path, policy_path: Path) -> dict[str, Any]:
    policy = read_json(policy_path)
    if policy.get("schema_version") != 1:
        raise ProvenanceError("Unsupported source provenance policy schema")
    try:
        manufacturer_guid = str(uuid.UUID(str(policy["manufacturer_guid"])))
    except (KeyError, ValueError) as exc:
        raise ProvenanceError("Source provenance policy has an invalid manufacturer_guid") from exc
    repository = str(policy.get("repository", "")).strip()
    if not repository:
        raise ProvenanceError("Source provenance policy is missing repository")
    for key in ("source_roots", "source_suffixes", "exclude_prefixes"):
        if not isinstance(policy.get(key), list) or not all(
            isinstance(value, str) and value for value in policy[key]
        ):
            raise ProvenanceError(f"Source provenance policy has invalid {key}")
    filenames = policy.get("source_filenames", [])
    if not isinstance(filenames, list) or not all(isinstance(value, str) for value in filenames):
        raise ProvenanceError("Source provenance policy has invalid source_filenames")
    policy["manufacturer_guid"] = manufacturer_guid
    policy["repository"] = repository
    return policy


def is_source_path(path: str, policy: dict[str, Any]) -> bool:
    normalized = path.replace("\\", "/")
    if any(
        normalized.startswith(prefix) or normalized == prefix.rstrip("/")
        for prefix in policy["exclude_prefixes"]
    ):
        return False
    if not any(
        normalized.startswith(root.rstrip("/") + "/") or normalized == root.rstrip("/")
        for root in policy["source_roots"]
    ):
        name = Path(normalized).name
        if name not in policy["source_filenames"]:
            return False
    suffix = Path(normalized).suffix.lower()
    name = Path(normalized).name
    return suffix in policy["source_suffixes"] or name in policy["source_filenames"]


def source_manifest(repo_root: Path, policy: dict[str, Any], paths: Iterable[str] | None = None) -> dict[str, Any]:
    manufacturer = uuid.UUID(policy["manufacturer_guid"])
    records: list[dict[str, Any]] = []
    for relative in paths or tracked_files(repo_root):
        if not is_source_path(relative, policy):
            continue
        source = repo_root / Path(relative)
        if source.is_symlink():
            raise ProvenanceError(f"Source path is a symbolic link: {relative}")
        if not source.is_file():
            continue
        raw = source.read_bytes()
        normalized = raw.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
        records.append(
            {
                "path": relative,
                "source_id": str(uuid.uuid5(manufacturer, relative)),
                "sha256": sha256_bytes(raw),
                "normalized_sha256": sha256_bytes(normalized),
                "size_bytes": len(raw),
            }
        )
    if not records:
        raise ProvenanceError("Source provenance inventory is empty")
    ids = [record["source_id"] for record in records]
    if len(ids) != len(set(ids)):
        raise ProvenanceError("Source provenance policy produced duplicate source IDs")
    return {
        "format_version": 1,
        "kind": SOURCE_MANIFEST_KIND,
        "manufacturer_guid": policy["manufacturer_guid"],
        "repository": policy["repository"],
        "commit_sha": repository_commit(repo_root),
        "id_algorithm": "uuid5(manufacturer_guid,path)",
        "hash_algorithm": "sha256",
        "source_count": len(records),
        "sources": records,
    }


def generate_source_manifest(
    repo_root: Path,
    policy_path: Path,
    output_path: Path,
) -> dict[str, Any]:
    policy = load_policy(repo_root, policy_path)
    manifest = source_manifest(repo_root, policy)
    write_json(output_path, manifest)
    return manifest


def verify_source_manifest(
    repo_root: Path,
    policy_path: Path,
    manifest_path: Path,
) -> dict[str, Any]:
    expected = source_manifest(repo_root, load_policy(repo_root, policy_path))
    actual = read_json(manifest_path)
    if actual != expected:
        missing = {
            record["path"]
            for record in expected["sources"]
            if record not in actual.get("sources", [])
        }
        changed = {
            record.get("path", "")
            for record in actual.get("sources", [])
            if record not in expected["sources"]
        }
        details = []
        if missing:
            details.append(f"missing or changed: {', '.join(sorted(missing)[:10])}")
        if changed:
            details.append(f"unexpected or stale: {', '.join(sorted(changed)[:10])}")
        raise ProvenanceError(
            "Source provenance manifest does not match tracked sources"
            + (f" ({'; '.join(details)})" if details else "")
        )
    return actual


def detect_binary_format(path: Path) -> str | None:
    with path.open("rb") as stream:
        magic = stream.read(16)
    if magic.startswith(b"MZ"):
        return "pe"
    if magic.startswith(b"\x7fELF"):
        return "elf"
    mach_o_magics = {
        b"\xfe\xed\xfa\xce",
        b"\xfe\xed\xfa\xcf",
        b"\xce\xfa\xed\xfe",
        b"\xcf\xfa\xed\xfe",
        b"\xca\xfe\xba\xbe",
        b"\xbe\xba\xfe\xca",
    }
    if len(magic) >= 4 and magic[:4] in mach_o_magics:
        return "macho"
    return None


def inventory_binaries(roots: Iterable[Path]) -> list[dict[str, Any]]:
    records: list[dict[str, Any]] = []
    seen_resolved: set[Path] = set()
    for root in roots:
        if not root.is_dir():
            raise ProvenanceError(f"Binary inventory root does not exist: {root}")
        for path in sorted(root.rglob("*")):
            if path.is_symlink():
                continue
            if not path.is_file():
                continue
            binary_format = detect_binary_format(path)
            if binary_format is None:
                continue
            resolved = path.resolve()
            if resolved in seen_resolved:
                continue
            seen_resolved.add(resolved)
            records.append(
                {
                    "path": path.relative_to(root).as_posix(),
                    "format": binary_format,
                    "sha256": sha256_file(path),
                    "size_bytes": path.stat().st_size,
                }
            )
    records.sort(key=lambda record: (record["format"], record["path"], record["sha256"]))
    return records


def package_records(package_dir: Path) -> list[dict[str, Any]]:
    if not package_dir.is_dir():
        raise ProvenanceError(f"Package directory does not exist: {package_dir}")
    records = []
    for path in sorted(package_dir.iterdir()):
        if path.is_file() and path.name.endswith(PACKAGE_SUFFIXES):
            records.append(
                {
                    "name": path.name,
                    "sha256": sha256_file(path),
                    "size_bytes": path.stat().st_size,
                }
            )
    if not records:
        raise ProvenanceError(f"No release packages found in {package_dir}")
    return records


def lane_manifest_paths(package_dir: Path) -> list[Path]:
    candidates = sorted(package_dir.glob("release-build-manifest-*.json"))
    if not candidates:
        legacy = package_dir / LANE_MANIFEST_NAME
        if legacy.is_file():
            candidates = [legacy]
    if not candidates:
        raise ProvenanceError("No release lane manifests found")
    return candidates


def aggregate_release_manifest(
    source_manifest_path: Path,
    package_dir: Path,
    output_path: Path,
) -> dict[str, Any]:
    source = read_json(source_manifest_path)
    if source.get("kind") != SOURCE_MANIFEST_KIND:
        raise ProvenanceError("Invalid source manifest kind")
    source_hash = sha256_file(source_manifest_path)
    actual_packages = package_records(package_dir)
    lanes = []
    expected_package_names: set[str] = set()
    expected_package_hashes: dict[str, str] = {}
    commit_sha = source.get("commit_sha")
    manufacturer_guid = source.get("manufacturer_guid")
    for path in lane_manifest_paths(package_dir):
        lane = read_json(path)
        lane_source = lane.get("source_provenance")
        if not isinstance(lane_source, dict):
            raise ProvenanceError(f"Lane manifest is missing source provenance: {path.name}")
        if lane_source.get("sha256") != source_hash:
            raise ProvenanceError(
                f"Lane manifest {path.name} is bound to a different source manifest"
            )
        identity = lane.get("identity")
        if not isinstance(identity, dict):
            raise ProvenanceError(f"Lane manifest {path.name} has no identity")
        if identity.get("source_sha") != commit_sha:
            raise ProvenanceError(f"Lane manifest {path.name} uses another source commit")
        binaries = lane.get("binaries")
        if not isinstance(binaries, list):
            raise ProvenanceError(f"Lane manifest {path.name} has no binary inventory")
        lane_packages = lane.get("packages")
        if not isinstance(lane_packages, list) or not lane_packages:
            raise ProvenanceError(f"Lane manifest {path.name} has no package records")
        for package in lane_packages:
            name = str(package.get("name", ""))
            digest = str(package.get("sha256", ""))
            if not name or not SHA256_PATTERN.fullmatch(digest):
                raise ProvenanceError(f"Lane manifest {path.name} has an invalid package record")
            if name in expected_package_hashes:
                raise ProvenanceError(f"Duplicate package name across lanes: {name}")
            expected_package_hashes[name] = digest
            expected_package_names.add(name)
        lanes.append(
            {
                "name": path.name,
                "sha256": sha256_file(path),
                "identity": identity,
                "binary_count": len(binaries),
                "binaries": binaries,
            }
        )
    package_by_name = {record["name"]: record["sha256"] for record in actual_packages}
    if package_by_name != expected_package_hashes:
        raise ProvenanceError("Release package set or SHA-256 values differ from lane manifests")
    manifest = {
        "format_version": 1,
        "kind": RELEASE_MANIFEST_KIND,
        "manufacturer_guid": manufacturer_guid,
        "repository": source.get("repository"),
        "commit_sha": commit_sha,
        "source_manifest": {
            "name": source_manifest_path.name,
            "sha256": source_hash,
            "source_count": source.get("source_count"),
        },
        "lanes": sorted(lanes, key=lambda lane: lane["name"]),
        "packages": actual_packages,
        "verification": {
            "source": "canonical tracked-source hash comparison",
            "binaries": "install-tree magic/header and SHA-256 comparison",
            "packages": "lane package SHA-256 comparison",
            "manufacturer": "GitHub Actions OIDC Sigstore certificate identity",
        },
    }
    write_json(output_path, manifest)
    return manifest


def verify_release_manifest(
    source_manifest_path: Path,
    package_dir: Path,
    manifest_path: Path,
) -> dict[str, Any]:
    expected_path = package_dir / ".release-provenance.expected.json"
    try:
        expected = aggregate_release_manifest(source_manifest_path, package_dir, expected_path)
        actual = read_json(manifest_path)
        if actual != expected:
            raise ProvenanceError("Release provenance manifest does not match release contents")
        return actual
    finally:
        expected_path.unlink(missing_ok=True)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    source = subparsers.add_parser("generate-source")
    source.add_argument("--repo-root", type=Path, default=Path("."))
    source.add_argument("--policy", type=Path)
    source.add_argument("--output", type=Path, required=True)

    verify_source = subparsers.add_parser("verify-source")
    verify_source.add_argument("--repo-root", type=Path, default=Path("."))
    verify_source.add_argument("--policy", type=Path)
    verify_source.add_argument("--manifest", type=Path, required=True)

    aggregate = subparsers.add_parser("aggregate-release")
    aggregate.add_argument("--source-manifest", type=Path, required=True)
    aggregate.add_argument("--package-dir", type=Path, required=True)
    aggregate.add_argument("--output", type=Path, required=True)

    verify_release = subparsers.add_parser("verify-release")
    verify_release.add_argument("--source-manifest", type=Path, required=True)
    verify_release.add_argument("--package-dir", type=Path, required=True)
    verify_release.add_argument("--manifest", type=Path, required=True)

    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv or sys.argv[1:])
    try:
        if args.command in {"generate-source", "verify-source"}:
            repo_root = args.repo_root.resolve()
            policy_path = (args.policy or repo_root / POLICY_PATH).resolve()
            if args.command == "generate-source":
                manifest = generate_source_manifest(repo_root, policy_path, args.output.resolve())
                print(
                    f"Generated source provenance for {manifest['source_count']} tracked files "
                    f"at {args.output}"
                )
            else:
                verify_source_manifest(repo_root, policy_path, args.manifest.resolve())
                print(f"Verified source provenance manifest {args.manifest}")
        elif args.command == "aggregate-release":
            manifest = aggregate_release_manifest(
                args.source_manifest.resolve(),
                args.package_dir.resolve(),
                args.output.resolve(),
            )
            print(
                f"Aggregated release provenance for {len(manifest['lanes'])} lanes and "
                f"{len(manifest['packages'])} packages"
            )
        else:
            verify_release_manifest(
                args.source_manifest.resolve(),
                args.package_dir.resolve(),
                args.manifest.resolve(),
            )
            print(f"Verified release provenance manifest {args.manifest}")
    except ProvenanceError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
