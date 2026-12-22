#!/usr/bin/env python3
"""Synchronize canonical labels and milestones without trusting issue text."""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path
from typing import Any

import yaml


def _normalize_title(value: str) -> str:
    return (
        value.replace("â†’", "→")
        .replace("Â·", "·")
        .replace("â€“", "–")
        .replace("â€”", "—")
    )


def _run(args: list[str], *, repo_root: Path) -> Any:
    result = subprocess.run(
        args,
        cwd=repo_root,
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or result.stdout.strip())
    if not result.stdout.strip():
        return []
    return json.loads(result.stdout)


def _labels(registry: list[dict[str, Any]], *, repo: str, repo_root: Path, apply: bool) -> dict[str, Any]:
    live = _run(
        ["gh", "label", "list", "--repo", repo, "--limit", "500", "--json", "name,color,description"],
        repo_root=repo_root,
    )
    by_name = {item["name"]: item for item in live}
    changed: list[dict[str, Any]] = []
    canonical = {item["name"] for item in registry}
    for item in registry:
        existing = by_name.get(item["name"])
        if existing is None:
            action = "create"
        elif (
            str(existing.get("color") or "").casefold()
            != str(item.get("color") or "").casefold()
            or (existing.get("description") or "")
            != (item.get("description") or "")
        ):
            action = "update"
        else:
            continue
        changed.append({"action": action, "name": item["name"]})
        if apply:
            args = [
                "gh",
                "label",
                "create" if action == "create" else "edit",
                item["name"],
                "--repo",
                repo,
                "--color",
                str(item["color"]),
                "--description",
                str(item.get("description") or ""),
            ]
            if action == "create":
                subprocess.run(args, cwd=repo_root, check=True)
            else:
                subprocess.run(args, cwd=repo_root, check=True)
    return {
        "mode": "apply" if apply else "preview",
        "changed": changed,
        "unknown": sorted(set(by_name) - canonical),
    }


def _milestones(config: dict[str, Any], *, repo: str, repo_root: Path, apply: bool) -> dict[str, Any]:
    live = _run(
        ["gh", "api", "--paginate", "--slurp", f"repos/{repo}/milestones?state=all&per_page=100"],
        repo_root=repo_root,
    )
    flattened = [
        item
        for page in live
        for item in (page if isinstance(page, list) else [page])
        if isinstance(item, dict)
    ]
    by_title = {_normalize_title(item["title"]): item for item in flattened}
    changed: list[dict[str, Any]] = []
    for item in config["milestones"]:
        existing = by_title.get(_normalize_title(item["title"]))
        fields = {
            "title": item["title"],
            "state": item["state"],
            "description": item.get("description", ""),
            "due_on": item.get("due_on") or "",
        }
        if existing is None:
            action = "create"
        elif any(
            (existing.get(key) or "") != value
            for key, value in fields.items()
            if key != "due_on"
        ):
            action = "update"
        else:
            continue
        changed.append({"action": action, "title": item["title"]})
        if apply:
            args = ["gh", "api", "--method", "POST" if action == "create" else "PATCH"]
            endpoint = f"repos/{repo}/milestones"
            if action == "update":
                endpoint += f"/{existing['number']}"
            args.extend([endpoint, "--input", "-"])
            subprocess.run(
                args,
                cwd=repo_root,
                input=json.dumps(fields),
                text=True,
                check=True,
            )
    return {"mode": "apply" if apply else "preview", "changed": changed}


def _assign_milestones(
    config: dict[str, Any], *, repo: str, repo_root: Path, apply: bool, limit: int
) -> dict[str, Any]:
    issues = _run(
        [
            "gh",
            "issue",
            "list",
            "--repo",
            repo,
            "--state",
            "open",
            "--limit",
            str(limit),
            "--json",
            "number,title,labels,milestone",
        ],
        repo_root=repo_root,
    )
    milestones = _run(
        ["gh", "api", "--paginate", "--slurp", f"repos/{repo}/milestones?state=open&per_page=100"],
        repo_root=repo_root,
    )
    flattened = [
        item
        for page in milestones
        for item in (page if isinstance(page, list) else [page])
        if isinstance(item, dict)
    ]
    by_title = {_normalize_title(item["title"]): item["number"] for item in flattened}
    default = config.get("settings", {}).get("default_milestone") or "Backlog"
    updates = []
    for issue in issues:
        if issue.get("milestone"):
            continue
        labels = {item["name"].casefold() for item in issue.get("labels", [])}
        selected = ""
        for rule in config.get("assignment_rules", []):
            if labels.intersection(str(name).casefold() for name in rule.get("labels_any", [])):
                selected = str(rule.get("milestone") or "")
                break
        selected = selected or default
        number = by_title.get(_normalize_title(selected))
        if number is None:
            raise RuntimeError(f"canonical milestone {selected!r} is not present")
        updates.append({"issue": issue["number"], "milestone": selected})
        if apply:
            subprocess.run(
                ["gh", "issue", "edit", str(issue["number"]), "--repo", repo, "--milestone", selected],
                cwd=repo_root,
                check=True,
            )
    return {"mode": "apply" if apply else "preview", "updates": updates}


