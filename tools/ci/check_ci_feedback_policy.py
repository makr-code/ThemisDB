#!/usr/bin/env python3
"""Enforce centralized CI feedback mutation boundaries."""

from __future__ import annotations

import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github" / "workflows"
ALLOWLIST = ROOT / "tools" / "ci" / "ci_feedback_legacy_allowlist.json"
DIRECT_PATTERNS = {
    "issue-create": "github.rest.issues.create(",
    "issue-comment": "github.rest.issues.createComment(",
    "comment-update": "github.rest.issues.updateComment(",
    "issue-update": "github.rest.issues.update({",
    "issue-label-add": "github.rest.issues.addLabels(",
    "issue-label-remove": "github.rest.issues.removeLabel(",
    "pull-create": "github.rest.pulls.create(",
    "gh-issue-create": "gh issue create",
    "gh-issue-comment": "gh issue comment",
    "gh-pr-create": "gh pr create",
}


def main() -> int:
    config = json.loads(ALLOWLIST.read_text(encoding="utf-8"))
    approved = config.get("approved", [])
    allowed = {
        (entry["file"].replace("\\", "/"), entry["kind"]) for entry in approved
    }
    invalid = [
        entry
        for entry in approved
        if not all(entry.get(key) for key in ("file", "kind", "owner", "removal_target"))
    ]
    if invalid:
        print("Legacy CI feedback exceptions require file, kind, owner, and removal_target")
        return 1

    findings: list[tuple[str, str]] = []
    for path in sorted(WORKFLOWS.glob("*.yml")):
        content = path.read_text(encoding="utf-8")
        relative = path.relative_to(ROOT).as_posix()
        for kind, token in DIRECT_PATTERNS.items():
            if token in content and (relative, kind) not in allowed:
                findings.append((relative, kind))

    stale: list[tuple[str, str]] = []
    for relative, kind in sorted(allowed):
        path = ROOT / relative
        token = DIRECT_PATTERNS.get(kind)
        if (
            kind not in DIRECT_PATTERNS
            or not path.is_file()
            or token not in path.read_text(encoding="utf-8")
        ):
            stale.append((relative, kind))

    if findings or stale:
        for relative, kind in findings:
            print(f"Unapproved direct CI feedback mutation: {relative}: {kind}")
        for relative, kind in stale:
            print(f"Stale CI feedback exception: {relative}: {kind}")
        return 1

    print(
        f"CI feedback policy passed: {len(allowed)} explicit legacy exceptions, "
        "new direct issue/PR mutations blocked"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
