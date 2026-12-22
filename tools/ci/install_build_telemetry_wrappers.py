#!/usr/bin/env python3
"""Install transparent build-command wrappers for GitHub Actions jobs."""

from __future__ import annotations

import json
import os
import shutil
import sys
from pathlib import Path


COMMANDS = ("cmake", "ctest", "ninja", "cpack")


def quote(value: str) -> str:
    return value.replace("\\", "\\\\").replace('"', '\\"')


def write_launchers(
    bin_dir: Path, config: dict[str, str], python: str, script: Path, windows: bool
) -> None:
    config_path = quote(str((bin_dir / "real_commands.json").resolve()))
    if windows:
        # CMake must discover a native executable, not a shell or .cmd launcher.
        (bin_dir / "ninja").unlink(missing_ok=True)
        (bin_dir / "ninja.cmd").unlink(missing_ok=True)
    for command in config:
        if windows and command == "ninja":
            continue
        if windows:
            (bin_dir / f"{command}.cmd").write_text(
                f'@echo off\r\n"{quote(python)}" "{quote(str(script))}" '
                f'{command} "{config_path}" %*\r\nexit /b %ERRORLEVEL%\r\n',
                encoding="utf-8",
            )
        target = bin_dir / command
        target.write_text(
            "#!/usr/bin/env bash\n"
            "set -o pipefail\n"
            f'exec "{quote(python)}" "{quote(str(script))}" '
            f'{command} "{config_path}" "$@"\n',
            encoding="utf-8",
        )
        target.chmod(0o755)


def main() -> int:
    github_path = os.environ.get("GITHUB_PATH")
    runner_temp = os.environ.get("RUNNER_TEMP")
    workspace = os.environ.get("GITHUB_WORKSPACE")
    if not github_path or not runner_temp or not workspace:
        raise SystemExit("GITHUB_PATH, RUNNER_TEMP, and GITHUB_WORKSPACE are required")

    script = Path(
        os.environ.get(
            "THEMIS_BUILD_TELEMETRY_WRAPPER",
            str(Path(workspace) / "tools" / "ci" / "build_telemetry_wrapper.py"),
        )
    )
    if not script.is_file():
        raise SystemExit(f"telemetry wrapper is missing: {script}")

    bin_dir = Path(runner_temp) / "themis-build-telemetry" / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    config = {
        command: shutil.which(command)
        for command in COMMANDS
        if shutil.which(command)
    }
    missing = set(COMMANDS) - set(config)
    if missing:
        # ctest is paired with CMake; ninja is optional in consumers using another
        # generator, so only the actually available commands are wrapped.
        print(f"build telemetry: optional commands unavailable: {sorted(missing)}")

    (bin_dir / "real_commands.json").write_text(
        json.dumps(config, indent=2), encoding="utf-8"
    )

    write_launchers(bin_dir, config, sys.executable, script, os.name == "nt")

    with open(github_path, "a", encoding="utf-8") as stream:
        stream.write(f"{bin_dir}\n")
    wrapped = set(config) - ({"ninja"} if os.name == "nt" else set())
    print(f"build telemetry enabled for: {sorted(wrapped)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
