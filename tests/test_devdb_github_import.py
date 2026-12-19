import importlib.util
import io
import json
import sys
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
sys.path.insert(0, str(TOOLS))
import hydrate_pr_commits as pr_commits

SPEC = importlib.util.spec_from_file_location("devdb_github_import", TOOLS / "import_github.py")
assert SPEC is not None and SPEC.loader is not None
github_import = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(github_import)
FILE_SPEC = importlib.util.spec_from_file_location(
    "devdb_pr_files", TOOLS / "hydrate_pr_files.py"
)
assert FILE_SPEC is not None and FILE_SPEC.loader is not None
pr_files = importlib.util.module_from_spec(FILE_SPEC)
FILE_SPEC.loader.exec_module(pr_files)


class DevDbGitHubImportTests(TestCase):
    def test_put_entity_uses_confirmed_upsert_route(self):
        document = {"id": "issue:431", "number": 431}
        with patch.object(
            pr_files.adapter,
            "_http",
            return_value={
                "_http_status": 201, "success": True, "key": "issues:431"
            },
        ) as request:
            result = pr_files.adapter.t_put_entity({
                "table": "issues", "pk": "431", "document": document
            })

        self.assertTrue(result["success"])
        self.assertEqual(
            request.call_args.args[0:2], ("PUT", "/entities/issues:431")
        )
        body = request.call_args.args[2]
        self.assertEqual(body["key"], "issues:431")
        self.assertEqual(json.loads(body["blob"]), document)

    def test_put_entity_rejects_unconfirmed_upsert(self):
        with patch.object(
            pr_files.adapter, "_http",
            return_value={"success": True, "key": "issues:other"},
        ):
            with self.assertRaisesRegex(
                pr_files.adapter.ToolError, "did not confirm the entity upsert"
            ):
                pr_files.adapter.t_put_entity({
                    "table": "issues", "pk": "431", "document": {"number": 431}
                })

    def test_put_entity_encodes_array_fields_for_scalar_storage(self):
        document = {
            "id": "pr:42", "fixes": ["issue:7"], "files": [],
        }
        with patch.object(
            pr_files.adapter, "_http",
            return_value={"success": True, "key": "prs:42"},
        ) as request:
            pr_files.adapter.t_put_entity({
                "table": "prs", "pk": "42", "document": document
            })

        stored = json.loads(request.call_args.args[2]["blob"])
        self.assertEqual(stored["fixes"], '["issue:7"]')
        self.assertEqual(stored["files"], "[]")
        self.assertEqual(pr_files.adapter._decode_json_fields(stored), document)

    def test_aql_decodes_array_fields_without_rewriting_json_shaped_text(self):
        row = {
            "number": 42,
            "fixes": '["issue:7"]',
            "files": '[{"path":"src/a.cpp"}]',
            "title": '["literal title"]',
        }
        with patch.object(
            pr_files.adapter, "_http",
            return_value={"result": [json.dumps(row)]},
        ):
            result = pr_files.adapter.t_aql_query({"query": "FOR p IN prs RETURN p"})

        self.assertEqual(result["result"][0]["fixes"], ["issue:7"])
        self.assertEqual(result["result"][0]["files"], [{"path": "src/a.cpp"}])
        self.assertEqual(result["result"][0]["title"], '["literal title"]')

    def test_issue_document_contains_only_allowlisted_metadata(self):
        document = github_import.issue_document({
            "number": 123,
            "title": "Trace issue",
            "state": "closed",
            "labels": ["bug"],
            "url": "https://github.com/makr-code/ThemisDB/issues/123",
            "updated_at": "2026-11-24T00:00:00Z",
            "created_at": "2026-11-23T00:00:00Z",
            "body": "must not be stored",
            "user": {"login": "contributor"},
        })
        self.assertEqual(document["id"], "issue:123")
        self.assertEqual(document["labels"], ["bug"])
        self.assertNotIn("body", document)
        self.assertNotIn("user", document)

    def test_pull_request_extracts_same_repository_closures_without_body(self):
        document = github_import.pull_request_document({
            "number": 456,
            "title": "Fix issue links",
            "state": "closed",
            "merged": True,
            "base": "develop",
            "url": "https://github.com/makr-code/ThemisDB/pull/456",
            "updated_at": "2026-11-24T00:00:00Z",
            "created_at": "2026-11-23T00:00:00Z",
            "merge_commit_sha": "abc123",
            "body": (
                "Closes #12 and #13\n"
                "Fixes makr-code/ThemisDB#14\n"
                "Resolves other/repository#15\n"
                "This mentions #16 but does not close it"
            ),
            "user": {"login": "contributor"},
        }, "makr-code/ThemisDB")
        self.assertEqual(document["fixes"], ["issue:12", "issue:13", "issue:14"])
        self.assertEqual(document["files"], [])
        self.assertFalse(document["files_complete"])
        self.assertNotIn("body", document)
        self.assertNotIn("user", document)

    def test_closing_reference_requires_an_issue_token_after_the_keyword(self):
        body = (
            "Fixes CI failure from Actions run #19145420362\n"
            "Closes #12, #13 and makr-code/ThemisDB#14\n"
            "Fixes https://github.com/makr-code/ThemisDB/issues/15\n"
        )
        self.assertEqual(
            github_import._closing_issue_numbers(body, "makr-code/ThemisDB"),
            [12, 13, 14, 15],
        )

    def test_full_import_rejects_dangling_closing_references(self):
        issues = iter([{"number": 12}])
        prs = iter([{"number": 22, "fixes": ["issue:999"]}])
        with patch.object(github_import, "_fetch_kind", side_effect=[issues, prs]):
            with self.assertRaisesRegex(
                github_import.ImportError, "does not match an issue or pull request"
            ):
                github_import.fetch_records("makr-code/ThemisDB", None)

    def test_full_import_omits_closures_that_target_pull_requests(self):
        issues = iter([{"number": 12}])
        prs = iter([
            {"number": 22, "fixes": ["issue:23"]},
            {"number": 23, "fixes": []},
        ])
        with patch.object(github_import, "_fetch_kind", side_effect=[issues, prs]):
            _, imported_prs = github_import.fetch_records("makr-code/ThemisDB", None)
        self.assertEqual(imported_prs[0]["fixes"], [])

    def test_import_creates_indexes_before_writing_and_checks_entity_results(self):
        issues = [{"number": 1, "id": "issue:1"}]
        prs = [{"number": 2, "id": "pr:2"}]
        with patch.object(
            github_import.adapter,
            "t_put_entity",
            side_effect=[
                {"success": True, "key": "issues:1"},
                {"success": True, "key": "prs:2"},
            ],
        ) as put_entity, patch.object(
            github_import.adapter,
            "_http",
            side_effect=[
                *([{"success": True}] * 8),
            ],
        ) as http:
            result = github_import.import_records(issues, prs)
        self.assertEqual(result, {"issues": 1, "prs": 1})
        self.assertEqual(http.call_args_list[0].args[1], "/index/create")
        self.assertEqual(http.call_args_list[0].args[2]["field"], "title")
        self.assertEqual(http.call_args_list[1].args[2]["column"], "number")
        self.assertEqual(http.call_args_list[1].args[2]["field"], "number")
        self.assertEqual(http.call_args_list[3].args[2]["field"], "title")
        self.assertEqual(http.call_args_list[4].args[2]["column"], "number")
        self.assertEqual(http.call_args_list[4].args[2]["field"], "number")
        self.assertEqual(put_entity.call_args_list[0].args[0], {
            "table": "issues", "pk": 1, "document": issues[0]
        })
        self.assertEqual(put_entity.call_args_list[1].args[0], {
            "table": "prs", "pk": 2, "document": prs[0]
        })

    def test_import_fails_closed_when_entity_write_is_not_confirmed(self):
        with patch.object(
            github_import.adapter,
            "t_put_entity",
            side_effect=[
                {"success": True},
            ],
        ), patch.object(
            github_import.adapter,
            "_http",
            side_effect=[{"success": True}] * 3,
        ):
            with self.assertRaises(github_import.ImportError):
                github_import.import_records([{"number": 1}], [])

    def test_import_preserves_safe_http_error_details(self):
        with patch.object(
            github_import.adapter,
            "t_put_entity",
            side_effect=github_import.adapter.ToolError(
                "HTTP 409 PUT /entities/: entity already exists"
            ),
        ), patch.object(
            github_import.adapter,
            "_http",
            side_effect=[{"success": True}] * 3,
        ):
            with self.assertRaisesRegex(
                github_import.ImportError, "HTTP 409 PUT /entities/: entity already exists"
            ):
                github_import.import_records([{"number": 1}], [])

    def test_import_retries_only_rate_limited_entity_writes(self):
        response = {"success": True, "key": "issues:1"}
        with patch.object(
            github_import.adapter,
            "t_put_entity",
            side_effect=[
                github_import.adapter.ToolError(
                    'HTTP 429 PUT /entities/: {"retry_after_seconds":2}'
                ),
                response,
            ],
        ) as put, patch.object(github_import.time, "sleep") as sleep:
            self.assertEqual(github_import._write_table("issues", [{"number": 1}]), 1)

        self.assertEqual(put.call_count, 2)
        sleep.assert_called_once_with(2.0)

    def test_rate_limit_retry_delay_is_bounded_and_handles_invalid_payloads(self):
        self.assertEqual(
            github_import._retry_delay_seconds(github_import.adapter.ToolError(
                'HTTP 429 PUT /entities/: {"retry_after_seconds":500}'
            )),
            float(github_import.MAX_RETRY_DELAY_SECONDS),
        )
        self.assertEqual(
            github_import._retry_delay_seconds(github_import.adapter.ToolError(
                "HTTP 429 PUT /entities/: malformed"
            )),
            1.2,
        )

    def test_github_page_decodes_json_lines(self):
        encoded = json.dumps(json.dumps({"number": 1, "title": "safe"}))
        completed = type("Completed", (), {"returncode": 0, "stdout": encoded, "stderr": ""})()
        with patch.object(github_import.subprocess, "run", return_value=completed) as run:
            records = github_import._github_page("repos/makr-code/ThemisDB/issues?page=1", ".[] | @json")
        self.assertEqual(records, [{"number": 1, "title": "safe"}])
        self.assertEqual(run.call_args.args[0][0:2], ["gh", "api"])

    def test_graphql_rejects_partial_or_malformed_responses(self):
        responses = [
            {"data": {"repository": {"p1": {"number": 1}}}, "errors": [{"message": "failed"}]},
            {"data": {"repository": None}},
        ]
        for response in responses:
            with self.subTest(response=response):
                completed = type("Completed", (), {
                    "returncode": 0, "stdout": json.dumps(response), "stderr": ""
                })()
                with patch.object(github_import.subprocess, "run", return_value=completed):
                    with self.assertRaises(github_import.ImportError):
                        github_import._github_graphql("query")


