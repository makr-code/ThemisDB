#!/usr/bin/env python3
"""Report GitHub import completeness from DevDB without writing or calling GitHub."""

from __future__ import annotations

import argparse
import json
import math
import sys
from typing import Any

import themisdb_devdb_mcp as adapter

REPOSITORY = "makr-code/ThemisDB"
FILE_API_LIMIT = 3000
PR_120_DOCUMENTED_CHANGED_PATHS = 4652
MAX_SAFE_INTEGER = 9007199254740991
MAX_REPORTED_GAP_NUMBERS = 100

QUERIES = {
    "issues": (
        "FOR d IN issues RETURN {number: d.number, id: d.id, state: d.state}"
    ),
    "prs": (
        "FOR d IN prs RETURN {number: d.number, id: d.id, "
        "files_complete: d.files_complete, fixes: d.fixes}"
    ),
    "pr_file_sets": (
        "FOR d IN pr_file_sets RETURN {number: d.number, id: d.id, "
        "repository: d.repository, pr: d.pr, files_complete: d.files_complete, "
        "file_count: d.file_count, changed_path_count: d.changed_path_count}"
    ),
    "pr_commit_sets": (
        "FOR d IN pr_commit_sets RETURN {number: d.number, id: d.id, "
        "repository: d.repository, pr: d.pr, commits_complete: d.commits_complete, "
        "commit_count: d.commit_count}"
    ),
}


def _normalized_integer(value: Any) -> int | None:
    if type(value) is int:
        number = value
    elif type(value) is float and math.isfinite(value) and value.is_integer():
        if abs(value) > MAX_SAFE_INTEGER:
            return None
        number = int(value)
    else:
        return None
    if not -MAX_SAFE_INTEGER <= number <= MAX_SAFE_INTEGER:
        return None
    return number


def _normalized_number(value: Any) -> int | None:
    number = _normalized_integer(value)
    if number is None or number <= 0:
        return None
    return number


def _normalized_bool(value: Any) -> bool | None:
    if type(value) is bool:
        return value
    if value == "true":
        return True
    if value == "false":
        return False
    return None


def _fetch_table(table: str) -> dict[str, Any]:
    try:
        response = adapter.t_aql_query({"query": QUERIES[table]})
    except (adapter.ToolError, OSError, TimeoutError) as exc:
        # Do not echo arbitrary server text, which may contain imported data.
        return {
            "status": "failed",
            "observed_records": None,
            "reported_records": None,
            "error": type(exc).__name__,
        }

    if (
        not isinstance(response, dict)
        or not isinstance(response.get("result"), list)
        or type(response.get("count")) is not int
        or response["count"] < 0
    ):
        return {
            "status": "invalid_response",
            "observed_records": (
                len(response["result"])
                if isinstance(response, dict) and isinstance(response.get("result"), list)
                else None
            ),
            "reported_records": (
                response.get("count") if isinstance(response, dict) else None
            ),
            "error": "missing_or_invalid_result_or_count",
        }

    rows = response["result"]
    count = response["count"]
    result = {
        "status": "complete" if count == len(rows) else "partial",
        "observed_records": len(rows),
        "reported_records": count,
    }
    if count != len(rows):
        result["error"] = "result_count_does_not_match_reported_count"
        return result

    result["records"] = rows
    return result


def _index_metadata(
    rows: list[Any], collection: str
) -> tuple[dict[int, dict[str, Any]], int]:
    indexed: dict[int, dict[str, Any]] = {}
    seen: set[int] = set()
    invalid = 0
    for row in rows:
        if not isinstance(row, dict):
            invalid += 1
            continue
        number = _normalized_number(row.get("number"))
        if number is None:
            invalid += 1
            continue
        if number in seen:
            invalid += 1
            indexed.pop(number, None)
            continue
        seen.add(number)
        if row.get("id") != f"{'issue' if collection == 'issues' else 'pr'}:{number}":
            invalid += 1
            continue
        indexed[number] = row
    return indexed, invalid


