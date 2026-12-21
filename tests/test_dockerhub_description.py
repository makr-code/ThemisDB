import importlib.util
import json
import os
import tempfile
from unittest import mock
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "scripts/release/publish_dockerhub_description.py"
SPEC = importlib.util.spec_from_file_location("publish_dockerhub_description", SCRIPT)
PUBLISHER = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(PUBLISHER)


class DockerHubDescriptionTests(unittest.TestCase):
    def test_template_renders_release_identity(self):
        template = "# Release {{RELEASE_VERSION}}\n[Notes]({{RELEASE_URL}})\n"
        rendered = PUBLISHER.render_readme(
            template,
            "v2.4.5-alpha",
            "https://github.com/makr-code/ThemisDB/releases/tag/v2.4.5-alpha",
        )
        self.assertIn("# Release v2.4.5-alpha", rendered)
        self.assertNotIn("{{", rendered)

    def test_template_rejects_unresolved_or_unsafe_values(self):
        with self.assertRaisesRegex(ValueError, "Invalid release version"):
            PUBLISHER.render_readme(
                "{{RELEASE_VERSION}} {{UNKNOWN}}",
                "develop",
                "https://github.com/makr-code/ThemisDB/releases/tag/develop",
            )
        with self.assertRaisesRegex(ValueError, "HTTPS"):
            PUBLISHER.render_readme(
                "{{RELEASE_VERSION}}",
                "2.4.5",
                "http://github.com/makr-code/ThemisDB/releases/tag/v2.4.5",
            )
        with self.assertRaisesRegex(ValueError, "unresolved placeholders"):
            PUBLISHER.render_readme(
                "{{RELEASE_VERSION}} {{UNKNOWN}}",
                "2.4.5",
                "https://github.com/makr-code/ThemisDB/releases/tag/v2.4.5",
            )

    def test_hub_readme_is_renderable_and_bounded(self):
        template = (ROOT / "docker/HUB_README.md").read_text(encoding="utf-8")
        metadata = PUBLISHER.load_metadata(
            ROOT / "packaging/PUBLISHING_METADATA.json", "v2.4.5-alpha"
        )
        rendered = PUBLISHER.render_readme(
            template,
            "v2.4.5-alpha",
            "https://github.com/makr-code/ThemisDB/releases/tag/v2.4.5-alpha",
            str(metadata["logo_url"]),
        )
        self.assertIn("/opt/themis/share/doc", rendered)
        self.assertIn("docker run", rendered)
        self.assertIn(".logo/themisdb_logo_20261221.png", rendered)
        self.assertFalse(rendered.startswith("---"))
        self.assertNotIn("Exact model backend", rendered)
        self.assertLess(len(rendered), 100_000)

    def test_metadata_covers_portal_and_manual_fields(self):
        metadata = PUBLISHER.load_metadata(
            ROOT / "packaging/PUBLISHING_METADATA.json", "v2.4.5"
        )
        self.assertEqual(metadata["repository"], "themisdb/themisdb")
        self.assertIn("Databases & storage", metadata["categories"])
        self.assertIn("logo", metadata["manual_fields"])
        self.assertIn("source_link", metadata["manual_fields"])
        self.assertTrue((ROOT / metadata["logo_asset"]).is_file())
        self.assertEqual(
            metadata["documentation_url"],
            "https://github.com/makr-code/ThemisDB/tree/v2.4.5/docker/README.md",
        )
        patch = PUBLISHER.repository_patch(metadata, "# Overview")
        self.assertEqual(
            set(patch), {"description", "full_description"}
        )

    def test_publish_updates_and_verifies_supported_metadata(self):
        metadata = PUBLISHER.load_metadata(
            ROOT / "packaging/PUBLISHING_METADATA.json", "v2.4.5"
        )
        responses = [
            {"token": "jwt"},
            {},
            {},
            {
                "description": metadata["short_description"],
                "full_description": "# Overview",
                "categories": [
                    {"name": name} for name in metadata["categories"]
                ],
            },
        ]
        with mock.patch.object(
            PUBLISHER, "request_json", side_effect=responses
        ) as request:
            report = PUBLISHER.publish(
                "themisdb/themisdb", metadata, "# Overview", "user", "token"
            )
        self.assertIn("description", report["updated_fields"])
        self.assertEqual(request.call_args_list[1].args[:2], (
            "PATCH", "https://hub.docker.com/v2/repositories/themisdb/themisdb/"
        ))
        self.assertIn("immutabletags", request.call_args_list[2].args[1])
        self.assertEqual(request.call_args_list[2].kwargs["auth_scheme"], "Bearer")

    def test_publish_rejects_missing_category_drift(self):
        metadata = PUBLISHER.load_metadata(
            ROOT / "packaging/PUBLISHING_METADATA.json", "v2.4.5"
        )
        with mock.patch.object(PUBLISHER, "request_json", side_effect=[
            {"token": "jwt"},
            {},
            {},
            {
                "description": metadata["short_description"],
                "full_description": "# Overview",
                "categories": [],
            },
        ]):
            with self.assertRaisesRegex(RuntimeError, "manual repository settings"):
                PUBLISHER.publish(
                    "themisdb/themisdb", metadata, "# Overview", "user", "token"
                )

    def test_summary_lists_api_managed_and_portal_only_metadata(self):
        metadata = PUBLISHER.load_metadata(
            ROOT / "packaging/PUBLISHING_METADATA.json", "v2.4.5"
        )
        with tempfile.TemporaryDirectory() as temporary:
            summary = Path(temporary) / "summary.md"
            with mock.patch.dict(
                os.environ, {"GITHUB_STEP_SUMMARY": str(summary)}
            ):
                PUBLISHER.write_summary(metadata, "dry-run")
            text = summary.read_text(encoding="utf-8")
        self.assertIn("description", text)
        self.assertIn("immutable_tags", text)
        self.assertIn("logo", text)
        self.assertIn("collaborators", text)

if __name__ == "__main__":
    unittest.main()
