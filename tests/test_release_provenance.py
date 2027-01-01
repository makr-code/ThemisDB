import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts" / "ci"))

from release_provenance import (  # noqa: E402
    ProvenanceError,
    aggregate_release_manifest,
    generate_source_manifest,
    inventory_binaries,
    load_policy,
    source_manifest,
    verify_release_manifest,
    verify_source_manifest,
)


def init_repo(root: Path) -> str:
    (root / ".github").mkdir(parents=True, exist_ok=True)
    (root / "src").mkdir(exist_ok=True)
    (root / "include").mkdir(exist_ok=True)
    (root / ".github/source-provenance-policy.json").write_text(
        (ROOT / ".github/source-provenance-policy.json").read_text(encoding="utf-8"),
        encoding="utf-8",
    )
    subprocess.run(("git", "init", "-q", str(root)), check=True)
    subprocess.run(("git", "-C", str(root), "add", "."), check=True)
    subprocess.run(
        (
            "git",
            "-C",
            str(root),
            "-c",
            "user.name=Test",
            "-c",
            "user.email=test@example.com",
            "commit",
            "-q",
            "-m",
            "initial",
        ),
        check=True,
    )
    return subprocess.check_output(
        ("git", "-C", str(root), "rev-parse", "HEAD"),
        text=True,
    ).strip()


class SourceProvenanceTests(unittest.TestCase):
    def test_source_ids_are_stable_and_hashes_detect_raw_and_normalized_changes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "src").mkdir(parents=True)
            (root / "include").mkdir()
            (root / "src/main.cpp").write_bytes(b"int main() {\n  return 0;\n}\n")
            commit = init_repo(root)
            policy = load_policy(root, root / ".github/source-provenance-policy.json")

            before = source_manifest(root, policy)
            source = (root / "src/main.cpp")
            source.write_bytes(source.read_bytes().replace(b"\n", b"\r\n"))
            after = source_manifest(root, policy)

            self.assertEqual(commit, before["commit_sha"])
            self.assertEqual(before["sources"][0]["source_id"], after["sources"][0]["source_id"])
            self.assertNotEqual(before["sources"][0]["sha256"], after["sources"][0]["sha256"])
            self.assertEqual(
                before["sources"][0]["normalized_sha256"],
                after["sources"][0]["normalized_sha256"],
            )
            self.assertTrue(all(
                len(record["source_id"].split("-")) == 5 for record in before["sources"]
            ))

    def test_source_manifest_verification_is_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "src").mkdir(parents=True)
            (root / "src/lib.cpp").write_text("int value() { return 1; }\n")
            init_repo(root)
            manifest_path = root / "source-provenance.json"
            generate_source_manifest(
                root,
                root / ".github/source-provenance-policy.json",
                manifest_path,
            )
            verified = verify_source_manifest(
                root,
                root / ".github/source-provenance-policy.json",
                manifest_path,
            )
            self.assertEqual(verified["source_count"], 1)

            (root / "src/lib.cpp").write_text("int value() { return 2; }\n")
            with self.assertRaises(ProvenanceError):
                verify_source_manifest(
                    root,
                    root / ".github/source-provenance-policy.json",
                    manifest_path,
                )

    def test_binary_inventory_supports_all_primary_native_formats(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "bin").mkdir()
            binaries = {
                "themis.exe": b"MZ" + b"\0" * 126,
                "themis.dll": b"MZ" + b"\0" * 126,
                "themis": b"\x7fELF" + b"\0" * 124,
                "libthemis.dylib": b"\xcf\xfa\xed\xfe" + b"\0" * 124,
                "README.txt": b"not a binary",
            }
            for name, content in binaries.items():
                (root / "bin" / name).write_bytes(content)

            records = inventory_binaries((root / "bin",))
            formats = {(record["path"], record["format"]) for record in records}
            self.assertIn(("themis.exe", "pe"), formats)
            self.assertIn(("themis.dll", "pe"), formats)
            self.assertIn(("themis", "elf"), formats)
            self.assertIn(("libthemis.dylib", "macho"), formats)
            self.assertNotIn(("README.txt", "unknown"), formats)

    def test_release_manifest_binds_source_lanes_binaries_and_packages(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "src").mkdir(parents=True)
            (root / "src/main.cpp").write_text("int main() { return 0; }\n")
            commit = init_repo(root)
            packages = root / "release"
            packages.mkdir()
            package = packages / "themisdb-linux-amd64.zip"
            package.write_bytes(b"release package")
            source_path = packages / "source-provenance.json"
            source = generate_source_manifest(
                root,
                root / ".github/source-provenance-policy.json",
                source_path,
            )
            package_record = {
                "name": package.name,
                "sha256": hashlib.sha256(package.read_bytes()).hexdigest(),
            }
            lane = {
                "format_version": 1,
                "identity": {
                    "source_sha": commit,
                    "edition": "community",
                    "build_type": "Release",
                    "platform": "linux-amd64",
                    "architecture": "amd64",
                    "compiler": "gcc",
                    "triplet": "x64-linux",
                    "profile": "release-packages-v1",
                    "config_id": "0" * 64,
                },
                "source_provenance": {
                    "sha256": hashlib.sha256(source_path.read_bytes()).hexdigest(),
                    "manufacturer_guid": source["manufacturer_guid"],
                    "source_count": source["source_count"],
                },
                "binaries": [{
                    "path": "bin/themis",
                    "format": "elf",
                    "sha256": "1" * 64,
                    "size_bytes": 128,
                }],
                "packages": [package_record],
            }
            (packages / "release-build-manifest-linux-amd64.json").write_text(
                json.dumps(lane),
                encoding="utf-8",
            )
            output = packages / "release-provenance.json"
            manifest = aggregate_release_manifest(source_path, packages, output)

            self.assertEqual(manifest["commit_sha"], commit)
            self.assertEqual(manifest["lanes"][0]["binary_count"], 1)
            self.assertEqual(manifest["packages"], [{
                **package_record,
                "size_bytes": package.stat().st_size,
            }])
            verify_release_manifest(source_path, packages, output)

            package.write_bytes(b"tampered package")
            with self.assertRaises(ProvenanceError):
                verify_release_manifest(source_path, packages, output)


