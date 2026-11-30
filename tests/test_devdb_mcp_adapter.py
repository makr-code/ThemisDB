import importlib.util
import json
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from threading import Thread
from unittest import TestCase
from unittest.mock import call as unittest_call, patch


SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp" / "themisdb_devdb_mcp.py"
SPEC = importlib.util.spec_from_file_location("themisdb_devdb_mcp", SCRIPT)
assert SPEC is not None and SPEC.loader is not None
adapter = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(adapter)


class DevDbMcpAdapterTests(TestCase):
    @staticmethod
    def trace_issue_doc(kind, number, **extra):
        prefix, url_kind = ("issue", "issues") if kind == "issues" else ("pr", "pull")
        return {"id": f"{prefix}:{number}", "number": number, "title": "Example",
                "state": "closed", "url": f"https://github.com/makr-code/ThemisDB/{url_kind}/{number}",
                **extra}

    def test_trace_issue_checks_only_selected_exact_references(self):
        issue = self.trace_issue_doc("issues", 7)
        match = self.trace_issue_doc("prs", 10, fixes=["issue:7", "issue:70"])
        other = self.trace_issue_doc("prs", 11, fixes=["issue:70"])
        with patch.object(adapter, "_trace_issue_entity", side_effect=[issue, match, other, None]) as fetch:
            result = adapter.t_trace_issue({"number": 7, "pr_numbers": [10, 11, 12]})
        self.assertEqual(fetch.call_args_list, [
            unittest_call("issues", 7), unittest_call("prs", 10),
            unittest_call("prs", 11), unittest_call("prs", 12)])
        self.assertEqual([x["status"] for x in result["candidates"]],
                         ["matched", "not_matched", "not_imported"])
        self.assertEqual(result["coverage"], "caller_selected_only")
        self.assertFalse(result["selected_scan_complete"])
        self.assertEqual(result["freshness"], "not_checked_against_github")
        self.assertEqual(result["evidence"], "parsed_closing_references_only")
        self.assertTrue(next(x for x in adapter._tool_list() if x["name"] == "themis_trace_issue")
                        ["annotations"]["readOnlyHint"])

    def test_trace_issue_missing_issue_and_invalid_or_failed_candidates(self):
        bad = self.trace_issue_doc("prs", 10, fixes=["issue:7", "issue:07"])
        match = self.trace_issue_doc("prs", 11, fixes=["issue:7"])
        with patch.object(adapter, "_trace_issue_entity", side_effect=[
                None, bad, match, adapter._TraceIssueReadError("read_error")]) as fetch:
            result = adapter.t_trace_issue({"number": 7, "pr_numbers": [10, 11, 12, 13]})
        self.assertEqual(result["issue"]["status"], "not_imported")
        self.assertEqual([x["status"] for x in result["candidates"]],
                         ["invalid", "matched", "read_error", "not_checked"])
        self.assertFalse(result["selected_scan_complete"])
        self.assertEqual(fetch.call_count, 4)

    def test_trace_issue_complete_only_for_valid_selected_candidates(self):
        issue = self.trace_issue_doc("issues", 7)
        pr = self.trace_issue_doc("prs", 10, fixes=[])
        with patch.object(adapter, "_trace_issue_entity", side_effect=[issue, pr]):
            result = adapter.t_trace_issue({"number": 7, "pr_numbers": [10]})
        self.assertTrue(result["selected_scan_complete"])
        self.assertEqual(result["coverage"], "caller_selected_only")
        for bad in (self.trace_issue_doc("prs", 10), self.trace_issue_doc("prs", 10, fixes=[7]),
                    self.trace_issue_doc("prs", 10, fixes=["issue:7", "issue:7"]),
                    {**self.trace_issue_doc("prs", 10, fixes=["issue:7"]), "number": 10.0},
                    self.trace_issue_doc("prs", 10, fixes=["issue:7"], title="unsafe\ntext"),
                    self.trace_issue_doc("prs", 10, fixes=["issue:7"], url="https://example.test")):
            with self.subTest(bad=bad), patch.object(adapter, "_trace_issue_entity",
                                                       side_effect=[issue, bad]):
                result = adapter.t_trace_issue({"number": 7, "pr_numbers": [10]})
                self.assertEqual(result["candidates"][0]["status"], "invalid")
                self.assertFalse(result["selected_scan_complete"])

    def test_trace_issue_validation_fails_before_network(self):
        requests = [
            {}, {"number": True, "pr_numbers": [1]}, {"number": 0, "pr_numbers": [1]},
            {"number": 2**53, "pr_numbers": [1]}, {"number": 1, "pr_numbers": []},
            {"number": 1, "pr_numbers": [True]}, {"number": 1, "pr_numbers": [1, 1]},
            {"number": 1, "pr_numbers": list(range(1, 22))},
            {"number": 1, "pr_numbers": [2**53]}, {"number": 1, "pr_numbers": ["1"]},
            {"number": 1, "pr_numbers": [1], "extra": 1},
        ]
        with patch.object(adapter, "_trace_issue_entity") as fetch:
            for args in requests:
                with self.subTest(args=args), self.assertRaises(adapter.ToolError):
                    adapter.t_trace_issue(args)
            fetch.assert_not_called()

    def test_trace_issue_rejects_bad_issue_metadata(self):
        for doc in ({"id": "issue:7", "number": 7},
                    self.trace_issue_doc("issues", 7, state="bogus"),
                    self.trace_issue_doc("issues", 7, url="https://example.test/7")):
            with self.subTest(doc=doc), patch.object(adapter, "_trace_issue_entity", return_value=doc):
                with self.assertRaises(adapter.ToolError):
                    adapter.t_trace_issue({"number": 7, "pr_numbers": [1]})

    def test_trace_issue_http_limits_and_direct_reads(self):
        requests = []
        issue = self.trace_issue_doc("issues", 7)
        match = self.trace_issue_doc("prs", 10, fixes=["issue:7"])

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                requests.append(self.path)
                if self.path.endswith(":12"):
                    self.send_response(404)
                    self.end_headers()
                    return
                if self.path.endswith(":13"):
                    self.send_response(302)
                    self.send_header("Location", "/target")
                    self.end_headers()
                    return
                self.send_response(200)
                self.end_headers()
                if self.path.endswith(":11"):
                    self.wfile.write(b"x" * (adapter.TRACE_ISSUE_MAX_RESPONSE_BYTES + 1))
                else:
                    doc = issue if self.path.startswith("/entities/issues:") else match
                    self.wfile.write(json.dumps({"blob": json.dumps(doc)}).encode())

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""):
                result = adapter.t_trace_issue({"number": 7, "pr_numbers": [10, 11, 12, 13, 14]})
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual([x["status"] for x in result["candidates"]],
                         ["matched", "invalid", "not_imported", "read_error", "not_checked"])
        self.assertEqual(requests, ["/entities/issues:7", "/entities/prs:10", "/entities/prs:11",
                                    "/entities/prs:12", "/entities/prs:13"])

    def test_trace_issue_rejects_duplicate_json_keys(self):
        with self.assertRaises(ValueError):
            adapter._trace_issue_json('{"fixes": [], "fixes": ["issue:7"]}')

    def test_issue_scan_reports_exact_matches_and_partial_pagination(self):
        page = [
            {"number": 10.0, "fixes": ["issue:7", "issue:70"]},
            {"number": 11.0, "fixes": ["issue:70"]},
            {"number": 12, "fixes": []},
        ]
        with patch.object(adapter, "_issue_scan_query", return_value=page) as query:
            result = adapter.t_scan_issue_prs({"number": 7, "offset": 4, "limit": 3})
        query.assert_called_once_with(4, 3)
        self.assertEqual([r["status"] for r in result["candidates"]],
                         ["matched", "not_matched", "not_matched"])
        self.assertEqual(result["status"], "partial")
        self.assertEqual(result["suggested_next_offset"], 7)
        self.assertEqual(result["coverage"], "single_unordered_page_only")
        self.assertEqual(result["global_completeness"], "not_established")
        self.assertEqual(result["snapshot"], "not_atomic_page_order_not_stable")
        self.assertEqual(result["freshness"], "not_checked_against_github")
        self.assertEqual(result["issue_existence"], "not_checked")
        self.assertEqual(result["issue_number"], 7)
        self.assertEqual(result["server_scan_bound"], "limit_applied_after_fetch")
        tool = next(x for x in adapter._tool_list() if x["name"] == "themis_scan_issue_prs")
        self.assertTrue(tool["annotations"]["readOnlyHint"])

    def test_issue_scan_unverifiable_rows_and_empty_page_are_errors(self):
        page = [
            {"number": 1.0, "fixes": None},
            {"number": 2, "fixes": ["issue:7"]},
            {"number": 3},
            {"number": 4, "fixes": ["issue:07"]},
            {"number": 5, "fixes": ["issue:7", "issue:7"]},
            {"number": 6, "fixes": ["issue:7", 9]},
            {"number": 7, "fixes": "issue:7"},
            {"number": True, "fixes": []},
            {"number": 3.5, "fixes": []},
            {"number": 0, "fixes": []},
            {"number": 2**53, "fixes": []},
            {"number": 10**400, "fixes": []},
            {"number": float("inf"), "fixes": []},
            {"fixes": []},
            {"number": 8, "fixes": ["issue:7"]},
            {"number": 8.0, "fixes": []},
        ]
        with patch.object(adapter, "_issue_scan_query", return_value=page):
            reply = adapter._call_tool({"name": "themis_scan_issue_prs",
                                        "arguments": {"number": 7}})
        result = json.loads(reply["content"][0]["text"])
        self.assertTrue(reply["isError"])
        self.assertEqual(result["status"], "unverifiable")
        self.assertEqual(result["diagnostic"],
                         "missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record")
        self.assertEqual(result["candidates"][1]["status"], "matched")
        self.assertTrue(all(r["status"] == "unverifiable"
                            for i, r in enumerate(result["candidates"]) if i != 1))
        self.assertEqual(result["candidates"][-1]["reason"], "duplicate_pr_number")
        self.assertNotIn('"fixes":', reply["content"][0]["text"])
        with patch.object(adapter, "_issue_scan_query", return_value=[]):
            reply = adapter._call_tool({"name": "themis_scan_issue_prs",
                                        "arguments": {"number": 7}})
        result = json.loads(reply["content"][0]["text"])
        self.assertTrue(reply["isError"])
        self.assertEqual(result["empty_page_projection"], "not_observed")
        self.assertEqual(result["issue_existence"], "not_checked")
        self.assertIsNone(result["suggested_next_offset"])

    def test_issue_scan_validation_and_page_boundaries(self):
        invalid = ({}, {"number": True}, {"number": 0}, {"number": 2**53},
                   {"number": 1.0}, {"number": "1"}, {"number": 1, "offset": True},
                   {"number": 1, "offset": -1}, {"number": 1, "offset": 10001},
                   {"number": 1, "limit": False}, {"number": 1, "limit": 0},
                   {"number": 1, "limit": 51}, {"number": 1, "extra": 0})
        with patch.object(adapter, "_issue_scan_query") as query:
            for args in invalid:
                with self.subTest(args=args), self.assertRaises(adapter.ToolError):
                    adapter.t_scan_issue_prs(args)
            query.assert_not_called()
        with patch.object(adapter, "_issue_scan_query",
                          return_value=[{"number": 1, "fixes": []}]):
            short = adapter.t_scan_issue_prs({"number": 1, "limit": 2})
            boundary = adapter.t_scan_issue_prs({"number": 1, "offset": 10000, "limit": 1})
        self.assertIsNone(short["suggested_next_offset"])
        self.assertEqual(short["global_completeness"], "not_established")
        self.assertIsNone(boundary["suggested_next_offset"])

    def test_issue_scan_bounded_mock_http_and_bad_envelopes(self):
        requests = []
        responses = [
            (200, json.dumps({"table": "prs", "count": 2,
                              "result": [{"number": 351.0, "fixes": ["issue:350"]},
                                         {"number": 1.0, "fixes": []}]}).encode()),
            (200, json.dumps({"table": "prs", "count": 2,
                              "result": [{"number": 351.0, "fixes": ["issue:350"]},
                                         {"number": 1.0, "fixes": None}]}).encode()),
            (200, b'{"table":"prs","count":1,"result":[],"result":[]}'),
            (200, b"x" * (adapter.TRACE_ISSUE_MAX_RESPONSE_BYTES + 1)),
            (200, b'{"table":"prs","count":0,"result":[{}]}'),
            (404, b"private server detail"),
            (302, b"redirect"),
        ]

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                requests.append((self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
                status, body = responses.pop(0)
                self.send_response(status)
                if status == 302:
                    self.send_header("Location", "/target")
                self.end_headers()
                try:
                    self.wfile.write(body)
                except (BrokenPipeError, ConnectionResetError):
                    pass

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""):
                reply = adapter._call_tool({"name": "themis_scan_issue_prs",
                                            "arguments": {"number": 350, "offset": 2, "limit": 2}})
                self.assertFalse(reply["isError"])
                self.assertEqual(json.loads(reply["content"][0]["text"])["status"], "partial")
                result = adapter.t_scan_issue_prs({"number": 350, "offset": 2, "limit": 2})
                self.assertEqual([r["status"] for r in result["candidates"]],
                                 ["matched", "unverifiable"])
                for _ in range(5):
                    with self.assertRaises(adapter.ToolError) as error:
                        adapter.t_scan_issue_prs({"number": 350, "offset": 2, "limit": 2})
                    self.assertNotIn("private server detail", str(error.exception))
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual(len(requests), 7)
        for path, body in requests:
            self.assertEqual(path, "/query/aql")
            self.assertEqual(body["query"],
                             "FOR p IN prs LIMIT 2, 2 RETURN {number:p.number,fixes:p.fixes}")
            self.assertTrue(body["allow_full_scan"])
            self.assertEqual(set(body), {"query", "allow_full_scan"})

    def test_issue_title_candidates_are_bounded_and_exactly_checked(self):
        issue = self.trace_issue_doc("issues", 7, title="Cache rebuild timeout")
        trace = {
            "issue": {"status": "stored_metadata"},
            "selected_scan_complete": True,
            "evidence": "parsed_closing_references_only",
            "candidates": [
                {"number": 42, "status": "matched",
                 "pr": self.trace_issue_doc("prs", 42, title="Fix cache rebuild timeout")}
            ],
        }
        with patch.object(adapter, "_trace_issue_entity", return_value=issue) as read, \
                patch.object(adapter, "_issue_title_search",
                             return_value=[{"pk": "42", "score": 1.25}]) as search, \
                patch.object(adapter, "t_trace_issue", return_value=trace) as check:
            result = adapter.t_suggest_issue_prs({"number": 7, "limit": 1})
        read.assert_called_once_with("issues", 7)
        search.assert_called_once_with("Cache rebuild timeout", 1)
        check.assert_called_once_with({"number": 7, "pr_numbers": [42]})
        self.assertEqual(result["status"], "partial")
        self.assertTrue(result["selected_scan_complete"])
        self.assertEqual(result["coverage"], "indexed_pr_title_top_n_only")
        self.assertEqual(result["global_completeness"], "not_established")
        self.assertEqual(result["freshness"], "not_checked_against_github")
        self.assertEqual(result["candidates"][0]["title_score"], 1.25)
        self.assertEqual(result["candidates"][0]["status"], "matched")
        self.assertIn("no result proves", result["interpretation"])
        with patch.object(adapter, "_trace_issue_entity", return_value=issue), \
                patch.object(adapter, "_issue_title_search",
                             return_value=[{"pk": "42", "score": 1.25}]), \
                patch.object(adapter, "t_trace_issue", return_value=trace):
            reply = adapter._call_tool({"name": "themis_suggest_issue_prs",
                                        "arguments": {"number": 7, "limit": 1}})
        self.assertFalse(reply["isError"])
        tool = next(x for x in adapter._tool_list() if x["name"] == "themis_suggest_issue_prs")
        self.assertTrue(tool["annotations"]["readOnlyHint"])

    def test_issue_title_candidates_fail_closed_for_invalid_search_rows(self):
        issue = self.trace_issue_doc("issues", 7, title="Cache rebuild timeout")
        for hits in (
            [{"pk": "prs:42", "score": 1.0}],
            [{"pk": "42", "score": float("nan")}],
            [{"pk": "42", "score": 1.0}, {"pk": "42", "score": 0.5}],
        ):
            with self.subTest(hits=hits), \
                    patch.object(adapter, "_trace_issue_entity", return_value=issue), \
                    patch.object(adapter, "_issue_title_search", return_value=hits), \
                    patch.object(adapter, "t_trace_issue") as check:
                with self.assertRaises(adapter.ToolError):
                    adapter.t_suggest_issue_prs({"number": 7})
                check.assert_not_called()
        with patch.object(adapter, "_trace_issue_entity", return_value=None), \
                patch.object(adapter, "_issue_title_search") as search:
            result = adapter.t_suggest_issue_prs({"number": 7})
        self.assertEqual(result["status"], "issue_not_imported")
        self.assertFalse(result["selected_scan_complete"])
        search.assert_not_called()
        with patch.object(adapter, "_trace_issue_entity", return_value=None):
            reply = adapter._call_tool({"name": "themis_suggest_issue_prs",
                                        "arguments": {"number": 7}})
        self.assertTrue(reply["isError"])
        with patch.object(adapter, "_trace_issue_entity",
                          return_value=self.trace_issue_doc("issues", 7, title="")), \
                patch.object(adapter, "_issue_title_search") as search:
            result = adapter.t_suggest_issue_prs({"number": 7})
        self.assertEqual(result["status"], "unsearchable_issue_title")
        search.assert_not_called()

    def test_issue_title_candidate_reader_bounds_and_rejects_real_http_responses(self):
        requests = []
        current_case = {"name": ""}

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                requests.append((self.path, self.headers.get("Authorization")))
                case = current_case["name"]
                if case == "overlimit":
                    status, body = 200, b"x" * (adapter.TRACE_ISSUE_MAX_RESPONSE_BYTES + 1)
                elif case == "duplicate":
                    status = 200
                    body = b'{"blob":"{\\"id\\":\\"issue:7\\",\\"id\\":\\"issue:7\\"}"}'
                elif case == "redirect":
                    status, body = 302, b"private redirect body"
                    self.send_response(status)
                    self.send_header("Location", "/redirect-target")
                    self.end_headers()
                    self.wfile.write(body)
                    return
                elif case == "server_error":
                    status, body = 503, b"private server detail"
                else:
                    status, body = 404, b"not imported"
                self.send_response(status)
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        cases = {
            "overlimit": ("invalid", True),
            "duplicate": ("invalid", True),
            "redirect": ("read_error", True),
            "server_error": ("read_error", True),
            "missing": ("issue_not_imported", True),
        }
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""), \
                    patch.object(adapter, "_issue_title_search") as search:
                for case, (expected_status, expected_error) in cases.items():
                    current_case["name"] = case
                    reply = adapter._call_tool({
                        "name": "themis_suggest_issue_prs", "arguments": {"number": 7}
                    })
                    result = json.loads(reply["content"][0]["text"])
                    with self.subTest(case=case):
                        self.assertEqual(result["status"], expected_status)
                        self.assertEqual(reply["isError"], expected_error)
                        self.assertFalse(result["selected_scan_complete"])
                        self.assertEqual(result["candidates"], [])
                search.assert_not_called()
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual(requests, [
            ("/entities/issues:7", None),
            ("/entities/issues:7", None),
            ("/entities/issues:7", None),
            ("/entities/issues:7", None),
            ("/entities/issues:7", None),
        ])

    def test_issue_title_search_uses_only_bounded_fulltext_post_without_auth(self):
        requests = []

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                requests.append((self.path, self.headers.get("Authorization"), body))
                response = {
                    "table": "prs", "column": "title", "query": body["query"],
                    "count": 1, "results": [{"pk": "42", "score": 1.25}],
                }
                encoded = json.dumps(response).encode()
                self.send_response(200)
                self.end_headers()
                self.wfile.write(encoded)

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""):
                hits = adapter._issue_title_search("Cache rebuild timeout", 5)
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual(hits, [{"pk": "42", "score": 1.25}])
        self.assertEqual(requests, [("/search/fulltext", None, {
            "table": "prs", "column": "title", "query": "Cache rebuild timeout", "limit": 5
        })])

    def test_issue_title_search_hides_server_errors_and_rejects_bad_envelopes(self):
        responses = [
            (404, b"private server detail"),
            (200, b'{"table":"prs","column":"title","query":"x","count":1,"results":[]}'),
            (200, b"x" * (adapter.ISSUE_TITLE_CANDIDATE_MAX_RESPONSE_BYTES + 1)),
        ]

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                status, body = responses.pop(0)
                self.send_response(status)
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""):
                with self.assertRaises(adapter.ToolError) as error:
                    adapter._issue_title_search("x", 1)
                self.assertNotIn("private server detail", str(error.exception))
                for _ in range(2):
                    with self.assertRaises(adapter.ToolError):
                        adapter._issue_title_search("x", 1)
        finally:
            server.shutdown()
            thread.join()
            server.server_close()

    def test_issue_title_candidate_input_is_strict(self):
        invalid = (
            {}, {"number": True}, {"number": 0}, {"number": 2**53},
            {"number": 7, "limit": False}, {"number": 7, "limit": 0},
            {"number": 7, "limit": 21}, {"number": 7, "aql": "REMOVE"},
        )
        with patch.object(adapter, "_trace_issue_entity") as read, \
                patch.object(adapter, "_issue_title_search") as search:
            for args in invalid:
                with self.subTest(args=args), self.assertRaises(adapter.ToolError):
                    adapter.t_suggest_issue_prs(args)
            read.assert_not_called()
            search.assert_not_called()

    def test_trace_pr_returns_explicit_links_and_paginated_snapshots(self):
        sha = "a" * 40
        pr = {"id": "pr:42", "number": 42, "url": "https://github.com/makr-code/ThemisDB/pull/42",
              "title": "Example", "fixes": ["issue:7"]}
        files = {"id": "pr_file_set:42", "number": 42, "repository": "makr-code/ThemisDB",
                 "pr": "pr:42", "head_sha": sha, "base_sha": sha, "files_complete": True,
                 "file_count": 2, "files": [{"path": "src/a.cpp", "status": "modified"},
                                             {"path": "tests/a.cpp", "status": "added"}]}
        commits = {"id": "pr_commit_set:42", "number": 42, "repository": "makr-code/ThemisDB",
                   "pr": "pr:42", "head_sha": sha, "base_sha": sha, "commits_complete": True,
                   "commit_count": 2, "commits": [sha, "b" * 40]}
        with patch.object(adapter, "t_get_entity", side_effect=[
                {"blob": json.dumps(pr)}, {"blob": json.dumps(files)}, {"blob": json.dumps(commits)}]):
            result = adapter.t_trace_pr({"number": 42, "offset": 1, "limit": 1})
        self.assertEqual(result["issue_links"], ["issue:7"])
        self.assertEqual(result["files"]["items"], [files["files"][1]])
        self.assertEqual(result["commits"]["items"], [commits["commits"][1]])
        self.assertEqual(result["files"]["total"], 2)
        self.assertEqual(result["freshness"], "not_checked_against_github")
        self.assertEqual(result["files"]["head_sha"], sha)
        self.assertTrue(result["snapshots_match"])
        commits["head_sha"] = "c" * 40
        with patch.object(adapter, "t_get_entity", side_effect=[
                {"blob": json.dumps(pr)}, {"blob": json.dumps(files)}, {"blob": json.dumps(commits)}]):
            self.assertFalse(adapter.t_trace_pr({"number": 42})["snapshots_match"])

    def test_trace_pr_distinguishes_missing_snapshots_from_errors(self):
        pr = {"id": "pr:42", "number": 42, "url": "https://github.com/makr-code/ThemisDB/pull/42",
              "title": "Example", "fixes": []}
        missing = adapter.ToolError("HTTP 404 GET /entities/pr_file_sets:42: not found")
        with patch.object(adapter, "t_get_entity", side_effect=[
                {"blob": json.dumps(pr)}, missing,
                adapter.ToolError("HTTP 404 GET /entities/pr_commit_sets:42: not found")]):
            result = adapter.t_trace_pr({"number": 42})
        self.assertEqual(result["files"]["status"], "not_imported")
        self.assertEqual(result["commits"]["status"], "not_imported")
        self.assertIsNone(result["snapshots_match"])
        with patch.object(adapter, "t_get_entity", side_effect=[
                {"blob": json.dumps(pr)}, adapter.ToolError("HTTP 429 GET /entities/pr_file_sets:42")]):
            with self.assertRaisesRegex(adapter.ToolError, "429"):
                adapter.t_trace_pr({"number": 42})

    def test_trace_pr_rejects_invalid_input_and_inconsistent_snapshot(self):
        for args in ({"number": True}, {"number": 0}, {"number": 1, "offset": -1},
                     {"number": 1, "limit": 0}, {"number": 1, "limit": 101}):
            with self.subTest(args=args), self.assertRaises(adapter.ToolError):
                adapter.t_trace_pr(args)
        pr = {"id": "pr:42", "number": 42, "url": "https://github.com/makr-code/ThemisDB/pull/42",
              "title": "Example", "fixes": []}
        bad = {"id": "pr_file_set:42", "number": 42, "repository": "makr-code/ThemisDB",
               "pr": "pr:42", "head_sha": "a" * 40, "base_sha": "a" * 40,
               "files_complete": True, "file_count": 1, "files": []}
        with patch.object(adapter, "t_get_entity", side_effect=[
                {"blob": json.dumps(pr)}, {"blob": json.dumps(bad)}]):
            with self.assertRaisesRegex(adapter.ToolError, "invalid"):
                adapter.t_trace_pr({"number": 42})

    def test_analyze_pr_path_scope_counts_only_literal_path_rules(self):
        sha = "a" * 40
        files = [
            {"path": "src/one.cpp", "status": "modified"},
            {"path": "tests/one.cpp", "status": "added"},
            {"path": "docs/design.md", "status": "modified"},
            {"path": "docs/sub/design.markdown", "status": "added"},
            {"path": ".github/issues/012-expand-integration-test-coverage.md",
             "status": "modified"},
            {"path": "docs/design.MD", "status": "modified"},
            {"path": "docs/new.cpp", "previous_path": "src/one.cpp", "status": "renamed"},
        ]
        snapshot = {
            "id": "pr_file_set:42", "number": 42, "repository": "makr-code/ThemisDB",
            "pr": "pr:42", "head_sha": sha, "base_sha": "b" * 40,
            "files_complete": True, "file_count": len(files), "changed_path_count": len(files),
            "files": files,
        }
        with patch.object(adapter, "_trace_issue_entity", return_value=snapshot) as read:
            result = adapter.t_analyze_pr_path_scope({"number": 42})

        read.assert_called_once_with("pr_file_sets", 42)
        self.assertEqual(result["status"], "observed")
        self.assertEqual(result["path_counts"],
                         {"src_paths": 1, "tests_paths": 1, "docs_markdown_paths": 2})
        self.assertEqual(result["unique_paths_examined"], 7)
        self.assertIn("previous_path", result["path_unit"])
        self.assertIn("case-sensitive", result["path_rules"]["docs_markdown_paths"])
        self.assertEqual(result["snapshot"]["status"], "declared_complete_and_metadata_consistent")
        self.assertEqual(result["global_completeness"], "not_established")
        self.assertEqual(result["freshness"], "not_checked_against_github")
        self.assertNotIn("files", result)

    def test_analyze_pr_path_scope_fails_closed_for_missing_or_invalid_snapshots(self):
        sha = "a" * 40
        valid = {
            "id": "pr_file_set:42", "number": 42, "repository": "makr-code/ThemisDB",
            "pr": "pr:42", "head_sha": sha, "base_sha": sha,
            "files_complete": True, "file_count": 1, "changed_path_count": 1,
            "files": [{"path": "src/one.cpp", "status": "modified"}],
        }
        cases = [
            (None, "snapshot_not_imported"),
            ({**valid, "files_complete": False}, "snapshot_not_marked_complete"),
            ({**valid, "file_count": 2}, "snapshot_file_count_mismatch"),
            ({**valid, "changed_path_count": 2}, "snapshot_changed_path_count_mismatch"),
            ({**valid, "files": [{"path": "src/../outside.cpp", "status": "modified"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "files": [{"path": "src/one.cpp", "status": "copied"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "files": [{"path": "src/one.cpp", "previous_path": "old.cpp",
                                  "status": "modified"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "files": [{"path": "src/one.cpp", "status": []}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "file_count": 2, "files": [
                {"path": "src/one.cpp", "status": "modified"},
                {"path": "src/one.cpp", "status": "modified"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "file_count": 2, "files": [
                {"path": "src/one.cpp", "status": "added"},
                {"path": "src/one.cpp", "status": "modified"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "files": [{"path": "src/" + ("a" * 4_097), "status": "modified"}]},
             "snapshot_file_entry_invalid"),
            ({**valid, "file_count": 3_000, "changed_path_count": 3_000,
              "files": [{"path": f"src/{index}.cpp", "status": "modified"}
                        for index in range(3_000)]},
             "snapshot_exceeds_supported_file_limit"),
            (adapter._TraceIssueReadError("invalid"), "snapshot_invalid_or_over_limit"),
        ]
        for value, reason in cases:
            with self.subTest(reason=reason), patch.object(
                    adapter, "_trace_issue_entity", side_effect=value
                    if isinstance(value, Exception) else None, return_value=value):
                result = adapter.t_analyze_pr_path_scope({"number": 42})
                self.assertEqual(result["status"], "unverifiable")
                self.assertEqual(result["reason"], reason)
                self.assertNotIn("path_counts", result)

        with patch.object(adapter, "_trace_issue_entity",
                          side_effect=adapter._TraceIssueReadError("read_error")):
            with self.assertRaisesRegex(adapter.ToolError, "could not be read"):
                adapter.t_analyze_pr_path_scope({"number": 42})

        empty = {**valid, "file_count": 0, "changed_path_count": 0, "files": []}
        with patch.object(adapter, "_trace_issue_entity", return_value=empty):
            result = adapter.t_analyze_pr_path_scope({"number": 42})
        self.assertEqual(result["status"], "observed")
        self.assertEqual(result["unique_paths_examined"], 0)
        self.assertEqual(result["path_counts"],
                         {"src_paths": 0, "tests_paths": 0, "docs_markdown_paths": 0})

        replaced = {**valid, "file_count": 2, "files": [
            {"path": "src/one.cpp", "status": "added"},
            {"path": "src/one.cpp", "status": "removed"}]}
        with patch.object(adapter, "_trace_issue_entity", return_value=replaced):
            result = adapter.t_analyze_pr_path_scope({"number": 42})
        self.assertEqual(result["status"], "observed")
        self.assertEqual(result["path_counts"]["src_paths"], 1)

        with patch.object(adapter, "_trace_issue_entity") as read:
            for args in ({}, {"number": True}, {"number": 0}, {"number": 2**53},
                         {"number": 42, "path": "/query/aql"}):
                with self.subTest(args=args), self.assertRaises(adapter.ToolError):
                    adapter.t_analyze_pr_path_scope(args)
            read.assert_not_called()
        tool = next(item for item in adapter._tool_list()
                    if item["name"] == "themis_analyze_pr_path_scope")
        self.assertTrue(tool["annotations"]["readOnlyHint"])
        self.assertFalse(tool["inputSchema"]["additionalProperties"])
        with patch.object(adapter, "_trace_issue_entity", return_value=None):
            reply = adapter._call_tool({
                "name": "themis_analyze_pr_path_scope", "arguments": {"number": 42}
            })
        self.assertTrue(reply["isError"])

    def test_analyze_pr_path_scope_bounds_the_fixed_snapshot_response(self):
        requests = []

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                requests.append((self.command, self.path))
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b"x" * (adapter.TRACE_ISSUE_MAX_RESPONSE_BYTES + 1))

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"), \
                    patch.object(adapter, "BEARER_TOKEN", ""):
                result = adapter.t_analyze_pr_path_scope({"number": 42})
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual(result["status"], "unverifiable")
        self.assertEqual(result["reason"], "snapshot_invalid_or_over_limit")
        self.assertEqual(requests, [("GET", "/entities/pr_file_sets:42")])

    def test_bearer_authentication_and_redirect_refusal(self):
        received = []

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                received.append((self.path, self.headers.get("Authorization")))
                if self.headers.get("Authorization") != "Bearer test-token":
                    self.send_response(401)
                    self.end_headers()
                    return
                if self.path == "/redirect":
                    self.send_response(302)
                    self.send_header("Location", "/target")
                else:
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                self.end_headers()
                if self.path != "/redirect":
                    self.wfile.write(json.dumps({"ok": True}).encode())

            def log_message(self, format, *args):
                pass

        server = HTTPServer(("127.0.0.1", 0), Handler)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with patch.object(adapter, "BASE_URL", f"http://127.0.0.1:{server.server_port}"):
                with patch.object(adapter, "BEARER_TOKEN", ""):
                    with self.assertRaises(adapter.ToolError):
                        adapter._http("GET", "/health")
                with patch.object(adapter, "BEARER_TOKEN", "test-token"):
                    self.assertTrue(adapter._http("GET", "/health")["ok"])
                    with self.assertRaises(adapter.ToolError):
                        adapter._http("GET", "/redirect")
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
        self.assertEqual(received, [("/health", None),
                                    ("/health", "Bearer test-token"),
                                    ("/redirect", "Bearer test-token")])

    def test_bearer_token_rejects_unsafe_transport_and_invalid_format(self):
        for url, token in (("http://example.test", "valid-token"),
                           ("http://127.0.0.1", "invalid\r\ntoken")):
            with self.subTest(url=url), patch.object(adapter, "BASE_URL", url), \
                    patch.object(adapter, "BEARER_TOKEN", token), \
                    patch.object(adapter.urllib.request, "build_opener") as opener:
                with self.assertRaises(adapter.ToolError):
                    adapter._http("GET", "/health")
                opener.assert_not_called()

    def test_bearer_token_bypasses_proxy_and_allows_https(self):
        with patch.object(adapter, "BEARER_TOKEN", "test-token"), \
                patch.object(adapter.urllib.request, "build_opener") as build:
            headers = {}
            adapter._authenticated_opener("https://example.test/health", headers)
        self.assertEqual(headers["Authorization"], "Bearer test-token")
        proxy, redirects = build.call_args.args
        self.assertEqual(proxy.proxies, {})
        self.assertIsInstance(redirects, adapter._NoRedirect)

    def test_vector_persist_rejects_non_hnsw_and_unknown_config(self):
        for config in ({"hnswEnabled": False}, {}, {"hnswEnabled": "true"}, []):
            with self.subTest(config=config):
                with patch.object(adapter, "_http", return_value=config) as http:
                    result = adapter._call_tool({
                        "name": "themis_vector_persist", "arguments": {"action": "save"}
                    })
                self.assertTrue(result["isError"])
                self.assertIn("HNSW", result["content"][0]["text"])
                http.assert_called_once_with("GET", "/vector/index/config")

    def test_vector_persist_forwards_supported_backend(self):
        for config in ({"hnswEnabled": True}, {"fallbackPersistenceSupported": True}):
            with self.subTest(config=config):
                with patch.object(adapter, "_http", side_effect=[config, {"message": "ok"}]) as http:
                    result = adapter.t_vector_persist({"action": "save", "directory": "/data/test"})
                self.assertEqual(result["message"], "ok")
                self.assertEqual(http.call_args_list[0].args, ("GET", "/vector/index/config"))
                self.assertEqual(http.call_args_list[1].args,
                                 ("POST", "/vector/index/save", {"directory": "/data/test"}))

    def test_unverified_vector_operations_fail_before_http(self):
        requests = (
            ("themis_vector_insert", {"items": [{"pk": "pr:1", "vector": [1.0]}]}),
            ("themis_vector_search", {"vector": [1.0]}),
            ("themis_vector_persist", {"action": "load"}),
            ("themis_hybrid_search", {"query": "example"}),
        )
        for name, args in requests:
            with self.subTest(name=name), patch.object(adapter, "_http") as http:
                result = adapter._call_tool({"name": name, "arguments": args})
            self.assertTrue(result["isError"])
            self.assertIn("model identity", result["content"][0]["text"])
            http.assert_not_called()

    def test_health_exposes_vector_restriction(self):
        with patch.object(adapter, "_http", return_value={"ok": True}):
            self.assertFalse(adapter.t_health({})["vector_insert_search_load_enabled"])

    def test_graph_write_is_blocked_by_default(self):
        with patch.object(adapter, "ALLOW_GRAPH_WRITES", False), patch.object(adapter, "_http") as http:
            result = adapter._call_tool({
                "name": "themis_create_edge",
                "arguments": {"id": "fixes:pr:1->issue:2", "from": "pr:1", "to": "issue:2"},
            })
        self.assertTrue(result["isError"])
        self.assertIn("collide", result["content"][0]["text"])
        http.assert_not_called()

    def test_graph_write_can_be_enabled_after_schema_verification(self):
        with patch.object(adapter, "ALLOW_GRAPH_WRITES", True), patch.object(adapter, "_http") as http:
            adapter.t_create_edge({"id": "e1", "from": "a", "to": "b"})
        http.assert_called_once_with("POST", "/graph/edge", {"id": "e1", "_from": "a", "_to": "b"})

    def test_inference_forwards_request_with_inference_timeout(self):
        with patch.object(adapter, "_http", return_value={"text": "Paris"}) as http:
            result = adapter._call_tool({
                "name": "themis_llm_infer",
                "arguments": {"prompt": "The capital is", "max_tokens": 8, "temperature": 0},
            })
        self.assertFalse(result["isError"])
        self.assertIn("Paris", result["content"][0]["text"])
        http.assert_called_once_with(
            "POST", "/api/v1/llm/inference",
            {"prompt": "The capital is", "max_tokens": 8, "temperature": 0},
            timeout=adapter.LLM_TIMEOUT,
        )

    def test_inference_reports_missing_prompt_and_server_failure(self):
        result = adapter._call_tool({"name": "themis_llm_infer", "arguments": {}})
        self.assertTrue(result["isError"])
        with patch.object(adapter, "_http", side_effect=adapter.ToolError("HTTP 500 model unavailable")):
            result = adapter._call_tool({"name": "themis_llm_infer", "arguments": {"prompt": "Hello"}})
        self.assertTrue(result["isError"])
        self.assertIn("model unavailable", result["content"][0]["text"])

    def test_embed_forwards_model_identity_and_dimension(self):
        payload = {"embedding": [0.6, 0.8], "dimensions": 2,
                   "model_id": "sha256:" + "a" * 64 + ":llama-final-token-l2-v1"}
        with patch.object(adapter, "_http", return_value=payload) as http:
            result = adapter.t_llm_embed({"text": "hello"})
        self.assertEqual(result, payload)
        http.assert_called_once_with("POST", "/api/v1/llm/embed", {"text": "hello"},
                                     timeout=adapter.LLM_TIMEOUT)

    def test_embed_rejects_bad_response(self):
        model_id = "sha256:" + "a" * 64 + ":llama-final-token-l2-v1"
        responses = [
            {}, {"embedding": [], "dimensions": 0, "model_id": model_id},
            {"embedding": [0.0], "dimensions": 1, "model_id": model_id},
            {"embedding": [float("nan")], "dimensions": 1, "model_id": model_id},
            {"embedding": [float("inf")], "dimensions": 1, "model_id": model_id},
            {"embedding": [10**400], "dimensions": 1, "model_id": model_id},
            {"embedding": [2], "dimensions": 1, "model_id": model_id},
            {"embedding": [1], "dimensions": True, "model_id": model_id},
            {"embedding": [1], "dimensions": 2, "model_id": model_id},
            {"embedding": [1], "dimensions": 1, "model_id": ""},
        ]
        for response in responses:
            with self.subTest(response=response), patch.object(adapter, "_http", return_value=response):
                result = adapter._call_tool({"name": "themis_llm_embed", "arguments": {"text": "x"}})
                self.assertTrue(result["isError"])
