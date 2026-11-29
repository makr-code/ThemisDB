import importlib.util
import io
import json
import sys
from contextlib import redirect_stdout
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
sys.path.insert(0, str(TOOLS))
SPEC = importlib.util.spec_from_file_location(
    "devdb_import_completeness", TOOLS / "report_import_completeness.py"
)
assert SPEC is not None and SPEC.loader is not None
reporter = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(reporter)


def file_snapshot(number, *, complete=True, count=2):
    return {
        "number": float(number),
        "id": f"pr_file_set:{number}",
        "repository": reporter.REPOSITORY,
        "pr": f"pr:{number}",
        "files_complete": "true" if complete else "false",
        "file_count": float(count),
        "changed_path_count": float(count),
    }


def commit_snapshot(number, *, complete=True, count=1):
    return {
        "number": float(number),
        "id": f"pr_commit_set:{number}",
        "repository": reporter.REPOSITORY,
        "pr": f"pr:{number}",
        "commits_complete": "true" if complete else "false",
        "commit_count": float(count),
    }


class DevDbImportCompletenessTests(TestCase):
    def test_main_reports_counts_and_keeps_pr_120_file_set_incomplete(self):
        responses = {
            "issues": {"count": 3, "result": [
                {"number": 7.0, "id": "issue:7", "state": "closed"},
                {"number": 8.0, "id": "issue:8", "state": "closed"},
                {"number": 9.0, "id": "issue:9", "state": "open"},
            ]},
            "prs": {"count": 2, "result": [
                {
                    "number": 1.0, "id": "pr:1", "files_complete": "false",
                    "fixes": ["issue:7"],
                },
                {
                    "number": 120.0, "id": "pr:120", "files_complete": "false",
                    "fixes": [],
                },
            ]},
            "pr_file_sets": {"count": 2, "result": [
                {**file_snapshot(1), "changed_path_count": None},
                file_snapshot(120, count=1)
            ]},
            "pr_commit_sets": {"count": 2, "result": [
                commit_snapshot(1), commit_snapshot(120, count=2)
            ]},
        }
        calls = []

        def query(arguments):
            calls.append(arguments["query"])
            table = next(name for name in responses if f"IN {name} " in arguments["query"])
            return responses[table]

        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=query), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        self.assertEqual(exit_code, 1)
        self.assertEqual(report["mode"], "read_only")
        self.assertEqual(report["report_status"], "incomplete")
        self.assertEqual(report["read_status"], "complete")
        self.assertIn("never claims", report["report_status_meaning"])
        self.assertEqual(report["import_completeness"], "not_fully_complete")
        self.assertEqual(report["tables"]["issues"]["observed_records"], 3)
        self.assertEqual(report["coverage"]["file_sets"]["status"], "incomplete")
        self.assertEqual(
            report["coverage"]["file_sets"]["eligible_complete_snapshots_for_database_prs"],
            1,
        )
        self.assertEqual(
            report["coverage"]["file_sets"]["database_prs_without_eligible_complete_snapshot"],
            1,
        )
        self.assertEqual(
            report["coverage"]["file_sets"][
                "database_prs_without_eligible_complete_snapshot_numbers"
            ],
            [120],
        )
        self.assertFalse(
            report["coverage"]["file_sets"][
                "database_prs_without_eligible_complete_snapshot_numbers_truncated"
            ]
        )
        self.assertEqual(
            report["coverage"]["commit_sets"][
                "database_prs_without_eligible_complete_snapshot_numbers"
            ],
            [],
        )
        self.assertTrue(
            report["coverage"]["file_sets"]["pr_120_stored_complete_marker_excluded"]
        )
        self.assertTrue(
            report["coverage"]["file_sets"]["pr_120_snapshot_record_present"]
        )
        self.assertEqual(report["known_incomplete"]["pr_120_file_snapshot"]["status"], "incomplete")
        self.assertEqual(
            report["known_incomplete"]["pr_120_file_snapshot"]["github_file_api_limit"],
            3000,
        )
        self.assertEqual(report["skip_accounting"]["known_oversized_file_prs"], [120])
        self.assertFalse(report["freshness"]["github_revalidated"])
        traceability = report["issue_pr_traceability"]
        self.assertEqual(traceability["status"], "assessed")
        self.assertEqual(traceability["closed_issues_in_database"], 2)
        self.assertEqual(
            traceability["closed_issues_with_imported_pr_closing_reference"], 1
        )
        self.assertEqual(
            traceability["closed_issues_without_imported_pr_closing_reference"], 1
        )
        self.assertEqual(traceability["candidate_issue_numbers"], [8])
        self.assertIn("not proof", traceability["scope"])
        self.assertEqual(len(calls), 4)
        self.assertTrue(all(query.startswith("FOR d IN ") for query in calls))
        self.assertTrue(all("head_sha" not in query and "base_sha" not in query for query in calls))
        self.assertTrue(any("state: d.state" in query for query in calls))
        self.assertTrue(any("fixes: d.fixes" in query for query in calls))

    def test_traceability_fails_closed_when_pr_fixes_are_missing(self):
        responses = {
            "issues": {"count": 1, "result": [
                {"number": 1, "id": "issue:1", "state": "closed"}
            ]},
            "prs": {"count": 1, "result": [
                {"number": 2, "id": "pr:2", "files_complete": False}
            ]},
            "pr_file_sets": {"count": 0, "result": []},
            "pr_commit_sets": {"count": 0, "result": []},
        }

        def query(arguments):
            table = next(name for name in responses if f"IN {name} " in arguments["query"])
            return responses[table]

        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=query), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        self.assertEqual(exit_code, 1)
        self.assertEqual(report["issue_pr_traceability"]["status"], "unavailable")
        self.assertEqual(
            report["issue_pr_traceability"]["reason"],
            "PR fixes metadata is missing or invalid",
        )

    def test_traceability_fails_closed_on_invalid_states_and_references(self):
        for issue_state, fixes, reason in (
            ("unknown", [], "issue state is missing or invalid"),
            ("closed", ["pr:2"], "PR fixes metadata contains an invalid reference"),
            ("closed", ["issue:01"], "PR fixes metadata contains an invalid reference"),
        ):
            with self.subTest(issue_state=issue_state, fixes=fixes):
                responses = {
                    "issues": {"count": 1, "result": [
                        {"number": 1, "id": "issue:1", "state": issue_state}
                    ]},
                    "prs": {"count": 1, "result": [
                        {"number": 2, "id": "pr:2", "fixes": fixes}
                    ]},
                    "pr_file_sets": {"count": 0, "result": []},
                    "pr_commit_sets": {"count": 0, "result": []},
                }

                def query(arguments):
                    table = next(
                        name for name in responses
                        if f"IN {name} " in arguments["query"]
                    )
                    return responses[table]

                output = io.StringIO()
                with patch.object(reporter.adapter, "t_aql_query", side_effect=query), \
                        redirect_stdout(output):
                    reporter.main([])

                report = json.loads(output.getvalue())
                self.assertEqual(report["issue_pr_traceability"]["status"], "unavailable")
                self.assertEqual(report["issue_pr_traceability"]["reason"], reason)

    def test_traceability_candidate_numbers_are_bounded_and_flag_truncation(self):
        issues = [
            {"number": number, "id": f"issue:{number}", "state": "closed"}
            for number in range(1, 102)
        ]
        responses = {
            "issues": {"count": len(issues), "result": issues},
            "prs": {"count": 0, "result": []},
            "pr_file_sets": {"count": 0, "result": []},
            "pr_commit_sets": {"count": 0, "result": []},
        }

        def query(arguments):
            table = next(name for name in responses if f"IN {name} " in arguments["query"])
            return responses[table]

        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=query), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        traceability = report["issue_pr_traceability"]
        self.assertEqual(exit_code, 1)
        self.assertEqual(traceability["status"], "assessed")
        self.assertEqual(
            traceability["closed_issues_without_imported_pr_closing_reference"], 101
        )
        self.assertEqual(traceability["candidate_issue_numbers"], list(range(1, 101)))
        self.assertTrue(traceability["candidate_issue_numbers_truncated"])

    def test_partial_query_is_reported_and_coverage_is_not_claimed(self):
        responses = [
            {"count": 1, "result": [{"number": 1, "id": "issue:1"}]},
            {"count": 2, "result": [{"number": 1, "id": "pr:1"}]},
            {"count": 0, "result": []},
            {"count": 0, "result": []},
        ]
        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=responses), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        self.assertEqual(exit_code, 1)
        self.assertEqual(report["report_status"], "unavailable")
        self.assertEqual(report["read_status"], "partial")
        self.assertEqual(report["tables"]["prs"]["status"], "partial")
        self.assertEqual(report["tables"]["prs"]["observed_records"], 1)
        self.assertEqual(report["tables"]["prs"]["reported_records"], 2)
        self.assertEqual(report["coverage"]["file_sets"]["status"], "unavailable")

    def test_failed_table_fetch_is_redacted_and_other_tables_are_still_read(self):
        responses = [
            {"count": 0, "result": []},
            reporter.adapter.ToolError("HTTP 500 with private response details"),
            {"count": 0, "result": []},
            {"count": 0, "result": []},
        ]
        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=responses) as query, \
                redirect_stdout(output):
            exit_code = reporter.main([])

        text = output.getvalue()
        report = json.loads(text)
        self.assertEqual(exit_code, 1)
        self.assertEqual(report["report_status"], "unavailable")
        self.assertEqual(report["read_status"], "partial")
        self.assertEqual(report["tables"]["prs"]["status"], "failed")
        self.assertEqual(report["tables"]["prs"]["error"], "ToolError")
        self.assertNotIn("private response details", text)
        self.assertEqual(query.call_count, 4)
        self.assertEqual(report["coverage"]["database_pr_metadata"]["status"], "unavailable")

    def test_invalid_records_are_counted_and_not_marked_complete(self):
        responses = [
            {"count": 1, "result": [{"number": True, "id": "issue:True"}]},
            {"count": 1, "result": [{"number": 1.0, "id": "pr:1"}]},
            {"count": 2, "result": [
                file_snapshot(1),
                {**file_snapshot(2), "file_count": "not-a-count"},
            ]},
            {"count": 0, "result": []},
        ]
        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=responses), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        self.assertEqual(exit_code, 1)
        self.assertEqual(report["report_status"], "unavailable")
        self.assertEqual(report["read_status"], "invalid_data")
        self.assertEqual(report["import_completeness"], "not_assessable")
        self.assertEqual(report["coverage"]["file_sets"]["status"], "unavailable")
        self.assertNotIn(
            "eligible_complete_snapshots_for_database_prs",
            report["coverage"]["file_sets"],
        )
        self.assertNotIn(
            "database_prs_without_eligible_complete_snapshot_numbers",
            report["coverage"]["file_sets"],
        )
        self.assertEqual(
            report["record_validation"]["issues"]["invalid_or_duplicate_records"],
            1,
        )
        self.assertEqual(report["coverage"]["file_sets"]["invalid_or_duplicate_records"], 1)
        self.assertEqual(report["record_validation"]["pr_file_sets"]["valid_records"], 1)

    def test_missing_pr_number_lists_are_sorted_bounded_and_flag_truncation(self):
        numbers = list(range(101, 202))
        responses = {
            "issues": {"count": 0, "result": []},
            "prs": {"count": len(numbers), "result": [
                {"number": float(number), "id": f"pr:{number}"}
                for number in reversed(numbers)
            ]},
            "pr_file_sets": {"count": 0, "result": []},
            "pr_commit_sets": {"count": 0, "result": []},
        }

        def query(arguments):
            table = next(name for name in responses if f"IN {name} " in arguments["query"])
            return responses[table]

        output = io.StringIO()
        with patch.object(reporter.adapter, "t_aql_query", side_effect=query), \
                redirect_stdout(output):
            exit_code = reporter.main([])

        report = json.loads(output.getvalue())
        self.assertEqual(exit_code, 1)
        for collection in ("file_sets", "commit_sets"):
            coverage = report["coverage"][collection]
            reported_numbers = coverage[
                "database_prs_without_eligible_complete_snapshot_numbers"
            ]
            self.assertEqual(coverage["database_prs_without_eligible_complete_snapshot"], 101)
            self.assertEqual(len(reported_numbers), reporter.MAX_REPORTED_GAP_NUMBERS)
            self.assertEqual(reported_numbers, list(range(101, 201)))
            self.assertTrue(
                coverage[
                    "database_prs_without_eligible_complete_snapshot_numbers_truncated"
                ]
            )

