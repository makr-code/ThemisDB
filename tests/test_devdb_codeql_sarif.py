import hashlib
import io
import json
import subprocess
import sys
import unittest
from pathlib import Path
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
sys.path.insert(0, str(TOOLS))
import inspect_codeql_sarif as sarif


def document():
    return {
        "version": "2.1.0",
        "runs": [{
            "tool": {"driver": {"name": "CodeQL"}},
            "versionControlProvenance": [{"revisionId": "a" * 40}],
            "results": [{
                "ruleId": "cpp/test-rule", "level": "warning",
                "message": {"text": "SECRET"},
                "partialFingerprints": {"primaryLocationLineHash": "fingerprint:1"},
                "locations": [{"physicalLocation": {
                    "artifactLocation": {"uri": "src/example.cpp"},
                    "region": {"startLine": 12}
                }}]
            }]
        }]
    }


def encoded(data):
    return json.dumps(data).encode("utf-8")


class CodeqlSarifInspectionTests(unittest.TestCase):
    def test_exact_source_identity_and_bounded_primary_finding(self):
        raw = encoded(document())
        first = sarif.inspect(raw)
        self.assertEqual(first, sarif.inspect(raw))
        self.assertEqual(first["source_sha256"], hashlib.sha256(raw).hexdigest())
        self.assertEqual(first["source_revisions_unverified"], ["a" * 40])
        self.assertEqual(first["result_count"], 1)
        finding = first["findings"][0]
        self.assertEqual(finding["rule_id"], "cpp/test-rule")
        self.assertEqual(finding["primary_location"]["path"], "src/example.cpp")
        self.assertEqual(finding["primary_location"]["line"], 12)
        self.assertEqual(finding["primary_fingerprint_sha256"],
                         hashlib.sha256(b"fingerprint:1").hexdigest())
        self.assertNotIn("SECRET", json.dumps(first))
        self.assertNotIn("fingerprint:1", json.dumps(first))

    def test_unsafe_uri_stays_unresolved_and_missing_data_is_explicit(self):
        for uri in ("../private", "%2e%2e/private", "/tmp/file", "file:///tmp/file",
                    "src\\file.cpp", "src/file.cpp?query=secret"):
            data = document()
            result = data["runs"][0]["results"][0]
            result["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] = uri
            with self.subTest(uri=uri):
                location = sarif.inspect(encoded(data))["findings"][0]["primary_location"]
                self.assertEqual(location["status"], "unresolved")
                self.assertIsNone(location["path"])
        data = document()
        result = data["runs"][0]["results"][0]
        result.pop("locations")
        result.pop("partialFingerprints")
        result.pop("level")
        finding = sarif.inspect(encoded(data))["findings"][0]
        self.assertEqual(finding["primary_location"]["status"], "not_provided")
        self.assertIsNone(finding["primary_fingerprint_sha256"])
        self.assertIsNone(finding["level"])

    def test_resolves_artifact_index_and_rejects_unknown_uri_base(self):
        data = document()
        run = data["runs"][0]
        run["artifacts"] = [{"location": {"uri": "src/a.cpp"}}]
        location = run["results"][0]["locations"][0]["physicalLocation"]["artifactLocation"]
        location.clear()
        location["index"] = 0
        self.assertEqual(sarif.inspect(encoded(data))["findings"][0]["primary_location"]["path"], "src/a.cpp")
        run["artifacts"][0]["location"]["uriBaseId"] = "UNKNOWN"
        self.assertEqual(sarif.inspect(encoded(data))["findings"][0]["primary_location"]["status"], "unresolved")
        location["uriBaseId"] = "%SRCROOT%"
        self.assertEqual(sarif.inspect(encoded(data))["findings"][0]["primary_location"]["status"], "unresolved")

    def test_invalid_inputs_fail_instead_of_skipping_results(self):
        invalid = [b'{"version":"2.1.0","version":"2.1.0","runs":[]}', b"\xff",
                   b'{"version":"2.1.0","runs":[{"tool":{"driver":{"name":"other"}},"results":[]}]}']
        data = document()
        data["runs"][0]["results"].append({"message": {"text": "no rule"}})
        invalid.append(encoded(data))
        data = document()
        data["runs"][0]["versionControlProvenance"][0]["revisionId"] = "not-a-revision"
        invalid.append(encoded(data))
        data = document()
        data["runs"][0]["results"][0]["partialFingerprints"]["primaryLocationLineHash"] = ""
        invalid.append(encoded(data))
        data = document()
        data["runs"][0]["results"][0]["locations"][0]["physicalLocation"]["region"]["startLine"] = 0
        invalid.append(encoded(data))
        for raw in invalid:
            with self.subTest(raw=raw[:80]), self.assertRaises(sarif.SarifError):
                sarif.inspect(raw)
        with patch.object(sarif, "MAX_BYTES", 10), \
                patch.object(Path, "open", return_value=io.BytesIO(b"x" * 11)):
            with self.assertRaises(sarif.SarifError):
                sarif._read("selected.sarif")
        with patch.object(sarif, "MAX_RESULTS", 0):
            with self.assertRaises(sarif.SarifError):
                sarif.inspect(encoded(document()))

    def test_cli_accepts_stdin_and_reports_invalid_input(self):
        command = [sys.executable, str(TOOLS / "inspect_codeql_sarif.py"), "--input", "-"]
        success = subprocess.run(command, input=encoded(document()), capture_output=True, check=True)
        self.assertEqual(json.loads(success.stdout)["result_count"], 1)
        self.assertNotIn(b"SECRET", success.stdout + success.stderr)
        failure = subprocess.run(command, input=b"not json", capture_output=True)
        self.assertEqual(failure.returncode, 1)
        self.assertEqual(failure.stdout, b"")


if __name__ == "__main__":
    unittest.main()