def _snapshot_rows(
    rows: list[Any], kind: str
) -> tuple[dict[int, dict[str, Any]], int, int]:
    indexed: dict[int, dict[str, Any]] = {}
    seen: set[int] = set()
    invalid = 0
    incomplete = 0
    complete_field = f"{kind}s_complete"
    count_field = f"{kind}_count"
    for row in rows:
        if not isinstance(row, dict):
            invalid += 1
            continue
        number = _normalized_number(row.get("number"))
        if number is None:
            invalid += 1
            continue
        if number in seen:
            invalid += 1
            indexed.pop(number, None)
            continue
        seen.add(number)
        count = _normalized_integer(row.get(count_field))
        is_valid = (
            row.get("id") == f"pr_{kind}_set:{number}"
            and row.get("repository") == REPOSITORY
            and row.get("pr") == f"pr:{number}"
            and count is not None
            and count >= 0
        )
        if kind == "file" and row.get("changed_path_count") is not None:
            changed_path_count = _normalized_integer(row["changed_path_count"])
            is_valid = is_valid and (
                changed_path_count is not None
                and 0 <= changed_path_count <= count
            )
        if not is_valid:
            invalid += 1
            indexed.pop(number, None)
            continue
        if _normalized_bool(row.get(complete_field)) is not True:
            incomplete += 1
            continue
        indexed[number] = row
    return indexed, invalid, incomplete


def _record_validation(
    tables: dict[str, dict[str, Any]]
) -> dict[str, dict[str, Any]]:
    validation: dict[str, dict[str, Any]] = {}
    for table in QUERIES:
        if tables[table]["status"] != "complete":
            validation[table] = {
                "status": "unavailable",
                "valid_records": None,
                "invalid_or_duplicate_records": None,
            }
            continue
        if table in ("issues", "prs"):
            indexed, invalid = _index_metadata(tables[table]["records"], table)
            valid = len(indexed)
        else:
            kind = "file" if table == "pr_file_sets" else "commit"
            indexed, invalid, incomplete = _snapshot_rows(
                tables[table]["records"], kind
            )
            valid = len(indexed) + incomplete
        validation[table] = {
            "status": "valid" if invalid == 0 else "invalid_data",
            "valid_records": valid,
            "invalid_or_duplicate_records": invalid,
        }
    return validation