class ReleaseProvenanceWorkflowTests(unittest.TestCase):
    def test_release_workflow_signs_and_verifies_manufacturer_provenance(self):
        workflow = yaml.safe_load(
            (ROOT / ".github/workflows/release-mainline.yml").read_text(encoding="utf-8")
        )
        package_steps = workflow["jobs"]["package"]["steps"]
        validate_steps = workflow["jobs"]["validate-release-manifest"]["steps"]
        package_job = workflow["jobs"]["package"]
        validation_job = workflow["jobs"]["validate-release-manifest"]
        package_commands = "\n".join(step.get("run", "") for step in package_steps)
        validation_commands = "\n".join(step.get("run", "") for step in validate_steps)
        attest = next(
            step for step in package_steps
            if "attest-build-provenance" in str(step.get("uses"))
        )

        self.assertIn("release_provenance.py", package_commands)
        self.assertIn("aggregate-release", package_commands)
        self.assertIn("cosign sign-blob --yes", package_commands)
        self.assertIn("cosign verify-blob", package_commands)
        self.assertIn("preflight-release-policy", package_job["needs"])
        self.assertEqual(
            package_steps[0]["with"]["ref"],
            "${{ needs.preflight-release-policy.outputs.source_sha }}",
        )
        self.assertIn("release/source-provenance.json", attest["with"]["subject-path"])
        self.assertIn("release/release-provenance.json", attest["with"]["subject-path"])
        self.assertIn("verify-source", validation_commands)
        self.assertIn("verify-release", validation_commands)
        self.assertIn("cosign verify-blob", validation_commands)
        self.assertIn("certificate-identity-regexp", validation_commands)
        self.assertIn("preflight-release-policy", validation_job["needs"])
        self.assertEqual(
            validate_steps[0]["with"]["ref"],
            "${{ needs.preflight-release-policy.outputs.source_sha }}",
        )

    def test_reusable_lane_records_install_tree_native_binaries(self):
        workflow = yaml.safe_load(
            (ROOT / ".github/workflows/reusable-cmake-build.yml").read_text(encoding="utf-8")
        )
        step = next(
            step for step in workflow["jobs"]["build"]["steps"]
            if step.get("name") == "Write validated release package identity"
        )
        self.assertIn("generate-source", step["run"])
        self.assertIn("--binary-root", step["run"])
        self.assertIn("release-build-manifest-${{ inputs.release_platform }}.json", step["run"])


if __name__ == "__main__":
    unittest.main()
