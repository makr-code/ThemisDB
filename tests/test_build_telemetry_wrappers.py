import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "install_build_telemetry_wrappers",
    ROOT / "tools/ci/install_build_telemetry_wrappers.py",
)
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)


class BuildTelemetryLauncherTests(unittest.TestCase):
    def test_windows_removes_stale_ninja_without_a_detected_command(self):
        with tempfile.TemporaryDirectory() as temp:
            bin_dir = Path(temp)
            for name in ("ninja", "ninja.cmd"):
                (bin_dir / name).write_text("stale launcher")
            installer.write_launchers(
                bin_dir, {}, sys.executable,
                ROOT / "tools/ci/build_telemetry_wrapper.py", windows=True,
            )
            self.assertFalse((bin_dir / "ninja").exists())
            self.assertFalse((bin_dir / "ninja.cmd").exists())

    def test_windows_preserves_native_ninja_discovery(self):
        cmake = shutil.which("cmake")
        ninja = shutil.which("ninja")
        if not cmake or not ninja:
            self.skipTest("CMake and Ninja are required")
        with tempfile.TemporaryDirectory(prefix="telemetry test ") as temp:
            root = Path(temp)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            for name in ("ninja", "ninja.cmd"):
                (bin_dir / name).write_text("stale launcher")
            installer.write_launchers(
                bin_dir,
                {"cmake": cmake, "ninja": ninja},
                sys.executable,
                ROOT / "tools/ci/build_telemetry_wrapper.py",
                windows=True,
            )
            self.assertFalse((bin_dir / "ninja").exists())
            self.assertFalse((bin_dir / "ninja.cmd").exists())
            self.assertTrue((bin_dir / "cmake").is_file())
            self.assertTrue((bin_dir / "cmake.cmd").is_file())
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(probe NONE)\n"
            )
            result = subprocess.run(
                [cmake, "-S", str(root), "-B", str(root / "build"), "-G", "Ninja"],
                env={**os.environ, "PATH": str(bin_dir) + os.pathsep + os.environ["PATH"]},
                capture_output=True,
                text=True,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            cache = (root / "build/CMakeCache.txt").read_text()
            self.assertIn(f"CMAKE_MAKE_PROGRAM:FILEPATH={Path(ninja).as_posix()}", cache)

    def test_non_windows_still_wraps_ninja(self):
        with tempfile.TemporaryDirectory() as temp:
            bin_dir = Path(temp)
            installer.write_launchers(
                bin_dir, {"ninja": "/usr/bin/ninja"}, sys.executable,
                ROOT / "tools/ci/build_telemetry_wrapper.py", windows=False,
            )
            self.assertTrue((bin_dir / "ninja").is_file())
            self.assertFalse((bin_dir / "ninja.cmd").exists())


if __name__ == "__main__":
    unittest.main()
