#!/usr/bin/env python3
"""Report active GitHub workflow entries absent from the local repository."""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = REPO_ROOT / ".github" / "workflows"


def remote_only_active(
    local_names: set[str],
    remote_workflows: list[dict[str, object]],
) -> list[dict[str, object]]:
    return sorted(
        (
            workflow
            for workflow in remote_workflows
            if workflow.get("state") == "active"
            and str(workflow.get("path", "")).startswith(".github/workflows/")
            and str(workflow.get("path", "")).split("/")[-1] not in local_names
        ),
        key=lambda workflow: str(workflow.get("path", "")),
    )


def load_remote_workflows(repository: str) -> list[dict[str, object]]:
    result = subprocess.run(
        [
            "gh",
            "workflow",
            "list",
            "--repo",
            repository,
            "--all",
            "--limit",
            "300",
            "--json",
            "id,name,path,state",
        ],
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or "gh workflow list failed")
    data = json.loads(result.stdout)
    if not isinstance(data, list):
        raise RuntimeError("gh workflow list did not return a JSON array")
    return data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", default="makr-code/ThemisDB")
    parser.add_argument(
        "--fail-on-active",
        action="store_true",
        help="Return non-zero when active remote-only workflow paths remain.",
    )
    args = parser.parse_args()

    local_names = {path.name for path in WORKFLOWS_DIR.glob("*.yml")}
    try:
        remote = load_remote_workflows(args.repo)
    except (RuntimeError, json.JSONDecodeError) as exc:
        parser.error(str(exc))
    stale = remote_only_active(local_names, remote)

    print(json.dumps({
        "repository": args.repo,
        "local_workflow_count": len(local_names),
        "remote_only_active_count": len(stale),
        "remote_only_active": stale,
    }, indent=2))
    return 1 if args.fail_on_active and stale else 0


if __name__ == "__main__":
    raise SystemExit(main())
