#!/usr/bin/env python3
"""Drive one Copilot roadmap issue at a time without merging pull requests."""

from __future__ import annotations

import argparse
import fnmatch
import json
import os
import re
import subprocess
from pathlib import Path
from typing import Any


REPO_DEFAULT = "makr-code/ThemisDB"
QUEUE_LABEL = "queue/roadmap-copilot"
DELEGATED_LABEL = "copilot/delegated"
WORKING_LABEL = "copilot/status-working"
NEEDS_REVIEW_LABEL = "status:needs-review"
READY_TO_MERGE_LABEL = "status/ready-to-merge"
NEEDS_HUMAN_LABEL = "status:needs-info"
ROADMAP_COPILOT_AGENT = "themisdb-roadmap-implementer"
COPILOT_ASSIGNEE = "Copilot"
COPILOT_COMMENT_AUTHORS = {"copilot", "copilot-swe-agent"}
MAX_QUEUE_ISSUES = 100
ROADMAP_SOURCE_MARKER = "Developer diary source key:"
TRUSTED_ISSUE_BOTS = {"github-actions[bot]", "app/github-actions"}
ALWAYS_REQUIRED_REVIEW_WORKFLOWS = {
    "Gate: PR File Size",
}
REQUIRED_REVIEW_WORKFLOWS = ALWAYS_REQUIRED_REVIEW_WORKFLOWS | {
    "Gate: PR Core",
    "Gate: PR Doc Metadata",
    "Gate: Workflow Guidelines Compliance",
    "CodeQL",
}
CORE_REVIEW_PATHS = (
    "CMakeLists.txt",
    "CMakePresets.json",
    "cmake/**/*.cmake",
    "cmake/**/*.txt",
    "cmake/**/*.in",
    "src/aql/**",
    "src/server/**",
    "include/server/**",
    "src/auth/**",
    "include/auth/**",
    "src/api/**",
    "include/api/**",
    "src/network/**",
    "include/network/**",
    "**/*.proto",
    "tests/test_server_authorization_evidence.py",
    "include/aql/**",
    "src/query/aql_parser*",
    "include/query/aql_parser*",
    "tests/*.cpp",
    "tests/**/*.cpp",
    "tests/CMakeLists.txt",
    "tests/**/CMakeLists.txt",
    "tests/test_test_registration.py",
    "tests/test_cmake_registration_contracts.py",
    "src/storage/**",
    "include/storage/**",
    "tests/storage/**",
    "tests/test_wal_process_crash_report.py",
    "tests/test_wal_process_crash_workflows.py",
    "tests/test_final_runtime_inference_gate.py",
    "tests/test_runtime_smoke_gate.py",
    "tests/test_docker_base_image_security.py",
    "tests/test_docker_runtime_package_regressions.py",
    "tests/test_docker_platform_validation.py",
    "tests/test_release_runtime_payload.py",
    "tests/cmake/RunRegisteredTest.cmake",
    "scripts/release/runtime_smoke_gate.py",
    "scripts/release/validate_runtime_payload.py",
    "scripts/release/runtime-dependencies-ubuntu-24.04.txt",
    "docker/Dockerfile.unified",
    "Dockerfile",
    ".github/dependabot.yml",
    ".github/workflows/**/*.yml",
    ".github/workflows/**/*.yaml",
    ".github/actions/**/action.yml",
    ".github/actions/**/*.sh",
    ".github/actions/**/*.py",
    ".github/scripts/**/*.py",
    ".github/scripts/**/*.sh",
    ".github/WORKFLOW_GUIDELINES.md",
    ".github/WORKFLOW_REGISTRY.md",
    "tools/ci/**/*.py",
    "tools/ci/**/*.sh",
    "tools/ci/workflow_fail_open_allowlist.json",
    "tools/tests/**/*.py",
)
DOC_METADATA_ROOTS = (
    "CHANGELOG.md",
    "ROADMAP.md",
    "RELEASE_STRATEGY.md",
    "SECURITY.md",
    "VERSIONING.md",
    "VERSION",
    "RELEASE_TYPE",
    "docs/**/*.md",
    "audit/**/*.md",
    "security/**/*.md",
    "ai_context/**/*.md",
    ".github/**/*.md",
    "tests/**/*.md",
    "src/**/FEATURES.md",
    "README.md",
    "QUICKSTART.md",
    "SETUP.md",
    "CONTRIBUTING.md",
    "SUPPORT.md",
    "INDEX.md",
    "LOG.md",
    "AI_WIKI_INTEGRATION_PLAYBOOK.md",
    "DOCUMENTATION_GOVERNANCE.md",
    ".github/doc-metadata-gate.json",
    "scripts/validate_doc_metadata.py",
    "scripts/compendium_claim_guard.py",
    "scripts/validate_module_features.py",
    "tests/test_doc_metadata_gate.py",
)
WORKFLOW_GUIDELINE_PATHS = (
    ".github/workflows/*.yml",
    ".github/WORKFLOW_GUIDELINES.md",
    ".github/WORKFLOW_REGISTRY.md",
    ".github/actions/write-run-summary/action.yml",
    ".github/workflows/gate-workflow-guidelines.yml",
)
PR_CONTRACT_HEADING = "## Copilot Task Summary"
PR_CONTRACT_FIELDS = {
    "Objective",
    "Research",
    "Plan",
    "TODOs",
    "Execution",
    "Scope",
    "Acceptance",
    "Validation",
    "Risks",
}
PRIORITY_ORDER = {
    "priority:critical": 0,
    "priority:high": 1,
    "priority:medium": 2,
    "priority:low": 3,
}


