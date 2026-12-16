#!/usr/bin/env python3
"""Import complete GitHub PR file metadata into a separate DevDB collection."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import time
from typing import Any, Callable

import import_github as github
import themisdb_devdb_mcp as adapter

REPOSITORY = "makr-code/ThemisDB"
PAGE_SIZE = 100
MAX_FILES = 3000
PR_JQ = (
    '[{number, changed_files, head_sha:.head.sha, base_sha:.base.sha}] | .[] | @json'
)
FILES_JQ = ".[] | {filename, status, previous_filename} | @json"
SHA = re.compile(r"[0-9a-f]{40}")


class FileSetLimitError(github.ImportError):
    """GitHub's file-list limit prevents verifying a complete snapshot."""


def _devdb_request(operation: Callable[[dict[str, Any]], Any], arguments: dict[str, Any]) -> Any:
    for _ in range(4):
        try:
            return operation(arguments)
        except adapter.ToolError as exc:
            if not str(exc).startswith("HTTP 429 "):
                raise
            print("DevDB rate-limited; retrying the rejected request", file=sys.stderr, flush=True)
            time.sleep(1.2)
    return operation(arguments)


def _snapshot(number: int) -> dict[str, Any]:
    records = github._github_page(f"repos/{REPOSITORY}/pulls/{number}", PR_JQ)
    if len(records) != 1:
        raise github.ImportError(f"PR #{number}: missing or duplicate metadata")
    record = records[0]
    count = record.get("changed_files")
    if (
        record.get("number") != number
        or type(count) is not int
        or count < 0
        or not all(
            isinstance(record.get(field), str) and SHA.fullmatch(record[field])
            for field in ("head_sha", "base_sha")
        )
    ):
        raise github.ImportError(
            f"PR #{number}: invalid metadata"
        )
    if count >= MAX_FILES:
        raise FileSetLimitError(f"PR #{number}: at least {MAX_FILES} changed paths")
    return record


def fetch_file_set(number: int) -> dict[str, Any]:
    if type(number) is not int or number <= 0:
        raise github.ImportError("PR number must be a positive integer")
    before = _snapshot(number)
    files: list[dict[str, str]] = []
    seen: dict[str, set[str]] = {}
    page = 1
    while True:
        records = github._github_page(
            f"repos/{REPOSITORY}/pulls/{number}/files?per_page={PAGE_SIZE}&page={page}",
            FILES_JQ,
        )
        if len(records) > PAGE_SIZE:
            raise github.ImportError(f"PR #{number}: oversized GitHub page")
        for record in records:
            path, status, previous = (
                record.get("filename"), record.get("status"), record.get("previous_filename")
            )
            if (
                not isinstance(path, str) or not path
                or not isinstance(status, str) or not status
                or (previous is not None and (not isinstance(previous, str) or not previous))
                or (status == "renamed" and previous is None)
            ):
                raise github.ImportError(f"PR #{number}: invalid or duplicate file metadata")
            previous_statuses = seen.get(path, set())
            if previous_statuses and (
                status in previous_statuses or previous_statuses | {status} != {"added", "removed"}
            ):
                raise github.ImportError(f"PR #{number}: invalid or duplicate file metadata")
            item = {"path": path, "status": status}
            if previous is not None:
                item["previous_path"] = previous
            files.append(item)
            seen.setdefault(path, set()).add(status)
        if len(seen) > before["changed_files"]:
            raise github.ImportError(f"PR #{number}: file count exceeded GitHub metadata")
        if len(records) < PAGE_SIZE:
            break
        if len(files) >= MAX_FILES:
            raise FileSetLimitError(f"PR #{number}: GitHub file limit may have truncated the list")
        page += 1

    after = _snapshot(number)
    if before != after or len(seen) != before["changed_files"]:
        raise github.ImportError(f"PR #{number}: incomplete or changing file list; retry")
    return {
        "id": f"pr_file_set:{number}",
        "repository": REPOSITORY,
        "pr": f"pr:{number}",
        "number": number,
        "head_sha": before["head_sha"],
        "base_sha": before["base_sha"],
        "file_count": len(files),
        "changed_path_count": len(seen),
        "files": files,
        "files_complete": True,
    }


