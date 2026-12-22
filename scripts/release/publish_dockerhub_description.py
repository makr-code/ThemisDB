#!/usr/bin/env python3
"""Render and optionally publish Docker Hub repository documentation."""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import urllib.error
import urllib.request
from pathlib import Path


HUB_LOGIN_URL = "https://hub.docker.com/v2/users/login/"
HUB_REPOSITORY_URL = "https://hub.docker.com/v2/repositories/{repository}/"
HUB_IMMUTABLE_TAGS_URL = (
    "https://hub.docker.com/v2/namespaces/{namespace}/repositories/"
    "{repository}/immutabletags"
)
VERSION_RE = re.compile(r"^v?\d+\.\d+\.\d+(?:-[A-Za-z0-9.-]+)?$")
SUPPORTED_PATCH_FIELDS = ("description", "full_description")


def render_readme(
    template: str, version: str, release_url: str, logo_url: str = ""
) -> str:
    if not VERSION_RE.fullmatch(version):
        raise ValueError(f"Invalid release version '{version}'.")
    if not release_url.startswith("https://"):
        raise ValueError("Release URL must use HTTPS.")
    rendered = (
        template.replace("{{RELEASE_VERSION}}", version)
        .replace("{{RELEASE_URL}}", release_url)
        .replace("{{LOGO_URL}}", logo_url)
    )
    rendered = re.sub(r"\A---\n.*?\n---\n+", "", rendered, count=1, flags=re.DOTALL)
    rendered = rendered.replace(
        "Exact model backend not verifiable from final document text alone.\n\n",
        "",
    )
    unresolved = re.findall(r"\{\{[^}]+\}\}", rendered)
    if unresolved:
        raise ValueError(f"Docker Hub README has unresolved placeholders: {unresolved}")
    if not rendered.strip():
        raise ValueError("Docker Hub README is empty.")
    if len(rendered) > 100_000:
        raise ValueError("Docker Hub README exceeds the registry full-description limit.")
    return rendered


def request_json(
    method: str,
    url: str,
    payload: dict[str, object] | None = None,
    token: str = "",
    auth_scheme: str = "JWT",
) -> dict[str, object]:
    body = None if payload is None else json.dumps(payload).encode("utf-8")
    headers = {"Content-Type": "application/json", "Accept": "application/json"}
    if token:
        headers["Authorization"] = f"{auth_scheme} {token}"
    request = urllib.request.Request(url, data=body, headers=headers, method=method)
    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            content = response.read()
            return json.loads(content) if content else {}
    except urllib.error.HTTPError as error:
        detail = error.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Docker Hub request failed ({error.code}): {detail}") from error
    except urllib.error.URLError as error:
        raise RuntimeError(f"Docker Hub connection failed: {error.reason}") from error


def load_metadata(path: Path, version: str) -> dict[str, object]:
    if not path.is_file():
        raise ValueError(f"Docker Hub metadata file not found: {path}")
    try:
        metadata = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise ValueError(f"Invalid Docker Hub metadata JSON: {error}") from error
    if not isinstance(metadata, dict):
        raise ValueError("Docker Hub metadata root must be a JSON object.")
    product = metadata.get("product")
    docker = metadata.get("docker_hub")
    if not isinstance(product, dict) or not isinstance(docker, dict):
        raise ValueError("Publishing metadata requires product and docker_hub objects.")
    merged = {
        **product,
        **docker,
        "short_description": product.get("short_description"),
        "source_url": product.get("source_url"),
        "logo_asset": product.get("logo_asset"),
        "logo_url": product.get("logo_url"),
    }
    required = (
        "repository",
        "short_description",
        "overview_file",
        "project_url",
        "documentation_url",
        "source_url",
        "logo_asset",
        "logo_url",
        "categories",
        "immutable_tags",
        "manual_fields",
    )
    missing = [name for name in required if name not in merged]
    if missing:
        raise ValueError(f"Docker Hub metadata is missing fields: {', '.join(missing)}")
    categories = merged["categories"]
    if (
        not isinstance(categories, list)
        or not categories
        or not all(isinstance(item, str) and item.strip() for item in categories)
    ):
        raise ValueError("Docker Hub categories must be a non-empty string list.")
    immutable = merged["immutable_tags"]
    if (
        not isinstance(immutable, dict)
        or not isinstance(immutable.get("enabled"), bool)
        or not isinstance(immutable.get("rules"), list)
        or not all(isinstance(rule, str) for rule in immutable["rules"])
    ):
        raise ValueError("Docker Hub immutable_tags requires enabled and string rules.")
    manual = merged["manual_fields"]
    if not isinstance(manual, dict) or not manual:
        raise ValueError("Docker Hub manual_fields must describe portal-only settings.")
    if not re.fullmatch(
        r"[A-Za-z0-9._-]+/[A-Za-z0-9._-]+", str(merged["repository"])
    ):
        raise ValueError(f"Invalid Docker Hub repository '{merged['repository']}'.")
    rendered_metadata = json.loads(
        json.dumps(merged).replace("{{RELEASE_VERSION}}", version)
    )
    for field in ("project_url", "documentation_url", "source_url", "logo_url"):
        if not str(rendered_metadata[field]).startswith("https://"):
            raise ValueError(f"Docker Hub {field} must use HTTPS.")
    return rendered_metadata


def repository_patch(metadata: dict[str, object], full_description: str) -> dict[str, str]:
    short_description = str(metadata["short_description"]).strip()
    if not short_description or len(short_description) > 100:
        raise ValueError("Docker Hub short description must contain 1-100 characters.")
    patch = {
        "description": short_description,
        "full_description": full_description,
    }
    if set(patch) != set(SUPPORTED_PATCH_FIELDS):
        raise AssertionError("Docker Hub patch field set is incomplete.")
    return patch