def _run(
    repo_root: Path,
    args: list[str],
    *,
    stdin: str | None = None,
    env: dict[str, str] | None = None,
) -> str:
    result = subprocess.run(
        ["gh", *args],
        cwd=repo_root,
        input=stdin,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        timeout=120,
        check=False,
    )
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"gh {' '.join(args[:2])} failed: {detail}")
    return result.stdout


def _json(repo_root: Path, args: list[str]) -> Any:
    raw = _run(repo_root, [*args])
    try:
        return json.loads(raw)
    except json.JSONDecodeError as exc:
        raise RuntimeError(f"gh returned invalid JSON for {' '.join(args[:2])}") from exc


def _api(
    repo_root: Path,
    path: str,
    *,
    method: str = "GET",
    fields: dict[str, Any] | None = None,
    env: dict[str, str] | None = None,
) -> Any:
    args = ["api", f"repos/{path}"]
    if method != "GET":
        args.extend(["--method", method, "--input", "-"])
        raw = _run(repo_root, args, stdin=json.dumps(fields or {}), env=env)
        try:
            return json.loads(raw)
        except json.JSONDecodeError as exc:
            raise RuntimeError(f"GitHub API returned invalid JSON for {method} {path}") from exc
    raw = _run(repo_root, args, env=env)
    try:
        return json.loads(raw)
    except json.JSONDecodeError as exc:
        raise RuntimeError(f"GitHub API returned invalid JSON for {method} {path}") from exc


def _label_names(issue: dict[str, Any]) -> set[str]:
    return {
        label["name"]
        for label in issue.get("labels", [])
        if isinstance(label, dict) and label.get("name")
    }


def _is_delegated(issue: dict[str, Any]) -> bool:
    labels = _label_names(issue)
    assignees = {
        assignee["login"]
        for assignee in issue.get("assignees", [])
        if isinstance(assignee, dict) and assignee.get("login")
    }
    return bool(
        labels
        & {DELEGATED_LABEL, WORKING_LABEL, "in-progress/copilot"}
    ) or COPILOT_ASSIGNEE in assignees


def _priority_rank(issue: dict[str, Any]) -> int:
    ranks = [
        PRIORITY_ORDER[label]
        for label in _label_names(issue)
        if label in PRIORITY_ORDER
    ]
    return min(ranks, default=4)


def _list_queue(repo_root: Path, repo: str) -> list[dict[str, Any]]:
    fields = "number,title,body,labels,assignees,author,state,createdAt,url"

    def list_issues(
        state: str,
        selectors: list[str],
        limit: int,
    ) -> list[dict[str, Any]]:
        issues = _json(
            repo_root,
            [
                "issue",
                "list",
                "--repo",
                repo,
                "--state",
                state,
                "--label",
                QUEUE_LABEL,
                *selectors,
                "--limit",
                str(limit),
                "--json",
                fields,
            ],
        )
        if not isinstance(issues, list):
            raise RuntimeError("GitHub returned an invalid queue issue inventory")
        return issues

    open_issues = list_issues("open", [], MAX_QUEUE_ISSUES + 1)
    if len(open_issues) > MAX_QUEUE_ISSUES:
        raise RuntimeError(
            f"Copilot queue inventory exceeds the bounded {MAX_QUEUE_ISSUES} issue limit"
        )
    closed_active = [
        *list_issues("closed", ["--search", f"label:{DELEGATED_LABEL}"], 2),
        *list_issues("closed", ["--search", f"label:{WORKING_LABEL}"], 2),
        *list_issues("closed", ["--assignee", COPILOT_ASSIGNEE], 2),
    ]
    issues = {
        issue["number"]: issue
        for issue in [*open_issues, *closed_active]
        if isinstance(issue, dict) and isinstance(issue.get("number"), int)
    }
    candidates = [
        issue
        for issue in issues.values()
        if ROADMAP_SOURCE_MARKER in str(issue.get("body") or "")
    ]
    owner = repo.partition("/")[0].casefold()
    untrusted = [
        issue
        for issue in candidates
        if str((issue.get("author") or {}).get("login") or "").casefold()
        not in {owner, *TRUSTED_ISSUE_BOTS}
    ]
    if untrusted:
        raise RuntimeError(
            "Untrusted issues carry queue/roadmap-copilot: "
            + ", ".join(
                f"#{issue['number']} by "
                f"{(issue.get('author') or {}).get('login') or 'unknown'}"
                for issue in untrusted
            )
        )
    return candidates


def _linked_pull_requests(repo_root: Path, repo: str, issue_number: int) -> list[int]:
    pages = _json(
        repo_root,
        [
            "api",
            "--paginate",
            "--slurp",
            f"repos/{repo}/issues/{issue_number}/timeline?per_page=100",
        ],
    )
    events = [
        event
        for page in (pages if isinstance(pages, list) else [pages])
        for event in (page if isinstance(page, list) else [page])
    ]
    numbers: set[int] = set()
    for event in events:
        if not isinstance(event, dict):
            continue
        source = event.get("source") or {}
        issue = source.get("issue") or {}
        pull = issue.get("pull_request") or {}
        url = str(pull.get("url") or "")
        match = re.search(r"/pulls/([0-9]+)$", url)
        if match:
            numbers.add(int(match.group(1)))
    return sorted(numbers)


def _pull_request(repo_root: Path, repo: str, number: int) -> dict[str, Any]:
    result = _api(repo_root, f"{repo}/pulls/{number}")
    if not isinstance(result, dict):
        raise RuntimeError(f"GitHub returned invalid data for pull request #{number}")
    return result


def _closes_issue(pull: dict[str, Any], repo: str, issue_number: int) -> bool:
    body = str(pull.get("body") or "")
    repository_ref = rf"(?:{re.escape(repo)}\s*)?"
    return bool(
        re.search(
            rf"(?im)\b(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s+"
            rf"{repository_ref}#{issue_number}\b",
            body,
        )
    )