def _graphql_files_page(numbers: list[int]) -> dict[str, Any]:
    fields = " ".join(
        f"p{number}:pullRequest(number:{number}) "
        "{number headRefOid baseRefOid changedFiles files(first:100) "
        "{totalCount pageInfo {hasNextPage} nodes {path changeType}}}"
        for number in numbers
    )
    query = f'query {{ repository(owner:"makr-code", name:"ThemisDB") {{ {fields} }} }}'
    return github._github_graphql(query)


def fetch_file_batch(numbers: list[int]) -> dict[int, dict[str, Any] | None]:
    """Fetch small, non-rename file sets twice; others require the REST path."""
    before = _graphql_files_page(numbers)
    after = _graphql_files_page(numbers)
    documents: dict[int, dict[str, Any] | None] = {}
    statuses = {"ADDED": "added", "DELETED": "removed", "MODIFIED": "modified"}
    for number in numbers:
        record = before.get(f"p{number}")
        if not isinstance(record, dict) or record != after.get(f"p{number}"):
            raise github.ImportError(f"PR #{number}: missing or changing GraphQL snapshot")
        connection = record.get("files")
        if connection is None and "files" in record:
            documents[number] = None
            continue
        if not isinstance(connection, dict):
            raise github.ImportError(f"PR #{number}: invalid GraphQL file list")
        nodes = connection.get("nodes")
        page_info = connection.get("pageInfo")
        count, total = record.get("changedFiles"), connection.get("totalCount")
        head, base = record.get("headRefOid"), record.get("baseRefOid")
        if (
            type(record.get("number")) is not int or record["number"] != number
            or type(count) is not int or count < 0
            or type(total) is not int or total < 0
            or not isinstance(nodes, list) or len(nodes) > 100
            or not isinstance(page_info, dict) or type(page_info.get("hasNextPage")) is not bool
            or not isinstance(head, str) or not SHA.fullmatch(head)
            or not isinstance(base, str) or not SHA.fullmatch(base)
        ):
            raise github.ImportError(f"PR #{number}: invalid GraphQL metadata")
        has_next = page_info["hasNextPage"]
        if (has_next and (len(nodes) != 100 or total <= len(nodes))) or (
            not has_next and total != len(nodes)
        ):
            raise github.ImportError(f"PR #{number}: incomplete GraphQL file list")
        if has_next or count >= MAX_FILES:
            documents[number] = None
            continue
        items: list[dict[str, str]] = []
        seen: dict[str, set[str]] = {}
        needs_rest = False
        for node in nodes:
            if not isinstance(node, dict):
                raise github.ImportError(f"PR #{number}: invalid GraphQL file metadata")
            path, change_type = node.get("path"), node.get("changeType")
            if not isinstance(path, str) or not path or not isinstance(change_type, str):
                raise github.ImportError(f"PR #{number}: invalid GraphQL file metadata")
            if change_type not in statuses:
                needs_rest = True
                continue
            status = statuses[change_type]
            previous = seen.get(path, set())
            if previous and (status in previous or previous | {status} != {"added", "removed"}):
                raise github.ImportError(f"PR #{number}: duplicate GraphQL file metadata")
            items.append({"path": path, "status": status})
            seen.setdefault(path, set()).add(status)
        if needs_rest:
            documents[number] = None
            continue
        if len(seen) != count:
            raise github.ImportError(f"PR #{number}: incomplete GraphQL file list")
        documents[number] = {
            "id": f"pr_file_set:{number}", "repository": REPOSITORY, "pr": f"pr:{number}",
            "number": number, "head_sha": head, "base_sha": base, "file_count": len(items),
            "changed_path_count": len(seen), "files": items, "files_complete": True,
        }
    return documents


