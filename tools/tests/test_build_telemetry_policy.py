from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
POLICY = ROOT / "tools" / "ci" / "check_build_telemetry_policy.py"


def test_all_direct_build_jobs_enable_telemetry() -> None:
    result = subprocess.run(
        [sys.executable, str(POLICY)],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
    )
    assert result.returncode == 0, result.stdout + result.stderr


def test_release_presets_default_internal_telemetry_on() -> None:
    presets = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
    release_configs = [
        preset
        for preset in presets["configurePresets"]
        if "release" in preset.get("name", "")
        and preset.get("cacheVariables")
        and preset.get("name") not in {"windows-release-production"}
    ]
    assert release_configs
    source = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    assert 'CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$"' in source
    assert "set(THEMIS_ENABLE_CYCLE_METRICS ON CACHE BOOL" in source
    assert "set(THEMIS_ENABLE_METRICS_EXPORT ON CACHE BOOL" in source


def test_telemetry_wrapper_covers_build_commands_and_cache_stats() -> None:
    installer = (
        ROOT / "tools" / "ci" / "install_build_telemetry_wrappers.py"
    ).read_text(encoding="utf-8")
    wrapper = (
        ROOT / "tools" / "ci" / "build_telemetry_wrapper.py"
    ).read_text(encoding="utf-8")
    for command in ("cmake", "ctest", "ninja", "cpack"):
        assert f'"{command}"' in installer
    assert "duration_seconds" in wrapper
    assert "cache_stats()" in wrapper
    assert "commands.jsonl" in wrapper