def _is_copilot_pr_for_issue(pull: dict[str, Any], issue_number: int) -> bool:
    head = pull.get("head") or {}
    ref = str(head.get("ref") or "")
    body = str(pull.get("body") or "")
    if not ref.casefold().startswith("copilot/"):
        return False
    return bool(
        re.search(
            rf"(?im)(?:\bComplete Roadmap issue\s+#{issue_number}\b|"
            rf"\bPRIMARY TASK\s+[-—]\s+COMPLETE ISSUE\s+#{issue_number}\b|"
            rf"https://github\.com/[^/\s]+/[^/\s]+/issues/{issue_number}\b)",
            body,
        )
    )


def _checks(repo_root: Path, repo: str, number: int) -> list[dict[str, Any]]:
    checks = _json(
        repo_root,
        [
            "pr",
            "checks",
            str(number),
            "--repo",
            repo,
            "--json",
            "bucket,completedAt,name,startedAt,state,workflow",
        ],
    )
    if not isinstance(checks, list):
        raise RuntimeError(f"pull request #{number} returned invalid required-check data")
    latest: dict[tuple[str, str], tuple[tuple[str, int], dict[str, Any]]] = {}
    for index, check in enumerate(checks):
        workflow = str(check.get("workflow") or "")
        name = str(check.get("name") or "")
        timestamp = str(
            check.get("completedAt")
            or check.get("startedAt")
            or ""
        )
        key = (workflow, name)
        rank = (timestamp, index)
        previous = latest.get(key)
        if previous is None or rank > previous[0]:
            latest[key] = (rank, check)
    return [check for _, check in sorted(latest.values(), key=lambda item: item[0][1])]


def _pull_request_files(repo_root: Path, repo: str, number: int) -> list[str]:
    pages = _json(
        repo_root,
        [
            "api",
            "--paginate",
            "--slurp",
            f"repos/{repo}/pulls/{number}/files?per_page=100",
        ],
    )
    paths = [
        str(item.get("filename") or "").replace("\\", "/")
        for page in (pages if isinstance(pages, list) else [pages])
        for item in (page if isinstance(page, list) else [page])
        if isinstance(item, dict) and item.get("filename")
    ]
    if not paths:
        raise RuntimeError(
            f"pull request #{number} returned no changed-file inventory"
        )
    return sorted(set(paths))


def _required_review_workflows(files: list[str]) -> set[str]:
    required = set(ALWAYS_REQUIRED_REVIEW_WORKFLOWS)
    paths = [path.replace("\\", "/") for path in files]

    def matches(patterns: tuple[str, ...]) -> bool:
        for path in paths:
            for pattern in patterns:
                variants = (pattern, pattern.replace("/**/", "/"))
                if any(fnmatch.fnmatchcase(path, variant) for variant in variants):
                    return True
        return False

    if matches(CORE_REVIEW_PATHS):
        required.add("Gate: PR Core")
    if matches(DOC_METADATA_ROOTS):
        required.add("Gate: PR Doc Metadata")
    if matches(WORKFLOW_GUIDELINE_PATHS):
        required.add("Gate: Workflow Guidelines Compliance")
    if any(
        path.endswith(
            (
                ".c",
                ".cc",
                ".cpp",
                ".cxx",
                ".h",
                ".hh",
                ".hpp",
                ".hxx",
                ".go",
                ".java",
                ".kt",
                ".kts",
                ".js",
                ".jsx",
                ".ts",
                ".tsx",
                ".py",
                ".rb",
                ".rs",
                ".cs",
                ".swift",
            )
        )
        for path in paths
    ):
        required.add("CodeQL")
    return required


def _pull_request_comments(
    repo_root: Path,
    repo: str,
    number: int,
) -> list[dict[str, Any]]:
    pages = _json(
        repo_root,
        [
            "api",
            "--paginate",
            "--slurp",
            f"repos/{repo}/issues/{number}/comments?per_page=100",
        ],
    )
    return [
        comment
        for page in (pages if isinstance(pages, list) else [pages])
        for comment in (page if isinstance(page, list) else [page])
        if isinstance(comment, dict)
    ]


def _summary_from_text(text: str) -> str | None:
    heading_matches = list(
        re.finditer(
            r"(?im)^#{1,3}\s+(Research|Plan|TODOs?|Execution)\s*$",
            text,
        )
    )
    sections = {}
    for match in heading_matches:
        tail = text[match.end():]
        next_heading = re.search(r"(?im)^#{1,3}\s+.+$", tail)
        value = tail[: next_heading.start()] if next_heading else tail
        sections[match.group(1).casefold()] = re.sub(r"\s+", " ", value).strip()
    markers = list(
        re.finditer(
            r"(?i)(?:\*\*)?(Objective|Research|Plan|TODOs?|Execution|Scope|Acceptance/Validation|Acceptance|Validation|Risks?)(?:\*\*)?\s*:",
            text,
        )
    )
    values: dict[str, str] = {}
    for index, marker in enumerate(markers):
        end = markers[index + 1].start() if index + 1 < len(markers) else len(text)
        raw_field = marker.group(1).casefold()
        fields = (
            ("Acceptance", "Validation")
            if raw_field == "acceptance/validation"
            else ("TODOs",)
            if raw_field in {"todo", "todos"}
            else ("Risks",)
            if raw_field == "risk"
            else (marker.group(1).title(),)
        )
        value = text[marker.end():end].strip(" \t\r\n-*")
        value = re.sub(r"\s+", " ", value)
        if value:
            for field in fields:
                values[field] = value
    phase_fields = {
        "research": "Research",
        "plan": "Plan",
        "todo": "TODOs",
        "todos": "TODOs",
        "execution": "Execution",
    }
    for key, field in phase_fields.items():
        if sections.get(key) and field not in values:
            values[field] = sections[key]
    if set(values) != PR_CONTRACT_FIELDS:
        return None
    return "\n".join(
        [
            PR_CONTRACT_HEADING,
            "",
            *[
                f"- {field}: {values[field]}"
                for field in (
                    "Objective",
                    "Research",
                    "Plan",
                    "TODOs",
                    "Execution",
                    "Scope",
                    "Acceptance",
                    "Validation",
                    "Risks",
                )
            ],
        ]
    )