def _existing_pr(number: int) -> None:
    result = _devdb_request(adapter.t_get_entity, {"table": "prs", "pk": str(number)})
    if not isinstance(result, dict) or not isinstance(result.get("blob"), str):
        raise github.ImportError(f"PR #{number}: DevDB PR record is missing or invalid")
    try:
        document = json.loads(result["blob"])
    except json.JSONDecodeError as exc:
        raise github.ImportError(f"PR #{number}: invalid DevDB PR record") from exc
    if (
        not isinstance(document, dict)
        or document.get("id") != f"pr:{number}"
        or document.get("url") != f"https://github.com/{REPOSITORY}/pull/{number}"
    ):
        raise github.ImportError(f"PR #{number}: DevDB PR belongs to a different source")


def store_file_set(document: dict[str, Any]) -> None:
    number = document["number"]
    _existing_pr(number)
    result = _devdb_request(adapter.t_put_entity, {
        "table": "pr_file_sets",
        "pk": str(number),
        "document": document,
    })
    if (
        not isinstance(result, dict)
        or result.get("_http_status") not in (200, 201)
        or result.get("success") is not True
        or result.get("key") != f"pr_file_sets:{number}"
    ):
        raise github.ImportError(f"PR #{number}: DevDB did not confirm the file-set write")


def store_snapshot_batch(table: str, documents: list[dict[str, Any]]) -> None:
    if table not in ("pr_file_sets", "pr_commit_sets") or not documents:
        raise github.ImportError("invalid or empty snapshot batch")
    for document in documents:
        _existing_pr(document["number"])
    operations = [{
        "op": "put",
        "key": f"{table}:{document['number']}",
        "blob": json.dumps(document, ensure_ascii=False, separators=(",", ":")),
    } for document in documents]
    result = _devdb_request(
        lambda body: adapter._http("POST", "/entities/batch", body),
        {"operations": operations},
    )
    if (
        not isinstance(result, dict)
        or result.get("success") is not True
        or type(result.get("succeeded")) is not int
        or result["succeeded"] != len(documents)
        or type(result.get("failed")) is not int
        or result["failed"] != 0
    ):
        raise github.ImportError(
            f"DevDB batch for {table} was incomplete; inspect the target before retrying"
        )


def _database_numbers(table: str) -> set[int]:
    result = _devdb_request(adapter.t_aql_query, {"query": f"FOR d IN {table} RETURN d.number"})
    if not isinstance(result, dict) or not isinstance(result.get("result"), list):
        raise github.ImportError(f"{table}: invalid DevDB enumeration")
    values = result["result"]
    if type(result.get("count")) is not int or result["count"] != len(values):
        raise github.ImportError(f"{table}: incomplete DevDB enumeration")
    numbers: set[int] = set()
    for value in values:
        if (
            type(value) not in (int, float)
            or not 0 < value <= 9007199254740991
            or int(value) != value
        ):
            raise github.ImportError(f"{table}: invalid PR number in DevDB")
        number = int(value)
        if number in numbers:
            raise github.ImportError(f"{table}: duplicate PR number in DevDB")
        numbers.add(number)
    return numbers