def write_summary(plan: dict[str, object], mode: str) -> None:
    summary_path = os.environ.get("GITHUB_STEP_SUMMARY")
    if not summary_path:
        return
    manual = plan.get("manual_fields", {})
    if not isinstance(manual, dict):
        manual = {}
    lines = [
        "## Docker Hub repository metadata",
        "",
        f"- Mode: `{mode}`",
        f"- Repository: `{plan['repository']}`",
        f"- API-managed fields: `{', '.join(SUPPORTED_PATCH_FIELDS)}`, `immutable_tags`",
        f"- Categories verified: `{', '.join(str(v) for v in plan['categories'])}`",
        "",
        "### Portal-only checks",
    ]
    lines.extend(f"- **{name}:** {description}" for name, description in manual.items())
    with open(summary_path, "a", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")


def publish(
    repository: str,
    metadata: dict[str, object],
    full_description: str,
    username: str,
    token: str,
) -> dict[str, object]:
    if not username or not token:
        raise ValueError("Docker Hub username and token are required for publication.")
    login = request_json(
        "POST", HUB_LOGIN_URL, {"username": username, "password": token}
    )
    jwt = login.get("token")
    if not isinstance(jwt, str) or not jwt:
        raise RuntimeError("Docker Hub login did not return a JWT.")
    namespace, name = repository.split("/", 1)
    patch = repository_patch(metadata, full_description)
    request_json(
        "PATCH",
        HUB_REPOSITORY_URL.format(repository=repository),
        patch,
        token=jwt,
    )
    immutable = metadata["immutable_tags"]
    assert isinstance(immutable, dict)
    request_json(
        "PATCH",
        HUB_IMMUTABLE_TAGS_URL.format(namespace=namespace, repository=name),
        {
            "immutable_tags": immutable["enabled"],
            "immutable_tags_rules": immutable["rules"],
        },
        token=jwt,
        auth_scheme="Bearer",
    )
    actual = request_json(
        "GET", HUB_REPOSITORY_URL.format(repository=repository), token=jwt
    )
    for field in SUPPORTED_PATCH_FIELDS:
        if actual.get(field) != patch[field]:
            raise RuntimeError(f"Docker Hub did not retain {field} after publication.")
    actual_categories = {
        str(item.get("name", ""))
        for item in actual.get("categories", [])
        if isinstance(item, dict)
    }
    expected_categories = set(metadata["categories"])
    missing_categories = sorted(expected_categories - actual_categories)
    if missing_categories:
        raise RuntimeError(
            "Docker Hub categories require manual repository settings update: "
            + ", ".join(missing_categories)
        )
    return {
        "repository": repository,
        "updated_fields": list(SUPPORTED_PATCH_FIELDS),
        "immutable_tags": immutable,
        "verified_categories": sorted(actual_categories & expected_categories),
        "manual_fields": sorted(str(key) for key in metadata["manual_fields"]),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--metadata", type=Path, required=True, help="Docker Hub metadata JSON")
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument("--release-version", required=True, help="Published release version/tag")
    parser.add_argument("--release-url", required=True, help="Published GitHub release URL")
    parser.add_argument(
        "--username",
        default=os.environ.get("DOCKERHUB_USERNAME", ""),
        help="Docker Hub username (default: DOCKERHUB_USERNAME)",
    )
    parser.add_argument(
        "--token",
        default=os.environ.get("DOCKERHUB_TOKEN", ""),
        help="Docker Hub access token (default: DOCKERHUB_TOKEN)",
    )
    parser.add_argument("--dry-run", action="store_true", help="Validate and render only")
    parser.add_argument("--output", type=Path, help="Optional path for rendered Markdown")
    parser.add_argument("--report", type=Path, help="Optional JSON publication plan/report")
    args = parser.parse_args()

    try:
        metadata = load_metadata(args.metadata, args.release_version)
        repository = str(metadata["repository"])
        readme = args.repo_root / str(metadata["overview_file"])
        if not readme.is_file():
            raise ValueError(f"Docker Hub README template not found: {readme}")
        rendered = render_readme(
            readme.read_text(encoding="utf-8"),
            args.release_version,
            args.release_url,
            str(metadata["logo_url"]),
        )
        logo_asset = args.repo_root / str(metadata["logo_asset"])
        if not logo_asset.is_file() or logo_asset.stat().st_size == 0:
            raise ValueError(f"Docker Hub logo asset not found or empty: {logo_asset}")
        patch = repository_patch(metadata, rendered)
        plan = {
            "repository": repository,
            "release_version": args.release_version,
            "release_url": args.release_url,
            "patch": patch,
            "immutable_tags": metadata["immutable_tags"],
            "categories": metadata["categories"],
            "manual_fields": metadata["manual_fields"],
        }
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(rendered, encoding="utf-8")
        if args.report:
            args.report.parent.mkdir(parents=True, exist_ok=True)
        if args.dry_run:
            if args.report:
                args.report.write_text(
                    json.dumps({"mode": "dry-run", **plan}, indent=2) + "\n",
                    encoding="utf-8",
                )
            write_summary(plan, "dry-run")
            print(
                f"Dry-run: validated {len(rendered)} bytes for {repository} "
                f"release {args.release_version}."
            )
        else:
            report = publish(
                repository, metadata, rendered, args.username, args.token
            )
            if args.report:
                args.report.write_text(
                    json.dumps({"mode": "publish", **report}, indent=2) + "\n",
                    encoding="utf-8",
                )
            write_summary(plan, "publish")
            print(f"Published Docker Hub metadata for {repository}.")
    except (OSError, ValueError, RuntimeError) as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
