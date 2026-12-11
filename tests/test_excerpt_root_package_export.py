#!/usr/bin/env python3

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(
    os.environ.get("THEMIS_SOURCE_ROOT", Path(__file__).resolve().parent.parent)
).resolve()
EXCERPT_CMAKE = REPO_ROOT / "src" / "excerpt" / "CMakeLists.txt"


@unittest.skipUnless(shutil.which("cmake"), "CMake is required for Excerpt package tests")
class ExcerptRootPackageExportTests(unittest.TestCase):
    def test_root_install_exports_package_for_relocated_consumer_configuration(self) -> None:
        with tempfile.TemporaryDirectory(prefix="themis-excerpt-export-") as temp_dir:
            root = Path(temp_dir)
            source = root / "source"
            build = root / "build"
            source.mkdir()
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(excerpt_root_package_fixture LANGUAGES CXX)\n"
                "add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED GLOBAL)\n"
                f'set(THEMIS_ROOT_DIR "{REPO_ROOT.as_posix()}")\n'
                f'add_subdirectory("{EXCERPT_CMAKE.parent.as_posix()}" excerpt)\n'
                "install(DIRECTORY \"${THEMIS_ROOT_DIR}/include/excerpt/\"\n"
                "  DESTINATION include/excerpt COMPONENT development)\n"
                # Generate only the install-time target path; do not invoke a build.
                "file(GENERATE OUTPUT \"$<TARGET_FILE:themis_excerpt>\" CONTENT \"\")\n",
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "cmake",
                    "-S",
                    str(source),
                    "-B",
                    str(build),
                    "-DCMAKE_CONFIGURATION_TYPES=Release",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            install_prefix = root / "install"
            subprocess.run(
                [
                    "cmake",
                    "--install",
                    str(build),
                    "--config",
                    "Release",
                    "--component",
                    "development",
                    "--prefix",
                    str(install_prefix),
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            package_config = (
                install_prefix / "lib" / "cmake" / "ThemisExcerpt" / "ThemisExcerptConfig.cmake"
            )
            self.assertTrue(package_config.is_file())
            self.assertIn(
                "find_dependency(nlohmann_json CONFIG)",
                package_config.read_text(encoding="utf-8"),
            )
            target_export = (
                install_prefix
                / "lib"
                / "cmake"
                / "ThemisExcerpt"
                / "ThemisExcerptTargets.cmake"
            )
            self.assertTrue(target_export.is_file())
            export_text = target_export.read_text(encoding="utf-8")
            self.assertIn("ThemisExcerpt::themis_excerpt", export_text)
            self.assertIn("INTERFACE_INCLUDE_DIRECTORIES", export_text)
            self.assertIn("nlohmann_json", export_text)

            dependency_dir = install_prefix / "lib" / "cmake" / "nlohmann_json"
            dependency_dir.mkdir(parents=True)
            (dependency_dir / "nlohmann_jsonConfig.cmake").write_text(
                "if(NOT TARGET nlohmann_json::nlohmann_json)\n"
                "  add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)\n"
                "endif()\n",
                encoding="utf-8",
            )
            consumer = root / "consumer"
            consumer.mkdir()
            (consumer / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(excerpt_installed_consumer NONE)\n"
                "find_package(ThemisExcerpt CONFIG REQUIRED)\n"
                "file(TO_CMAKE_PATH \"${CMAKE_PREFIX_PATH}\" _normalized_prefix)\n"
                "get_target_property(_includes ThemisExcerpt::themis_excerpt "
                "INTERFACE_INCLUDE_DIRECTORIES)\n"
                "if(NOT _includes STREQUAL \"${_normalized_prefix}/include\")\n"
                "  message(FATAL_ERROR \"unexpected Excerpt include path: ${_includes}\")\n"
                "endif()\n"
                "get_target_property(_configs ThemisExcerpt::themis_excerpt "
                "IMPORTED_CONFIGURATIONS)\n"
                "if(NOT _configs)\n"
                "  message(FATAL_ERROR \"Excerpt package has no imported configurations\")\n"
                "endif()\n"
                "foreach(_config IN LISTS _configs)\n"
                "  get_target_property(_library ThemisExcerpt::themis_excerpt "
                "\"IMPORTED_LOCATION_${_config}\")\n"
                "  string(FIND \"${_library}\" \"${_normalized_prefix}/lib/\" _prefix_pos)\n"
                "  if(NOT _prefix_pos EQUAL 0)\n"
                "    message(FATAL_ERROR \"Excerpt library is outside the install prefix\")\n"
                "  endif()\n"
                "endforeach()\n",
                encoding="utf-8",
            )
            subprocess.run(
                [
                    "cmake",
                    "-S",
                    str(consumer),
                    "-B",
                    str(root / "consumer-build"),
                    f"-DCMAKE_PREFIX_PATH={install_prefix}",
                ],
                check=True,
                capture_output=True,
                text=True,
            )


if __name__ == "__main__":
    unittest.main()
