#!/usr/bin/env python3
"""Validate the one-source publishing metadata consumed by all release targets."""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path


TAG_RE = re.compile(r"^[a-z0-9][a-z0-9+._-]{0,39}$")
URL_RE = re.compile(r"^https://[^\s\\]+$")
VERSION_RE = re.compile(r"^v?\d+\.\d+\.\d+(?:-[0-9A-Za-z][0-9A-Za-z.-]*)?$")


class MetadataValidationError(RuntimeError):
    pass


def require_mapping(parent: dict[str, object], name: str) -> dict[str, object]:
    value = parent.get(name)
    if not isinstance(value, dict):
        raise MetadataValidationError(f"{name} must be an object")
    return value


def require_string(mapping: dict[str, object], name: str) -> str:
    value = mapping.get(name)
    if not isinstance(value, str) or not value.strip():
        raise MetadataValidationError(f"{name} must be a non-empty string")
    return value.strip()


def require_url(mapping: dict[str, object], name: str) -> str:
    value = require_string(mapping, name)
    if not URL_RE.fullmatch(value):
        raise MetadataValidationError(f"{name} must be an HTTPS URL")
    return value


def validate(root: Path, version: str) -> dict[str, object]:
    path = root / "packaging" / "PUBLISHING_METADATA.json"
    if not path.is_file():
        raise MetadataValidationError(f"Missing publishing metadata: {path}")
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise MetadataValidationError(f"Invalid publishing metadata: {error}") from error
    if not isinstance(data, dict) or data.get("schema_version") != 1:
        raise MetadataValidationError("Publishing metadata requires schema_version 1.")

    product = require_mapping(data, "product")
    github = require_mapping(data, "github_release")
    docker = require_mapping(data, "docker_hub")
    winget = require_mapping(data, "winget")

    for key in (
        "name",
        "repository",
        "short_description",
        "description",
        "publisher",
        "copyright",
        "license",
    ):
        require_string(product, key)
    for key in (
        "project_url",
        "homepage_url",
        "documentation_url",
        "support_url",
        "source_url",
        "logo_url",
    ):
        require_url(product, key)

    if not VERSION_RE.fullmatch(version):
        raise MetadataValidationError(f"Invalid version '{version}'.")
    tag_version = version if version.startswith("v") else f"v{version}"
    rendered_logo = require_url(product, "logo_url").replace(
        "{{RELEASE_VERSION}}", tag_version
    )
    logo_asset = root / require_string(product, "logo_asset")
    if not logo_asset.is_file() or logo_asset.stat().st_size == 0:
        raise MetadataValidationError(f"Logo asset is missing or empty: {logo_asset}")

    tags = product.get("tags")
    if (
        not isinstance(tags, list)
        or not tags
        or not all(isinstance(tag, str) and TAG_RE.fullmatch(tag) for tag in tags)
    ):
        raise MetadataValidationError("product.tags must be a non-empty WinGet-safe list.")

    for key in ("name_template", "nightly_name_template", "overview_heading", "overview"):
        require_string(github, key)
    require_url(github, "documentation_note") if require_string(
        github, "documentation_note"
    ).startswith("https://") else None
    require_string(github, "security_note")

    if str(docker.get("repository")) == "":
        raise MetadataValidationError("docker_hub.repository must be non-empty.")
    require_string(docker, "overview_file")
    require_url(docker, "documentation_url")
    categories = docker.get("categories")
    if not isinstance(categories, list) or not categories or not all(
        isinstance(category, str) and category.strip() for category in categories
    ):
        raise MetadataValidationError("docker_hub.categories must be non-empty.")
    immutable = require_mapping(docker, "immutable_tags")
    if not isinstance(immutable.get("enabled"), bool) or not isinstance(
        immutable.get("rules"), list
    ):
        raise MetadataValidationError("docker_hub.immutable_tags is invalid.")
    require_mapping(docker, "manual_fields")

    for key in (
        "package_identifier",
        "preview_package_identifier",
        "package_name",
        "preview_package_name",
        "moniker",
        "preview_moniker",
        "short_description_de",
    ):
        require_string(winget, key)
    winget_tags = winget.get("tags")
    if (
        not isinstance(winget_tags, list)
        or not winget_tags
        or not all(isinstance(tag, str) and TAG_RE.fullmatch(tag) for tag in winget_tags)
    ):
        raise MetadataValidationError("winget.tags must be a non-empty WinGet-safe list.")

    if not str(product["short_description"]) == str(product["short_description"]).strip():
        raise MetadataValidationError("short_description must not include surrounding whitespace.")
    if len(str(product["short_description"])) > 100:
        raise MetadataValidationError("short_description exceeds Docker Hub 100 characters.")

    return {
        "version": tag_version,
        "product": str(product["name"]),
        "repository": str(product["repository"]),
        "docker_repository": str(docker["repository"]),
        "winget_package": str(winget["package_identifier"]),
        "winget_preview_package": str(winget["preview_package_identifier"]),
        "logo_asset": logo_asset.relative_to(root).as_posix(),
        "logo_url": rendered_logo,
        "categories": categories,
        "tags": tags,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        report = validate(args.root.resolve(), args.version)
    except (MetadataValidationError, OSError) as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(
            json.dumps(report, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
    print(json.dumps(report, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