class DevDbPrFileImportTests(TestCase):
    def snapshot(self, count=1, head="a" * 40):
        return {"number": 351, "changed_files": count, "head_sha": head, "base_sha": "b" * 40}

    def test_complete_paginated_files_preserve_rename_without_patch(self):
        files = [
            {"filename": f"src/file{i}.cpp", "status": "modified", "patch": "private"}
            for i in range(100)
        ]
        files.append({
            "filename": "src/new.cpp", "status": "renamed",
            "previous_filename": "src/old.cpp", "patch": "private",
        })
        snapshot = self.snapshot(101)
        with patch.object(pr_files.github, "_github_page",
                          side_effect=[[snapshot], files[:100], files[100:], [snapshot]]) as fetch:
            result = pr_files.fetch_file_set(351)
        self.assertEqual(fetch.call_count, 4)
        self.assertTrue(result["files_complete"])
        self.assertEqual(result["pr"], "pr:351")
        self.assertEqual(result["file_count"], 101)
        self.assertEqual(result["files"][-1], {
            "path": "src/new.cpp", "status": "renamed", "previous_path": "src/old.cpp"
        })
        self.assertNotIn("patch", json.dumps(result))

    def test_incomplete_or_changing_file_list_is_rejected(self):
        file = {"filename": "src/file.cpp", "status": "modified"}
        for before, after in (
            (self.snapshot(2), self.snapshot(2)),
            (self.snapshot(), self.snapshot(head="c" * 40)),
        ):
            with self.subTest(before=before, after=after):
                with patch.object(pr_files.github, "_github_page",
                                  side_effect=[[before], [file], [after]]):
                    with self.assertRaisesRegex(pr_files.github.ImportError, "incomplete or changing"):
                        pr_files.fetch_file_set(351)

    def test_removed_and_added_same_path_are_distinct_changes(self):
        snapshot = self.snapshot(1)
        files = [
            {"filename": "clients/swift/.build/debug", "status": "removed"},
            {"filename": "clients/swift/.build/debug", "status": "added"},
        ]
        with patch.object(pr_files.github, "_github_page",
                          side_effect=[[snapshot], files, [snapshot]]):
            result = pr_files.fetch_file_set(351)
        self.assertEqual(result["file_count"], 2)
        self.assertEqual(result["changed_path_count"], 1)
        self.assertEqual([entry["status"] for entry in result["files"]], ["removed", "added"])

    def test_duplicate_invalid_rename_and_api_limit_are_rejected(self):
        file = {"filename": "src/file.cpp", "status": "modified"}
        for records in (
            [file, file],
            [{"filename": "src/new.cpp", "status": "renamed"}],
        ):
            with self.subTest(records=records):
                with patch.object(pr_files.github, "_github_page",
                                  side_effect=[[self.snapshot(2)], records]):
                    with self.assertRaises(pr_files.github.ImportError):
                        pr_files.fetch_file_set(351)
        for count in (3000, 3001):
            with patch.object(pr_files.github, "_github_page", return_value=[self.snapshot(count)]):
                with self.assertRaises(pr_files.github.ImportError):
                    pr_files.fetch_file_set(351)

    def test_storage_preserves_separate_pr_document_and_checks_source(self):
        pr = {"id": "pr:351", "url": "https://github.com/makr-code/ThemisDB/pull/351"}
        document = {"number": 351, "files_complete": True}
        with patch.object(pr_files.adapter, "t_get_entity", return_value={"blob": json.dumps(pr)}), \
             patch.object(pr_files.adapter, "t_put_entity", return_value={
                 "_http_status": 201, "success": True, "key": "pr_file_sets:351"
             }) as put:
            pr_files.store_file_set(document)
        self.assertEqual(put.call_args.args[0]["table"], "pr_file_sets")
        self.assertEqual(put.call_args.args[0]["pk"], "351")
        pr["url"] = "https://github.com/other/repo/pull/351"
        with patch.object(pr_files.adapter, "t_get_entity", return_value={"blob": json.dumps(pr)}), \
             patch.object(pr_files.adapter, "t_put_entity") as put:
            with self.assertRaises(pr_files.github.ImportError):
                pr_files.store_file_set(document)
        put.assert_not_called()

    def test_storage_rejects_unconfirmed_write(self):
        with patch.object(pr_files, "_existing_pr"), \
             patch.object(pr_files.adapter, "t_put_entity", return_value={}):
            with self.assertRaises(pr_files.github.ImportError):
                pr_files.store_file_set({"number": 351})

    def test_skip_oversized_is_explicit_and_exits_nonzero(self):
        stderr = io.StringIO()
        with patch.object(pr_files, "fetch_file_set", side_effect=[
            pr_files.FileSetLimitError("PR #1: limit"), {"number": 2, "file_count": 1}
        ]), patch.object(pr_files, "store_file_set") as store, \
             redirect_stderr(stderr), redirect_stdout(io.StringIO()):
            result = pr_files.main(["--apply", "--skip-oversized", "--pr", "1", "--pr", "2"])
        self.assertEqual(result, 1)
        store.assert_called_once_with({"number": 2, "file_count": 1})
        self.assertIn("Skipped: PR #1: limit", stderr.getvalue())
        self.assertIn("Import incomplete: skipped 1 oversized PR(s): #1", stderr.getvalue())

    def test_skip_oversized_does_not_skip_other_errors(self):
        with patch.object(pr_files, "fetch_file_set", side_effect=pr_files.github.ImportError(
            "incomplete or changing"
        )) as fetch, redirect_stderr(io.StringIO()):
            result = pr_files.main(["--skip-oversized", "--pr", "1", "--pr", "2"])
        self.assertEqual(result, 1)
        self.assertEqual(fetch.call_count, 1)

    def test_graphql_file_failure_falls_back_to_rest_batch(self):
        documents = [{"number": 1, "file_count": 1}, {"number": 2, "file_count": 2}]
        with patch.object(
            pr_files, "fetch_file_batch",
            side_effect=pr_files.github.ImportError("GraphQL 502"),
        ), patch.object(pr_files, "fetch_file_set", side_effect=documents) as fetch, \
             patch.object(pr_files, "store_snapshot_batch") as store, \
             redirect_stderr(io.StringIO()), redirect_stdout(io.StringIO()):
            result = pr_files.main([
                "--apply", "--graphql-batch", "--pr", "1", "--pr", "2"
            ])
        self.assertEqual(result, 0)
        self.assertEqual(fetch.call_count, 2)
        store.assert_called_once_with("pr_file_sets", documents)

    def test_oversized_stops_by_default(self):
        with patch.object(pr_files, "fetch_file_set", side_effect=pr_files.FileSetLimitError(
            "PR #1: limit"
        )) as fetch, redirect_stderr(io.StringIO()):
            result = pr_files.main(["--pr", "1", "--pr", "2"])
        self.assertEqual(result, 1)
        self.assertEqual(fetch.call_count, 1)

    def test_from_db_skips_stored_and_limits_selected_prs(self):
        def fetch(number):
            return {"number": number, "file_count": 1}

        with patch.object(pr_files.adapter, "t_aql_query", side_effect=[
            {"count": 4, "result": [4.0, 1.0, 3.0, 2.0]},
            {"count": 2, "result": [
                {
                    "number": 1.0, "id": "pr_file_set:1", "repository": pr_files.REPOSITORY,
                    "pr": "pr:1", "complete": "false",
                },
                {
                    "number": 2.0, "id": "pr_file_set:2", "repository": pr_files.REPOSITORY,
                    "pr": "pr:2", "complete": "true",
                },
            ]},
        ]), patch.object(pr_files, "fetch_file_set", side_effect=fetch) as requested, \
             patch.object(pr_files, "store_file_set") as store, \
             redirect_stdout(io.StringIO()) as stdout:
            result = pr_files.main([
                "--from-db", "--skip-stored", "--max-prs", "2", "--apply"
            ])
        self.assertEqual(result, 0)
        self.assertEqual([call.args[0] for call in requested.call_args_list], [1, 3])
        self.assertEqual(store.call_count, 2)
        self.assertIn("complete stored sets without checking freshness", stdout.getvalue())

    def test_from_db_rejects_bad_enumeration_and_orphan_file_sets(self):
        bad_results = [
            [
                {"count": 2, "result": [1.0]},
                {"count": 0, "result": []},
            ],
            [
                {"count": 2, "result": [1.0, 1.0]},
                {"count": 0, "result": []},
            ],
            [
                {"count": 1, "result": [1.5]},
                {"count": 0, "result": []},
            ],
            [
                {"count": 1, "result": [float("nan")]},
                {"count": 0, "result": []},
            ],
            [
                {"count": 1, "result": [1.0]},
                {"count": 1, "result": [{
                    "number": 2.0, "id": "pr_file_set:2",
                    "repository": pr_files.REPOSITORY, "pr": "pr:2", "complete": True,
                }]},
            ],
        ]
        for responses in bad_results:
            with self.subTest(responses=responses):
                with patch.object(pr_files.adapter, "t_aql_query", side_effect=responses), \
                     patch.object(pr_files, "fetch_file_set") as fetch, \
                     redirect_stderr(io.StringIO()), redirect_stdout(io.StringIO()):
                    result = pr_files.main(["--from-db", "--skip-stored"])
                self.assertEqual(result, 1)
                fetch.assert_not_called()

    def test_skip_stored_only_skips_complete_source_matched_snapshots(self):
        for table, prefix in (
            ("pr_file_sets", "file"),
            ("pr_commit_sets", "commit"),
        ):
            with self.subTest(table=table), patch.object(
                pr_files.adapter,
                "t_aql_query",
                side_effect=[
                    {"count": 4, "result": [1.0, 2.0, 3.0, 4.0]},
                    {"count": 3, "result": [
                        {
                            "number": 1.0, "id": f"pr_{prefix}_set:1",
                            "repository": pr_files.REPOSITORY, "pr": "pr:1",
                            "complete": "false",
                        },
                        {
                            "number": 2.0, "id": f"pr_{prefix}_set:2",
                            "repository": pr_files.REPOSITORY, "pr": "pr:2",
                            "complete": True,
                        },
                        {
                            "number": 3.0, "id": f"pr_{prefix}_set:3",
                            "repository": "other/repository", "pr": "pr:3",
                            "complete": True,
                        },
                    ]},
                ],
            ) as query:
                selected = pr_files._select_from_db(table, 4, True)
            self.assertEqual(selected, [1, 3, 4])
            self.assertIn(
                "files_complete" if prefix == "file" else "commits_complete",
                query.call_args_list[1].args[0]["query"],
            )

    def graphql_record(self, number, nodes, count=None, total=None, has_next=False):
        return {
            "number": number, "headRefOid": "a" * 40, "baseRefOid": "b" * 40,
            "changedFiles": len({node["path"] for node in nodes}) if count is None else count,
            "files": {"totalCount": len(nodes) if total is None else total,
                      "pageInfo": {"hasNextPage": has_next}, "nodes": nodes},
        }

    def test_graphql_file_batch_handles_duplicate_path_and_falls_back_for_rename(self):
        page = {
            "p1": self.graphql_record(1, [
                {"path": "src/file", "changeType": "DELETED"},
                {"path": "src/file", "changeType": "ADDED"},
            ]),
            "p2": self.graphql_record(2, [{"path": "src/new", "changeType": "RENAMED"}]),
        }
        with patch.object(pr_files, "_graphql_files_page", return_value=page):
            result = pr_files.fetch_file_batch([1, 2])
        self.assertEqual(result[1]["changed_path_count"], 1)
        self.assertEqual([x["status"] for x in result[1]["files"]], ["removed", "added"])
        self.assertIsNone(result[2])

    def test_graphql_file_batch_rejects_changing_incomplete_and_duplicate_lists(self):
        nodes = [{"path": "src/file", "changeType": "MODIFIED"}]
        page = {"p1": self.graphql_record(1, nodes)}
        changed = {"p1": self.graphql_record(1, nodes, count=2)}
        duplicate = {"p1": self.graphql_record(1, nodes * 2)}
        for responses in ([page, changed], [changed, changed], [duplicate, duplicate], [page, {}]):
            with self.subTest(responses=responses):
                with patch.object(pr_files, "_graphql_files_page", side_effect=responses):
                    with self.assertRaises(pr_files.github.ImportError):
                        pr_files.fetch_file_batch([1])

    def test_graphql_file_batch_falls_back_to_rest_for_large_lists(self):
        nodes = [{"path": f"src/{i}", "changeType": "MODIFIED"} for i in range(100)]
        page = {"p1": self.graphql_record(1, nodes, count=101, total=101, has_next=True)}
        with patch.object(pr_files, "_graphql_files_page", return_value=page):
            self.assertIsNone(pr_files.fetch_file_batch([1])[1])
        with patch.object(pr_files, "fetch_file_batch", return_value={1: None}), \
             patch.object(pr_files, "fetch_file_set", return_value={
                 "number": 1, "file_count": 101
             }) as rest, patch.object(pr_files, "store_snapshot_batch") as store, \
             redirect_stdout(io.StringIO()):
            result = pr_files.main(["--graphql-batch", "--apply", "--pr", "1"])
        self.assertEqual(result, 0)
        rest.assert_called_once_with(1)
        store.assert_called_once_with("pr_file_sets", [{"number": 1, "file_count": 101}])

    def test_graphql_null_file_list_requires_rest_not_an_empty_snapshot(self):
        record = self.graphql_record(1, [])
        record["files"] = None
        with patch.object(pr_files, "_graphql_files_page", return_value={"p1": record}):
            self.assertIsNone(pr_files.fetch_file_batch([1])[1])
        with patch.object(pr_files, "fetch_file_batch", return_value={1: None}), \
             patch.object(pr_files, "fetch_file_set", side_effect=pr_files.FileSetLimitError(
                 "PR #1: at least 3000 changed paths"
             )), patch.object(pr_files, "store_snapshot_batch") as store, \
             redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = pr_files.main(["--graphql-batch", "--skip-oversized", "--apply", "--pr", "1"])
        self.assertEqual(result, 1)
        store.assert_not_called()

    def test_batch_checks_every_pr_before_write_and_rejects_partial_result(self):
        documents = [{"number": 1}, {"number": 2}]
        with patch.object(pr_files, "_existing_pr") as existing, \
             patch.object(pr_files.adapter, "_http", return_value={
                 "success": True, "succeeded": 1, "failed": 1
             }) as write:
            with self.assertRaises(pr_files.github.ImportError):
                pr_files.store_snapshot_batch("pr_file_sets", documents)
        self.assertEqual([x.args[0] for x in existing.call_args_list], [1, 2])
        self.assertEqual(len(write.call_args.args[2]["operations"]), 2)
        with patch.object(pr_files, "_existing_pr", side_effect=pr_files.github.ImportError(
            "wrong source"
        )), patch.object(pr_files.adapter, "_http") as write:
            with self.assertRaises(pr_files.github.ImportError):
                pr_files.store_snapshot_batch("pr_file_sets", documents)
        write.assert_not_called()


