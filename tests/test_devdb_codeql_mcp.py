import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
SCRIPT = TOOLS / "codeql_sarif_mcp.py"


def fixture():
    return {
        "version": "2.1.0",
        "runs": [{
            "tool": {"driver": {"name": "CodeQL"}},
            "results": [{
                "ruleId": "cpp/test", "message": {"text": "PRIVATE"},
                "locations": [{"physicalLocation": {
                    "artifactLocation": {"uri": f"src/file-{i}.cpp"},
                    "region": {"startLine": i + 1}
                }}]
            } for i in range(7)]
        }]
    }


def request(mid, method, params=None):
    message = {"jsonrpc": "2.0", "id": mid, "method": method}
    if params is not None:
        message["params"] = params
    return json.dumps(message)


class CodeqlMcpTests(unittest.TestCase):
    def test_stdio_protocol_exposes_only_fixed_bounded_read_tool(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "selected.sarif"
            path.write_text(json.dumps(fixture()), encoding="utf-8")
            lines = [
                request(1, "initialize", {"protocolVersion": "2025-03-26"}),
                '{"jsonrpc":"2.0","method":"notifications/initialized"}',
                request(2, "tools/list"),
                request(3, "tools/call", {"name": "themis_codeql_findings", "arguments": {}}),
                request(4, "tools/call", {"name": "themis_codeql_findings",
                                          "arguments": {"offset": 5, "limit": 5}}),
                request(5, "tools/call", {"name": "themis_codeql_findings",
                                          "arguments": {"path": "private.sarif"}}),
                request(6, "tools/call", {"name": "themis_codeql_findings",
                                          "arguments": {"limit": 6}}),
                request(7, "tools/call", {"name": "themis_codeql_findings",
                                          "arguments": {"offset": True}}),
                request(8, "tools/call", {"name": "themis_put_entity", "arguments": {}}),
                '{"jsonrpc":"2.0","id":9,"id":10,"method":"ping"}',
                request(11, "tools/call", {"name": "themis_codeql_findings", "arguments": {},
                                           "_meta": {"progressToken": 17}}),
                request(12, "tools/call", {"name": "themis_codeql_findings", "arguments": {},
                                           "_meta": "invalid"}),
            ]
            proc = subprocess.run(
                [sys.executable, str(SCRIPT), "--input", str(path)],
                input=("\n".join(lines) + "\n").encode(), capture_output=True, check=True,
            )
        self.assertNotIn(b"PRIVATE", proc.stdout + proc.stderr)
        responses = [json.loads(line) for line in proc.stdout.splitlines()]
        self.assertEqual(len(responses), 11)
        self.assertEqual(responses[0]["result"]["protocolVersion"], "2025-03-26")
        tools = responses[1]["result"]["tools"]
        self.assertEqual([item["name"] for item in tools],
                         ["themis_codeql_findings", "themis_codeql_match_paths",
                          "themis_codeql_path_graph"])
        self.assertTrue(tools[0]["annotations"]["readOnlyHint"])
        first = json.loads(responses[2]["result"]["content"][0]["text"])
        second = json.loads(responses[3]["result"]["content"][0]["text"])
        self.assertEqual((first["result_count"], len(first["findings"]), first["next_offset"]), (7, 5, 5))
        self.assertEqual((len(second["findings"]), second["next_offset"]), (2, None))
        self.assertEqual(first["source_sha256"], second["source_sha256"])
        self.assertTrue(all(row["result"]["isError"] for row in responses[4:8]))
        self.assertEqual(responses[8]["error"]["code"], -32700)
        self.assertEqual(json.loads(responses[9]["result"]["content"][0]["text"])["result_count"], 7)
        self.assertTrue(responses[10]["result"]["isError"])

    def test_selected_paths_match_only_primary_locations_without_filesystem_access(self):
        data = fixture()
        data["runs"][0]["results"].append({"ruleId": "cpp/unresolved"})
        data["runs"][0]["results"][1]["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] = "src/file-0.cpp"
        data["runs"][0]["results"][2]["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] = "src/with%20space.cpp"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "selected.sarif"
            path.write_text(json.dumps(data), encoding="utf-8")
            inputs = [
                {"paths": ["src/file-0.cpp", "src/File-0.cpp", "not-present.cpp", "src/with space.cpp"]},
                {"paths": []}, {"paths": ["../outside"]}, {"paths": ["C:\\secret"]},
                {"paths": ["one", "one"]}, {"paths": ["x"] * 21},
                {"paths": ["bad\u0000path"]}, {"paths": ["x" * 4097]}, {"paths": [None]},
                {"paths": ["valid"], "other": 1},
            ]
            messages = [
                request(index, "tools/call", {"name": "themis_codeql_match_paths", "arguments": args})
                for index, args in enumerate(inputs, 1)
            ]
            proc = subprocess.run(
                [sys.executable, str(SCRIPT), "--input", str(path)],
                input=("\n".join(messages) + "\n").encode(), capture_output=True, check=True,
            )
        responses = [json.loads(line)["result"] for line in proc.stdout.splitlines()]
        result = json.loads(responses[0]["content"][0]["text"])
        self.assertEqual(result["coverage"], "caller_selected_paths_only")
        self.assertEqual(result["result_count"], 8)
        self.assertEqual(result["unresolved_primary_locations"], 1)
        self.assertEqual([row["primary_location_count"] for row in result["matches"]], [2, 0, 0, 1])
        self.assertEqual(len(result["source_sha256"]), 64)
        self.assertTrue(all(row["isError"] for row in responses[1:]))
        self.assertNotIn(b"PRIVATE", proc.stdout + proc.stderr)

    def test_graph_pages_are_transient_and_preserve_finding_identity(self):
        data = fixture()
        for result in data["runs"][0]["results"]:
            result["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] = "src/common.cpp"
        data["runs"][0]["results"].append({"ruleId": "cpp/unresolved"})
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "selected.sarif"
            path.write_text(json.dumps(data), encoding="utf-8")
            inputs = [
                {"paths": ["src/common.cpp"], "offset": 0, "limit": 5},
                {"paths": ["src/common.cpp"], "offset": 5, "limit": 5},
                {"paths": ["src/other.cpp"]}, {"paths": ["../outside"]},
                {"paths": ["src/common.cpp"], "offset": True},
                {"paths": ["src/common.cpp"], "limit": 6},
                {"paths": ["src/common.cpp"], "path": "other.sarif"},
            ]
            messages = [
                request(index, "tools/call", {"name": "themis_codeql_path_graph", "arguments": args})
                for index, args in enumerate(inputs, 1)
            ]
            proc = subprocess.run(
                [sys.executable, str(SCRIPT), "--input", str(path)],
                input=("\n".join(messages) + "\n").encode(), capture_output=True, check=True,
            )
        responses = [json.loads(line)["result"] for line in proc.stdout.splitlines()]
        first, second, empty = [json.loads(row["content"][0]["text"]) for row in responses[:3]]
        self.assertEqual((first["storage"], first["coverage"]), ("transient", "caller_selected_paths_only"))
        self.assertEqual((first["matched_findings"], first["unresolved_primary_locations"]), (7, 1))
        self.assertEqual((len(first["edges"]), first["next_offset"]), (5, 5))
        self.assertEqual((len(second["edges"]), second["next_offset"]), (2, None))
        first_ids = {node["id"] for node in first["nodes"]}
        second_ids = {node["id"] for node in second["nodes"]}
        self.assertTrue(all(edge["from"] in first_ids and edge["to"] in first_ids
                            and edge["kind"] == "primary_location" for edge in first["edges"]))
        self.assertEqual(len(first_ids & second_ids), 1)
        self.assertEqual(len(first_ids | second_ids), 8)
        self.assertEqual((empty["nodes"], empty["edges"], empty["matched_findings"]), ([], [], 0))
        self.assertTrue(all(row["isError"] for row in responses[3:]))
        self.assertNotIn(b"PRIVATE", proc.stdout + proc.stderr)

    def test_snapshot_is_loaded_once_even_if_selected_file_changes(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "selected.sarif"
            path.write_text(json.dumps(fixture()), encoding="utf-8")
            process = subprocess.Popen(
                [sys.executable, str(SCRIPT), "--input", str(path)],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                text=True, encoding="utf-8",
            )
            try:
                assert process.stdin is not None and process.stdout is not None
                process.stdin.write(request(1, "initialize") + "\n")
                process.stdin.flush()
                self.assertEqual(json.loads(process.stdout.readline())["id"], 1)
                path.write_text("invalid", encoding="utf-8")
                process.stdin.write(request(2, "tools/call", {
                    "name": "themis_codeql_findings", "arguments": {}
                }) + "\n")
                process.stdin.flush()
                result = json.loads(process.stdout.readline())["result"]
                self.assertEqual(json.loads(result["content"][0]["text"])["result_count"], 7)
                process.stdin.close()
                self.assertEqual(process.wait(timeout=10), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                if process.stdout:
                    process.stdout.close()
                if process.stderr:
                    process.stderr.close()

    def test_invalid_source_and_oversized_request_fail_closed(self):
        relative = subprocess.run([sys.executable, str(SCRIPT), "--input", "relative.sarif"],
                                  input=b"", capture_output=True)
        self.assertNotEqual(relative.returncode, 0)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "selected.sarif"
            path.write_text(json.dumps(fixture()), encoding="utf-8")
            result = subprocess.run([sys.executable, str(SCRIPT), "--input", str(path)],
                                    input=b"x" * 64001, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, b"")
            self.assertIn(b"input limit", result.stderr)
            path.write_text("invalid", encoding="utf-8")
            result = subprocess.run([sys.executable, str(SCRIPT), "--input", str(path)],
                                    input=b"", capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertNotIn(str(path).encode(), result.stderr)


if __name__ == "__main__":
    unittest.main()
