from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
POLICY = ROOT / "tools" / "ci" / "check_build_telemetry_policy.py"
INSTALLER = ROOT / "tools" / "ci" / "install_build_telemetry_wrappers.py"


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"unable to load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BuildTelemetryPolicyTests(unittest.TestCase):
    def test_all_direct_build_jobs_enable_telemetry(self) -> None:
        result = subprocess.run(
            [sys.executable, str(POLICY)],
            cwd=ROOT,
            text=True,
            capture_output=True,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_policy_rejects_all_uncovered_build_command_forms(self) -> None:
        policy = load_module("build_telemetry_policy", POLICY)
        with tempfile.TemporaryDirectory() as temp_dir:
            workflows = Path(temp_dir)
            (workflows / "fixture.yml").write_text(
                """
name: fixture
jobs:
  cmake-generator:
    steps:
      - run: cmake -GNinja -S . -B build
  ctest-list:
    steps:
      - run: ctest -N
  ninja-only:
    steps:
      - run: ninja --version
  cpack-only:
    steps:
      - run: cpack -G TGZ
""",
                encoding="utf-8",
            )
            output = io.StringIO()
            with patch.object(policy, "WORKFLOWS", workflows):
                with contextlib.redirect_stdout(output):
                    result = policy.main()

        self.assertEqual(result, 1)
        for job in ("cmake-generator", "ctest-list", "ninja-only", "cpack-only"):
            self.assertIn(f"fixture.yml:{job}", output.getvalue())

    def test_release_defaults_cover_multi_config_builds(self) -> None:
        presets = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
        release_configs = [
            preset
            for preset in presets["configurePresets"]
            if "release" in preset.get("name", "")
            and preset.get("cacheVariables")
            and preset.get("name") not in {"windows-release-production"}
        ]
        self.assertTrue(release_configs)
        source = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn('CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$"', source)
        self.assertIn("CMAKE_CONFIGURATION_TYPES", source)
        self.assertIn("set(THEMIS_ENABLE_CYCLE_METRICS ON CACHE BOOL", source)
        self.assertIn("set(THEMIS_ENABLE_METRICS_EXPORT ON CACHE BOOL", source)
        self.assertIn("$<$<CONFIG:Release,RelWithDebInfo>:THEMIS_ENABLE_CYCLE_METRICS>", source)
        self.assertIn("$<$<CONFIG:Release,RelWithDebInfo>:THEMIS_ENABLE_METRICS_EXPORT>", source)

    def test_windows_launchers_support_shell_and_native_tool_lookup(self) -> None:
        installer = load_module("build_telemetry_installer", INSTALLER)
        with tempfile.TemporaryDirectory() as temp_dir:
            bin_dir = Path(temp_dir)
            installer.write_launchers(
                bin_dir,
                {
                    "cmake": r"C:\Program Files\CMake\bin\cmake.exe",
                    "ninja": r"C:\Program Files\Ninja\ninja.exe",
                },
                r"C:\Python\python.exe",
                Path(r"C:\tools\build_telemetry_wrapper.py"),
                windows=True,
            )
            batch_launcher = (bin_dir / "cmake.cmd").read_text(encoding="utf-8")
            bash_launcher = (bin_dir / "cmake").read_text(encoding="utf-8")
            self.assertFalse((bin_dir / "ninja.cmd").exists())
            self.assertFalse((bin_dir / "ninja").exists())

        self.assertIn("build_telemetry_wrapper.py", batch_launcher)
        self.assertIn("real_commands.json", batch_launcher)
        self.assertIn("exit /b %ERRORLEVEL%", batch_launcher)
        self.assertTrue(bash_launcher.startswith("#!/usr/bin/env bash\n"))
        self.assertIn('real_commands.json" "$@"', bash_launcher)

    def test_launcher_works_without_runner_environment(self) -> None:
        installer = load_module("build_telemetry_installer_sanitized", INSTALLER)
        with tempfile.TemporaryDirectory(prefix="telemetry test ") as temp_dir:
            root = Path(temp_dir)
            bin_dir = root / "themis-build-telemetry" / "bin"
            bin_dir.mkdir(parents=True)
            (bin_dir / "real_commands.json").write_text(
                json.dumps({"cmake": sys.executable}), encoding="utf-8"
            )
            installer.write_launchers(
                bin_dir, {"cmake": sys.executable}, sys.executable,
                ROOT / "tools" / "ci" / "build_telemetry_wrapper.py", windows=os.name == "nt",
            )
            env = os.environ.copy()
            env.pop("RUNNER_TEMP", None)
            env.pop("GITHUB_STEP_SUMMARY", None)
            args = ["-c", "import sys; print(sys.argv[1]); sys.exit(7)", "argument with spaces"]
            result = subprocess.run(
                [str(bin_dir / ("cmake.cmd" if os.name == "nt" else "cmake")), *args],
                cwd=root, env=env,
                text=True, capture_output=True, check=False,
            )
            self.assertEqual(result.returncode, 7, result.stderr)
            self.assertEqual(result.stdout.strip(), "argument with spaces")
            log = root / "themis-build-telemetry" / "commands.jsonl"
            record = json.loads(log.read_text(encoding="utf-8"))
            self.assertEqual(record["args"], args)
            self.assertEqual(record["exit_code"], 7)

    def test_wrapper_records_command_metrics(self) -> None:
        installer = INSTALLER.read_text(encoding="utf-8")
        wrapper = (ROOT / "tools" / "ci" / "build_telemetry_wrapper.py").read_text(
            encoding="utf-8"
        )
        for command in ("cmake", "ctest", "ninja", "cpack"):
            self.assertIn(f'"{command}"', installer)
        self.assertIn("duration_seconds", wrapper)
        self.assertIn("cache_stats()", wrapper)
        self.assertIn("commands.jsonl", wrapper)
