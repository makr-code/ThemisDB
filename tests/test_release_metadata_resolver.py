"""Tests for scripts/release/resolve_release_metadata.py (GitHub release/repository metadata resolver)."""

import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest import mock
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
RESOLVER = ROOT / "scripts/release/resolve_release_metadata.py"
SPEC = importlib.util.spec_from_file_location("resolve_release_metadata", RESOLVER)
RESOLVER_MODULE = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(RESOLVER_MODULE)
REPO = "makr-code/ThemisDB"

FAKE_GH = """#!/usr/bin/env python3
import json, os, shutil, sys
with open(os.environ["GH_CALL_LOG"], "a", encoding="utf-8") as log:
    log.write(" ".join(sys.argv[1:]) + "\\n")
responses = json.load(open(os.environ["FAKE_GH_RESPONSES"], encoding="utf-8"))
if sys.argv[1:3] == ["release", "download"]:
    name = sys.argv[sys.argv.index("--pattern") + 1]
    directory = sys.argv[sys.argv.index("--dir") + 1]
    if responses["downloads"].get(sys.argv[3]) is None:
        print("Simulated asset download failure", file=sys.stderr)
        sys.exit(1)
    shutil.copyfile(responses["downloads"][sys.argv[3]], os.path.join(directory, name))
    sys.exit(0)
path = sys.argv[-1]
if sys.argv[1] != "api" or path not in responses:
    print("gh: Not Found (HTTP 404)", file=sys.stderr)
    sys.exit(1)
print(json.dumps(responses[path]))
"""


def repository_response(**overrides):
    data = {
        "html_url": f"https://github.com/{REPO}",
        "description": "Themis Database System - High-performance C++ hybrid-database",
        "homepage": "https:\\\\www.themisdb.org",
        "license": {"key": "other", "spdx_id": "NOASSERTION"},
        "default_branch": "develop",
        "owner": {"login": "makr-code"},
        "topics": ["Database", "graph", "vector", "graph", "has space", "x" * 41],
    }
    data.update(overrides)
    return data


def release_response(tag, prerelease=False, draft=False, published_at="2026-11-20T10:00:00Z", assets=None, body="Notes"):
    if assets is None:
        assets = [{
            "name": f"ThemisDB-COMMUNITY-{tag[1:]}-windows-x64.zip",
            "browser_download_url": f"https://github.com/{REPO}/releases/download/{tag}/ThemisDB-COMMUNITY-{tag[1:]}-windows-x64.zip",
            "size": 1024,
            "digest": "sha256:" + "a" * 64,
        }, {
            "name": f"ThemisDB-COMMUNITY-{tag[1:]}-linux-amd64.tar.gz",
            "browser_download_url": f"https://github.com/{REPO}/releases/download/{tag}/linux.tar.gz",
            "size": 2048,
        }]
    return {
        "tag_name": tag,
        "html_url": f"https://github.com/{REPO}/releases/tag/{tag}",
        "prerelease": prerelease,
        "draft": draft,
        "published_at": published_at,
        "body": body,
        "assets": assets,
    }