def _pr_contract_issues(summary: str) -> list[str]:
    issues: list[str] = []
    todo_match = re.search(
        r"(?im)^-\s+(?:\*\*)?TODOs(?:\*\*)?\s*:\s*(.+?)\s*$",
        summary,
    )
    if not todo_match:
        issues.append("TODOs field is missing")
    else:
        todo_text = todo_match.group(1)
        completed = len(re.findall(r"\[x\]", todo_text, re.I))
        open_items = len(re.findall(r"\[\s\]", todo_text))
        if completed == 0:
            issues.append("TODOs contain no completed checkbox")
        if open_items:
            issues.append("TODOs contain open checkboxes")
    for field in ("Research", "Plan", "Execution"):
        match = re.search(
            rf"(?im)^-\s+(?:\*\*)?{field}(?:\*\*)?\s*:\s*(.+?)\s*$",
            summary,
        )
        if not match:
            issues.append(f"{field} field is missing")
        else:
            value = match.group(1).strip().casefold()
            if not value or "<" in value or value in {"todo", "tbd", "n/a", "pending"}:
                issues.append(f"{field} field is not actionable")
    return issues


def _visible_pr_body(body: str) -> str:
    return re.sub(
        r"(?is)<details>\s*.*?</details>",
        "",
        body,
    ).strip()


def _copilot_comment_contract(
    repo_root: Path,
    repo: str,
    number: int,
) -> str | None:
    comments = _pull_request_comments(repo_root, repo, number)
    for comment in reversed(comments):
        user = comment.get("user") or {}
        login = str(user.get("login") or "").casefold()
        if login not in COPILOT_COMMENT_AUTHORS:
            continue
        summary = _summary_from_text(str(comment.get("body") or ""))
        if summary:
            return summary
    return None


def _copilot_steering_env() -> dict[str, str] | None:
    if os.environ.get("GITHUB_ACTIONS") != "true":
        return None
    if not os.environ.get("COPILOT_OAUTH_TOKEN"):
        raise RuntimeError(
            "COPILOT_OAUTH_TOKEN is required to steer Copilot from Actions"
        )
    if not os.environ.get("GH_CONFIG_DIR"):
        raise RuntimeError(
            "GH_CONFIG_DIR is required to steer Copilot from Actions"
        )
    env = os.environ.copy()
    env.pop("GH_TOKEN", None)
    return env


def _post_once(
    repo_root: Path,
    repo: str,
    number: int,
    comments: list[dict[str, Any]],
    marker: str,
    body: str,
    *,
    apply: bool,
) -> bool:
    if any(marker in str(comment.get("body") or "") for comment in comments):
        return False
    if apply:
        _api(
            repo_root,
            f"{repo}/issues/{number}/comments",
            method="POST",
            fields={"body": "\n\n".join([marker, body])},
            env=_copilot_steering_env(),
        )
    return True


def _request_pr_work_order(
    repo_root: Path,
    repo: str,
    issue: dict[str, Any],
    number: int,
    pull: dict[str, Any],
    *,
    apply: bool,
) -> bool:
    head_sha = str((pull.get("head") or {}).get("sha") or "unknown")
    marker = (
        f"<!-- copilot-roadmap-work-order:"
        f"{issue['number']}:{head_sha} -->"
    )
    comments = _pull_request_comments(repo_root, repo, number)
    body = "\n\n".join(
        [
            "@copilot Continue this existing pull request. Do not create a new PR or ask for a technical approval.",
            _work_order(issue),
        ]
    )
    return _post_once(
        repo_root,
        repo,
        number,
        comments,
        marker,
        body,
        apply=apply,
    )


def _request_pr_check_recovery(
    repo_root: Path,
    repo: str,
    issue: dict[str, Any],
    number: int,
    pull: dict[str, Any],
    failed_checks: list[str],
    *,
    apply: bool,
) -> bool:
    head_sha = str((pull.get("head") or {}).get("sha") or "unknown")
    base_sha = str((pull.get("base") or {}).get("sha") or "unknown")
    check_key = re.sub(
        r"[^a-z0-9]+",
        "-",
        "|".join(sorted(failed_checks)).casefold(),
    ).strip("-")
    marker = (
        f"<!-- copilot-roadmap-check-recovery:"
        f"{issue['number']}:{head_sha}:{base_sha}:{check_key} -->"
    )
    checks = "\n".join(f"- {name}" for name in sorted(failed_checks))
    body = "\n\n".join(
        [
            "@copilot Fix the failed checks on this existing pull request.",
            "Failed checks:",
            checks,
            (
                "Inspect the exact workflow logs, make the smallest repository-"
                "consistent changes, run focused validation, and update the PR "
                "summary with exact outcomes. Do not create a new PR or pause "
                "for ordinary technical approval."
            ),
        ]
    )
    return _post_once(
        repo_root,
        repo,
        number,
        _pull_request_comments(repo_root, repo, number),
        marker,
        body,
        apply=apply,
    )


