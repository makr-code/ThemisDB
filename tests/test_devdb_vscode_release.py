import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import yaml


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / ".github/scripts/devdb_vscode_release.py"
spec = importlib.util.spec_from_file_location("devdb_vscode_release", SCRIPT)
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)

REQUEST = {
    "EVENT_NAME": "schedule",
    "REPOSITORY": "makr-code/ThemisDB",
    "REF": "refs/heads/develop",
    "RUN_NUMBER": "17",
    "RUN_ATTEMPT": "2",
}
MANIFEST = {
    "publisher": "makr-code",
    "name": "devdb",
    "version": "1.2.3",
    "scripts": {"build": "build", "test": "test"},
}


class DevdbReleaseTests(unittest.TestCase):
    def test_request_rejects_untrusted_events_and_refs(self):
        release.validate_request(REQUEST)
        for change in (
            {"EVENT_NAME": "pull_request"},
            {"EVENT_NAME": "push"},
            {"REPOSITORY": "fork/ThemisDB"},
            {"REF": "refs/heads/feature"},
            {"REF": "refs/tags/devdb-v1.2.3"},
        ):
            with self.subTest(change=change), self.assertRaises(ValueError):
                release.validate_request({**REQUEST, **change})

    def test_manual_dispatch_is_allowed_only_from_develop(self):
        release.validate_request({**REQUEST, "EVENT_NAME": "workflow_dispatch"})
        with self.assertRaises(ValueError):
            release.validate_request({
                **REQUEST,
                "EVENT_NAME": "workflow_dispatch",
                "REF": "refs/heads/feature",
            })

    def test_missing_extension_and_missing_scripts_fail(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(release, "EXTENSION", Path(tmp)):
            with self.assertRaisesRegex(ValueError, "prerequisite missing"):
                release.read_source(REQUEST)
            (Path(tmp) / "package.json").write_text(json.dumps({**MANIFEST, "scripts": {}}))
            (Path(tmp) / "package-lock.json").write_text("{}")
            with self.assertRaisesRegex(ValueError, "build and focused test"):
                release.read_source(REQUEST)

    def test_identity_and_version_mismatches_fail(self):
        for change in (
            {"publisher": "other"},
            {"version": "1.2.3-rc1"},
            {"name": "../bad"},
        ):
            with self.subTest(change=change), self.assertRaises(ValueError):
                release.validate_manifest({**MANIFEST, **change}, REQUEST)

    def test_packaged_manifest_must_match_source(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(release, "EXTENSION", Path(tmp)):
            root = Path(tmp)
            (root / "package.json").write_text(json.dumps(MANIFEST))
            (root / "package-lock.json").write_text("{}")
            vsix = root / "extension.vsix"
            for name, valid in (("devdb", True), ("other", False)):
                with zipfile.ZipFile(vsix, "w") as archive:
                    archive.writestr("extension/package.json", json.dumps({**MANIFEST, "name": name}))
                if valid:
                    release.validate_artifact(vsix, REQUEST)
                else:
                    with self.assertRaisesRegex(ValueError, "identity differs"):
                        release.validate_artifact(vsix, REQUEST)

    def test_ci_version_is_unique_per_run_and_attempt(self):
        self.assertEqual(release.marketplace_version("1.2.3", "17", "2"), "1.2.17003002")
        self.assertEqual(release.marketplace_version("1.2.3", "18", "1"), "1.2.18003001")
        for source, run, attempt in (
            ("1.2.3-rc1", "17", "1"),
            ("1.2.3", "0", "1"),
            ("1.2.3", "17", "1000"),
        ):
            with self.subTest(source=source, run=run, attempt=attempt), self.assertRaises(ValueError):
                release.marketplace_version(source, run, attempt)

    def test_prepare_version_updates_manifest_and_lock_only(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(release, "EXTENSION", Path(tmp)):
            root = Path(tmp)
            (root / "package.json").write_text(json.dumps(MANIFEST))
            (root / "package-lock.json").write_text(json.dumps({
                "version": "1.2.3",
                "packages": {"": {"version": "1.2.3", "name": "devdb"}},
            }))
            version = release.prepare_version(REQUEST)
            manifest = json.loads((root / "package.json").read_text())
            lock = json.loads((root / "package-lock.json").read_text())
            self.assertEqual(version, "1.2.17003002")
            self.assertEqual(manifest["version"], version)
            self.assertEqual(lock["version"], version)
            self.assertEqual(lock["packages"][""]["version"], version)

    def test_workflow_builds_independently_then_publishes_stable_release(self):
        workflow = yaml.safe_load((ROOT / ".github/workflows/release-devdb-vscode.yml").read_text())
        triggers = workflow.get(True, workflow.get("on"))
        self.assertEqual(set(triggers), {"schedule", "workflow_dispatch"})
        self.assertEqual(triggers["schedule"], [{"cron": "5 6 * * *"}])
        build, publish = (workflow["jobs"][name] for name in ("build", "publish"))
        self.assertEqual(build["timeout-minutes"], 20)
        self.assertEqual(publish["timeout-minutes"], 15)
        self.assertEqual(publish["needs"], ["build"])
        self.assertNotIn("id-token", build["permissions"])
        self.assertEqual(build["permissions"]["actions"], "read")
        self.assertEqual(build["outputs"]["changed"], "${{ steps.changes.outputs.changed }}")
        self.assertEqual(publish["permissions"]["id-token"], "write")
        self.assertIn("needs.build.result == 'success'", publish["if"])
        self.assertIn("needs.build.outputs.changed == 'true'", publish["if"])
        self.assertEqual(publish["environment"], "devdb-marketplace-production")
        self.assertFalse(any("continue-on-error" in step for step in build["steps"]))
        setup_steps = [
            step for step in build["steps"]
            if step.get("uses") == "./.github/actions/setup-devdb-vsix"
        ]
        self.assertEqual(len(setup_steps), 1)
        changes = next(step for step in build["steps"] if step.get("id") == "changes")
        self.assertIn('.name == "publish" and .conclusion == "success"', changes["run"])
        self.assertIn("git diff --quiet", changes["run"])
        self.assertIn("tools/themisdb-devdb-vscode", changes["run"])
        for name in (
            "Install, build and test VSIX",
            "Prepare unique Marketplace version",
            "Package and validate VSIX",
        ):
            step = next(step for step in build["steps"] if step.get("name") == name)
            self.assertIn("steps.changes.outputs.changed == 'true'", step["if"])
        build_commands = "\n".join(step.get("run", "") for step in build["steps"])
        publish_commands = "\n".join(step.get("run", "") for step in publish["steps"])
        for command in (
            "request", "source", "npm run build", "npm test",
            "prepare-version", "vsce package --no-dependencies", "artifact",
        ):
            self.assertIn(command, build_commands)
        self.assertNotIn("publish --oidc", build_commands)
        publish_setup = next(
            step for step in publish["steps"]
            if step.get("uses") == "./.github/actions/setup-devdb-vsix"
        )
        self.assertEqual(publish_setup["with"]["ignore-scripts"], "true")
        self.assertIn("sha256sum --check", publish_commands)
        self.assertIn("publish --oidc --packagePath", publish_commands)
        self.assertNotIn("npm install --prefix", publish_commands)
        self.assertIn(
            "./.github/actions/setup-devdb-vsix",
            {step.get("uses") for step in publish["steps"]},
        )
        self.assertNotIn("--pre-release", build_commands + publish_commands)
        self.assertNotIn("--skip-duplicate", publish_commands)

    def test_shared_vsix_setup_validates_composite_input_without_shell_interpolation(self):
        setup = yaml.safe_load(
            (ROOT / ".github/actions/setup-devdb-vsix/action.yml").read_text()
        )
        install = next(
            step for step in setup["runs"]["steps"]
            if step.get("name") == "Install locked DevDB dependencies"
        )
        self.assertEqual(install["env"]["IGNORE_SCRIPTS"], "${{ inputs.ignore-scripts }}")
        self.assertNotIn("inputs.ignore-scripts", install["run"])
        self.assertIn('case "$IGNORE_SCRIPTS"', install["run"])
        self.assertIn("ignore-scripts must be true or false", install["run"])


if __name__ == "__main__":
    unittest.main()