def _migrate_label_aliases(
    aliases: dict[str, str],
    *,
    repo: str,
    repo_root: Path,
    apply: bool,
    limit: int,
) -> dict[str, Any]:
    issues = _run(
        [
            "gh",
            "issue",
            "list",
            "--repo",
            repo,
            "--state",
            "all",
            "--limit",
            str(limit),
            "--json",
            "number,labels,state",
        ],
        repo_root=repo_root,
    )
    pulls = _run(
        [
            "gh",
            "pr",
            "list",
            "--repo",
            repo,
            "--state",
            "all",
            "--limit",
            str(limit),
            "--json",
            "number,labels,state",
        ],
        repo_root=repo_root,
    )
    results = []
    for item_type, items in (("issue", issues), ("pull", pulls)):
        for item in items:
            labels = {label["name"] for label in item.get("labels", [])}
            replacements = {
                alias: target
                for alias, target in aliases.items()
                if alias in labels and target != alias
            }
            if not replacements:
                continue
            final_labels = sorted((labels - set(replacements)) | set(replacements.values()))
            results.append(
                {
                    "type": item_type,
                    "number": item["number"],
                    "state": item["state"],
                    "replace": replacements,
                }
            )
            if apply:
                command = [
                    "gh",
                    item_type,
                    "edit",
                    str(item["number"]),
                    "--repo",
                    repo,
                ]
                for alias in replacements:
                    command.extend(["--remove-label", alias])
                for target in sorted(set(replacements.values()) - labels):
                    command.extend(["--add-label", target])
                subprocess.run(command, cwd=repo_root, check=True)
    return {
        "mode": "apply" if apply else "preview",
        "migrations": results,
        "migration_count": len(results),
    }


def _prune_label_aliases(
    aliases: dict[str, str],
    *,
    repo: str,
    repo_root: Path,
    apply: bool,
) -> dict[str, Any]:
    protected = set(aliases.values())
    live = _run(
        ["gh", "label", "list", "--repo", repo, "--limit", "500", "--json", "name"],
        repo_root=repo_root,
    )
    live_names = {item["name"] for item in live}
    candidates = sorted(set(aliases) & live_names - protected)
    blocked = []
    deletions = []
    for alias in candidates:
        search = _run(
            [
                "gh",
                "issue",
                "list",
                "--repo",
                repo,
                "--state",
                "all",
                "--label",
                alias,
                "--limit",
                "1",
                "--json",
                "number",
            ],
            repo_root=repo_root,
        )
        if search:
            blocked.append({"label": alias, "remaining_items": True})
            continue
        deletions.append(alias)
        if apply:
            subprocess.run(
                ["gh", "label", "delete", alias, "--repo", repo, "--yes"],
                cwd=repo_root,
                check=True,
            )
    return {
        "mode": "apply" if apply else "preview",
        "delete_candidates": deletions,
        "blocked": blocked,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument("--repo", default="makr-code/ThemisDB")
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--limit", type=int, default=1000)
    parser.add_argument(
        "kind",
        choices=[
            "labels",
            "milestones",
            "assign-milestones",
            "migrate-label-aliases",
            "prune-label-aliases",
        ],
    )
    args = parser.parse_args()
    root = args.repo_root.resolve()
    if args.kind == "labels":
        registry = yaml.safe_load((root / ".github" / "labels.yml").read_text(encoding="utf-8"))
        result = _labels(registry, repo=args.repo, repo_root=root, apply=args.apply)
    elif args.kind == "migrate-label-aliases":
        aliases = yaml.safe_load(
            (root / ".github" / "label-aliases.yml").read_text(encoding="utf-8")
        )["aliases"]
        result = _migrate_label_aliases(
            aliases,
            repo=args.repo,
            repo_root=root,
            apply=args.apply,
            limit=args.limit,
        )
    elif args.kind == "prune-label-aliases":
        aliases = yaml.safe_load(
            (root / ".github" / "label-aliases.yml").read_text(encoding="utf-8")
        )["aliases"]
        result = _prune_label_aliases(
            aliases,
            repo=args.repo,
            repo_root=root,
            apply=args.apply,
        )
    else:
        config = yaml.safe_load((root / ".github" / "milestones.yml").read_text(encoding="utf-8"))
        if args.kind == "milestones":
            result = _milestones(config, repo=args.repo, repo_root=root, apply=args.apply)
        else:
            result = _assign_milestones(
                config,
                repo=args.repo,
                repo_root=root,
                apply=args.apply,
                limit=args.limit,
            )
    print(json.dumps(result, indent=2, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