def _request_pr_completion_recovery(
    repo_root: Path,
    repo: str,
    issue: dict[str, Any],
    number: int,
    pull: dict[str, Any],
    completion_issues: list[str],
    *,
    apply: bool,
) -> bool:
    head_sha = str((pull.get("head") or {}).get("sha") or "unknown")
    issue_key = re.sub(
        r"[^a-z0-9]+",
        "-",
        "|".join(sorted(completion_issues)).casefold(),
    ).strip("-")
    marker = (
        f"<!-- copilot-roadmap-completion-recovery:"
        f"{issue['number']}:{head_sha}:{issue_key} -->"
    )
    comments = _pull_request_comments(repo_root, repo, number)
    if any(marker in str(comment.get("body") or "") for comment in comments):
        return False
    if apply and not pull.get("draft"):
        _run(
            repo_root,
            ["pr", "ready", "--undo", str(number), "--repo", repo],
        )
    missing = "\n".join(f"- {item}" for item in sorted(completion_issues))
    body = "\n\n".join(
        [
            "@copilot Continue this existing pull request through completion.",
            "The completion contract still reports:",
            missing,
            (
                "Resolve every item, run the smallest focused validation, and "
                "replace placeholder or stale Research/Plan/TODO/Execution "
                "fields with exact evidence. If a genuine external blocker "
                "remains, state it precisely and add a concrete human-owned "
                "follow-up instead of reporting the task as complete. Do not "
                "create another PR."
            ),
        ]
    )
    return _post_once(
        repo_root,
        repo,
        number,
        comments,
        marker,
        body,
        apply=apply,
    )


def _request_pr_conflict_recovery(
    repo_root: Path,
    repo: str,
    issue: dict[str, Any],
    number: int,
    pull: dict[str, Any],
    *,
    apply: bool,
) -> bool:
    head_sha = str((pull.get("head") or {}).get("sha") or "unknown")
    base_sha = str((pull.get("base") or {}).get("sha") or "unknown")
    marker = (
        f"<!-- copilot-roadmap-conflict-recovery:"
        f"{issue['number']}:{head_sha}:{base_sha} -->"
    )
    body = (
        "@copilot Resolve the merge conflict on this existing pull request "
        "against the current base branch. Preserve the task's production "
        "behavior, run focused validation, update the PR evidence, and push to "
        "this branch. Do not create another PR or ask for approval for an "
        "ordinary conflict-resolution choice."
    )
    return _post_once(
        repo_root,
        repo,
        number,
        _pull_request_comments(repo_root, repo, number),
        marker,
        body,
        apply=apply,
    )


def _replace_labels(repo_root: Path, repo: str, issue: dict[str, Any], add: set[str], remove: set[str]) -> None:
    labels = sorted((_label_names(issue) - remove) | add)
    _api(
        repo_root,
        f"{repo}/issues/{issue['number']}",
        method="PATCH",
        fields={"labels": labels},
    )


def _work_order(issue: dict[str, Any]) -> str:
    body = str(issue.get("body") or "")

    def section(name: str) -> str:
        match = re.search(
            rf"(?ims)^##\s+{re.escape(name)}\s*$\n(?P<body>.*?)(?=^##\s+|\Z)",
            body,
        )
        return str(match.group("body") or "") if match else ""

    def checkbox_items(name: str) -> list[str]:
        return [
            re.sub(r"\s+", " ", item).strip()
            for item in re.findall(
                r"(?m)^-\s+\[[ xX]\]\s+(?:Resolve:\s*)?(.+?)\s*$",
                section(name),
            )
        ]

    def bullet_items(name: str) -> list[str]:
        return [
            re.sub(r"\s+", " ", item).strip()
            for item in re.findall(
                r"(?m)^-\s+(?!\[[ xX]\])(.+?)\s*$",
                section(name),
            )
        ]

    sections = {
        "Objective": re.search(
            r"(?im)^-\s+Objective:\s*(.+?)\s*$",
            body,
        ),
        "Scope": re.search(
            r"(?im)^-\s+Scope:\s*(.+?)\s*$",
            body,
        ),
        "Acceptance": re.findall(
            r"(?im)^-\s+\[\s\]\s+Resolve:\s*(.+?)\s*$",
            body,
        ),
        "Validation": re.findall(
            r"(?im)^-\s+(Keep the implementation|Run the smallest|Add or update|Record exact)\s+(.+?)\s*$",
            body,
        ),
    }
    objective = sections["Objective"].group(1) if sections["Objective"] else issue["title"]
    scope = sections["Scope"].group(1) if sections["Scope"] else "Only files required by the acceptance criterion"
    acceptance = checkbox_items("Acceptance criteria") or sections["Acceptance"] or [issue["title"]]
    validation = [
        f"{prefix} {detail}".strip()
        for prefix, detail in sections["Validation"]
    ]
    validation = (
        bullet_items("Validation")
        or validation
        or ["Run the smallest build and test target covering the changed files."]
    )
    blockers = bullet_items("External blockers")
    non_goals = bullet_items("Non-goals")
    acceptance_lines = "\n".join(
        f"{index}. {criterion}"
        for index, criterion in enumerate(acceptance, start=1)
    )
    validation_lines = "\n".join(
        f"{index}. {criterion}"
        for index, criterion in enumerate(validation, start=1)
    )
    return "\n".join(
        [
            "DERIVED WORK ORDER",
            f"Objective: {objective}",
            f"Scope: {scope}",
            "Acceptance:",
            acceptance_lines,
            "Validation:",
            validation_lines,
            "External blockers:",
            "\n".join(f"- {item}" for item in blockers) or "- none recorded",
            "Non-goals:",
            "\n".join(f"- {item}" for item in non_goals) or "- none recorded",
            "Research → Plan → TODO → Execute → Verify:",
            "1. Research the exact source, existing implementation, tests, architecture/API evidence, and prior PRs.",
            "2. Plan the smallest repository-consistent solution and record non-goals.",
            "3. Convert the plan into a concrete TODO checklist with one item per verifiable change.",
            "4. Execute the TODOs without pausing for approval on ordinary technical choices; reuse existing PR work.",
            "5. Verify each TODO with the smallest focused build, test, lint, or CI contract.",
            "6. Update the PR Research, Plan, TODO, Execution, and Copilot Task Summary sections.",
            "7. Stop only for an external blocker; choose repository-consistent best practice otherwise.",
        ]
    )


