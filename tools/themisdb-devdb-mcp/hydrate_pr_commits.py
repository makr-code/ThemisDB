#!/usr/bin/env python3
"""Import complete GitHub PR commit SHA lists into a separate DevDB collection."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from typing import Any

import hydrate_pr_files as files
import import_github as github
import themisdb_devdb_mcp as adapter

MAX_COMMITS = 250
SNAPSHOT_JQ = '[{number, commit_count:.commits, head_sha:.head.sha, base_sha:.base.sha}] | .[] | @json'
COMMITS_JQ = ".[] | {sha} | @json"
SHA = re.compile(r"[0-9a-f]{40}")


class CommitSetLimitError(github.ImportError):
    """GitHub's commit-list limit prevents verifying a complete snapshot."""


def _snapshot(number: int) -> dict[str, Any]:
    records = github._github_page(f"repos/{files.REPOSITORY}/pulls/{number}", SNAPSHOT_JQ)
    if len(records) != 1:
        raise github.ImportError(f"PR #{number}: missing or duplicate metadata")
    record = records[0]
    count = record.get("commit_count")
    if (
        record.get("number") != number
        or type(count) is not int
        or count < 0
        or not all(
            isinstance(record.get(field), str) and SHA.fullmatch(record[field])
            for field in ("head_sha", "base_sha")
        )
    ):
        raise github.ImportError(f"PR #{number}: invalid metadata")
    if count > MAX_COMMITS:
        raise CommitSetLimitError(f"PR #{number}: more than {MAX_COMMITS} commits")
    return record


def fetch_commit_set(number: int) -> dict[str, Any]:
    if type(number) is not int or number <= 0:
        raise github.ImportError("PR number must be a positive integer")
    before = _snapshot(number)
    commits: list[str] = []
    seen: set[str] = set()
    page = 1
    while True:
        records = github._github_page(
            f"repos/{files.REPOSITORY}/pulls/{number}/commits?per_page={files.PAGE_SIZE}&page={page}",
            COMMITS_JQ,
        )
        if len(records) > files.PAGE_SIZE:
            raise github.ImportError(f"PR #{number}: oversized GitHub page")
        for record in records:
            sha = record.get("sha")
            if not isinstance(sha, str) or not SHA.fullmatch(sha) or sha in seen:
                raise github.ImportError(f"PR #{number}: invalid or duplicate commit SHA")
            commits.append(sha)
            seen.add(sha)
        if len(commits) > before["commit_count"]:
            raise github.ImportError(f"PR #{number}: commit count exceeded GitHub metadata")
        if len(records) < files.PAGE_SIZE:
            break
        page += 1

    after = _snapshot(number)
    if before != after or len(commits) != before["commit_count"]:
        raise github.ImportError(f"PR #{number}: incomplete or changing commit list; retry")
    return {
        "id": f"pr_commit_set:{number}",
        "repository": files.REPOSITORY,
        "pr": f"pr:{number}",
        "number": number,
        "head_sha": before["head_sha"],
        "base_sha": before["base_sha"],
        "commit_count": len(commits),
        "commits": commits,
        "commits_complete": True,
    }


def _graphql_page(numbers: list[int]) -> dict[str, Any]:
    fields = " ".join(
        f"p{number}:pullRequest(number:{number}) "
        "{number headRefOid baseRefOid commits(first:100) "
        "{totalCount pageInfo {hasNextPage} nodes {commit {oid}}}}"
        for number in numbers
    )
    query = f'query {{ repository(owner:"makr-code", name:"ThemisDB") {{ {fields} }} }}'
    return github._github_graphql(query)


def fetch_commit_batch(numbers: list[int]) -> dict[int, dict[str, Any] | None]:
    """Fetch up to 100 commits per PR twice; None requires the paginated REST path."""
    before = _graphql_page(numbers)
    after = _graphql_page(numbers)
    documents: dict[int, dict[str, Any] | None] = {}
    for number in numbers:
        record = before.get(f"p{number}")
        if not isinstance(record, dict) or record != after.get(f"p{number}"):
            raise github.ImportError(f"PR #{number}: missing or changing GraphQL snapshot")
        connection = record.get("commits")
        if not isinstance(connection, dict):
            raise github.ImportError(f"PR #{number}: invalid GraphQL commit list")
        nodes = connection.get("nodes")
        page_info = connection.get("pageInfo")
        count = connection.get("totalCount")
        head, base = record.get("headRefOid"), record.get("baseRefOid")
        if (
            record.get("number") != number
            or type(count) is not int or count < 0
            or not isinstance(nodes, list) or len(nodes) > 100
            or not isinstance(page_info, dict) or type(page_info.get("hasNextPage")) is not bool
            or not isinstance(head, str) or not SHA.fullmatch(head)
            or not isinstance(base, str) or not SHA.fullmatch(base)
        ):
            raise github.ImportError(f"PR #{number}: invalid GraphQL metadata")
        commits: list[str] = []
        for node in nodes:
            commit = node.get("commit") if isinstance(node, dict) else None
            sha = commit.get("oid") if isinstance(commit, dict) else None
            if not isinstance(sha, str) or not SHA.fullmatch(sha) or sha in commits:
                raise github.ImportError(f"PR #{number}: invalid or duplicate GraphQL commit SHA")
            commits.append(sha)
        has_next = page_info["hasNextPage"]
        if (has_next and (len(commits) != 100 or count <= len(commits))) or (
            not has_next and count != len(commits)
        ):
            raise github.ImportError(f"PR #{number}: incomplete GraphQL commit list")
        if has_next:
            documents[number] = None
        else:
            documents[number] = {
                "id": f"pr_commit_set:{number}", "repository": files.REPOSITORY,
                "pr": f"pr:{number}", "number": number, "head_sha": head, "base_sha": base,
                "commit_count": len(commits), "commits": commits, "commits_complete": True,
            }
    return documents


