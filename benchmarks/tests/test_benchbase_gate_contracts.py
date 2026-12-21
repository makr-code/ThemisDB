"""Static contracts for the PostgreSQL JDBC / BenchBase smoke gate."""

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (
    ROOT / ".github" / "workflows" / "postgres-jdbc-benchbase-smoke.yml"
)
GATE_SCRIPT = (
    ROOT / "tools" / "ci" / "run_postgres_jdbc_benchbase_gate.ps1"
)
JDBC_RUNNER = ROOT / "tests" / "jdbc" / "run_postgres_jdbc_smoke.py"
BENCHBASE_RUNNER = ROOT / "benchmarks" / "benchbase" / "run_benchbase.py"


class JdbcBenchBaseGateStaticContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.workflow = WORKFLOW.read_text(encoding="utf-8")
        cls.script = GATE_SCRIPT.read_text(encoding="utf-8")
        cls.jdbc_runner = JDBC_RUNNER.read_text(encoding="utf-8")
        cls.benchbase_runner = BENCHBASE_RUNNER.read_text(encoding="utf-8")

    def test_checkout_uses_the_canonical_full_sha_pin(self):
        self.assertIn(
            "actions/checkout@fbc6f3992d24b796d5a048ff273f7fcc4a7b6c09",
            self.workflow,
        )
        self.assertNotRegex(self.workflow, r"actions/checkout@v\d")

    def test_upload_artifact_uses_the_canonical_full_sha_pin(self):
        self.assertIn(
            "actions/upload-artifact@330a01c490aca151604b8cf639adc76d48f6c5d4",
            self.workflow,
        )
        self.assertNotRegex(self.workflow, r"actions/upload-artifact@v\d")

    def test_server_binary_config_and_revision_inputs_are_required(self):
        for name in (
            "expected_server_sha256",
            "expected_server_config_sha256",
            "server_source_revision",
        ):
            with self.subTest(name=name):
                match = re.search(
                    rf"{name}:\n(?P<body>(?:        .*\n)+)", self.workflow
                )
                self.assertIsNotNone(match)
                self.assertIn("required: true", match.group("body"))

    def test_gate_requires_and_checks_server_and_config_hashes(self):
        self.assertIn(
            "Assert-Artifact 'ThemisDB server binary'",
            self.script,
        )
        self.assertIn(
            "Assert-Artifact 'ThemisDB server config'",
            self.script,
        )
        self.assertIn("server_config_sha256 = $configSha", self.script)
        self.assertIn("server_binary_sha256 = $serverSha", self.script)

    def test_source_revision_must_match_checkout_head(self):
        self.assertIn("git -C $root rev-parse HEAD", self.script)
        self.assertIn("ServerSourceRevision does not match", self.script)
        self.assertRegex(
            self.script,
            r"ServerSourceRevision -notmatch '\^\[0-9a-fA-F\]\{40\}\$'",
        )

    def test_output_is_rejected_when_preexisting_without_overwrite(self):
        self.assertIn("if (Test-Path -LiteralPath $output)", self.script)
        self.assertIn("if (-not $Overwrite)", self.script)
        self.assertIn("OutputDirectory already exists", self.script)

    def test_server_data_is_owned_empty_and_forced(self):
        self.assertIn("$serverData = Join-Path $output 'server-data'", self.script)
        self.assertIn("@(Get-ChildItem -LiteralPath $serverData -Force).Count", self.script)
        self.assertIn("$env:THEMIS_DATA_DIR = $serverData", self.script)
        self.assertIn("'--data-dir', $serverData", self.script)

    def test_loopback_identity_and_port_are_explicit(self):
        self.assertIn("$env:THEMIS_POSTGRES_WIRE_HOST = '127.0.0.1'", self.script)
        self.assertIn("'--host', '127.0.0.1'", self.script)
        self.assertIn("Assert-LoopbackPortAvailable $PostgresPort", self.script)
        self.assertIn("postgres_port = $PostgresPort", self.script)
        self.assertIn("jdbc:postgresql://127.0.0.1", self.script)

    def test_jdbc_readiness_must_observe_real_server_identity(self):
        self.assertIn("expected_server_identity = 'ThemisDB'", self.script)
        self.assertIn("SELECT version()", self.jdbc_runner + self.read_java_source())
        self.assertIn("JDBC_SERVER_IDENTITY=", self.read_java_source())
        self.assertIn("serverProcess.HasExited", self.script)

    def test_checked_in_jdbc_path_exercises_sslmode_prefer(self):
        self.assertIn("sslmode=prefer", self.jdbc_runner)
        self.assertIn("sslmode=prefer", self.script)

    def test_manifest_never_names_a_raw_jdbc_url(self):
        for source in (self.jdbc_runner, self.benchbase_runner):
            manifest_region = "\n".join(
                line for line in source.splitlines()
                if "manifest" in line or "endpoint" in line
            )
            self.assertNotIn('"jdbc_url": jdbc_url', manifest_region)
            self.assertNotIn('"jdbc_url": args.jdbc_url', manifest_region)
        self.assertIn('"endpoint": endpoint["endpoint"]', self.jdbc_runner)
        self.assertIn('"jdbc_endpoint": sanitized_jdbc_endpoint', self.benchbase_runner)

    @staticmethod
    def read_java_source():
        return (
            ROOT / "tests" / "jdbc" / "PostgresJdbcSmoke.java"
        ).read_text(encoding="utf-8")


if __name__ == "__main__":
    unittest.main()