def _create_copilot_task(
    repo_root: Path,
    repo: str,
    issue: dict[str, Any],
) -> str:
    pr_contract = """\
EXECUTION POLICY ONLY — NOT A DELIVERABLE

For a Copilot-ready issue, choose the smallest repository-consistent
best-practice solution without asking for approval on ordinary technical
decisions. Resolve ambiguity from repository code, tests, architecture docs,
and existing conventions. Document the selected approach and rationale.

Pause for human input only when the acceptance criterion genuinely depends on
external authorization, unavailable hardware or credentials, or contradictory
repository requirements that cannot be resolved safely. Do not ask for approval
merely to choose APIs, test structure, formatting, or a compatible
implementation detail.

MANDATORY COMPLETION CONTRACT

Before the agent task completes, update the pull request body itself with this exact section:

## Copilot Task Summary

- Objective: <one sentence for the acceptance criterion>
- Research: <evidence reviewed and constraints found>
- Plan: <ordered repository-consistent approach and non-goals>
- TODOs: <completed checklist derived from the plan>
- Execution: <what was implemented and which TODOs were completed>
- Scope: <changed files and explicit non-goals>
- Acceptance: <result for the single source checkbox>
- Validation: <exact build/test commands and outcomes>
- Risks: <remaining risks or "none">

Do not report the task as complete after only research, a plan, or an
"Initial plan" commit. For a coding task, a plan-only branch or a pull request
with zero changed files is incomplete. Continue implementing and validating the
single acceptance criterion.

Do not report the task as complete while Research, Plan, TODO, changed files, or
the final section is missing, or while the single acceptance criterion is
unresolved. Keep the pull request as a Draft until all required checks report
pass or skip.
"""
    prompt = "\n\n".join(
        [
            f"PRIMARY TASK — COMPLETE ISSUE #{issue['number']}: {issue['title']}",
            _work_order(issue),
            pr_contract,
            f"Source issue: {issue.get('url') or f'https://github.com/{repo}/issues/{issue['number']}'}",
            str(issue.get("body") or ""),
            "Preserve the repository PR template outside the required task summary.",
            f"Fixes #{issue['number']}",
        ]
    )
    agent_token = os.environ.get("COPILOT_OAUTH_TOKEN")
    if os.environ.get("GITHUB_ACTIONS") == "true" and not agent_token:
        raise RuntimeError(
            "COPILOT_OAUTH_TOKEN is required to create a Copilot coding-agent task"
        )
    if os.environ.get("GITHUB_ACTIONS") == "true" and not os.environ.get("GH_CONFIG_DIR"):
        raise RuntimeError(
            "GH_CONFIG_DIR is required to authenticate gh agent-task in Actions"
        )
    agent_env = os.environ.copy()
    agent_env.pop("GH_TOKEN", None)
    output = _run(
        repo_root,
        [
            "agent-task",
            "create",
            "-F",
            "-",
            "--repo",
            repo,
            "--base",
            "develop",
            "--custom-agent",
            ROADMAP_COPILOT_AGENT,
        ],
        stdin=prompt,
        env=agent_env,
    ).strip()
    if not output:
        raise RuntimeError(
            f"GitHub accepted issue #{issue['number']} without returning agent task evidence"
        )
    return output


def _dispatch(repo_root: Path, repo: str, issue: dict[str, Any], *, apply: bool) -> dict[str, Any]:
    result = {
        "action": "assign" if apply else "would_assign",
        "issue": issue["number"],
        "url": issue.get("url"),
    }
    if apply:
        result["agent_task"] = _create_copilot_task(repo_root, repo, issue)
        _replace_labels(
            repo_root,
            repo,
            issue,
            {DELEGATED_LABEL, WORKING_LABEL},
            {NEEDS_REVIEW_LABEL, READY_TO_MERGE_LABEL, NEEDS_HUMAN_LABEL},
        )
    return result


def _dispatch_next(
    repo_root: Path,
    repo: str,
    queue: list[dict[str, Any]],
    excluded_issue: int,
    *,
    apply: bool,
) -> dict[str, Any]:
    candidates = sorted(
        (
            issue
            for issue in queue
            if issue["number"] != excluded_issue
            and str(issue.get("state") or "open").casefold() == "open"
        ),
        key=lambda issue: (
            _priority_rank(issue),
            issue.get("createdAt") or "",
            issue["number"],
        ),
    )
    if not candidates:
        return {"action": "idle", "queue_count": max(0, len(queue) - 1)}
    result = _dispatch(repo_root, repo, candidates[0], apply=apply)
    result["queue_count"] = max(0, len(queue) - 1)
    return result


