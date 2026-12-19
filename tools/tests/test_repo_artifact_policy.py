from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
POLICY_SCRIPT = REPOSITORY_ROOT / "tools" / "ci" / "repo_artifact_policy.py"
MAX_FILE_BYTES = 5 * 1024 * 1024


class RepoArtifactPolicyTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp_dir = tempfile.TemporaryDirectory()
        self.repo = Path(self.temp_dir.name)
        self._git("init", "-q")
        self._git("config", "user.email", "test@example.invalid")
        self._git("config", "user.name", "Artifact Policy Test")
        (self.repo / "base.txt").write_text("baseline\n", encoding="utf-8")
        self._git("add", "base.txt")
        self._git("commit", "-qm", "base")
        self.base_ref = self._git("rev-parse", "HEAD").stdout.strip()
        self.allowlist_path = self.repo / "allowlist.json"
        self._write_allowlist({})

    def tearDown(self) -> None:
        self.temp_dir.cleanup()

    def _git(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            ["git", "-C", str(self.repo), *args],
            check=True,
            capture_output=True,
            text=True,
        )

    def _write_allowlist(self, files: dict[str, str]) -> None:
        self.allowlist_path.write_text(json.dumps({"files": files}), encoding="utf-8")

    def _run_gate(self) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [
                sys.executable,
                str(POLICY_SCRIPT),
                "check",
                "--repo-root",
                str(self.repo),
                "--base-ref",
                self.base_ref,
                "--head-ref",
                "HEAD",
                "--allowlist",
                str(self.allowlist_path),
            ],
            capture_output=True,
            text=True,
            check=False,
        )

    def test_inventory_records_revision_and_blob_sizes(self) -> None:
        output = self.repo / "artifact-inventory.json"
        command = [
                sys.executable,
                str(POLICY_SCRIPT),
                "inventory",
                "--repo-root",
                str(self.repo),
                "--before-ref",
                self.base_ref,
                "--after-ref",
                "INDEX",
                "--output",
                str(output),
            ]
        result = subprocess.run(
            command,
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(report["baseline_commit_sha"], self.base_ref)
        self.assertEqual(report["before"]["tracked_entries"], 1)
        self.assertEqual(report["before"]["tracked_blob_bytes"], len(b"baseline\n"))
        self.assertEqual(report["after"]["tracked_blob_bytes"], len(b"baseline\n"))
        self.assertEqual(report["threshold"]["bytes"], MAX_FILE_BYTES)
        self.assertEqual(report["excluded_output_path"], "artifact-inventory.json")

        self._git("add", "artifact-inventory.json")
        repeated_result = subprocess.run(
            command,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(repeated_result.returncode, 0, repeated_result.stderr)
        repeated = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(repeated["after_tree_ref"], report["after_tree_ref"])
        self.assertEqual(repeated["after"]["tracked_entries"], 1)
        self.assertEqual(repeated["after"]["tracked_blob_bytes"], len(b"baseline\n"))

    def test_inventory_classifies_generated_verification_outputs(self) -> None:
        paths = (
            "ai_context/developer_llm_wiki/module_doxygen_artifacts_smoke/retrieval/xml/index.xml",
            "_artifacts/verification/snapshot-scan-independent-20261130/snapshot_tests.map",
        )
        for path in paths:
            file_path = self.repo / path
            file_path.parent.mkdir(parents=True, exist_ok=True)
            file_path.write_text("generated\n", encoding="utf-8")
            self._git("add", path)
        self._git("commit", "-qm", "add generated Doxygen smoke output")
        output = self.repo / "artifact-inventory.json"

        result = subprocess.run(
            [
                sys.executable,
                str(POLICY_SCRIPT),
                "inventory",
                "--repo-root",
                str(self.repo),
                "--before-ref",
                self.base_ref,
                "--after-ref",
                "HEAD",
                "--output",
                str(output),
            ],
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(output.read_text(encoding="utf-8"))
        groups = report["after"]["generated_output_groups"]
        doxygen_group = next(group for group in groups if group["id"] == "doxygen_outputs")
        self.assertEqual(doxygen_group["file_count"], 1)
        self.assertIn("_smoke", doxygen_group["path_pattern"])
        verification_group = next(group for group in groups if group["id"] == "verification_maps")
        self.assertEqual(verification_group["file_count"], 1)
        self.assertEqual(
            verification_group["files"][0]["classification"],
            "generated verification linker map",
        )

    def test_generated_doxygen_xml_and_snapshot_map_are_ignored(self) -> None:
        paths = (
            "ai_context/developer_llm_wiki/module_doxygen_artifacts_smoke/retrieval/xml/index.xml",
            "_artifacts/verification/snapshot-scan-independent-20990101/snapshot_tests.map",
        )
        result = subprocess.run(
            [
                "git",
                "-C",
                str(REPOSITORY_ROOT),
                "check-ignore",
                "--no-index",
                "-v",
                "--",
                *paths,
            ],
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(len(result.stdout.splitlines()), len(paths), result.stdout)

    def _commit_file(self, path: str, size: int) -> None:
        file_path = self.repo / path
        file_path.parent.mkdir(parents=True, exist_ok=True)
        with file_path.open("wb") as stream:
            stream.truncate(size)
        self._git("add", path)
        self._git("commit", "-qm", f"add {path}")

    def test_rejects_new_file_larger_than_five_mib(self) -> None:
        path = "artifacts/new-output.bin"
        self._commit_file(path, MAX_FILE_BYTES + 1)

        result = self._run_gate()

        self.assertEqual(result.returncode, 1)
        self.assertIn(path, result.stderr)
        self.assertIn(str(MAX_FILE_BYTES), result.stderr)

    def test_allows_exact_path_with_reviewed_rationale(self) -> None:
        path = "tests/fixtures/approved_large_fixture.bin"
        self._commit_file(path, MAX_FILE_BYTES + 1)
        self._write_allowlist({path: "Intentional deterministic fixture for integration tests."})

        result = self._run_gate()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(f"ALLOW {path}", result.stdout)

    def test_exact_five_mib_boundary_is_allowed(self) -> None:
        self._commit_file("artifacts/at-limit.bin", MAX_FILE_BYTES)

        result = self._run_gate()

        self.assertEqual(result.returncode, 0, result.stderr)

    def test_rejects_file_enlarged_across_limit(self) -> None:
        path = "artifacts/growing-output.bin"
        self._commit_file(path, 128)
        enlarged_path = self.repo / path
        enlarged_path.write_bytes(b"\0" * (MAX_FILE_BYTES + 1))
        self._git("add", path)
        self._git("commit", "-qm", f"enlarge {path}")

        result = self._run_gate()

        self.assertEqual(result.returncode, 1)
        self.assertIn(path, result.stderr)

    def test_rejects_type_change_to_oversized_regular_blob(self) -> None:
        path = "artifacts/link-becomes-large.bin"
        blob = subprocess.run(
            ["git", "-C", str(self.repo), "hash-object", "-w", "--stdin"],
            input="target",
            check=True,
            capture_output=True,
            text=True,
        ).stdout.strip()
        self._git("update-index", "--add", "--cacheinfo", f"120000,{blob},{path}")
        self._git("commit", "-qm", "add symlink entry")
        file_path = self.repo / path
        file_path.parent.mkdir(parents=True, exist_ok=True)
        file_path.write_bytes(b"\0" * (MAX_FILE_BYTES + 1))
        self._git("add", path)
        self._git("commit", "-qm", "replace symlink with large blob")

        result = self._run_gate()

        self.assertEqual(result.returncode, 1)
        self.assertIn(path, result.stderr)

    def test_allows_preexisting_oversized_file_to_remain_unchanged_or_grow(self) -> None:
        path = "artifacts/legacy-large-output.bin"
        self._commit_file(path, MAX_FILE_BYTES + 1)
        self.base_ref = self._git("rev-parse", "HEAD").stdout.strip()
        with (self.repo / path).open("ab") as stream:
            stream.write(b"\0")
        self._git("add", path)
        self._git("commit", "-qm", f"modify {path}")

        result = self._run_gate()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("pre-existing blob remains above the limit", result.stdout)

    def test_allowlist_rejects_globs(self) -> None:
        self._write_allowlist({"tests/fixtures/*.bin": "Too broad."})

        result = self._run_gate()

        self.assertEqual(result.returncode, 2)
        self.assertIn("glob patterns are not allowed", result.stderr)


if __name__ == "__main__":
    unittest.main()
