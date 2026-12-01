import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
DOCKERFILES = (ROOT / "Dockerfile", ROOT / "docker/Dockerfile.unified")
DEPENDABOT = ROOT / ".github/dependabot.yml"
RELEASE = ROOT / ".github/workflows/release-docker-image.yml"


class DockerBaseImageSecurityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dependabot = yaml.safe_load(DEPENDABOT.read_text(encoding="utf-8"))
        cls.workflow = yaml.safe_load(RELEASE.read_text(encoding="utf-8"))
        cls.manifest_steps = cls.workflow["jobs"]["merge-image-manifest"]["steps"]
        cls.manifest_script = next(
            step["run"] for step in cls.manifest_steps if step.get("id") == "manifest"
        )

    def test_external_base_images_are_digest_pinned(self):
        for dockerfile in DOCKERFILES:
            with self.subTest(dockerfile=dockerfile.name):
                references = []
                aliases = set()
                for line in dockerfile.read_text(encoding="utf-8").splitlines():
                    parts = line.split()
                    if len(parts) < 2 or parts[0].upper() != "FROM":
                        continue
                    image = parts[1]
                    references.append(image)
                    if len(parts) >= 4 and parts[2].upper() == "AS":
                        aliases.add(parts[3].lower())

                external = [
                    image for image in references
                    if image.lower() != "scratch" and image.lower() not in aliases
                ]
                self.assertTrue(external)
                for image in external:
                    with self.subTest(image=image):
                        self.assertRegex(image, r".+@sha256:[0-9a-f]{64}$")

    def test_dependabot_updates_root_and_release_dockerfiles_weekly(self):
        docker_updates = [
            update for update in self.dependabot["updates"]
            if update["package-ecosystem"] == "docker"
        ]
        self.assertEqual({update["directory"] for update in docker_updates}, {"/", "/docker"})
        for update in docker_updates:
            self.assertEqual(update["target-branch"], "develop")
            self.assertEqual(update["schedule"]["interval"], "weekly")

    def run_manifest(
        self,
        *,
        candidate_digest,
        final_digest,
        tags="ghcr.io/makr-code/themisdb:2.5.0,ghcr.io/makr-code/themisdb:latest",
        sign_exit=0,
        verify_exit=0,
    ):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            artifacts = root / "docker-digests"
            artifacts.mkdir()
            (artifacts / "docker-digest-linux-amd64.txt").write_text(
                "ghcr.io/makr-code/themisdb:42-linux-amd64@sha256:"
                + "a" * 64 + "\n",
                encoding="utf-8",
            )
            (artifacts / "docker-digest-linux-arm64.txt").write_text(
                "ghcr.io/makr-code/themisdb:42-linux-arm64@sha256:"
                + "b" * 64 + "\n",
                encoding="utf-8",
            )
            events = root / "events"
            functions = root / "functions"
            functions.write_text(
                """
docker() {
    printf 'docker %s\\n' "$*" >> "$EVENTS"
    if [[ "$*" == *"imagetools inspect"* ]]; then
        if [[ "$*" == *"ops11-candidate-"* ]]; then
            printf '%s\\n' "$CANDIDATE_DIGEST"
        else
            printf '%s\\n' "$FINAL_DIGEST"
        fi
        return 0
    fi
    [[ "$*" == *"imagetools create"* ]]
}
cosign() {
    printf 'cosign %s\\n' "$*" >> "$EVENTS"
    case "$1" in
        sign) return "$SIGN_EXIT" ;;
        verify) return "$VERIFY_EXIT" ;;
        *) return 2 ;;
    esac
}
""",
                encoding="utf-8",
            )
            result = subprocess.run(
                ["bash", "-euo", "pipefail", "-c", self.manifest_script],
                cwd=root,
                env={
                    **os.environ,
                    "BASH_ENV": str(functions),
                    "EVENTS": str(events),
                    "GITHUB_OUTPUT": str(root / "output"),
                    "GITHUB_RUN_ID": "123",
                    "GITHUB_RUN_ATTEMPT": "1",
                    "TAG_LIST": tags,
                    "CANDIDATE_DIGEST": candidate_digest,
                    "FINAL_DIGEST": final_digest,
                    "SIGN_EXIT": str(sign_exit),
                    "VERIFY_EXIT": str(verify_exit),
                },
                text=True,
                capture_output=True,
                check=False,
            )
            output = (root / "output").read_text(encoding="utf-8") if (root / "output").exists() else ""
            return result, events.read_text(encoding="utf-8") if events.exists() else "", output

    def test_signed_digest_is_verified_before_release_tags_are_created(self):
        digest = "sha256:" + "c" * 64
        result, events, output = self.run_manifest(candidate_digest=digest, final_digest=digest)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertLess(events.index("cosign sign"), events.index("--tag ghcr.io/makr-code/themisdb:2.5.0"))
        self.assertLess(
            events.index("cosign verify"),
            events.index("--tag ghcr.io/makr-code/themisdb:2.5.0"),
        )
        self.assertIn(f"digest={digest}", output)

    def test_each_registry_candidate_is_signed_before_any_release_tag(self):
        digest = "sha256:" + "c" * 64
        tags = (
            "ghcr.io/makr-code/themisdb:2.5.0,"
            "ghcr.io/makr-code/themisdb:latest,"
            "themisdb/themisdb:2.5.0,"
            "themisdb/themisdb:latest"
        )
        result, events, _ = self.run_manifest(
            candidate_digest=digest,
            final_digest=digest,
            tags=tags,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        event_lines = events.splitlines()
        first_release_tag = next(
            index for index, line in enumerate(event_lines)
            if "docker buildx imagetools create" in line
            and "--tag " in line
            and ("2.5.0" in line)
        )
        self.assertEqual(sum("cosign sign" in line for line in event_lines[:first_release_tag]), 2)
        self.assertEqual(sum("cosign verify" in line for line in event_lines[:first_release_tag]), 2)
        self.assertIn("--tag ghcr.io/makr-code/themisdb:latest", events)
        self.assertIn("--tag themisdb/themisdb:latest", events)

    def test_invalid_candidate_digest_and_signature_fail_before_release_tags(self):
        digest = "sha256:" + "c" * 64
        cases = (
            ("sha256:invalid", digest, 0, 0),
            (digest, digest, 1, 0),
            (digest, digest, 0, 1),
        )
        for candidate, final, sign_exit, verify_exit in cases:
            with self.subTest(candidate=candidate, sign_exit=sign_exit, verify_exit=verify_exit):
                result, events, _ = self.run_manifest(
                    candidate_digest=candidate,
                    final_digest=final,
                    sign_exit=sign_exit,
                    verify_exit=verify_exit,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn("--tag ghcr.io/makr-code/themisdb:2.5.0", events)

    def test_published_digest_mismatch_fails_the_release_gate(self):
        result, events, _ = self.run_manifest(
            candidate_digest="sha256:" + "c" * 64,
            final_digest="sha256:" + "d" * 64,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--tag ghcr.io/makr-code/themisdb:2.5.0", events)
        self.assertNotIn("cosign verify", events.split("--tag ghcr.io/makr-code/themisdb:2.5.0", 1)[-1])


if __name__ == "__main__":
    unittest.main()