def _coverage_report(
    tables: dict[str, dict[str, Any]],
    validation: dict[str, dict[str, Any]],
) -> dict[str, Any]:
    report: dict[str, Any] = {
        "database_pr_metadata": {"status": "unavailable"},
        "file_sets": {"status": "unavailable"},
        "commit_sets": {"status": "unavailable"},
    }
    if validation["prs"]["status"] == "unavailable":
        report["database_pr_metadata"]["reason"] = "PR metadata query was not complete"
        report["file_sets"]["reason"] = "PR metadata is needed for coverage counts"
        report["commit_sets"]["reason"] = "PR metadata is needed for coverage counts"
        return report
    if validation["prs"]["status"] == "invalid_data":
        report["database_pr_metadata"] = {
            "status": "invalid_data",
            "observed_records": tables["prs"]["observed_records"],
            "valid_unique_records": validation["prs"]["valid_records"],
            "invalid_or_duplicate_records": validation["prs"][
                "invalid_or_duplicate_records"
            ],
        }
        report["file_sets"]["reason"] = "invalid PR metadata prevents reliable coverage"
        report["commit_sets"]["reason"] = "invalid PR metadata prevents reliable coverage"
        return report

    prs, invalid_prs = _index_metadata(tables["prs"]["records"], "prs")
    report["database_pr_metadata"] = {
        "status": "valid",
        "observed_records": tables["prs"]["observed_records"],
        "valid_unique_records": len(prs),
        "invalid_or_duplicate_records": invalid_prs,
        "records_with_files_complete_true": sum(
            _normalized_bool(row.get("files_complete")) is True
            for row in prs.values()
        ),
        "records_without_files_complete_true": sum(
            _normalized_bool(row.get("files_complete")) is not True
            for row in prs.values()
        ),
        "scope": "PR records currently stored in the queried DevDB, not all GitHub PRs",
    }

    for table, kind in (("pr_file_sets", "file"), ("pr_commit_sets", "commit")):
        key = "file_sets" if kind == "file" else "commit_sets"
        if validation[table]["status"] == "unavailable":
            report[key]["reason"] = f"{table} query was not complete"
            continue
        if validation[table]["status"] == "invalid_data":
            report[key] = {
                "status": "unavailable",
                "reason": f"{table} contains invalid or duplicate records",
                "snapshot_records": tables[table]["observed_records"],
                "valid_records": validation[table]["valid_records"],
                "invalid_or_duplicate_records": validation[table][
                    "invalid_or_duplicate_records"
                ],
            }
            continue
        snapshots, invalid, incomplete = _snapshot_rows(
            tables[table]["records"], kind
        )
        stored_numbers = {
            number
            for row in tables[table]["records"]
            if isinstance(row, dict)
            and (number := _normalized_number(row.get("number"))) is not None
        }
        known_cap_record = snapshots.get(120) if kind == "file" else None
        eligible_numbers = set(snapshots)
        if kind == "file":
            # The documented PR #120 result exceeds GitHub's file API cap.
            eligible_numbers.discard(120)
        eligible_for_prs = eligible_numbers & set(prs)
        missing_numbers = sorted(set(prs) - eligible_for_prs)
        report[key] = {
            "status": "complete",
            "snapshot_records": tables[table]["observed_records"],
            "marked_complete_and_valid_records": len(snapshots),
            "marked_incomplete_records": incomplete,
            "invalid_or_duplicate_records": invalid,
            "records_without_snapshot_for_database_prs": len(set(prs) - stored_numbers),
            "database_prs_without_eligible_complete_snapshot": len(missing_numbers),
            "database_prs_without_eligible_complete_snapshot_numbers": (
                missing_numbers[:MAX_REPORTED_GAP_NUMBERS]
            ),
            "database_prs_without_eligible_complete_snapshot_numbers_truncated": (
                len(missing_numbers) > MAX_REPORTED_GAP_NUMBERS
            ),
            "eligible_complete_snapshots_for_database_prs": len(eligible_for_prs),
            "orphan_snapshot_records": len(stored_numbers - set(prs)),
        }
        if kind == "file":
            report[key]["pr_120_snapshot_record_present"] = 120 in stored_numbers
            report[key]["pr_120_stored_complete_marker_excluded"] = (
                known_cap_record is not None
            )
        if report[key]["database_prs_without_eligible_complete_snapshot"] > 0:
            report[key]["status"] = "incomplete"
        else:
            report[key]["status"] = "assessed"

    return report