def _complete_snapshot_numbers(table: str) -> set[int]:
    complete_fields = {
        "pr_file_sets": "files_complete",
        "pr_commit_sets": "commits_complete",
    }
    complete_field = complete_fields.get(table)
    if complete_field is None:
        raise github.ImportError(f"{table}: unsupported snapshot collection")

    query = (
        f"FOR d IN {table} RETURN {{number: d.number, id: d.id, "
        f"repository: d.repository, pr: d.pr, complete: d.{complete_field}}}"
    )
    result = _devdb_request(adapter.t_aql_query, {"query": query})
    if not isinstance(result, dict) or not isinstance(result.get("result"), list):
        raise github.ImportError(f"{table}: invalid DevDB snapshot enumeration")
    rows = result["result"]
    if type(result.get("count")) is not int or result["count"] != len(rows):
        raise github.ImportError(f"{table}: incomplete DevDB snapshot enumeration")

    complete_numbers: set[int] = set()
    seen_numbers: set[int] = set()
    snapshot_kind = "file" if table == "pr_file_sets" else "commit"
    for row in rows:
        if not isinstance(row, dict):
            raise github.ImportError(f"{table}: invalid DevDB snapshot record")
        value = row.get("number")
        if (
            type(value) not in (int, float)
            or not 0 < value <= 9007199254740991
            or int(value) != value
        ):
            raise github.ImportError(f"{table}: invalid PR number in DevDB")
        number = int(value)
        if number in seen_numbers:
            raise github.ImportError(f"{table}: duplicate PR number in DevDB")
        seen_numbers.add(number)

        marker = row.get("complete")
        is_complete = type(marker) is bool and marker
        if marker == "true":
            is_complete = True
        if (
            is_complete
            and row.get("id") == f"pr_{snapshot_kind}_set:{number}"
            and row.get("repository") == REPOSITORY
            and row.get("pr") == f"pr:{number}"
        ):
            complete_numbers.add(number)
    return complete_numbers


def _select_from_db(table: str, max_prs: int, skip_stored: bool) -> list[int]:
    numbers = _database_numbers("prs")
    if skip_stored:
        stored = _complete_snapshot_numbers(table)
        if not stored <= numbers:
            raise github.ImportError(f"{table} includes PRs absent from DevDB metadata")
        numbers -= stored
        print(
            f"Skipped {len(stored)} complete stored sets without checking freshness",
            flush=True,
        )
    selected = sorted(numbers)[:max_prs]
    print(f"Selected {len(selected)} of {len(numbers)} remaining PRs", flush=True)
    return selected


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
                        help="with --from-db, skip complete matching file sets without checking freshness")
    parser.add_argument("--apply", action="store_true", help="write verified file sets to DevDB")
    parser.add_argument("--skip-oversized", action="store_true",
                        help="continue past PRs exceeding the API limit; exit nonzero")
    parser.add_argument("--graphql-batch", action="store_true",
                        help="batch up to 20 PRs per GraphQL request, using REST for other cases")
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
            selected = _select_from_db("pr_file_sets", args.max_prs, args.skip_stored)
        else:
            selected = args.pr
        batch_size = 20 if args.graphql_batch else 1
        for offset in range(0, len(selected), batch_size):
            batch = selected[offset:offset + batch_size]
            documents: dict[int, dict[str, Any] | None] = {}
            if args.graphql_batch:
                try:
                    documents = fetch_file_batch(batch)
                except (github.ImportError, subprocess.TimeoutExpired) as exc:
                    print(
                        f"GraphQL file batch failed; retrying {len(batch)} PR(s) with REST: {exc}",
                        file=sys.stderr,
                        flush=True,
                    )
            verified: list[dict[str, Any]] = []
            for number in batch:
                try:
                    document = documents.get(number) or fetch_file_set(number)
                except FileSetLimitError as exc:
                    if not args.skip_oversized:
                        raise
                    skipped.append(number)
                    print(f"Skipped: {exc}", file=sys.stderr, flush=True)
                    continue
                verified.append(document)
            if args.apply and verified:
                if args.graphql_batch:
                    store_snapshot_batch("pr_file_sets", verified)
                else:
                    store_file_set(verified[0])
            for document in verified:
                completed += 1
                print(f"PR #{document['number']}: {document['file_count']} files "
                      f"({'stored' if args.apply else 'dry run'})", flush=True)
    except (github.ImportError, adapter.ToolError, OSError, subprocess.TimeoutExpired) as exc:
        print(f"PR file import stopped after {completed} completed PRs: {exc}", file=sys.stderr)
        return 1
    if skipped:
        print(f"Import incomplete: skipped {len(skipped)} oversized PR(s): "
              + ", ".join(f"#{number}" for number in skipped), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
