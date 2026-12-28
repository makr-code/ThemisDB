"""Regression tests for complete static transport inventory and strict coverage evidence."""
import importlib.util
from pathlib import Path
import re
import unittest
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "evidence", ROOT / "tools/ci/server_authorization_evidence.py")
evidence = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(evidence)


class ServerAuthorizationEvidenceTests(unittest.TestCase):
    def test_inventory_contains_all_declared_rpc_methods_and_route_policies(self):
        result = evidence.inventory()
        self.assertGreater(result["summary"]["http_routes"], 300)
        self.assertGreater(result["summary"]["proto_methods"], 0)
        self.assertEqual(len(result["graphql_paths"]), 2)
        self.assertEqual(len(result["websocket_and_tls_paths"]), 5)
        for proto in result["proto_files"]:
            source = evidence.without_comments(
                (ROOT / proto["path"]).read_text(encoding="utf-8")
            )
            import re
            self.assertEqual(len(proto["methods"]), len(re.findall(r"\brpc\s+\w+", source)))

    def test_streaming_and_service_blocks_with_rpc_options(self):
        source = '''
        package test;
        // rpc Ignored(X) returns (Y);
        service One {
          rpc First(stream A) returns (stream B) { option (custom) = { value: "}" }; }
          rpc Second(A) returns (B);
        }
        service Two { rpc Third(.test.A) returns (.test.B); }
        '''
        methods = evidence.proto_methods("test.proto", source)
        self.assertEqual([m["full_method"] for m in methods],
                         ["/test.One/First", "/test.One/Second", "/test.Two/Third"])
        self.assertTrue(methods[0]["client_streaming"])
        self.assertTrue(methods[0]["server_streaming"])
        self.assertFalse(methods[1]["server_streaming"])

    def test_new_enum_without_policy_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for path in ("src/server/http_server.cpp", "include/server/route_auth_policy.inc"):
                destination = root / path
                destination.parent.mkdir(parents=True, exist_ok=True)
                text = (ROOT / path).read_text(encoding="utf-8")
                if path.endswith(".cpp"):
                    text = text.replace("enum class Route {",
                                        "enum class Route { UnregisteredTestRoute,", 1)
                destination.write_text(text, encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Route/policy mismatch"):
                evidence.inventory(root)

    def test_mandatory_ci_and_coverage_publication_cannot_silently_disappear(self):
        gate = (ROOT / ".github/workflows/gate-pr-core.yml").read_text(encoding="utf-8")
        for path in ("src/server/**", "include/server/**", "src/auth/**", "include/auth/**",
                     "'**/*.proto'", "tests/test_server_authorization_evidence.py"):
            self.assertGreaterEqual(gate.count("- " + path), 1)
        pr = (
            ROOT / ".github/workflows/reusable-pr-build-components-gate.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("module_server_test_route_authorization_matrix_focused", pr)
        self.assertIn("module_server_test_route_authorization_ingress_focused", pr)
        self.assertIn("--no-tests=error", pr)
        self.assertIn("needs: [release-critical-tests, server-authorization-inventory]", pr)
        self.assertIn('if [[ "${inventory_result}" != "success" ]]', pr)
        self.assertIn('"$PWD/build-community-release/server-authorization-tests.xml"', pr)
        nightly = (
            ROOT / ".github/workflows/coverage-report-nightly.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("-DTHEMIS_ENABLE_HTTP_SERVER=ON", nightly)
        self.assertNotIn("-DTHEMIS_ENABLE_HTTP_SERVER=OFF", nightly)
        self.assertIn("server_authorization_evidence.py coverage", nightly)
        self.assertIn("server-coverage.lcov", nightly)
        self.assertIn("server-coverage-evidence.json", nightly)
        self.assertIn('"$PWD/build/server-authorization-tests.xml"', nightly)
        self.assertEqual(evidence.LINE_THRESHOLD, 70)
        self.assertEqual(evidence.BRANCH_THRESHOLD, 60)

    def test_shared_ingress_is_wired_for_http_and_both_upgrade_sessions(self):
        server = (ROOT / "src/server/http_server.cpp").read_text(encoding="utf-8")
        self.assertEqual(len(re.findall(
            r"server_->requireRegisteredAccess\(\s*request_,\s*true,"
            r"\s*&upgrade_auth\s*\)",
            server,
        )), 2)
        dispatch = server.split("HttpServer::routeRequest(", 1)[1]
        self.assertLess(dispatch.index("requireRegisteredAccess("),
                        dispatch.index("// Early routing for Ethics"))
        for source in ("http2_session.cpp", "http3_session.cpp"):
            self.assertIn("server_->routeRequest(req)",
                          (ROOT / "src/server" / source).read_text(encoding="utf-8"))

    def test_coverage_thresholds_are_inclusive_and_missing_data_fails(self):
        path = evidence.CRITICAL_FILES[0]
        def lcov(line_hits, branch_hits):
            return (f"SF:/repo/{path}\n" +
                    "".join(f"DA:{i},{int(i <= line_hits)}\n" for i in range(1, 11)) +
                    "".join(f"BRDA:1,0,{i},{int(i < branch_hits)}\n" for i in range(10)) +
                    "end_of_record\n")
        self.assertTrue(evidence.coverage_evidence(lcov(7, 6), [path])["passed"])
        self.assertFalse(evidence.coverage_evidence(lcov(6, 6), [path])["passed"])
        self.assertFalse(evidence.coverage_evidence(lcov(7, 5), [path])["passed"])
        self.assertFalse(evidence.coverage_evidence("", [path])["passed"])
        self.assertFalse(evidence.coverage_evidence(f"SF:{path}\nDA:1,1\n", [path])["passed"])

    def test_duplicate_lcov_records_merge_and_unknown_branch_is_uncovered(self):
        path = evidence.CRITICAL_FILES[0]
        text = f"SF:{path}\nDA:1,0\nBRDA:1,0,0,-\nend_of_record\n"
        result = evidence.coverage_evidence(text, [path])
        self.assertFalse(result["passed"])
        text += f"SF:{path}\nDA:1,1\nBRDA:1,0,0,1\nend_of_record\n"
        result = evidence.coverage_evidence(text, [path])
        self.assertTrue(result["passed"])
        self.assertEqual(result["files"][path]["lines_found"], 1)


if __name__ == "__main__":
    unittest.main()