class ReleaseMetadataResolverTests(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.directory = Path(self._temp.name)
        binaries = self.directory / "bin"
        binaries.mkdir()
        gh = binaries / "gh"
        gh.write_text(FAKE_GH)
        gh.chmod(0o755)
        self.path = f"{binaries}{os.pathsep}{os.environ['PATH']}"
        (self.directory / "LICENSE").write_text(
            "MIT License with Government Clause\n\nCopyright (c) 2025 The ThemisDB Authors\n"
        )
        (self.directory / "VERSION").write_text("2.4.0\n")
        self.responses = {f"repos/{REPO}": repository_response()}

    def tearDown(self):
        self._temp.cleanup()

    def run_resolver(self, *args, repo=REPO):
        (self.directory / "responses.json").write_text(json.dumps(self.responses))
        output = self.directory / "github-output"
        output.write_text("")
        metadata_path = self.directory / "metadata.json"
        if metadata_path.exists():
            metadata_path.unlink()
        result = subprocess.run(
            [sys.executable, str(RESOLVER), "--repo", repo, "--repo-root", str(self.directory),
             "--output", str(metadata_path), "--github-output", str(output), *args],
            cwd=self.directory,
            env={**os.environ, "PATH": self.path, "FAKE_GH_RESPONSES": str(self.directory / "responses.json"),
                 "GH_CALL_LOG": str(self.directory / "gh-calls")},
            capture_output=True, text=True,
        )
        outputs = dict(line.split("=", 1) for line in output.read_text().splitlines() if "=" in line)
        metadata = json.loads(metadata_path.read_text()) if metadata_path.exists() else None
        return result, metadata, outputs

    def set_releases(self, *releases):
        self.responses = {key: value for key, value in self.responses.items() if "/releases" not in key}
        self.responses[f"repos/{REPO}/releases?per_page=100"] = list(releases)
        for release in releases:
            self.responses[f"repos/{REPO}/releases/tags/{release['tag_name']}"] = release

    def test_repository_metadata_falls_back_to_license_file_and_repository_url(self):
        self.set_releases(release_response("v2.4.0"))
        result, metadata, outputs = self.run_resolver("--version", "2.4.0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["license"], "MIT License with Government Clause")
        self.assertEqual(metadata["license_spdx"], "")
        self.assertEqual(metadata["publisher"], "The ThemisDB Authors")
        self.assertEqual(metadata["copyright"], "Copyright (c) 2025 The ThemisDB Authors")
        self.assertEqual(metadata["homepage"], f"https://github.com/{REPO}")
        self.assertIn("is not a valid http(s) URL", result.stderr)
        self.assertEqual(metadata["publisher_support_url"], f"https://github.com/{REPO}/issues")
        self.assertEqual(metadata["license_url"], f"https://github.com/{REPO}/blob/v2.4.0/LICENSE")
        self.assertEqual(metadata["tags"], ["database", "graph", "vector"])
        self.assertEqual(outputs["license"], "MIT License with Government Clause")
        self.assertEqual(outputs["source"], "explicit")

    def test_publishing_metadata_is_single_source_for_portal_defaults(self):
        target = self.directory / "packaging"
        target.mkdir()
        shutil.copyfile(
            ROOT / "packaging/PUBLISHING_METADATA.json",
            target / "PUBLISHING_METADATA.json",
        )
        with mock.patch.object(
            RESOLVER_MODULE, "gh_api", return_value=repository_response()
        ):
            metadata = RESOLVER_MODULE.resolve_repository(
                REPO, self.directory
            )
        self.assertEqual(
            metadata["description"],
            "High-performance multi-model database with ACID, graph, vector, time-series, and AQL.",
        )
        self.assertEqual(metadata["publisher"], "ThemisDB Team")
        self.assertEqual(metadata["homepage"], "https://github.com/makr-code/ThemisDB")
        self.assertEqual(
            metadata["publishing_metadata_source"],
            "packaging/PUBLISHING_METADATA.json",
        )
        self.assertEqual(
            metadata["winget"]["preview_package_identifier"],
            "ThemisDB.ThemisDB.Preview",
        )

    def test_spdx_license_and_valid_homepage_are_used(self):
        self.responses[f"repos/{REPO}"] = repository_response(
            license={"spdx_id": "MIT"}, homepage="https://www.themisdb.org")
        self.set_releases(release_response("v2.4.0"))
        result, metadata, _ = self.run_resolver("--version", "v2.4.0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["license"], "MIT")
        self.assertEqual(metadata["homepage"], "https://www.themisdb.org")

    def test_missing_description_or_license_fails_with_clear_error(self):
        self.set_releases(release_response("v2.4.0"))
        self.responses[f"repos/{REPO}"] = repository_response(description="  ")
        result, metadata, _ = self.run_resolver("--version", "2.4.0")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("no GitHub description", result.stderr)
        self.assertIsNone(metadata)

        self.responses[f"repos/{REPO}"] = repository_response(license=None)
        (self.directory / "LICENSE").unlink()
        result, _, _ = self.run_resolver("--version", "2.4.0")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("License for", result.stderr)

    def test_long_description_and_release_notes_are_truncated(self):
        self.responses[f"repos/{REPO}"] = repository_response(description="d" * 400)
        self.set_releases(release_response("v2.4.0", body="n" * 20000))
        result, metadata, _ = self.run_resolver("--version", "2.4.0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertLessEqual(len(metadata["description"]), 256)
        self.assertLessEqual(len(metadata["release_notes"]), 10000)
        self.assertIn("truncated", result.stderr)

    def test_missing_release_body_uses_matching_changelog_section(self):
        release = {
            "tag_name": "v2.4.5-alpha",
            "draft": False,
            "prerelease": True,
            "published_at": "2026-12-20T00:00:00Z",
            "html_url": "https://github.com/example/ThemisDB/releases/tag/v2.4.5-alpha",
            "body": "",
            "assets": [{"name": "themisdb.zip", "browser_download_url": "https://example.test/themisdb.zip"}],
        }
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "CHANGELOG.md").write_text(
                "## [2.4.4] - 2026-12-01\n\nold\n\n"
                "## [2.4.5-alpha] - 2026-12-20\n\n- Matching notes\n\n"
                "## [2.4.3]\n\nolder\n",
                encoding="utf-8",
            )
            with mock.patch.object(RESOLVER_MODULE, "select_release", return_value=release):
                metadata = RESOLVER_MODULE.resolve_release(
                    "example/ThemisDB", "2.4.5-alpha", True, False, [], "", root
                )
        self.assertEqual(metadata["release_notes"], "- Matching notes")
        self.assertEqual(metadata["release_notes_source"], "changelog")

        with tempfile.TemporaryDirectory() as temporary:
            with mock.patch.object(RESOLVER_MODULE, "select_release", return_value=release):
                with self.assertRaisesRegex(
                    RESOLVER_MODULE.MetadataError,
                    "has no release notes body and CHANGELOG.md has no matching",
                ):
                    RESOLVER_MODULE.resolve_release(
                        "example/ThemisDB",
                        "2.4.5-alpha",
                        True,
                        False,
                        [],
                        "",
                        Path(temporary),
                    )

    def test_auto_resolution_selects_latest_published_stable_release(self):
        self.set_releases(
            release_response("v2.3.0", published_at="2026-10-01T00:00:00Z"),
            release_response("v2.4.0", published_at="2026-11-01T00:00:00Z"),
            release_response("v2.5.0-alpha", prerelease=True, published_at="2026-11-10T00:00:00Z"),
            release_response("v2.5.0-rc1", published_at="2026-11-11T00:00:00Z"),
            release_response("v2.6.0", draft=True, published_at=None),
            release_response("v2.4.1-nightly.20261112", published_at="2026-11-12T00:00:00Z"),
            release_response("minimal-v2.9.0", published_at="2026-11-13T00:00:00Z"),
        )
        result, metadata, outputs = self.run_resolver()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["version"], "2.4.0")
        self.assertEqual(outputs["source"], "latest-published")
        self.assertEqual(outputs["is-prerelease"], "false")

        result, metadata, _ = self.run_resolver("--allow-prerelease")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["version"], "2.5.0-rc1")
        self.assertTrue(metadata["is_prerelease"])

        result, metadata, _ = self.run_resolver("--allow-prerelease", "--include-nightly")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["version"], "2.4.1-nightly.20261112")

    def test_auto_resolution_without_candidates_fails(self):
        self.set_releases(release_response("v2.5.0-alpha", prerelease=True))
        result, _, _ = self.run_resolver()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("No published stable release", result.stderr)

    def test_auto_resolution_selects_latest_release_satisfying_required_assets(self):
        windows_spec = r"windows-zip=windows.*(x64|amd64).*\.zip$"
        for assets in (
            [],
            [{"name": "themisdb-1.0.0-source.zip", "size": 1}],
            [{"name": "windows-x64.zip", "size": 0}],
            [{"name": "a-windows-x64.zip", "size": 1}, {"name": "b-windows-x64.zip", "size": 1}],
            [None, {}, {"name": "windows-x64.zip"}],
        ):
            with self.subTest(assets=assets):
                self.set_releases(
                    release_response("v1.0.0", published_at="2026-02-16T17:41:51Z", assets=assets),
                    release_response("v1.3.0", published_at="2025-12-21T07:13:14Z"),
                    release_response("v1.2.0", published_at="2025-12-01T00:00:00Z"),
                    release_response("v2.4.0-alpha", prerelease=True),
                )
                result, metadata, outputs = self.run_resolver("--require-asset", windows_spec)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(metadata["tag"], "v1.3.0")
                self.assertEqual(outputs["asset-windows-zip"], "ThemisDB-COMMUNITY-1.3.0-windows-x64.zip")
                self.assertEqual(outputs["source"], "latest-published")
                self.assertIn("Skipping v1.0.0", result.stderr)

                result, metadata, _ = self.run_resolver(
                    "--version", "1.0.0", "--require-asset", windows_spec)
                self.assertNotEqual(result.returncode, 0)
                self.assertIsNone(metadata)

    def test_auto_resolution_requires_all_assets_and_preserves_prerelease_opt_in(self):
        self.set_releases(
            release_response("v2.4.0", assets=[{"name": "windows-x64.zip", "size": 1}]),
            release_response("v2.4.0-alpha", prerelease=True),
        )
        requirements = ("--require-asset", r"zip=windows.*\.zip$",
                        "--require-asset", r"tar=linux.*\.tar\.gz$")
        result, metadata, outputs = self.run_resolver(*requirements)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("satisfying required assets: zip, tar", result.stderr)
        self.assertIsNone(metadata)
        self.assertEqual(outputs, {})

        result, metadata, outputs = self.run_resolver("--allow-prerelease", *requirements)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["tag"], "v2.4.0-alpha")
        self.assertEqual(outputs["is-prerelease"], "true")

    def create_runtime_archive(self, name, *, docs=True, model=True):
        package = self.directory / name
        with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            if docs:
                for filename, content in (
                    ("CURRENT", "MANIFEST-000001\n"),
                    ("MANIFEST-000001", "manifest"),
                    ("000002.sst", "documents"),
                ):
                    archive.writestr(f"ThemisDB/data/docs.db/{filename}", content)
            if model:
                source = self.directory / "tinyllama.gguf"
                with source.open("wb") as stream:
                    stream.write(b"GGUF")
                    stream.truncate(100_000_001)
                archive.write(source, "ThemisDB/models/tinyllama.gguf")
        return str(package)

    def test_runtime_selection_skips_old_incomplete_release_and_validates_explicit_version(self):
        self.set_releases(
            release_response("v1.3.0", published_at="2026-12-01T00:00:00Z"),
            release_response("v2.4.0", published_at="2026-11-01T00:00:00Z"),
        )
        self.responses["downloads"] = {
            "v1.3.0": self.create_runtime_archive("old.zip", docs=False),
            "v2.4.0": self.create_runtime_archive("complete.zip"),
        }
        requirements = ("--require-asset", r"windows-zip=windows.*\.zip$",
                        "--validate-runtime-asset", "windows-zip")
        result, metadata, outputs = self.run_resolver(*requirements)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["tag"], "v2.4.0")
        self.assertEqual(outputs["source"], "latest-published")
        self.assertIn("Skipping v1.3.0", result.stderr)
        self.assertIn("no compiled data/docs.db", result.stderr)

        result, metadata, outputs = self.run_resolver("--version", "1.3.0", *requirements)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("v1.3.0 runtime asset", result.stderr)
        self.assertIsNone(metadata)
        self.assertEqual(outputs, {})

    def test_runtime_selection_can_explicitly_allow_optional_docs_database(self):
        self.set_releases(release_response("v1.3.0"))
        self.responses["downloads"] = {
            "v1.3.0": self.create_runtime_archive("legacy.zip", docs=False),
        }
        requirements = ("--require-asset", r"windows-zip=windows.*\.zip$",
                        "--validate-runtime-asset", "windows-zip")

        result, metadata, outputs = self.run_resolver(*requirements, "--allow-missing-docs-db")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["tag"], "v1.3.0")
        self.assertEqual(outputs["source"], "latest-published")

        self.responses["downloads"]["v1.3.0"] = self.create_runtime_archive(
            "missing-model.zip", docs=False, model=False
        )
        result, metadata, outputs = self.run_resolver(*requirements, "--allow-missing-docs-db")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("TinyLlama GGUF is missing", result.stderr)
        self.assertIsNone(metadata)
        self.assertEqual(outputs, {})

    def test_runtime_selection_checks_only_newest_compatible_candidate(self):
        self.set_releases(
            release_response("v1.3.0", published_at="2025-12-01T00:00:00Z"),
            release_response("v2.4.0", published_at="2026-11-01T00:00:00Z"),
        )
        self.responses["downloads"] = {"v2.4.0": self.create_runtime_archive("complete.zip")}
        result, metadata, _ = self.run_resolver(
            "--require-asset", r"zip=windows.*\.zip$", "--validate-runtime-asset", "zip")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["tag"], "v2.4.0")
        calls = (self.directory / "gh-calls").read_text()
        self.assertEqual(calls.count("release download"), 1)

    def test_runtime_selection_preserves_preview_opt_in_and_model_requirement(self):
        requirements = ("--require-asset", r"zip=windows.*\.zip$",
                        "--validate-runtime-asset", "zip")
        for prerelease in (False, True):
            for model in (False, True):
                with self.subTest(prerelease=prerelease, model=model):
                    self.set_releases(release_response("v2.4.0", prerelease=prerelease))
                    self.responses["downloads"] = {
                        "v2.4.0": self.create_runtime_archive("preview.zip", docs=False, model=model),
                    }
                    for allow in (False, True):
                        result, metadata, outputs = self.run_resolver(
                            *requirements, *(("--allow-prerelease",) if allow else ()))
                        self.assertEqual(result.returncode == 0, prerelease and model and allow, result.stderr)
                        if result.returncode:
                            self.assertIsNone(metadata)
                            self.assertEqual(outputs, {})
                            self.assertIn("publish a compatible release", result.stderr)
                        else:
                            self.assertTrue(metadata["is_prerelease"])

    def test_runtime_download_failure_does_not_select_an_older_release(self):
        self.set_releases(
            release_response("v2.4.0", published_at="2026-12-01T00:00:00Z"),
            release_response("v1.3.0", published_at="2025-12-01T00:00:00Z"),
        )
        self.responses["downloads"] = {"v2.4.0": None, "v1.3.0": None}
        result, metadata, outputs = self.run_resolver(
            "--require-asset", r"zip=windows.*\.zip$", "--validate-runtime-asset", "zip")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Could not download runtime asset", result.stderr)
        self.assertNotIn("Skipping v2.4.0", result.stderr)
        self.assertEqual((self.directory / "gh-calls").read_text().count("release download"), 1)
        self.assertIsNone(metadata)
        self.assertEqual(outputs, {})

    def test_explicit_prerelease_opt_out_does_not_download_payload(self):
        self.set_releases(release_response("v2.4.0", prerelease=True))
        result, metadata, _ = self.run_resolver(
            "--version", "2.4.0", "--require-asset", r"zip=windows.*\.zip$",
            "--validate-runtime-asset", "zip")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(metadata["is_prerelease"])
        self.assertNotIn("release download", (self.directory / "gh-calls").read_text())

    def test_explicit_release_must_exist_and_be_published(self):
        for overrides in ({"draft": True}, {"published_at": None}, {"published_at": ""}, {"published_at": "today"}):
            with self.subTest(**overrides):
                self.set_releases({**release_response("v2.4.0"), **overrides})
                result, _, _ = self.run_resolver("--version", "2.4.0")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("not published", result.stderr)
        self.set_releases()
        result, _, _ = self.run_resolver("--version", "2.4.0")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not found", result.stderr)

    def test_required_assets_must_match_exactly_one_non_empty_file(self):
        self.set_releases(release_response("v2.4.0"))
        result, metadata, outputs = self.run_resolver(
            "--version", "2.4.0", "--require-asset", r"windows-zip=windows.*(x64|amd64).*\.zip$")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(outputs["asset-windows-zip"], "ThemisDB-COMMUNITY-2.4.0-windows-x64.zip")
        windows = next(asset for asset in metadata["assets"] if asset["name"].endswith(".zip"))
        self.assertEqual(windows["sha256"], "a" * 64)
        self.assertTrue(windows["url"].startswith("https://github.com/"))

        for name, assets, message in [
            ("missing", [], "has no uploaded assets"),
            ("none", [{"name": "linux.tar.gz", "size": 1}], "found 0"),
            ("duplicate", [{"name": "a-windows-x64.zip", "size": 1}, {"name": "b-windows-x64.zip", "size": 1}], "found 2"),
            ("empty", [{"name": "a-windows-x64.zip", "size": 0}], "is empty"),
        ]:
            with self.subTest(name):
                self.set_releases(release_response("v2.4.0", assets=assets))
                result, _, _ = self.run_resolver(
                    "--version", "2.4.0", "--require-asset", r"windows-zip=windows.*(x64|amd64).*\.zip$")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)

    def test_invalid_inputs_fail_before_contacting_github(self):
        for args, repo, message in [
            (("--version", "2.4.0/../../bad"), REPO, "Invalid release version"),
            ((), "not-a-repo", "Invalid or missing repository"),
            (("--require-asset", "Bad=.*"), REPO, "Invalid --require-asset"),
            (("--require-asset", "zip=("), REPO, "Invalid regex"),
            (("--validate-runtime-asset", "zip"), REPO, "must name a --require-asset key"),
        ]:
            with self.subTest(args=args, repo=repo):
                calls = self.directory / "gh-calls"
                if calls.exists():
                    calls.unlink()
                result, _, _ = self.run_resolver(*args, repo=repo)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)

    def test_repository_only_mode_uses_version_file_without_release_lookup(self):
        result, metadata, outputs = self.run_resolver("--repository-only")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(metadata["version"], "2.4.0")
        self.assertEqual(metadata["source"], "repository")
        self.assertEqual(metadata["license_url"], f"https://github.com/{REPO}/blob/develop/LICENSE")
        self.assertNotIn("releases", (self.directory / "gh-calls").read_text())
        self.assertEqual(outputs["version"], "2.4.0")

        result, _, _ = self.run_resolver("--repository-only", "--require-asset", "zip=x")
        self.assertNotEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
