import importlib.util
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
        rendered = PUBLISHER.render_readme(
            template,
            "v2.4.5-alpha",
            "https://github.com/makr-code/ThemisDB/releases/tag/v2.4.5-alpha",
        )
        self.assertIn("/opt/themis/share/doc", rendered)
        self.assertIn("docker run", rendered)
        self.assertFalse(rendered.startswith("---"))
        self.assertNotIn("Exact model backend", rendered)
        self.assertLess(len(rendered), 100_000)

if __name__ == "__main__":
    unittest.main()