def store_commit_set(document: dict[str, Any]) -> None:
    number = document["number"]
    files._existing_pr(number)
    result = files._devdb_request(adapter.t_put_entity, {
        "table": "pr_commit_sets", "pk": str(number), "document": document,
    })
    if (
        not isinstance(result, dict)
        or result.get("_http_status") not in (200, 201)
        or result.get("success") is not True
        or result.get("key") != f"pr_commit_sets:{number}"
    ):
        raise github.ImportError(f"PR #{number}: DevDB did not confirm the commit-set write")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    selection = parser.add_mutually_exclusive_group(required=True)
    selection.add_argument("--pr", type=int, action="append",
                           help="PR number; repeat for each PR")
    selection.add_argument("--from-db", action="store_true",
                           help="select PR numbers from DevDB metadata")
    parser.add_argument("--max-prs", type=int, default=100,
                        help="maximum selected PRs for --from-db (default: 100)")
    parser.add_argument("--skip-stored", action="store_true",
                        help="with --from-db, skip complete matching commit sets without checking freshness")
    parser.add_argument("--skip-oversized", action="store_true",
                        help="continue past PRs exceeding the API limit; exit nonzero")
    parser.add_argument("--graphql-batch", action="store_true",
                        help="batch up to 20 PRs per GraphQL request, with REST pagination as needed")
    parser.add_argument("--apply", action="store_true", help="write verified commit sets to DevDB")
    args = parser.parse_args(argv)
    if args.pr and (any(number <= 0 for number in args.pr)
                    or len(set(args.pr)) != len(args.pr)):
        parser.error("--pr values must be unique positive integers")
    if args.max_prs <= 0:
        parser.error("--max-prs must be positive")
    if args.skip_stored and not args.from_db:
        parser.error("--skip-stored requires --from-db")
    completed = 0
    skipped: list[int] = []
    try:
        if args.from_db:
            selected = files._select_from_db("pr_commit_sets", args.max_prs, args.skip_stored)
        else:
            selected = args.pr
        batch_size = 20 if args.graphql_batch else 1
        for offset in range(0, len(selected), batch_size):
            batch = selected[offset:offset + batch_size]
            documents: dict[int, dict[str, Any] | None] = {}
            if args.graphql_batch:
                try:
                    documents = fetch_commit_batch(batch)
                except (github.ImportError, subprocess.TimeoutExpired) as exc:
                    print(
                        f"GraphQL commit batch failed; retrying {len(batch)} PR(s) with REST: {exc}",
                        file=sys.stderr,
                        flush=True,
                    )
            verified: list[dict[str, Any]] = []
            for number in batch:
                try:
                    document = documents.get(number) or fetch_commit_set(number)
                except CommitSetLimitError as exc:
                    if not args.skip_oversized:
                        raise
                    skipped.append(number)
                    print(f"Skipped: {exc}", file=sys.stderr, flush=True)
                    continue
                verified.append(document)
            if args.apply and verified:
                if args.graphql_batch:
                    files.store_snapshot_batch("pr_commit_sets", verified)
                else:
                    store_commit_set(verified[0])
            for document in verified:
                completed += 1
                print(f"PR #{document['number']}: {document['commit_count']} commits "
                      f"({'stored' if args.apply else 'dry run'})", flush=True)
    except (github.ImportError, adapter.ToolError, OSError, subprocess.TimeoutExpired) as exc:
        print(f"PR commit import stopped after {completed} completed PRs: {exc}", file=sys.stderr)
        return 1
    if skipped:
        print(f"Import incomplete: skipped {len(skipped)} oversized PR(s): "
              + ", ".join(f"#{number}" for number in skipped), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
