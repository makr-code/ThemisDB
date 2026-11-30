#!/usr/bin/env python3
"""Import privacy-minimized GitHub issue and pull-request metadata into DevDB."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import time
from typing import Any, Iterator

import themisdb_devdb_mcp as adapter

PAGE_SIZE = 100
CLOSING_LINE = re.compile(
    r"^\s*(?:[-*]\s*)?(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s*:?\s*(.*)$",
    re.IGNORECASE | re.MULTILINE,
)
ISSUE_REFERENCE = re.compile(
    r"(?:(?P<owner>[A-Za-z0-9_.-]+)/(?P<repo>[A-Za-z0-9_.-]+))?#(?P<number>\d+)"
    r"|https?://github\.com/(?P<url_owner>[A-Za-z0-9_.-]+)/"
    r"(?P<url_repo>[A-Za-z0-9_.-]+)/issues/(?P<url_number>\d+)",
    re.IGNORECASE,
)

ISSUES_JQ = (
    ".[] | {number, title, state, labels:([.labels[]?.name] // []), "
    "url:.html_url, updated_at, created_at, is_pull_request:has(\"pull_request\")} | @json"
)
PULL_REQUESTS_JQ = (
    ".[] | {number, title, state, merged:(.merged_at != null), base:.base.ref, "
    "url:.html_url, updated_at, created_at, merge_commit_sha, body} | @json"
)
INDEX_FIELDS = {
    "issues": ("number", "state"),
    "prs": ("number", "state", "merged", "base"),
}
MAX_WRITE_ATTEMPTS = 4
MAX_RETRY_DELAY_SECONDS = 30


class ImportError(RuntimeError):
    """Raised when source enumeration or a target write is incomplete."""


def _validate_repo(repo: str) -> tuple[str, str]:
    match = re.fullmatch(r"([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+)", repo)
    if match is None:
        raise ImportError("repository must be in OWNER/REPO format")
    return match.group(1).lower(), match.group(2).lower()


def _github_page(path: str, jq_filter: str) -> list[dict[str, Any]]:
    result = subprocess.run(
        ["gh", "api", "--jq", jq_filter, path],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
        timeout=120,
    )
    if result.returncode != 0:
        detail = result.stderr.strip().splitlines()
        raise ImportError(
            "GitHub CLI request failed: "
            + (detail[-1][:500] if detail else "no diagnostic returned")
        )

    records: list[dict[str, Any]] = []
    if not isinstance(result.stdout, str):
        raise ImportError("GitHub CLI returned no readable metadata")
    for line in result.stdout.splitlines():
        if not line:
            continue
        try:
            encoded_record = json.loads(line)
            record = json.loads(encoded_record) if isinstance(encoded_record, str) else encoded_record
        except (json.JSONDecodeError, TypeError) as exc:
            raise ImportError("GitHub CLI returned a malformed metadata record") from exc
        if not isinstance(record, dict):
            raise ImportError("GitHub CLI returned a non-object metadata record")
        records.append(record)
    return records


def _github_graphql(query: str) -> dict[str, Any]:
    result = subprocess.run(
        ["gh", "api", "graphql", "-f", f"query={query}"],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        check=False, timeout=120,
    )
    if result.returncode != 0:
        detail = result.stderr.strip().splitlines()
        raise ImportError("GitHub GraphQL request failed: "
                          + (detail[-1][:500] if detail else "no diagnostic returned"))
    try:
        payload = json.loads(result.stdout)
        if not isinstance(payload, dict) or payload.get("errors"):
            raise ValueError("GraphQL response contains errors")
        repository = payload["data"]["repository"]
        if not isinstance(repository, dict):
            raise ValueError("missing repository")
        return repository
    except (ValueError, KeyError, TypeError) as exc:
        raise ImportError("GitHub GraphQL returned invalid metadata") from exc


def _validated_number(record: dict[str, Any]) -> int:
    number = record.get("number")
    if type(number) is not int or number <= 0:
        raise ImportError("GitHub returned an invalid issue or pull-request number")
    return number


def issue_document(record: dict[str, Any]) -> dict[str, Any] | None:
    if record.get("is_pull_request") is True:
        return None
    number = _validated_number(record)
    title = record.get("title")
    if not isinstance(title, str):
        raise ImportError(f"GitHub returned an invalid title for issue {number}")
    labels = record.get("labels", [])
    if not isinstance(labels, list) or not all(isinstance(label, str) for label in labels):
        raise ImportError(f"GitHub returned invalid labels for issue {number}")
    return {
        "id": f"issue:{number}",
        "number": number,
        "title": title,
        "state": record.get("state"),
        "labels": labels,
        "url": record.get("url"),
        "updated_at": record.get("updated_at"),
        "created_at": record.get("created_at"),
    }


def _closing_issue_numbers(body: Any, repo: str) -> list[int]:
    if not isinstance(body, str):
        return []
    owner, repository = _validate_repo(repo)
    numbers: set[int] = set()
    for line in body.splitlines():
        closing_line = CLOSING_LINE.match(line)
        if closing_line is None:
            continue
        references = closing_line.group(1).lstrip()
        while references:
            reference = ISSUE_REFERENCE.match(references)
            if reference is None:
                break
            reference_owner = reference.group("owner") or reference.group("url_owner")
            reference_repo = reference.group("repo") or reference.group("url_repo")
            is_same_repo = not reference_owner or (
                reference_owner.lower() == owner and reference_repo.lower() == repository
            )
            if is_same_repo:
                number = reference.group("number") or reference.group("url_number")
                if number is not None:
                    numbers.add(int(number))

            references = references[reference.end():].lstrip()
            if references.startswith(","):
                references = references[1:].lstrip()
            elif re.match(r"(?i)^and\b", references):
                references = re.sub(r"(?i)^and\b", "", references, count=1).lstrip()
    return sorted(numbers)


def pull_request_document(record: dict[str, Any], repo: str) -> dict[str, Any]:
    number = _validated_number(record)
    title = record.get("title")
    if not isinstance(title, str):
        raise ImportError(f"GitHub returned an invalid title for pull request {number}")
    return {
        "id": f"pr:{number}",
        "number": number,
        "title": title,
        "state": record.get("state"),
        "merged": record.get("merged") is True,
        "base": record.get("base"),
        "url": record.get("url"),
        "updated_at": record.get("updated_at"),
        "created_at": record.get("created_at"),
        "merge_commit_sha": record.get("merge_commit_sha"),
        "fixes": [f"issue:{issue}" for issue in _closing_issue_numbers(record.get("body"), repo)],
        "files": [],
        "files_complete": False,
    }


def _fetch_kind(repo: str, kind: str, limit: int | None) -> Iterator[dict[str, Any]]:
    owner, repository = _validate_repo(repo)
    if kind == "issues":
        path_template = (
            f"repos/{owner}/{repository}/issues?state=all&sort=created&direction=asc"
            f"&per_page={PAGE_SIZE}&page={{page}}"
        )
        jq_filter = ISSUES_JQ
    elif kind == "prs":
        path_template = (
            f"repos/{owner}/{repository}/pulls?state=all&sort=created&direction=asc"
            f"&per_page={PAGE_SIZE}&page={{page}}"
        )
        jq_filter = PULL_REQUESTS_JQ
    else:
        raise ImportError(f"unsupported GitHub resource: {kind}")

    imported = 0
    page = 1
    while limit is None or imported < limit:
        records = _github_page(path_template.format(page=page), jq_filter)
        if not records:
            return
        for record in records:
            if kind == "issues":
                document = issue_document(record)
                if document is None:
                    continue
            else:
                document = pull_request_document(record, repo)
            yield document
            imported += 1
            if limit is not None and imported >= limit:
                return
        page += 1


def fetch_records(repo: str, limit_per_kind: int | None) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    issues = list(_fetch_kind(repo, "issues", limit_per_kind))
    prs = list(_fetch_kind(repo, "prs", limit_per_kind))
    if limit_per_kind is None:
        issue_numbers = {issue["number"] for issue in issues}
        pr_numbers = {pr["number"] for pr in prs}
        for pr in prs:
            valid_fixes = []
            for reference in pr["fixes"]:
                issue_number = int(reference.split(":", 1)[1])
                if issue_number in issue_numbers:
                    valid_fixes.append(reference)
                elif issue_number in pr_numbers:
                    continue
                else:
                    raise ImportError(
                        f"PR #{pr['number']} closing reference #{issue_number} "
                        "does not match an issue or pull request in the repository"
                    )
            pr["fixes"] = valid_fixes
    return issues, prs


def _write_table(table: str, records: list[dict[str, Any]]) -> int:
    for offset, record in enumerate(records):
        number = record.get("number")
        key = f"{table}:{number}"
        arguments = {"table": table, "pk": number, "document": record}
        for attempt in range(MAX_WRITE_ATTEMPTS):
            try:
                result = adapter.t_put_entity(arguments)
                break
            except adapter.ToolError as exc:
                if not str(exc).startswith("HTTP 429 ") or attempt == MAX_WRITE_ATTEMPTS - 1:
                    raise ImportError(
                        f"DevDB write for {key} failed at offset {offset}: "
                        f"{str(exc)[:300]}; earlier records may already be durable. "
                        "Inspect the target before retrying."
                    ) from exc
                retry_delay = _retry_delay_seconds(exc)
                print(
                    f"DevDB rate-limited {key}; retrying in {retry_delay:g}s "
                    f"({attempt + 1}/{MAX_WRITE_ATTEMPTS - 1})",
                    file=sys.stderr,
                    flush=True,
                )
                time.sleep(retry_delay)
        else:
            raise ImportError(
                f"DevDB write for {key} failed at offset {offset}; "
                "earlier records may already be durable. Inspect the target before retrying."
            )
        if (
            not isinstance(result, dict)
            or result.get("success") is not True
            or result.get("key") != key
        ):
            raise ImportError(
                f"DevDB did not confirm the write for {key} at offset {offset}; "
                "earlier records may already be durable. Inspect the target before retrying."
            )
    return len(records)


def _retry_delay_seconds(exc: adapter.ToolError) -> float:
    raw = str(exc).partition(": ")[2]
    try:
        payload = json.loads(raw)
    except (TypeError, json.JSONDecodeError):
        return 1.2
    delay = payload.get("retry_after_seconds") if isinstance(payload, dict) else None
    if type(delay) is int and delay >= 0:
        return float(min(max(delay, 1), MAX_RETRY_DELAY_SECONDS))
    return 1.2


def import_records(
    issues: list[dict[str, Any]],
    prs: list[dict[str, Any]],
) -> dict[str, int]:
    if not issues and not prs:
        return {"issues": 0, "prs": 0}

    for table, records in (("issues", issues), ("prs", prs)):
        if not records:
            continue
        result = adapter.t_create_fulltext_index(
            {"table": table, "column": "title"}
        )
        if not isinstance(result, dict) or result.get("success") is not True:
            raise ImportError(f"DevDB did not confirm the fulltext index for {table}")
        for field in INDEX_FIELDS[table]:
            result = adapter._http(
                "POST",
                "/index/create",
                {"table": table, "field": field, "column": field},
            )
            if not isinstance(result, dict) or result.get("success") is not True:
                raise ImportError(
                    f"DevDB did not confirm the lookup index for {table}.{field}"
                )

    written_issues = _write_table("issues", issues) if issues else 0
    written_prs = _write_table("prs", prs) if prs else 0
    return {"issues": written_issues, "prs": written_prs}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", default="makr-code/ThemisDB", help="GitHub repository OWNER/REPO")
    parser.add_argument(
        "--limit-per-kind",
        type=int,
        default=100,
        help="maximum issues and PRs to fetch (default: 100); use --all for the full history",
    )
    parser.add_argument("--all", action="store_true", help="fetch all issues and PRs")
    parser.add_argument("--apply", action="store_true", help="write the fetched metadata to DevDB")
    args = parser.parse_args(argv)
    if args.limit_per_kind < 1:
        parser.error("--limit-per-kind must be positive")
    if args.all and args.limit_per_kind != 100:
        parser.error("--all cannot be combined with a non-default --limit-per-kind")

    try:
        issues, prs = fetch_records(args.repo, None if args.all else args.limit_per_kind)
        mode = "APPLY" if args.apply else "DRY RUN"
        print(f"{mode}: fetched {len(issues)} issues and {len(prs)} pull requests")
        print(
            "Issue/PR bodies, comments, authors, commit records, and changed-file paths "
            "are not stored; PR merge_commit_sha is metadata only."
        )
        if not args.apply:
            print("No DevDB writes performed; pass --apply to import metadata.")
            return 0
        counts = import_records(issues, prs)
        print(f"Imported {counts['issues']} issues and {counts['prs']} pull requests.")
        return 0
    except (ImportError, adapter.ToolError, OSError, subprocess.TimeoutExpired) as exc:
        print(f"GitHub import failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