class DevDbPrCommitImportTests(TestCase):
    def snapshot(self, count=1, head="a" * 40):
        return {"number": 351, "commit_count": count, "head_sha": head, "base_sha": "b" * 40}

    def test_paginated_sha_only_import_preserves_snapshot(self):
        commits = [{"sha": f"{number:040x}", "message": "not stored",
                    "author": {"email": "not stored"}} for number in range(101)]
        snapshot = self.snapshot(101)
        with patch.object(pr_commits.github, "_github_page", side_effect=[
            [snapshot], commits[:100], commits[100:], [snapshot]
        ]):
            result = pr_commits.fetch_commit_set(351)
        self.assertEqual(result["pr"], "pr:351")
        self.assertEqual(result["commit_count"], 101)
        self.assertTrue(result["commits_complete"])
        self.assertEqual(result["commits"], [item["sha"] for item in commits])
        self.assertNotIn("message", json.dumps(result))
        self.assertNotIn("author", json.dumps(result))

    def test_commit_limit_duplicates_and_changed_snapshot_fail_closed(self):
        cases = [
            [[self.snapshot(251)]],
            [[self.snapshot(2)], [{"sha": "c" * 40}, {"sha": "c" * 40}]],
            [[self.snapshot()], [{"sha": "c" * 40}], [self.snapshot(head="d" * 40)]],
            [[self.snapshot(2)], [{"sha": "c" * 40}], [self.snapshot(2)]],
        ]
        for responses in cases:
            with self.subTest(responses=responses):
                with patch.object(pr_commits.github, "_github_page", side_effect=responses):
                    with self.assertRaises(pr_commits.github.ImportError):
                        pr_commits.fetch_commit_set(351)

    def test_exact_api_limit_is_accepted_when_counts_match(self):
        snapshot = self.snapshot(250)
        commits = [{"sha": f"{number:040x}"} for number in range(250)]
        with patch.object(pr_commits.github, "_github_page", side_effect=[
            [snapshot], commits[:100], commits[100:200], commits[200:], [snapshot]
        ]):
            self.assertEqual(pr_commits.fetch_commit_set(351)["commit_count"], 250)

    def test_store_checks_pr_source_and_write_confirmation(self):
        document = {"number": 351, "commits_complete": True}
        with patch.object(pr_commits.files, "_existing_pr") as existing, \
             patch.object(pr_commits.adapter, "t_put_entity", return_value={
                 "_http_status": 201, "success": True, "key": "pr_commit_sets:351"
             }) as put:
            pr_commits.store_commit_set(document)
        existing.assert_called_once_with(351)
        self.assertEqual(put.call_args.args[0]["table"], "pr_commit_sets")
        with patch.object(pr_commits.files, "_existing_pr"), \
             patch.object(pr_commits.adapter, "t_put_entity", return_value={}):
            with self.assertRaises(pr_commits.github.ImportError):
                pr_commits.store_commit_set(document)

    def test_from_db_reports_and_skips_oversized_commits(self):
        stderr = io.StringIO()
        with patch.object(pr_commits.files, "_select_from_db", return_value=[1, 2]) as select, \
             patch.object(pr_commits, "fetch_commit_set", side_effect=[
                 pr_commits.CommitSetLimitError("PR #1: limit"), {"number": 2, "commit_count": 1}
             ]), patch.object(pr_commits, "store_commit_set") as store, \
             redirect_stdout(io.StringIO()), redirect_stderr(stderr):
            result = pr_commits.main([
                "--from-db", "--skip-stored", "--skip-oversized", "--apply"
            ])
        self.assertEqual(result, 1)
        select.assert_called_once_with("pr_commit_sets", 100, True)
        store.assert_called_once_with({"number": 2, "commit_count": 1})
        self.assertIn("Import incomplete: skipped 1 oversized PR(s): #1", stderr.getvalue())

    def test_skip_oversized_does_not_skip_other_commit_errors(self):
        with patch.object(pr_commits, "fetch_commit_set", side_effect=pr_commits.github.ImportError(
            "incomplete or changing"
        )) as fetch, redirect_stderr(io.StringIO()):
            result = pr_commits.main(["--skip-oversized", "--pr", "1", "--pr", "2"])
        self.assertEqual(result, 1)
        self.assertEqual(fetch.call_count, 1)

    def graphql_record(self, number, count, has_next=False):
        size = min(count, 100)
        return {
            "number": number, "headRefOid": "a" * 40, "baseRefOid": "b" * 40,
            "commits": {
                "totalCount": count, "pageInfo": {"hasNextPage": has_next},
                "nodes": [{"commit": {"oid": f"{i:040x}"}} for i in range(size)],
            },
        }

    def test_graphql_batch_fetches_short_lists_and_falls_back_for_long_lists(self):
        page = {"p1": self.graphql_record(1, 2), "p2": self.graphql_record(2, 101, True)}
        with patch.object(pr_commits, "_graphql_page", return_value=page):
            result = pr_commits.fetch_commit_batch([1, 2])
        self.assertEqual(result[1]["commit_count"], 2)
        self.assertTrue(result[1]["commits_complete"])
        self.assertIsNone(result[2])

    def test_graphql_rejects_changed_or_incomplete_snapshots(self):
        page = {"p1": self.graphql_record(1, 2)}
        changed = {"p1": self.graphql_record(1, 3)}
        incomplete = {"p1": self.graphql_record(1, 101)}
        for responses in ([page, changed], [incomplete, incomplete], [page, {}]):
            with self.subTest(responses=responses):
                with patch.object(pr_commits, "_graphql_page", side_effect=responses):
                    with self.assertRaises(pr_commits.github.ImportError):
                        pr_commits.fetch_commit_batch([1])

    def test_graphql_batch_uses_rest_for_large_prs(self):
        with patch.object(pr_commits, "fetch_commit_batch", return_value={
            1: {"number": 1, "commit_count": 1}, 2: None
        }), patch.object(pr_commits, "fetch_commit_set", return_value={
            "number": 2, "commit_count": 101
        }) as rest, patch.object(pr_commits.files, "store_snapshot_batch") as store, \
             redirect_stdout(io.StringIO()):
            result = pr_commits.main(["--graphql-batch", "--apply", "--pr", "1", "--pr", "2"])
        self.assertEqual(result, 0)
        rest.assert_called_once_with(2)
        store.assert_called_once_with("pr_commit_sets", [
            {"number": 1, "commit_count": 1}, {"number": 2, "commit_count": 101}
        ])

    def test_rate_limit_retry_is_bounded_and_other_errors_fail(self):
        document = {"number": 351}
        with patch.object(pr_commits.files, "_existing_pr") as existing, \
             patch.object(pr_commits.adapter, "t_put_entity", side_effect=[
                 pr_commits.adapter.ToolError("HTTP 429 PUT /entities/: limited"),
                 {"_http_status": 201, "success": True, "key": "pr_commit_sets:351"},
             ]) as put, patch.object(pr_commits.files.time, "sleep") as sleep, \
             redirect_stderr(io.StringIO()):
            pr_commits.store_commit_set(document)
        existing.assert_called_once_with(351)
        self.assertEqual(put.call_count, 2)
        sleep.assert_called_once()
        with patch.object(pr_commits.files, "_existing_pr"), \
             patch.object(pr_commits.adapter, "t_put_entity", side_effect=pr_commits.adapter.ToolError(
                 "HTTP 500 PUT /entities/: failed"
             )) as put:
            with self.assertRaises(pr_commits.adapter.ToolError):
                pr_commits.store_commit_set(document)
        self.assertEqual(put.call_count, 1)
        with patch.object(pr_commits.files, "_existing_pr"), \
             patch.object(pr_commits.adapter, "t_put_entity", side_effect=pr_commits.adapter.ToolError(
                 "HTTP 429 PUT /entities/: limited"
             )) as put, patch.object(pr_commits.files.time, "sleep"), \
             redirect_stderr(io.StringIO()):
            with self.assertRaises(pr_commits.adapter.ToolError):
                pr_commits.store_commit_set(document)
        self.assertEqual(put.call_count, 5)