def process_queue(repo_root: Path, repo: str, *, apply: bool = False) -> dict[str, Any]:
    queue = _list_queue(repo_root, repo)
    active = [issue for issue in queue if _is_delegated(issue)]
    if len(active) > 1:
        completed = []
        for issue in active:
            if str(issue.get("state") or "open").casefold() != "closed":
                continue
            linked = []
            for number in _linked_pull_requests(repo_root, repo, issue["number"]):
                pull = _pull_request(repo_root, repo, number)
                if (
                    _closes_issue(pull, repo, issue["number"])
                    or _is_copilot_pr_for_issue(pull, issue["number"])
                ):
                    linked.append(pull)
            if any(pull.get("merged") for pull in linked) and not any(
                pull.get("state") == "open" for pull in linked
            ):
                completed.append(issue)
        if completed:
            if apply:
                for issue in completed:
                    _replace_labels(
                        repo_root,
                        repo,
                        issue,
                        {"status:ready"},
                        {QUEUE_LABEL, DELEGATED_LABEL, WORKING_LABEL},
                    )
            return {
                "action": "reconciled_closed_issues" if apply else "would_reconcile_closed_issues",
                "issues": [issue["number"] for issue in completed],
            }
        raise RuntimeError(
            "Copilot roadmap queue is ambiguous: multiple delegated issues: "
            + ", ".join(f"#{issue['number']}" for issue in active)
        )
    if not active:
        candidates = sorted(
            (
                issue
                for issue in queue
                if str(issue.get("state") or "open").casefold() == "open"
            ),
            key=lambda issue: (
                _priority_rank(issue),
                issue.get("createdAt") or "",
                issue["number"],
            ),
        )
        if not candidates:
            return {"action": "idle", "queue_count": 0}
        for candidate in candidates:
            linked_open = []
            for number in _linked_pull_requests(repo_root, repo, candidate["number"]):
                pull = _pull_request(repo_root, repo, number)
                if (
                    pull.get("state") == "open"
                    and str((pull.get("head") or {}).get("ref") or "").casefold().startswith("copilot/")
                    and (
                        _closes_issue(pull, repo, candidate["number"])
                        or _is_copilot_pr_for_issue(pull, candidate["number"])
                    )
                ):
                    linked_open.append((number, pull))
            if len(linked_open) > 1:
                raise RuntimeError(
                    f"issue #{candidate['number']} has multiple open Copilot pull requests: "
                    + ", ".join(str(number) for number, _ in linked_open)
                )
            if linked_open:
                number = linked_open[0][0]
                if apply:
                    _replace_labels(
                        repo_root,
                        repo,
                        candidate,
                        {DELEGATED_LABEL, WORKING_LABEL},
                        {NEEDS_REVIEW_LABEL, READY_TO_MERGE_LABEL, NEEDS_HUMAN_LABEL},
                    )
                return {
                    "action": "recovered_active_task" if apply else "would_recover_active_task",
                    "issue": candidate["number"],
                    "pull_request": number,
                    "queue_count": len(queue),
                }
        result = _dispatch(repo_root, repo, candidates[0], apply=apply)
        result["queue_count"] = len(queue)
        return result

    issue = active[0]
    linked = []
    for number in _linked_pull_requests(repo_root, repo, issue["number"]):
        pull = _pull_request(repo_root, repo, number)
        if (
            _closes_issue(pull, repo, issue["number"])
            or _is_copilot_pr_for_issue(pull, issue["number"])
        ):
            linked.append((number, pull))
    linked_open = [(number, pull) for number, pull in linked if pull.get("state") == "open"]
    if len(linked_open) > 1:
        raise RuntimeError(
            f"issue #{issue['number']} has multiple open linked pull requests: "
            + ", ".join(str(number) for number, _ in linked_open)
        )
    if not linked_open:
        if linked:
            merged = any(pull.get("merged") for _, pull in linked)
            if merged:
                result = {
                    "action": "released_slot" if apply else "would_release_slot",
                    "issue": issue["number"],
                }
                if apply:
                    _replace_labels(
                        repo_root,
                        repo,
                        issue,
                        {"status:ready"},
                        {QUEUE_LABEL, DELEGATED_LABEL, WORKING_LABEL},
                    )
                    result["next"] = _dispatch_next(
                        repo_root,
                        repo,
                        queue,
                        issue["number"],
                        apply=True,
                    )
                return result
            else:
                result = {"action": "needs_human" if apply else "would_mark_needs_human", "issue": issue["number"]}
                if apply:
                    _replace_labels(
                        repo_root,
                        repo,
                        issue,
                        {NEEDS_HUMAN_LABEL},
                        {QUEUE_LABEL, DELEGATED_LABEL, WORKING_LABEL},
                    )
                return result
        if str(issue.get("state") or "open").casefold() == "closed":
            result = {
                "action": "needs_human" if apply else "would_mark_needs_human",
                "issue": issue["number"],
                "reason": "closed_issue_without_linked_pr",
            }
            if apply:
                _replace_labels(
                    repo_root,
                    repo,
                    issue,
                    {NEEDS_HUMAN_LABEL},
                    {QUEUE_LABEL, DELEGATED_LABEL, WORKING_LABEL},
                )
            return result
        return {"action": "waiting_for_copilot_pr", "issue": issue["number"]}

    number, pull = linked_open[0]
    body = str(pull.get("body") or "")
    visible_body = _visible_pr_body(body)
    missing_contract = []
    if PR_CONTRACT_HEADING.casefold() not in visible_body.casefold():
        missing_contract.append(PR_CONTRACT_HEADING)
    summary_start = visible_body.casefold().find(
        PR_CONTRACT_HEADING.casefold()
    )
    summary = visible_body[summary_start:] if summary_start >= 0 else ""
    missing_contract.extend(
        field
        for field in sorted(PR_CONTRACT_FIELDS)
        if not re.search(
            rf"(?im)^(?:[-*]\s*)?(?:\*\*)?{re.escape(field)}(?:\*\*)?\s*:",
            summary,
        )
    )
    if missing_contract:
        comment_contract = _copilot_comment_contract(repo_root, repo, number)
        if comment_contract:
            if not apply:
                return {
                    "action": "would_materialize_pr_contract",
                    "issue": issue["number"],
                    "pull_request": number,
                    "source": "copilot_comment",
                }
            existing_summary = body.casefold().find(
                PR_CONTRACT_HEADING.casefold()
            )
            if existing_summary >= 0:
                body = f"{body[:existing_summary].rstrip()}\n\n{comment_contract}\n"
            else:
                body = f"{body.rstrip()}\n\n{comment_contract}\n"
            _api(
                repo_root,
                f"{repo}/pulls/{number}",
                method="PATCH",
                fields={"body": body},
            )
            pull["body"] = body
            visible_body = _visible_pr_body(body)
            missing_contract = []
    if missing_contract:
        if _request_pr_work_order(
            repo_root,
            repo,
            issue,
            number,
            pull,
            apply=apply,
        ):
            return {
                "action": "requested_pr_work_order" if apply else "would_request_pr_work_order",
                "issue": issue["number"],
                "pull_request": number,
                "missing": missing_contract,
            }
        return {
            "action": "waiting_for_pr_contract",
            "issue": issue["number"],
            "pull_request": number,
            "missing": missing_contract,
        }
    summary_start = visible_body.casefold().rfind(
        PR_CONTRACT_HEADING.casefold()
    )
    summary = (
        visible_body[summary_start:]
        if summary_start >= 0
        else visible_body
    )
    completion_issues = _pr_contract_issues(summary)
    if completion_issues:
        if _request_pr_completion_recovery(
            repo_root,
            repo,
            issue,
            number,
            pull,
            completion_issues,
            apply=apply,
        ):
            return {
                "action": "requested_completion_recovery"
                if apply
                else "would_request_completion_recovery",
                "issue": issue["number"],
                "pull_request": number,
                "missing": completion_issues,
                "returned_to_draft": not bool(pull.get("draft")) if apply else False,
            }
        return {
            "action": "waiting_for_completion",
            "issue": issue["number"],
            "pull_request": number,
            "missing": completion_issues,
        }
    if "changed_files" in pull and int(pull["changed_files"]) <= 0:
        if _request_pr_work_order(
            repo_root,
            repo,
            issue,
            number,
            pull,
            apply=apply,
        ):
            return {
                "action": "requested_implementation"
                if apply
                else "would_request_implementation",
                "issue": issue["number"],
                "pull_request": number,
                "reason": "pull_request_has_no_changed_files",
            }
        return {
            "action": "waiting_for_implementation",
            "issue": issue["number"],
            "pull_request": number,
            "reason": "pull_request_has_no_changed_files",
        }
    checks = _checks(repo_root, repo, number)
    if not checks:
        return {
            "action": "waiting_for_checks",
            "issue": issue["number"],
            "pull_request": number,
            "reason": "required_checks_not_reported",
        }
    changed_files = _pull_request_files(repo_root, repo, number)
    required_workflows = _required_review_workflows(changed_files)
    workflow_names = {
        str(check.get("workflow") or "")
        for check in checks
    }
    missing_workflows = sorted(required_workflows - workflow_names)
    if missing_workflows:
        return {
            "action": "waiting_for_checks",
            "issue": issue["number"],
            "pull_request": number,
            "missing_workflows": missing_workflows,
            "required_workflows": sorted(required_workflows),
        }
    blocking = [
        check.get("name")
        for check in checks
        if str(check.get("bucket") or "").casefold() not in {"pass", "skipping"}
    ]
    if blocking:
        failed = [
            str(check.get("name"))
            for check in checks
            if str(check.get("bucket") or "").casefold() == "fail"
        ]
        if failed and _request_pr_check_recovery(
            repo_root,
            repo,
            issue,
            number,
            pull,
            failed,
            apply=apply,
        ):
            return {
                "action": "requested_check_recovery"
                if apply
                else "would_request_check_recovery",
                "issue": issue["number"],
                "pull_request": number,
                "failed_checks": sorted(failed),
            }
        return {
            "action": "waiting_for_checks",
            "issue": issue["number"],
            "pull_request": number,
            "blocking": blocking,
            "required_workflows": sorted(required_workflows),
        }
    if str(pull.get("mergeable_state") or "").casefold() == "dirty":
        if _request_pr_conflict_recovery(
            repo_root,
            repo,
            issue,
            number,
            pull,
            apply=apply,
        ):
            return {
                "action": "requested_conflict_recovery"
                if apply
                else "would_request_conflict_recovery",
                "issue": issue["number"],
                "pull_request": number,
                "reason": "merge_conflict",
            }
        return {
            "action": "needs_human",
            "issue": issue["number"],
            "pull_request": number,
            "reason": "merge_conflict",
        }
    if not pull.get("draft"):
        _release_to_review(issue, repo_root, repo, apply=apply)
        result = {
            "action": "ready_for_human_review",
            "issue": issue["number"],
            "pull_request": number,
        }
        if apply:
            result["next"] = _dispatch_next(
                repo_root,
                repo,
                queue,
                issue["number"],
                apply=True,
            )
        return result
    if apply:
        _run(repo_root, ["pr", "ready", str(number), "--repo", repo])
        _release_to_review(issue, repo_root, repo, apply=True)
        result = {
            "action": "marked_ready",
            "issue": issue["number"],
            "pull_request": number,
            "next": _dispatch_next(
                repo_root,
                repo,
                queue,
                issue["number"],
                apply=True,
            ),
        }
        return result
    return {
        "action": "would_mark_ready",
        "issue": issue["number"],
        "pull_request": number,
    }


def _release_to_review(
    issue: dict[str, Any],
    repo_root: Path,
    repo: str,
    *,
    apply: bool,
) -> None:
    if apply:
        _replace_labels(
            repo_root,
            repo,
            issue,
            {NEEDS_REVIEW_LABEL, READY_TO_MERGE_LABEL},
            {QUEUE_LABEL, DELEGATED_LABEL, WORKING_LABEL},
        )


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument("--repo", default=REPO_DEFAULT)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--result", type=Path)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    result = process_queue(args.repo_root.resolve(), args.repo, apply=args.apply)
    text = json.dumps(result, indent=2, sort_keys=True)
    print(text)
    if args.result:
        args.result.parent.mkdir(parents=True, exist_ok=True)
        args.result.write_text(text + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
