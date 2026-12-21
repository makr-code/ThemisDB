#!/usr/bin/env python3

import os
import shutil
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path


REPO_ROOT = Path(
    os.environ.get("THEMIS_SOURCE_ROOT", Path(__file__).resolve().parent.parent)
).resolve()
CREATE_ZIP_SCRIPT = REPO_ROOT / "cmake" / "packaging" / "CreateZipPackage.cmake"
RUNTIME_LAYOUT = REPO_ROOT / "cmake" / "packaging" / "RuntimeLayout.cmake"


@unittest.skipUnless(shutil.which("cmake"), "CMake is required for packaging regression tests")
class RuntimePluginPackageBoundaryTests(unittest.TestCase):
    def test_private_wiki_plugin_is_rejected_for_community_and_minimal(self) -> None:
        with tempfile.TemporaryDirectory(prefix="themis-private-plugin-") as temp_dir:
            root = Path(temp_dir)
            source = root / "source"
            (source / "plugins" / "themisdb_llm_wiki").mkdir(parents=True)
            (source / "plugins" / "themisdb_llm_wiki" / "CMakeLists.txt").write_text(
                "install(FILES \"${CMAKE_CURRENT_SOURCE_DIR}/plugin-artifact.txt\" "
                "DESTINATION plugins)\n",
                encoding="utf-8",
            )
            (source / "plugins" / "themisdb_llm_wiki" / "plugin-artifact.txt").write_text(
                "private plugin fixture\n",
                encoding="utf-8",
            )
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(private_plugin_fixture NONE)\n"
                f'include("{REPO_ROOT.as_posix()}/cmake/PrivatePlugins.cmake")\n'
                "set(WITH_PRIVATE_LLM_WIKI ON)\n"
                "themis_register_private_plugins(\"${CMAKE_CURRENT_SOURCE_DIR}/plugins\")\n",
                encoding="utf-8",
            )

            for edition in ("COMMUNITY", "MINIMAL"):
                result = subprocess.run(
                    [
                        "cmake",
                        "-S",
                        str(source),
                        "-B",
                        str(root / "build" / edition),
                        f"-DTHEMIS_EDITION={edition}",
                    ],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                with self.subTest(edition=edition):
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("WITH_PRIVATE_LLM_WIKI is not available", result.stderr)

            enterprise_build = root / "build" / "ENTERPRISE"
            subprocess.run(
                [
                    "cmake",
                    "-S",
                    str(source),
                    "-B",
                    str(enterprise_build),
                    "-DTHEMIS_EDITION=ENTERPRISE",
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            install_prefix = root / "install" / "ENTERPRISE"
            subprocess.run(
                [
                    "cmake",
                    "--install",
                    str(enterprise_build),
                    "--prefix",
                    str(install_prefix),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertTrue(
                (install_prefix / "plugins" / "plugin-artifact.txt").is_file()
            )

    def test_community_and_minimal_runtime_zips_exclude_wiki_source(self) -> None:
        with tempfile.TemporaryDirectory(prefix="themis-runtime-package-") as temp_dir:
            root = Path(temp_dir)
            source = root / "source"
            build = root / "build"
            release = root / "release"
            (source / "cmake" / "packaging").mkdir(parents=True)
            shutil.copy2(RUNTIME_LAYOUT, source / "cmake" / "packaging" / "RuntimeLayout.cmake")
            for name in (
                "README.md", "CHANGELOG.md", "RELEASE_STRATEGY.md", "QUICKSTART.md",
                "SETUP.md", "VERSION", "VERSIONING.md", "LICENSE",
            ):
                (source / name).write_text(f"fixture {name}\n", encoding="utf-8")

            private_source = (
                source / "plugins" / "themisdb_llm_wiki" / "private-source.cpp"
            )
            private_source.parent.mkdir(parents=True)
            private_source.write_text("// private plugin source\n", encoding="utf-8")
            public_manifest = source / "plugins" / "public_plugin" / "plugin.json"
            public_manifest.parent.mkdir(parents=True)
            public_manifest.write_text('{"name":"public_plugin"}\n', encoding="utf-8")
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(package_fixture NONE)\n"
                "include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/packaging/RuntimeLayout.cmake\")\n"
                "themis_release_runtime_dir_excludes(plugins _plugin_excludes)\n"
                "install(DIRECTORY \"${CMAKE_CURRENT_SOURCE_DIR}/plugins/\"\n"
                "  DESTINATION plugins COMPONENT runtime ${_plugin_excludes})\n",
                encoding="utf-8",
            )

            for edition, should_include_wiki in (
                ("COMMUNITY", False),
                ("MINIMAL", False),
                ("ENTERPRISE", True),
            ):
                subprocess.run(
                    [
                        "cmake",
                        "-S",
                        str(source),
                        "-B",
                        str(build),
                        f"-DTHEMIS_EDITION={edition}",
                    ],
                    check=True,
                    capture_output=True,
                    text=True,
                )

                install_prefix = root / "install" / edition
                subprocess.run(
                    [
                        "cmake",
                        "--install",
                        str(build),
                        "--prefix",
                        str(install_prefix),
                        "--component",
                        "runtime",
                    ],
                    check=True,
                    capture_output=True,
                    text=True,
                )
                installed_wiki_source = (
                    install_prefix / "plugins" / "themisdb_llm_wiki" / "private-source.cpp"
                )
                self.assertEqual(installed_wiki_source.exists(), should_include_wiki)

                package_name = f"ThemisDB-{edition}"
                subprocess.run(
                    [
                        "cmake",
                        f"-DTHEMIS_BINARY_DIR={build}",
                        f"-DTHEMIS_SOURCE_DIR={source}",
                        "-DTHEMIS_CONFIG=Release",
                        f"-DTHEMIS_EDITION={edition}",
                        f"-DTHEMIS_RELEASE_DIR={release}",
                        f"-DTHEMIS_PACKAGE_NAME={package_name}",
                        "-DTHEMIS_PACKAGE_WINDOWS=OFF",
                        "-P",
                        str(CREATE_ZIP_SCRIPT),
                    ],
                    check=True,
                    capture_output=True,
                    text=True,
                )

                with zipfile.ZipFile(release / f"{package_name}.zip") as archive:
                    members = set(archive.namelist())

                wiki_source_member = (
                    f"{package_name}/plugins/themisdb_llm_wiki/private-source.cpp"
                )
                public_manifest_member = (
                    f"{package_name}/plugins/public_plugin/plugin.json"
                )
                with self.subTest(edition=edition):
                    self.assertEqual(wiki_source_member in members, should_include_wiki)
                    self.assertIn(public_manifest_member, members)

if __name__ == "__main__":
    unittest.main()