def _issue_pr_traceability(
    tables: dict[str, dict[str, Any]],
    validation: dict[str, dict[str, Any]],
) -> dict[str, Any]:
    unavailable = {"status": "unavailable"}
    for collection in ("issues", "prs"):
        if validation[collection]["status"] != "valid":
            unavailable["reason"] = f"{collection} metadata is not valid"
            return unavailable

    closed_issues: set[int] = set()
    for issue in tables["issues"]["records"]:
        state = issue.get("state")
        if not isinstance(state, str) or state.lower() not in ("open", "closed"):
            unavailable["reason"] = "issue state is missing or invalid"
            return unavailable
        if state.lower() == "closed":
            number = _normalized_number(issue.get("number"))
            if number is None:
                unavailable["reason"] = "issue number is missing or invalid"
                return unavailable
            closed_issues.add(number)

    linked_issues: set[int] = set()
    for pr in tables["prs"]["records"]:
        fixes = pr.get("fixes")
        if not isinstance(fixes, list):
            unavailable["reason"] = "PR fixes metadata is missing or invalid"
            return unavailable
        for reference in fixes:
            if not isinstance(reference, str) or not reference.startswith("issue:"):
                unavailable["reason"] = "PR fixes metadata contains an invalid reference"
                return unavailable
            number_text = reference.removeprefix("issue:")
            if not number_text.isdecimal() or len(number_text) > 16:
                unavailable["reason"] = "PR fixes metadata contains an invalid reference"
                return unavailable
            number = _normalized_number(int(number_text))
            if number is None or reference != f"issue:{number}":
                unavailable["reason"] = "PR fixes metadata contains an invalid reference"
                return unavailable
            linked_issues.add(number)

    linked_closed = closed_issues & linked_issues
    missing = sorted(closed_issues - linked_issues)
    return {
        "status": "assessed",
        "closed_issues_in_database": len(closed_issues),
        "closed_issues_with_imported_pr_closing_reference": len(linked_closed),
        "closed_issues_without_imported_pr_closing_reference": len(missing),
        "candidate_issue_numbers": missing[:MAX_REPORTED_GAP_NUMBERS],
        "candidate_issue_numbers_truncated": len(missing) > MAX_REPORTED_GAP_NUMBERS,
        "scope": (
            "Stored PR fixes closing-keyword references only; not all GitHub issue "
            "links or current GitHub state. An unlinked issue is a review candidate, "
            "not proof that no fixing PR exists."
        ),
    }


def build_report() -> tuple[dict[str, Any], int]:
    tables = {name: _fetch_table(name) for name in QUERIES}
    validation = _record_validation(tables)
    if any(table["status"] != "complete" for table in tables.values()):
        read_status = "partial"
    elif any(item["status"] == "invalid_data" for item in validation.values()):
        read_status = "invalid_data"
    else:
        read_status = "complete"
    report_status = "incomplete" if read_status == "complete" else "unavailable"
    report = {
        "mode": "read_only",
        "source": "DevDB collections only; no GitHub requests or writes",
        "report_status": report_status,
        "read_status": read_status,
        "report_status_meaning": (
            "The report is incomplete when it detects known missing coverage; it is "
            "unavailable when reads are partial or projected records fail validation. "
            "This database-only command never claims full GitHub-history completeness."
        ),
        "import_completeness": (
            "not_assessable" if read_status != "complete" else "not_fully_complete"
        ),
        "completeness_validation_scope": (
            "Checks collection result counts, record identity, source, count metadata and "
            "stored completeness markers. Head/base SHA values are omitted because pilot "
            "AQL masks them; payload arrays and current GitHub state are not re-read."
        ),
        "collection_consistency": (
            "Collections are queried sequentially; this report is not an atomic database snapshot."
        ),
        "tables": {
            name: {key: value for key, value in result.items() if key != "records"}
            for name, result in tables.items()
        },
        "record_validation": validation,
        "coverage": _coverage_report(tables, validation),
        "issue_pr_traceability": _issue_pr_traceability(tables, validation),
        "known_incomplete": {
            "pr_120_file_snapshot": {
                "status": "incomplete",
                "reported_changed_paths": PR_120_DOCUMENTED_CHANGED_PATHS,
                "github_file_api_limit": FILE_API_LIMIT,
                "reason": (
                    "Repository documentation reports 4,652 changed paths; "
                    "the hydrator refuses file lists at or above 3,000 entries. "
                    "No complete file snapshot is asserted."
                ),
                "evidence": "repository documentation; not rechecked against GitHub",
            }
        },
        "skip_accounting": {
            "known_oversized_file_prs": [120],
            "historical_per_run_skipped_counts": "unknown; import runs are not logged here",
            "skip_stored_freshness": (
                "unknown; existing records may have been skipped without checking freshness"
            ),
        },
        "freshness": {
            "github_revalidated": False,
            "meaning": (
                "Stored head/base IDs are import-time identifiers only; this command does "
                "not compare them with GitHub. Completeness markers do not establish that "
                "a snapshot is current."
            ),
        },
    }
    return report, 0 if report_status == "complete" else 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args(argv)
    report, status = build_report()
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return status


if __name__ == "__main__":
    raise SystemExit(main())
