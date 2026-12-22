"""Contract tests for the fail-closed BenchBase integration."""

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from benchbase import run_benchbase as benchbase


class BenchBaseContractTests(unittest.TestCase):
    def setUp(self):
        self.payload = benchbase.load_profiles(benchbase.DEFAULT_PROFILES)
        self.profile_dir = benchbase.DEFAULT_PROFILES.parent

    def valid_jdbc_manifest(self):
        return {
            "schema_version": 2,
            "status": "passed",
            "driver_revision": "test-upstream-revision",
            "driver_sha256": "1" * 64,
            "endpoint": "jdbc:postgresql://127.0.0.1:5432/benchbase",
            "host": "127.0.0.1",
            "port": 5432,
            "username": "bench",
            "expected_server_identity": "ThemisDB",
            "server_identity": "PostgreSQL 14.0 (ThemisDB test)",
            "java_source_sha256": benchbase.sha256_file(
                benchbase.JDBC_JAVA_SOURCE
            ),
            "runner_source_sha256": benchbase.sha256_file(
                benchbase.JDBC_RUNNER_SOURCE
            ),
            "command_marker": "JDBC_SMOKE_OK",
        }

    def test_default_capabilities_block_execution(self):
        with self.assertRaisesRegex(benchbase.BenchBaseError, "unverified"):
            benchbase.require_capabilities(self.payload)

    def test_all_supported_workload_templates_are_valid(self):
        self.assertEqual({"tpcc", "ycsb", "smallbank"}, set(self.payload["profiles"]))
        for name, profile in self.payload["profiles"].items():
            with self.subTest(workload=name):
                rendered = benchbase.render_config(
                    self.profile_dir / profile["template"],
                    jdbc_url="jdbc:postgresql://127.0.0.1/themisdb?sslmode=disable&x=y",
                    username="bench&user",
                    password="<secret&value>",
                    batch_size=128,
                    scale_factor=1,
                    terminals=2,
                    measurement_seconds=10,
                    rate_limit="unlimited",
                    weights=profile["weights"],
                    record_count=profile.get("record_count"),
                )
                self.assertIn("jdbc:postgresql://", rendered)
                self.assertNotIn("<secret&value>", rendered)
                self.assertIn("&amp;", rendered)
                for transaction in profile["transactions"]:
                    self.assertIn(f"<name>{transaction}</name>", rendered)

    def test_unresolved_template_placeholder_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            template = Path(tmp) / "broken.xml"
            template.write_text("<parameters>{{UNKNOWN}}</parameters>", encoding="utf-8")
            with self.assertRaisesRegex(benchbase.BenchBaseError, "unresolved"):
                benchbase.render_config(
                    template,
                    jdbc_url="jdbc:postgresql://localhost/db",
                    username="bench",
                    password="secret",
                    batch_size=1,
                    scale_factor=1,
                    terminals=1,
                    measurement_seconds=1,
                    rate_limit="unlimited",
                    weights="100,0",
                    record_count=1,
                )

    def test_plan_only_is_blocked_from_current_run_but_reports_command(self):
        args = Mock(
            profiles=benchbase.DEFAULT_PROFILES,
            workload="tpcc",
            password_env="UNSET_BENCHBASE_PASSWORD",
            plan_only=True,
            output_dir=Path("planned-results"),
            java="java",
            jar=Path("benchbase.jar"),
            jdbc_url="jdbc:postgresql://127.0.0.1/benchbase",
            username="bench",
            batch_size=128,
            scale_factor=1,
            terminals=1,
            measurement_seconds=60,
            rate_limit="unlimited",
        )
        with patch("sys.stdout") as stdout:
            self.assertEqual(0, benchbase.run(args))
        plan_text = "".join(
            call.args[0] for call in stdout.write.call_args_list if call.args
        )
        self.assertIn('"execution_admitted": false', plan_text)
        self.assertIn('"blocked_capabilities"', plan_text)

    def test_smoke_requires_real_jdbc_manifest_and_jdbc_capability_is_verified(self):
        self.assertTrue(
            self.payload["capabilities"]["jdbc_interoperability"]["verified"]
        )
        with self.assertRaisesRegex(
            benchbase.BenchBaseError, "jdbc-smoke-manifest"
        ):
            benchbase.require_capabilities(
                self.payload,
                smoke=True,
                jdbc_smoke_manifest=None,
            )

    def test_smoke_accepts_only_completed_bounded_jdbc_evidence(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "jdbc-smoke-manifest.json"
            manifest.write_text(
                json.dumps(
                    self.valid_jdbc_manifest()
                ),
                encoding="utf-8",
            )
            benchbase.require_capabilities(
                self.payload,
                smoke=True,
                jdbc_smoke_manifest=manifest,
                jdbc_url="jdbc:postgresql://127.0.0.1:5432/benchbase?sslmode=prefer",
                username="bench",
                expected_driver_sha256="1" * 64,
                driver_revision="test-upstream-revision",
            )

    def test_execution_rejects_unverified_capabilities_before_java(self):
        args = Mock(
            profiles=benchbase.DEFAULT_PROFILES,
            workload="smallbank",
            password_env="THEMIS_BENCHBASE_PASSWORD",
            plan_only=False,
            output_dir=Path("planned-results"),
            java="java",
            jar=Path("missing.jar"),
        )
        args.jdbc_url = "jdbc:postgresql://127.0.0.1/benchbase"
        args.username = "bench"
        args.batch_size = 128
        args.scale_factor = 1
        args.terminals = 1
        args.measurement_seconds = 60
        args.rate_limit = "unlimited"
        with patch.dict(os.environ, {"THEMIS_BENCHBASE_PASSWORD": "secret"}):
            with patch.object(benchbase.subprocess, "run") as run_process:
                with self.assertRaisesRegex(benchbase.BenchBaseError, "unverified"):
                    benchbase.run(args)
        run_process.assert_not_called()

    def test_jdbc_url_rejects_embedded_credentials(self):
        for url in (
            "jdbc:postgresql://user:secret@localhost/db",
            "jdbc:postgresql://localhost/db?password=secret",
            "jdbc:postgresql://localhost/db?sslpassword=secret",
            "jdbc:postgresql://localhost/db?sslkey=/tmp/private.pem",
            "jdbc:postgresql://localhost/db?ssl-key-password=secret",
            "jdbc:postgresql://localhost/db?username=secret",
            "jdbc:postgresql://localhost/db?arbitrary=value",
            "http://localhost/db",
        ):
            with self.subTest(url=url):
                with self.assertRaises(benchbase.BenchBaseError):
                    benchbase.validate_jdbc_url(url)

    def test_jdbc_url_persists_only_sanitized_endpoint(self):
        endpoint = benchbase.sanitized_jdbc_endpoint(
            "jdbc:postgresql://127.0.0.1:5544/bench"
            "?sslmode=prefer&prepareThreshold=1"
        )
        self.assertEqual(
            endpoint,
            {
                "endpoint": "jdbc:postgresql://127.0.0.1:5544/bench",
                "host": "127.0.0.1",
                "port": 5544,
            },
        )
        self.assertNotIn("sslmode", endpoint["endpoint"])

    def test_jdbc_manifest_endpoint_mismatch_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "jdbc-smoke-manifest.json"
            manifest.write_text(
                json.dumps(self.valid_jdbc_manifest()),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(
                benchbase.BenchBaseError, "endpoint does not match"
            ):
                benchbase.verify_jdbc_smoke_manifest(
                    manifest,
                    jdbc_url="jdbc:postgresql://127.0.0.1:5544/benchbase",
                    username="bench",
                    expected_driver_sha256="1" * 64,
                    driver_revision="test-upstream-revision",
                )

    def test_jdbc_manifest_username_mismatch_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "jdbc-smoke-manifest.json"
            manifest.write_text(
                json.dumps(self.valid_jdbc_manifest()),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(
                benchbase.BenchBaseError, "username does not match"
            ):
                benchbase.verify_jdbc_smoke_manifest(
                    manifest,
                    jdbc_url="jdbc:postgresql://127.0.0.1/benchbase",
                    username="different-user",
                    expected_driver_sha256="1" * 64,
                    driver_revision="test-upstream-revision",
                )

    def test_jdbc_manifest_driver_identity_mismatch_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "jdbc-smoke-manifest.json"
            manifest.write_text(
                json.dumps(self.valid_jdbc_manifest()),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(
                benchbase.BenchBaseError, "driver SHA does not match"
            ):
                benchbase.verify_jdbc_smoke_manifest(
                    manifest,
                    jdbc_url="jdbc:postgresql://127.0.0.1/benchbase",
                    username="bench",
                    expected_driver_sha256="2" * 64,
                    driver_revision="test-upstream-revision",
                )

    def test_jar_pin_mismatch_rejects_after_all_capabilities_are_verified(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            profiles = json.loads(benchbase.DEFAULT_PROFILES.read_text(encoding="utf-8"))
            profiles["status"] = "verified"
            for item in profiles["capabilities"].values():
                item["verified"] = True
            profiles_path = root / "profiles.json"
            profiles_path.write_text(json.dumps(profiles), encoding="utf-8")
            for relative in (
                "config/sample_tpcc_config.xml",
                "config/sample_ycsb_config.xml",
                "config/sample_smallbank_config.xml",
            ):
                target = root / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(
                    (self.profile_dir / relative).read_text(encoding="utf-8"),
                    encoding="utf-8",
                )
            jar = root / "benchbase.jar"
            jar.write_bytes(b"not-a-real-jar")
            args = Mock(
                profiles=profiles_path,
                workload="ycsb",
                password_env="THEMIS_BENCHBASE_PASSWORD",
                plan_only=False,
                output_dir=root / "results",
                java="java",
                jar=jar,
                expected_jar_sha256="0" * 64,
                benchbase_revision="test",
                jdbc_url="jdbc:postgresql://127.0.0.1/benchbase",
                username="bench",
                batch_size=128,
                scale_factor=1,
                terminals=1,
                measurement_seconds=60,
                rate_limit="unlimited",
                overwrite=False,
            )
            with patch.dict(os.environ, {"THEMIS_BENCHBASE_PASSWORD": "secret"}):
                with self.assertRaisesRegex(benchbase.BenchBaseError, "SHA-256"):
                    benchbase.run(args)

    def test_success_without_workload_result_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            profiles = json.loads(benchbase.DEFAULT_PROFILES.read_text(encoding="utf-8"))
            profiles["status"] = "verified"
            for item in profiles["capabilities"].values():
                item["verified"] = True
            profiles_path = root / "profiles.json"
            profiles_path.write_text(json.dumps(profiles), encoding="utf-8")
            target = root / "config/sample_tpcc_config.xml"
            target.parent.mkdir(parents=True)
            target.write_text(
                (self.profile_dir / target.relative_to(root)).read_text(
                    encoding="utf-8"
                ),
                encoding="utf-8",
            )
            jar = root / "benchbase.jar"
            jar.write_bytes(b"pinned-test-jar")
            args = Mock(
                profiles=profiles_path,
                workload="tpcc",
                password_env="THEMIS_BENCHBASE_PASSWORD",
                plan_only=False,
                output_dir=root / "results",
                java="java",
                jar=jar,
                expected_jar_sha256=hashlib.sha256(jar.read_bytes()).hexdigest(),
                benchbase_revision="test-revision",
                jdbc_url="jdbc:postgresql://127.0.0.1/benchbase",
                username="bench",
                batch_size=128,
                scale_factor=1,
                terminals=1,
                measurement_seconds=60,
                rate_limit="unlimited",
                overwrite=False,
            )
            completed = subprocess.CompletedProcess([], 0, "", "")
            with patch.dict(os.environ, {"THEMIS_BENCHBASE_PASSWORD": "secret"}):
                with patch.object(benchbase.shutil, "which", return_value="java"):
                    with patch.object(
                        benchbase.subprocess, "run", return_value=completed
                    ):
                        with self.assertRaisesRegex(
                            benchbase.BenchBaseError, "without producing"
                        ):
                            benchbase.run(args)
            self.assertTrue(
                (root / "results/tpcc-benchbase.stdout.log").is_file()
            )


if __name__ == "__main__":
    unittest.main()
