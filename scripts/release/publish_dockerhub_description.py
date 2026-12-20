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
VERSION_RE = re.compile(r"^v?\d+\.\d+\.\d+(?:-[A-Za-z0-9.-]+)?$")
SHORT_DESCRIPTION = (
    "High-performance multi-model database with ACID, graph, vector, time-series, and AQL."
)


def render_readme(template: str, version: str, release_url: str) -> str:
    if not VERSION_RE.fullmatch(version):
        raise ValueError(f"Invalid release version '{version}'.")
    if not release_url.startswith("https://"):
        raise ValueError("Release URL must use HTTPS.")
    rendered = template.replace("{{RELEASE_VERSION}}", version).replace(
        "{{RELEASE_URL}}", release_url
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
    method: str, url: str, payload: dict[str, object] | None = None, token: str = ""
) -> dict[str, object]:
    body = None if payload is None else json.dumps(payload).encode("utf-8")
    headers = {"Content-Type": "application/json", "Accept": "application/json"}
    if token:
        headers["Authorization"] = f"JWT {token}"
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


def publish(repository: str, full_description: str, username: str, token: str) -> None:
    if not username or not token:
        raise ValueError("Docker Hub username and token are required for publication.")
    login = request_json(
        "POST", HUB_LOGIN_URL, {"username": username, "password": token}
    )
    jwt = login.get("token")
    if not isinstance(jwt, str) or not jwt:
        raise RuntimeError("Docker Hub login did not return a JWT.")
    request_json(
        "PATCH",
        HUB_REPOSITORY_URL.format(repository=repository),
        {
            "description": SHORT_DESCRIPTION,
            "full_description": full_description,
        },
        token=jwt,
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True, help="Docker Hub namespace/repository")
    parser.add_argument("--readme", type=Path, required=True, help="README template")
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
    args = parser.parse_args()

    try:
        if not re.fullmatch(r"[A-Za-z0-9._-]+/[A-Za-z0-9._-]+", args.repository):
            raise ValueError(f"Invalid Docker Hub repository '{args.repository}'.")
        if not args.readme.is_file():
            raise ValueError(f"Docker Hub README template not found: {args.readme}")
        rendered = render_readme(
            args.readme.read_text(encoding="utf-8"),
            args.release_version,
            args.release_url,
        )
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(rendered, encoding="utf-8")
        if args.dry_run:
            print(
                f"Dry-run: validated {len(rendered)} bytes for {args.repository} "
                f"release {args.release_version}."
            )
        else:
            publish(args.repository, rendered, args.username, args.token)
            print(f"Published Docker Hub description for {args.repository}.")
    except (OSError, ValueError, RuntimeError) as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
