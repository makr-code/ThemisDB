import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
TEST_SOURCE_SHA = "0123456789abcdef0123456789abcdef01234567"


def workflow(name):
    return yaml.safe_load((ROOT / ".github/workflows" / name).read_text(encoding="utf-8"))


def step(name, job, step_id):
    return next(item for item in workflow(name)["jobs"][job]["steps"] if item.get("id") == step_id)


def git_bash_executable():
    bash = shutil.which("bash")
    if os.name == "nt":
        candidate = Path(os.environ.get("ProgramFiles", "")) / "Git" / "bin" / "bash.exe"
        if candidate.is_file():
            bash = str(candidate)
    if bash is None:
        raise RuntimeError("A POSIX bash executable is required for workflow regression tests")
    return bash


def write_lf(path, content):
    with path.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(content)


def native_path_from_bash(path):
    if os.name != "nt" or not str(path).startswith("/"):
        return str(path)
    result = subprocess.run(
        [git_bash_executable(), "-c", 'cygpath -w "$1"', "_", str(path)],
        capture_output=True,
        text=True,
    )
    return result.stdout.strip() if result.returncode == 0 else str(path)


def bash_path(path):
    if os.name != "nt":
        return str(path)
    result = subprocess.run(
        [git_bash_executable(), "-c", 'cygpath -u "$1"', "_", str(path)],
        capture_output=True,
        text=True,
    )
    return result.stdout.strip() if result.returncode == 0 else str(path).replace("\\", "/")


def write_mock_command(directory, name, script):
    command = directory / name
    write_lf(command, script)
    command.chmod(0o755)
    if os.name == "nt":
        if script.startswith("#!/usr/bin/env python3"):
            interpreter = sys.executable
        else:
            interpreter = git_bash_executable()
        escaped = interpreter.replace('"', '""')
        (directory / f"{name}.cmd").write_text(
            f'@echo off\r\n"{escaped}" "%~dp0{name}" %*\r\n',
            encoding="utf-8",
        )
        (directory / f"{name}.ps1").write_text(
            f'& "{escaped}" "$PSScriptRoot\\{name}" @args\r\n'
            "exit $LASTEXITCODE\r\n",
            encoding="utf-8",
        )
    return command


def run_bash(script, directory, **environment):
    if "release-policy/VERSION" in script:
        release_policy = directory / "release-policy"
        release_policy.mkdir(exist_ok=True)
        shutil.copy(ROOT / "VERSION", release_policy / "VERSION")
    output = directory / "output"
    output.write_text("")
    step_summary = directory / "step-summary"
    step_summary.write_text("")
    github_env = environment.get("GITHUB_ENV", str(directory / "github-env"))
    Path(github_env).write_text("")
    runner_tools = directory / ".workflow-test-bin"
    runner_tools.mkdir(exist_ok=True)
    python_path = sys.executable.replace("\\", "/")
    for name in ("python", "python3"):
        write_mock_command(
            runner_tools,
            name,
            f'#!/bin/sh\nexec "{python_path}" "$@"\n',
        )
    if os.name == "nt":
        write_mock_command(
            runner_tools,
            "bash",
            f'#!/bin/sh\nexec "$(cygpath -u "{git_bash_executable()}")" "$@"\n',
        )
    supplied_path = environment.pop("PATH", os.environ["PATH"])
    if os.name == "nt":
        path_entries = f"{runner_tools}{os.pathsep}{supplied_path}"
        script_prelude = (
            'if [ -n "${THEMIS_TEST_PATH_ENTRIES:-}" ]; then\n'
            '  IFS=";" read -r -a themis_test_paths <<< "$THEMIS_TEST_PATH_ENTRIES"\n'
            '  themis_test_path=""\n'
            '  for themis_path in "${themis_test_paths[@]}"; do\n'
            '    [ -n "$themis_path" ] || continue\n'
            '    themis_path="$(cygpath -u "$themis_path")"\n'
            '    themis_test_path="${themis_test_path:+${themis_test_path}:}${themis_path}"\n'
            '  done\n'
            '  export PATH="${themis_test_path}${PATH:+:${PATH}}"\n'
            'fi\n'
        )
        effective_path = None
    else:
        path_entries = None
        script_prelude = ""
        effective_path = os.pathsep.join((str(runner_tools), supplied_path))
    script_path = directory / ".workflow-test-script.sh"
    script_path.write_text(script_prelude + script, encoding="utf-8")
    process_environment = {
        key: value for key, value in os.environ.items() if key.lower() != "path"
    }
    process_environment.update({
        "GITHUB_OUTPUT": str(output),
        "GITHUB_STEP_SUMMARY": str(step_summary),
        "GITHUB_ENV": github_env,
        "GITHUB_RUN_ID": "123456789",
        "GITHUB_RUN_NUMBER": "1",
        "GITHUB_RUN_ATTEMPT": "1",
        "SOURCE_SHA": TEST_SOURCE_SHA,
        **environment,
    })
    if os.name == "nt":
        process_environment["THEMIS_TEST_PATH_ENTRIES"] = path_entries
        for key in (
            "GITHUB_WORKSPACE",
            "RUNNER_TEMP",
            "GITHUB_ENV",
            "GITHUB_OUTPUT",
            "GITHUB_STEP_SUMMARY",
        ):
            if process_environment.get(key):
                process_environment[key] = bash_path(process_environment[key])
    else:
        process_environment["PATH"] = effective_path
    result = subprocess.run(
        [git_bash_executable(), "-euo", "pipefail", str(script_path)],
        cwd=directory,
        env=process_environment,
        capture_output=True, text=True,
    )
    values = dict(
        line.split("=", 1)
        for line in output.read_text(encoding="utf-8").splitlines()
        if "=" in line
    )
    return result, values


class DeploymentWorkflowTests(unittest.TestCase):
    def test_direct_root_cmake_jobs_initialize_pinned_llama_submodule(self):
        configure_pattern = re.compile(
            r"^\s*cmake\s+(?:--preset\b|-S\s+\.(?=\s|$)|-B\s)", re.MULTILINE
        )
        init_pattern = re.compile(r"git submodule update[^\n]*--[^\n]*llama\.cpp")
        for path in (ROOT / ".github/workflows").glob("*.yml"):
            for name, job in workflow(path.name).get("jobs", {}).items():
                commands = "\n".join(str(item.get("run", "")) for item in job.get("steps", []))
                configure = configure_pattern.search(commands)
                if not configure or "THEMIS_ENABLE_LLM=OFF" in commands:
                    continue
                with self.subTest(workflow=path.name, job=name):
                    initialize = init_pattern.search(commands)
                    self.assertIsNotNone(initialize, "LLM defaults to ON: initialize its public gitlink")
                    self.assertLess(initialize.start(), configure.start())
                    self.assertNotIn("--remote", initialize.group())

    def test_benchmark_runner_installs_required_system_dependencies(self):
        steps = workflow("reusable-benchmark-runner.yml")["jobs"]["run-benchmarks"]["steps"]
        install = next(item["run"] for item in steps if item.get("name") == "Install system dependencies")
        packages = shlex.split(install.replace("\\\n", " "))
        self.assertIn("libboost-filesystem-dev", packages)
        self.assertIn("libcpp-httplib-dev", packages)
        self.assertIn("libcurl4-openssl-dev", packages)
        self.assertIn("libmimalloc-dev", packages)
        self.assertIn("libpugixml-dev", packages)
        self.assertIn("libyaml-cpp-dev", packages)

        runner = workflow("reusable-benchmark-runner.yml")["jobs"]["run-benchmarks"]
        step_names = [step.get("name") for step in runner["steps"]]
        self.assertIn("Setup sccache", step_names)
        self.assertIn("CMAKE_CXX_COMPILER_LAUNCHER", runner["steps"][
            next(
                index for index, step in enumerate(runner["steps"])
                if step.get("name") == "CMake configure"
            )
        ]["run"])
        build = next(
            step["run"] for step in runner["steps"]
            if step.get("name") == "Build selected benchmark targets"
        )
        self.assertIn("BENCHMARK_BUILD_TARGETS", build)
        self.assertIn("--target", build)
        run = next(
            step["run"] for step in runner["steps"]
            if step.get("id") == "run_benchmarks"
        )
        for executable_pattern in (
            '"bench_*"',
            '"benchmark_*"',
            '"*_bench"',
            '"llm_bench"',
        ):
            self.assertIn(executable_pattern, run)

    @unittest.skipUnless(shutil.which("cmake"), "requires CMake")
    def test_core_mimalloc_link_selects_available_target(self):
        source = (ROOT / "cmake/CMakeLists.txt").read_text(encoding="utf-8")
        block = source.split("# v1.1.0: Link mimalloc (20-40% memory boost, drop-in replacement)", 1)[1]
        block = block.split("# Phase 3: Link jemalloc", 1)[0]
        for windows, targets, expected, error in (
            (False, ("mimalloc-static", "mimalloc"), "mimalloc-static", None),
            (False, ("mimalloc",), "mimalloc", None),
            (False, (), None, "no usable mimalloc target"),
            (True, ("mimalloc-static", "mimalloc"), "mimalloc", None),
            (True, ("mimalloc-static",), None, "target 'mimalloc' is unavailable"),
        ):
            with self.subTest(windows=windows, targets=targets), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                (directory / "empty.c").write_text("int dummy;\n", encoding="utf-8")
                (directory / "CMakeLists.txt").write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    "project(MimallocLink C)\n"
                    "add_library(themis_core STATIC empty.c)\n"
                    + "".join(f"add_library({target} INTERFACE IMPORTED)\n" for target in targets)
                    + "set(THEMIS_ENABLE_MIMALLOC ON)\nset(mimalloc_FOUND TRUE)\n"
                    + f"set(WIN32 {'TRUE' if windows else 'FALSE'})\n"
                    + block
                    + '\nget_target_property(linked themis_core LINK_LIBRARIES)\n'
                    + (f'if(NOT linked STREQUAL "{expected}")\n'
                       '  message(FATAL_ERROR "Unexpected allocator target: ${linked}")\n'
                       "endif()\n" if expected else ""),
                    encoding="utf-8",
                )
                result = subprocess.run(
                    ["cmake", "-S", str(directory), "-B", str(directory / "build")],
                    capture_output=True, text=True,
                )
                if expected:
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                else:
                    self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn(error, result.stdout + result.stderr)

    @unittest.skipUnless(shutil.which("cmake"), "requires CMake")
    def test_zlib_release_library_populates_imported_link_interface(self):
        dependencies = (ROOT / "cmake/Dependencies.cmake").read_text(encoding="utf-8")
        zlib_block = dependencies.split(
            'message(STATUS "Preseed ZLIB_LIBRARY=${ZLIB_LIBRARY} ZLIB_INCLUDE_DIR=${ZLIB_INCLUDE_DIR}")',
            1,
        )[1].split("# zstd (compression codec)", 1)[0]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            (directory / "include").mkdir()
            (directory / "lib").mkdir()
            (directory / "zlib.c").write_text(
                "int themis_test_zlib_symbol(void) { return 1; }\n",
                encoding="utf-8",
            )
            (directory / "main.c").write_text(
                "extern int themis_test_zlib_symbol(void);\n"
                "int main(void) { return themis_test_zlib_symbol() != 1; }\n",
                encoding="utf-8",
            )
            (directory / "FindZLIB.cmake").write_text(
                "set(ZLIB_FOUND TRUE)\n"
                "set(ZLIB_VERSION 1.3.2)\n"
                'set(ZLIB_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")\n'
                "set(ZLIB_LIBRARY_RELEASE zlib_static)\n"
                'set(ZLIB_LIBRARY "" CACHE FILEPATH "zlib aggregate library")\n'
                "add_library(ZLIB::ZLIB INTERFACE IMPORTED)\n"
            )
            (directory / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(ZlibReleaseLink C)\n"
                "add_library(zlib_static STATIC zlib.c)\n"
                'list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}")\n'
                'message(STATUS "Preseed ZLIB_LIBRARY=${ZLIB_LIBRARY} ZLIB_INCLUDE_DIR=${ZLIB_INCLUDE_DIR}")\n'
                + zlib_block
                + '\nget_target_property(_zlib_link_libraries ZLIB::ZLIB INTERFACE_LINK_LIBRARIES)\n'
                  'if(NOT _zlib_link_libraries STREQUAL "zlib_static")\n'
                  '  message(FATAL_ERROR "Unexpected ZLIB::ZLIB link interface: ${_zlib_link_libraries}")\n'
                  "endif()\n"
                  "add_executable(zlib_consumer main.c)\n"
                  "target_link_libraries(zlib_consumer PRIVATE ZLIB::ZLIB)\n"
            )
            configure = subprocess.run(
                ["cmake", "-S", str(directory), "-B", str(directory / "build")],
                capture_output=True, text=True,
            )
            self.assertEqual(configure.returncode, 0, configure.stdout + configure.stderr)
            build = subprocess.run(
                ["cmake", "--build", str(directory / "build"), "--target", "zlib_consumer"],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            executable = next(
                (
                    path for path in (directory / "build").rglob("zlib_consumer*")
                    if path.is_file() and (
                        os.name != "nt" or path.suffix.lower() in ("", ".exe")
                    )
                ),
                None,
            )
            self.assertIsNotNone(executable)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_mainline_llm_vulkan_lanes_install_spirv_headers(self):
        for filename, job in (
            ("reusable-mainline-validation-gates.yml", "linux-ctest"),
        ):
            with self.subTest(workflow=filename, job=job):
                setup = workflow(filename)["jobs"][job]["with"]["setup_command"]
                install = re.search(
                    r"sudo apt-get install -y --no-install-recommends\s+([^;\n]+)",
                    setup.replace("\\\n", " "),
                )
                self.assertIsNotNone(install)
                self.assertIn("spirv-headers", shlex.split(install.group(1)))

    def test_mainline_uses_matrix_as_only_runtime_build_producer(self):
        jobs = workflow("build-mainline.yml")["jobs"]
        self.assertIn("step2-platform-matrix", jobs)
        self.assertNotIn("fast-compile-check", jobs)
        self.assertNotIn("build", jobs)
        self.assertEqual(jobs["validation-gates"]["needs"], "step2-platform-matrix")
        status = next(
            step for step in jobs["update-build-labels"]["steps"]
            if step.get("id") == "status"
        )
        self.assertNotIn("BUILD_RESULT", status["env"])
        self.assertNotIn("FAST_RESULT", status["env"])
        self.assertLess(
            status["run"].index('[[ "${MATRIX_RESULT}" == failure ]]'),
            status["run"].index('[[ "${CTEST_RESULT}" == failure'),
        )

    def test_release_identity_discards_only_cpack_staging(self):
        steps = workflow("reusable-cmake-build.yml")["jobs"]["build"]["steps"]
        script = next(item["run"] for item in steps
                      if item.get("name") == "Write validated release package identity")
        for unexpected in (False, True):
            with self.subTest(unexpected=unexpected), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                (directory / ".github").mkdir()
                (directory / "scripts" / "ci").mkdir(parents=True)
                (directory / "src").mkdir()
                (directory / "src" / "sample.cpp").write_text("int main() { return 0; }\n")
                (directory / "build" / "install" / "bin").mkdir(parents=True)
                (directory / "build" / "install" / "bin" / "themis.exe").write_bytes(
                    b"MZ" + b"\0" * 126
                )
                shutil.copy2(
                    ROOT / ".github/source-provenance-policy.json",
                    directory / ".github/source-provenance-policy.json",
                )
                shutil.copy2(
                    ROOT / "scripts/ci/release_provenance.py",
                    directory / "scripts/ci/release_provenance.py",
                )
                shutil.copy2(
                    ROOT / "scripts/ci/release_build_artifact.py",
                    directory / "scripts/ci/release_build_artifact.py",
                )
                subprocess.run(["git", "init", "-q", str(directory)], check=True)
                subprocess.run(["git", "-C", str(directory), "add", "."], check=True)
                subprocess.run(
                    ["git", "-C", str(directory), "-c", "user.name=Test",
                     "-c", "user.email=test@example.com", "commit", "-q",
                     "-m", "test"], check=True,
                )
                sha = subprocess.check_output(
                    ["git", "-C", str(directory), "rev-parse", "HEAD"], text=True
                ).strip()
                configuration = {
                    "source_sha": sha, "edition": "community", "build_type": "Release",
                    "platform": "linux-arm64", "architecture": "arm64", "compiler": "gcc",
                    "triplet": "arm64-linux", "profile": "release-packages-v1",
                }
                identity = {**configuration, "configuration": configuration}
                identity["config_id"] = hashlib.sha256(
                    json.dumps(configuration, sort_keys=True, separators=(",", ":")).encode()
                ).hexdigest()
                packages = directory / "packages"
                (packages / "_CPack_Packages" / "Linux").mkdir(parents=True)
                (packages / "_CPack_Packages" / "Linux" / "staging").write_text("staging")
                (packages / "themisdb.tar.gz").write_bytes(b"package")
                if unexpected:
                    (packages / "unexpected").mkdir()
                executed_script = (
                    script.replace("${{ inputs.build_directory }}", "build")
                    .replace("${{ inputs.release_platform }}", "linux-arm64")
                )
                result, _ = run_bash(
                    executed_script, directory, GITHUB_WORKSPACE=str(directory),
                    RUNNER_TEMP=str(directory), PYTHON=sys.executable,
                    THEMIS_CACHE_TOOLS_PREFIX="", RELEASE_BUILD_MANIFEST=json.dumps(identity),
                )
                self.assertEqual(result.returncode == 0, not unexpected, result.stderr)
                self.assertFalse((packages / "_CPack_Packages").exists())
                self.assertTrue((packages / "themisdb.tar.gz").is_file())
                if unexpected:
                    self.assertIn("non-regular file", result.stderr)
                    self.assertTrue((packages / "unexpected").is_dir())
                else:
                    manifest = json.loads((packages / "release-build-manifest.json").read_text())
                    self.assertEqual([item["name"] for item in manifest["packages"]],
                                     ["themisdb.tar.gz"])

    def test_linux_bootstrap_retries_only_http_server_errors_and_fails_closed(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), BUILD_MATRIX="all", OS_SELECTOR="all",
                ARCH_SELECTOR="all", EDITION="community", BUILD_TYPE="Release",
                PACKAGING="auto", DISTRIBUTION="all", RUN_NUMBER="123",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        entries = json.loads(values["matrix"])["include"]
        cases = [
            ([], 1, [], 0),
            (["curl: (22) The requested URL returned error: 502"], 2, ["5"], 0),
            (["curl: (22) The requested URL returned error: 503"], 2, ["5"], 0),
            (["curl: (22) The requested URL returned error: 504"] * 2, 3, ["5", "10"], 0),
            (["curl: (22) The requested URL returned error: 504"] * 3, 3, ["5", "10"], 37),
            (["curl: (22) The requested URL returned error: 404"], 1, [], 37),
            (["curl: (60) SSL peer certificate cannot be authenticated"], 1, [], 37),
            (["vcpkg bootstrap failed: missing compiler"], 1, [], 37),
            (["curl: (22) The requested URL returned error: 504", "checksum mismatch"],
             2, ["5"], 37),
        ]
        for entry in entries:
            if not entry["id"].startswith("linux"):
                continue
            for errors, attempts, waits, status in cases:
                with self.subTest(lane=entry["id"], errors=errors), \
                        tempfile.TemporaryDirectory(prefix="bootstrap space ") as temp:
                    directory = Path(temp)
                    tools = directory / "tools"
                    tools.mkdir()
                    for name in ["git", "sudo"]:
                        write_mock_command(tools, name, "#!/bin/sh\nexit 0\n")
                    write_mock_command(
                        tools,
                        "sleep",
                        '#!/bin/sh\nprintf "%s\\n" "$1" >> "$WAIT_LOG"\n',
                    )
                    toolchain = directory / "vcpkg/scripts/buildsystems/vcpkg.cmake"
                    toolchain.parent.mkdir(parents=True)
                    toolchain.touch()
                    thrift_port = directory / "vcpkg/ports/thrift/portfile.cmake"
                    thrift_port.parent.mkdir(parents=True)
                    thrift_port.write_text(
                        'URLS "https://archive.apache.org/dist/thrift/${VERSION}/'
                        'thrift-${VERSION}.tar.gz"\n'
                    )
                    make_common = directory / "vcpkg/ports/vcpkg-make/vcpkg_make_common.cmake"
                    make_common.parent.mkdir(parents=True)
                    make_common.write_text(
                        'function(check_filter filter)\n'
                        '    cmake_parse_arguments(PARSE_ARGV 0 arg "" "EXCLUDE_FILTER" "")\n'
                        '    set(opts "--prefix=/installed" "--disable-shared")\n'
                        '    if(NOT arg_EXCLUDE_FILTER STREQUAL "")\n'
                        '        list(FILTER opts EXCLUDE REGEX "${arg_EXCLUDE_FILTER}")\n'
                        '    endif()\n'
                        '    set(result "${opts}" PARENT_SCOPE)\n'
                        'endfunction()\n'
                    )
                    github_env = directory / "github-env"
                    github_env.touch()
                    bootstrap = directory / "vcpkg/bootstrap-vcpkg.sh"
                    write_lf(bootstrap,
                        '#!/bin/bash\nset -euo pipefail\n'
                        '[ "$#" -eq 1 ] && [ "$1" = "-disableMetrics" ] || exit 42\n'
                        'attempt=0\n'
                        '[ ! -f "$ATTEMPT_LOG" ] || read -r attempt < "$ATTEMPT_LOG"\n'
                        'attempt=$((attempt + 1))\n'
                        'printf "%s\\n" "$attempt" > "$ATTEMPT_LOG"\n'
                        'if [ "$attempt" -le "$FAILURES" ]; then\n'
                        '  sed -n "${attempt}p" "$ERROR_LOG" >&2\n'
                        '  exit 37\n'
                        'fi\n'
                    )
                    bootstrap.chmod(0o755)
                    downloader = directory / "scripts/download-tinyllama-hf.sh"
                    downloader.parent.mkdir()
                    write_lf(downloader, 'touch "model-step-ran"\n')
                    error_log = directory / "errors"
                    error_log.write_text("\n".join(errors) + "\n")
                    attempt_log = directory / "attempts"
                    wait_log = directory / "waits"
                    result, _ = run_bash(
                        entry["setup_command"], directory,
                        PATH=f"{tools}{os.pathsep}{os.environ['PATH']}",
                        GITHUB_WORKSPACE=str(directory), RUNNER_TEMP=str(directory),
                        GITHUB_ENV=str(github_env),
                        FAILURES=str(len(errors)), ERROR_LOG=str(error_log),
                        ATTEMPT_LOG=str(attempt_log), WAIT_LOG=str(wait_log),
                    )
                    self.assertEqual(result.returncode, status, result.stderr)
                    self.assertIn("https://dlcdn.apache.org/thrift/", thrift_port.read_text())
                    self.assertNotIn("https://archive.apache.org/dist/thrift/", thrift_port.read_text())
                    overlay = directory / "vcpkg-make-overlay/vcpkg-make/vcpkg_make_common.cmake"
                    overlay_line = next(
                        line for line in github_env.read_text(encoding="utf-8").splitlines()
                        if line.startswith("VCPKG_OVERLAY_PORTS=")
                    )
                    self.assertEqual(
                        Path(native_path_from_bash(overlay_line.split("=", 1)[1])),
                        overlay.parent.parent,
                    )
                    self.assertIn('if(NOT arg_EXCLUDE_FILTER STREQUAL "")', make_common.read_text())
                    self.assertIn('if(DEFINED arg_EXCLUDE_FILTER AND NOT arg_EXCLUDE_FILTER STREQUAL "")',
                                  overlay.read_text())
                    if not errors:
                        check = directory / "check-filter.cmake"
                        check.write_text(
                            f'include("{overlay.as_posix()}")\n'
                            'check_filter(EXCLUDE_FILTER "")\n'
                            'if(NOT result STREQUAL "--prefix=/installed;--disable-shared")\n'
                            '  message(FATAL_ERROR "empty filter removed defaults: ${result}")\n'
                            'endif()\n'
                            'check_filter(EXCLUDE_FILTER "^--disable")\n'
                            'if(NOT result STREQUAL "--prefix=/installed")\n'
                            '  message(FATAL_ERROR "nonempty filter did not apply: ${result}")\n'
                            'endif()\n'
                        )
                        cmake = subprocess.run(
                            ["cmake", "-Wno-dev", "-P", str(check)],
                            capture_output=True, text=True,
                        )
                        self.assertEqual(cmake.returncode, 0, cmake.stderr)
                    self.assertEqual(int(attempt_log.read_text()), attempts)
                    self.assertEqual(wait_log.read_text().splitlines() if wait_log.exists() else [], waits)
                    self.assertEqual((directory / "model-step-ran").exists(), status == 0)
                    self.assertEqual(result.stdout.count("::warning::Transient vcpkg bootstrap"), len(waits))
                    for attempt, error in enumerate(errors[:attempts], 1):
                        bootstrap_log = directory / f"vcpkg-bootstrap-{attempt}.log"
                        self.assertTrue(bootstrap_log.is_file())
                        self.assertIn(error, bootstrap_log.read_text())

    def run_configure_recovery(self, directory, arch="X64", runner_os="Windows",
                               message="error: Download timed out.", retry_status=0,
                               initial_status=23, attempts=None):
        script = step("reusable-cmake-build.yml", "build", "configure")["run"]
        script = script.replace("${{ steps.resolve_mode.outputs.resolved_build_dir }}", "build")
        attempts = attempts or [(message, initial_status), ("", retry_status)]
        (directory / "messages").write_text("\n".join(item[0] for item in attempts) + "\n")
        (directory / "statuses").write_text("\n".join(str(item[1]) for item in attempts) + "\n")
        tools = directory / "configure-tools"
        tools.mkdir()
        sleep = tools / "sleep"
        write_lf(sleep, '#!/bin/sh\nprintf "%s\\n" "$1" >> "$WAIT_LOG"\n')
        sleep.chmod(0o755)
        command = (
            'attempt=0\n'
            '[ ! -f configure-attempted ] || read -r attempt < configure-attempted\n'
            'attempt=$((attempt + 1))\n'
            'printf "%s\\n" "$attempt" > configure-attempted\n'
            'if [ "$attempt" -gt 1 ]; then\n'
            '  echo retried >> configure-retries\n'
            'fi\n'
            'sed -n "${attempt}p" messages\n'
            'status=$(sed -n "${attempt}p" statuses)\n'
            'exit "${status:-99}"\n'
        )
        return run_bash(
            script, directory, WORKING_DIRECTORY=str(directory),
            RUNNER_TEMP=str(directory), RUNNER_ARCH=arch, RUNNER_OS=runner_os,
            CONFIGURE_COMMAND=command, PATH=f"{tools}{os.pathsep}{os.environ['PATH']}",
            WAIT_LOG=str(directory / "waits"),
        )[0]

    def test_configure_retries_download_timeouts_on_all_release_platforms(self):
        for arch, runner_os in [
            ("X64", "Windows"), ("X64", "Linux"),
            ("ARM64", "Linux"), ("ARM64", "macOS"),
        ]:
            with self.subTest(arch=arch, runner_os=runner_os), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                result = self.run_configure_recovery(directory, arch, runner_os)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual((directory / "configure-retries").read_text(), "retried\n")
                self.assertIn("retrying in 10s", result.stdout)
                self.assertEqual((directory / "waits").read_text(), "10\n")
                self.assertIn(
                    "Download timed out",
                    (directory / "cmake-build-configure-output.log").read_text(),
                )

    def test_configure_timeout_retry_is_bounded_and_preserves_final_failure(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            result = self.run_configure_recovery(
                directory, attempts=[("Download timed out", 37)] * 4,
            )
            self.assertEqual(result.returncode, 37, result.stderr)
            self.assertEqual((directory / "configure-retries").read_text(), "retried\n" * 3)
            self.assertEqual((directory / "waits").read_text().splitlines(), ["10", "30", "60"])

    def test_configure_backoff_stops_on_recovery_or_nontransient_failure(self):
        error = "error: curl operation failed with response code 504."
        for last_message, last_status in [("", 0), ("CMake Error: invalid configuration", 37)]:
            with self.subTest(last_status=last_status), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                result = self.run_configure_recovery(
                    directory, attempts=[(error, 23), (error, 23), (last_message, last_status)],
                )
                self.assertEqual(result.returncode, last_status, result.stderr)
                self.assertEqual((directory / "configure-retries").read_text(), "retried\n" * 2)
                self.assertEqual((directory / "waits").read_text().splitlines(), ["10", "30"])

    def test_configure_retries_vcpkg_ssl_connect_error_once(self):
        message = "error: curl operation failed with error code 35 (SSL connect error)."
        for arch, runner_os, retry_status in [
            ("X64", "Linux", 0), ("X64", "Windows", 37), ("ARM64", "macOS", 0),
        ]:
            with self.subTest(arch=arch, runner_os=runner_os), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                result = self.run_configure_recovery(
                    directory, arch, runner_os, message=message, retry_status=retry_status,
                )
                self.assertEqual(result.returncode, retry_status, result.stderr)
                self.assertEqual((directory / "configure-retries").read_text(), "retried\n")
                self.assertIn(message, (directory / "cmake-build-configure-output.log").read_text())

    def test_configure_retries_vcpkg_http_server_errors_once(self):
        for response_code in (502, 503, 504):
            message = f"error: curl operation failed with response code {response_code}."
            with self.subTest(response_code=response_code), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                result = self.run_configure_recovery(directory, message=message)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual((directory / "configure-retries").read_text(), "retried\n")
                self.assertIn(message, (directory / "cmake-build-configure-output.log").read_text())

    def test_configure_does_not_retry_success_or_unrelated_windows_failures(self):
        for initial_status, message in [
            (0, "Download timed out"),
            (0, "error: curl operation failed with error code 35 (SSL connect error)."),
            (23, "CMake Error: invalid configuration"),
            (23, "error: curl operation failed with error code 60 (SSL peer certificate cannot be authenticated)."),
            (23, "error: curl operation failed with response code 404."),
            (23, "error: building arrow:x64-windows failed with: BUILD_FAILED"),
        ]:
            with self.subTest(status=initial_status, message=message), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                result = self.run_configure_recovery(
                    directory, message=message, initial_status=initial_status,
                )
                self.assertEqual(result.returncode, initial_status, result.stderr)
                self.assertFalse((directory / "configure-retries").exists())

    def test_configure_retains_arm64_vcpkg_build_failure_recovery(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            result = self.run_configure_recovery(
                directory, arch="ARM64", runner_os="Linux",
                message="error: building arrow:arm64-linux failed with: BUILD_FAILED",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual((directory / "configure-retries").read_text(), "retried\n")

    def test_all_release_lanes_stop_on_build_failure_before_packaging(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), BUILD_MATRIX="all", OS_SELECTOR="all",
                ARCH_SELECTOR="all", EDITION="community", BUILD_TYPE="Release",
                PACKAGING="auto", DISTRIBUTION="all", RUN_NUMBER="123",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        entries = json.loads(values["matrix"])["include"]
        self.assertEqual(
            {entry["id"] for entry in entries},
            {"linux-amd64", "linux-arm64", "windows-amd64", "macos-arm64"},
        )
        for entry in entries:
            with self.subTest(lane=entry["id"]):
                self.assertFalse(entry.get("build_continue_on_error", False))
                self.assertFalse(entry["validation_continue_on_error"])
                self.assertIn("validate_runtime_payload.py", entry["validation_command"])

        caller = workflow("release-build-matrix.yml")["jobs"]["release-platform-matrix"]
        self.assertEqual(caller["uses"], "./.github/workflows/reusable-cmake-build.yml")
        self.assertEqual(
            caller["with"]["build_continue_on_error"],
            "${{ matrix.build_continue_on_error || false }}",
        )

    def test_windows_release_requires_successful_wix_msi(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), BUILD_MATRIX="all", OS_SELECTOR="windows",
                ARCH_SELECTOR="amd64", EDITION="community", BUILD_TYPE="Release",
                PACKAGING="auto", DISTRIBUTION="all", RUN_NUMBER="123",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        windows = json.loads(values["matrix"])["include"][0]
        package_command = windows["package_command"]
        self.assertIn("command -v candle", package_command)
        self.assertIn("command -v light", package_command)
        self.assertIn('echo "::error::CPack WiX generator failed."', package_command)
        self.assertIn("Selected WiX generator did not produce an MSI package", package_command)
        with tempfile.TemporaryDirectory(prefix="wix regression ") as temp:
            directory = Path(temp)
            tools = directory / "tools"
            tools.mkdir()
            build = directory / "build-msvc-windows-release"
            (build / "proto_generated").mkdir(parents=True)
            (build / "CMakeCache.txt").write_text(
                "THEMIS_ENABLE_GRPC:BOOL=ON\nTHEMIS_REQUIRE_SHARD_GRPC:BOOL=ON\n",
                encoding="utf-8",
            )
            (build / "proto_generated" / "shard_rpc.grpc.pb.h").write_text(
                "generated\n",
                encoding="utf-8",
            )
            for name in ("cmake", "candle", "light", "python3"):
                tool = tools / name
                write_lf(tool, "#!/bin/bash\nexit 0\n")
                tool.chmod(0o755)
            cpack = tools / "cpack"
            write_lf(
                cpack,
                '#!/bin/bash\nprintf "%s\\n" "$@" > cpack-args.txt\nexit 42\n',
            )
            cpack.chmod(0o755)
            result, _ = run_bash(
                package_command,
                directory,
                PATH=f"{tools}{os.pathsep}{os.environ['PATH']}",
                GITHUB_WORKSPACE=str(directory),
                PACKAGE_GENERATORS="WIX",
            )
            self.assertIn(
                "CPACK_COMPONENTS_ALL=runtime;tools;models;documentation",
                (directory / "cpack-args.txt").read_text().splitlines(),
            )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("CPack WiX generator failed.", result.stdout)

        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertRegex(
            cmake,
            r"set\(CPACK_COMPONENTS_ALL\s+runtime\s+tools\s+models\s+documentation\s*\)",
        )
        msi = (ROOT / "cmake/packaging/PackageMsi.cmake").read_text(encoding="utf-8")
        self.assertRegex(
            msi,
            r"set\(_themis_msi_components\s+runtime\s+tools\s+models\s+documentation\s*\)",
        )
        for packaging_file in (
            ROOT / "cmake/packaging/PackageZip.cmake",
            ROOT / "cmake/packaging/PackageMsi.cmake",
        ):
            with self.subTest(packaging_file=packaging_file.name):
                package = packaging_file.read_text(encoding="utf-8")
                target = "package-zip" if packaging_file.name == "PackageZip.cmake" else "package-msi"
                self.assertRegex(
                    package,
                    rf"if\(TARGET docs_database\)[\s\S]*?add_dependencies\({target}\s+docs_database\)",
                )
        docs_install = cmake.split("if(_themis_docs_db_mode STREQUAL \"BUILD\")", 1)[1].split(
            "elseif(_themis_docs_db_mode STREQUAL \"PREBUILT\")", 1
        )[0]
        self.assertNotRegex(
            docs_install,
            r"COMPONENT documentation\s+OPTIONAL",
        )

    def test_invalid_release_matrix_selectors_fail_before_lane_planning(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        common_environment = {
            "BUILD_MATRIX": "all",
            "OS_SELECTOR": "all",
            "ARCH_SELECTOR": "all",
            "EDITION": "community",
            "BUILD_TYPE": "Release",
            "PACKAGING": "auto",
            "DISTRIBUTION": "all",
            "RUN_NUMBER": "123",
        }
        cases = [
            ("BUILD_MATRIX", "unknown-only", "Unsupported build matrix selector"),
            ("OS_SELECTOR", "plan9", "Unsupported OS selector"),
            ("ARCH_SELECTOR", "riscv64", "Unsupported architecture selector"),
        ]

        for key, invalid_value, expected_error in cases:
            with self.subTest(selector=key), tempfile.TemporaryDirectory() as temp:
                environment = {**common_environment, key: invalid_value}
                result, values = run_bash(script, Path(temp), **environment)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(expected_error, result.stderr)
                self.assertNotIn("matrix=", values)

    def test_release_matrix_presets_respect_platform_filters(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        common_environment = {
            "OS_SELECTOR": "windows",
            "ARCH_SELECTOR": "all",
            "EDITION": "community",
            "BUILD_TYPE": "Release",
            "PACKAGING": "auto",
            "DISTRIBUTION": "all",
            "RUN_NUMBER": "123",
        }
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), **{**common_environment, "BUILD_MATRIX": "community-only"}
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        entries = json.loads(values["matrix"])["include"]
        self.assertEqual({entry["id"] for entry in entries}, {"windows-amd64"})

    def test_conflicting_release_matrix_presets_fail_with_selector_context(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        environment = {
            "BUILD_MATRIX": "linux-amd64-only",
            "OS_SELECTOR": "windows",
            "ARCH_SELECTOR": "all",
            "EDITION": "community",
            "BUILD_TYPE": "Release",
            "PACKAGING": "auto",
            "DISTRIBUTION": "all",
            "RUN_NUMBER": "123",
        }
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(script, Path(temp), **environment)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(
            "Release matrix selected no platforms for build_matrix=linux-amd64-only, "
            "os=windows, architecture=all",
            result.stderr,
        )
        self.assertNotIn("matrix=", values)

    def test_reusable_build_preserves_diagnostics_and_packages_after_non_cancelled_failure(self):
        steps = workflow("reusable-cmake-build.yml")["jobs"]["build"]["steps"]
        diagnostics = next(item for item in steps if item["name"] == "Upload artifacts")
        packages = next(item for item in steps if item["name"] == "Upload secondary artifacts")
        self.assertEqual(
            diagnostics["if"],
            "${{ always() && !cancelled() && inputs.artifact_name != '' && inputs.artifact_paths != '' }}",
        )
        self.assertIn("always()", packages["if"])
        self.assertIn("!cancelled()", packages["if"])
        self.assertEqual(
            diagnostics["with"]["if-no-files-found"],
            "${{ inputs.ctest_junit_path != '' && 'error' || 'ignore' }}",
        )

    def test_macos_release_uses_matching_llvm_compiler_headers_and_runtime(self):
        script = step("release-build-matrix.yml", "prepare-release-matrix", "plan")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            result, values = run_bash(
                script, directory, BUILD_MATRIX="os", OS_SELECTOR="all",
                ARCH_SELECTOR="all", EDITION="community", BUILD_TYPE="Release",
                PACKAGING="auto", DISTRIBUTION="all", RUN_NUMBER="123",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            entries = json.loads(values["matrix"])["include"]
            macos = next(item for item in entries if item["id"] == "macos-arm64")
            self.assertEqual(macos["runs_on"], "macos-14")
            self.assertEqual(macos["compiler"], "homebrew-llvm")
            setup = macos["setup_command"]
            self.assertIn("\nbrew install llvm\n", setup)
            self.assertIn('LLVM_PREFIX="$(brew --prefix llvm)"', setup)
            for setting in [
                "CC=${LLVM_PREFIX}/bin/clang",
                "CXX=${LLVM_PREFIX}/bin/clang++",
                "CXXFLAGS=-nostdinc++ -isystem ${LLVM_PREFIX}/include/c++/v1",
                "LDFLAGS=-L${LLVM_PREFIX}/lib/c++ -Wl,-rpath,${LLVM_PREFIX}/lib/c++",
            ]:
                self.assertIn(f'echo "{setting}"', setup)
            self.assertIn('} >> "$GITHUB_ENV"', setup)
            self.assertLess(setup.index("brew install llvm"), setup.index('LLVM_PREFIX='))
            for entry in entries:
                if entry["id"] != "macos-arm64":
                    self.assertNotIn("brew install llvm", entry["setup_command"])
                    self.assertNotEqual(entry["compiler"], "homebrew-llvm")

    def make_source(self, directory, release_type="stable"):
        scripts = directory / ".github/scripts"
        scripts.mkdir(parents=True)
        shutil.copy(ROOT / ".github/scripts/version-release-type-manager.sh", scripts)
        (directory / "VERSION").write_text("2.4.0\n")
        (directory / "RELEASE_TYPE").write_text(f"{release_type}\n")
        for arguments in [
            ["init", "-q"], ["config", "user.name", "Test"],
            ["config", "user.email", "test@example.invalid"], ["add", "."],
            ["commit", "-qm", "release"], ["tag", "v2.4.0"],
            ["tag", "minimal-v2.4.0"], ["tag", "v2.4.0-beta1"],
        ]:
            subprocess.run(["git", *arguments], cwd=directory, check=True, capture_output=True)
        sha = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=directory, text=True).strip()
        (directory / "VERSION").write_text("9.9.9\n")
        subprocess.run(["git", "commit", "-qam", "newer branch"], cwd=directory, check=True, capture_output=True)
        return sha

    def test_docker_explicit_tag_resolves_tag_commit_not_workflow_commit(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        for event in ["workflow_dispatch", "issue_comment"]:
            for tag, edition in [("v2.4.0", "COMMUNITY"), ("2.4.0", "COMMUNITY"),
                                 ("minimal-v2.4.0", "MINIMAL"), ("v2.4.0-beta1", "COMMUNITY")]:
                with self.subTest(event=event, tag=tag), tempfile.TemporaryDirectory() as temp:
                    directory = Path(temp)
                    sha = self.make_source(directory)
                    event_file = directory / "event.json"
                    event_file.write_text("{}")
                    result, values = run_bash(
                        script, directory, EVENT_NAME=event, GIT_REF="refs/heads/develop",
                        TAG_INPUT=tag, PUSH_INPUT="true", GITHUB_EVENT_PATH=str(event_file),
                    )
                    self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                    self.assertEqual(values["source_sha"], sha)
                    self.assertEqual(values["edition"], edition)
                    self.assertEqual(values["version"], "v2.4.0" if tag == "2.4.0" else tag)
                    self.assertEqual(values["release_type"], "beta" if "beta" in tag else "stable")
                    self.assertEqual((directory / "VERSION").read_text().strip(), "2.4.0")

    def test_docker_tag_checkout_does_not_require_version_manager_in_tag(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            (directory / "VERSION").write_text("2.4.0\n")
            (directory / "RELEASE_TYPE").write_text("stable\n")
            for arguments in [
                ["init", "-q"], ["config", "user.name", "Test"],
                ["config", "user.email", "test@example.invalid"], ["add", "VERSION", "RELEASE_TYPE"],
                ["commit", "-qm", "historical release"], ["tag", "v2.4.0"],
            ]:
                subprocess.run(["git", *arguments], cwd=directory, check=True, capture_output=True)

            scripts = directory / ".github/scripts"
            scripts.mkdir(parents=True)
            shutil.copy(ROOT / ".github/scripts/version-release-type-manager.sh", scripts)
            subprocess.run(["git", "add", "."], cwd=directory, check=True, capture_output=True)
            subprocess.run(
                ["git", "commit", "-qm", "add version manager"], cwd=directory, check=True, capture_output=True
            )

            result, values = run_bash(
                step("release-docker-image.yml", "prepare-release-context", "version")["run"],
                directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.0", PUSH_INPUT="true", GITHUB_EVENT_PATH="/dev/null",
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertEqual(values["version"], "v2.4.0")
            self.assertEqual(values["source_sha"], subprocess.check_output(
                ["git", "rev-parse", "v2.4.0^{commit}"], cwd=directory, text=True
            ).strip())

    def test_docker_publication_stages_missing_tags_but_rejects_invalid_or_private_tags(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        for tag in ["", "v2.4.99"]:
            with self.subTest(tag=tag), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                self.make_source(directory)
                source_sha = subprocess.check_output(
                    ["git", "rev-parse", "HEAD"], cwd=directory, text=True
                ).strip()
                result, values = run_bash(
                    script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                    TAG_INPUT=tag, PUSH_INPUT="true", GITHUB_EVENT_PATH="/dev/null",
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(values["source_sha"], source_sha)
                self.assertEqual(values["tag_exists"], "false")
                self.assertEqual(values["requires_source_preflight"], "true")
        for tag in ["develop", "enterprise-v2.4.0"]:
            with self.subTest(tag=tag), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                self.make_source(directory)
                result, _ = run_bash(
                    script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                    TAG_INPUT=tag, PUSH_INPUT="true", GITHUB_EVENT_PATH="/dev/null",
                )
                self.assertNotEqual(result.returncode, 0)

    def test_docker_publication_explains_missing_release_tag(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory)
            source_sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            result, values = run_bash(
                step("release-docker-image.yml", "prepare-release-context", "version")["run"],
                directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.99", PUSH_INPUT="true", GITHUB_EVENT_PATH="/dev/null",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(values["source_sha"], source_sha)
            self.assertEqual(values["tag_exists"], "false")
            self.assertEqual(values["tag_creation_needed"], "true")
            self.assertIn("Release tag 'v2.4.99' does not exist", result.stdout)

    def test_docker_dry_run_can_use_workflow_source_without_release_tag(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory)
            sha = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=directory, text=True).strip()
            result, values = run_bash(
                step("release-docker-image.yml", "prepare-release-context", "version")["run"],
                directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="", PUSH_INPUT="true", DRY_RUN="true", GITHUB_EVENT_PATH="/dev/null",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(values["version"], "v9.9.9")
            self.assertEqual(values["source_sha"], sha)

    def test_docker_dry_run_can_build_workflow_source_for_existing_release_tag(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            tagged_sha = self.make_source(directory)
            workflow_sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            result, values = run_bash(
                script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.0", PUSH_INPUT="true", DRY_RUN="true",
                BUILD_FROM_WORKFLOW_SOURCE="true", GITHUB_EVENT_PATH="/dev/null",
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertEqual(values["version"], "v2.4.0")
            self.assertEqual(values["source_sha"], workflow_sha)
            self.assertNotEqual(values["source_sha"], tagged_sha)
            self.assertEqual(
                subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=directory, text=True).strip(),
                workflow_sha,
            )
            self.assertIn("dry-run only", result.stdout)

    def test_dockerhub_overwrite_builds_workflow_source_for_existing_release(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            tagged_sha = self.make_source(directory)
            workflow_sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            result, values = run_bash(
                script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.0", PUSH_INPUT="true", DRY_RUN="false",
                BUILD_FROM_WORKFLOW_SOURCE="false", OVERWRITE_DOCKERHUB_IMAGE="true",
                OVERWRITE_DOCKERHUB_REASON="replace defective tag",
                REGISTRY="docker.io", OVERRIDE_SOURCE_PREFLIGHT="false",
                GITHUB_EVENT_PATH="/dev/null",
            )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(values["version"], "v2.4.0")
        self.assertEqual(values["source_sha"], workflow_sha)
        self.assertNotEqual(values["source_sha"], tagged_sha)
        self.assertIn("Docker Hub overwrite enabled", result.stdout)

    def test_dockerhub_overwrite_with_both_registry_is_scoped_to_dockerhub(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory)
            result, values = run_bash(
                script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.0", PUSH_INPUT="true", DRY_RUN="false",
                BUILD_FROM_WORKFLOW_SOURCE="false", OVERWRITE_DOCKERHUB_IMAGE="true",
                OVERWRITE_DOCKERHUB_REASON="replace defective tag",
                REGISTRY="both", OVERRIDE_SOURCE_PREFLIGHT="false",
                GITHUB_EVENT_PATH="/dev/null",
            )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(values["registry"], "docker.io")
        self.assertIn("limiting publication to Docker Hub", result.stdout)

    def test_dockerhub_overwrite_without_tag_uses_canonical_version(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        for release_type in ("stable", "alpha", "beta", "rc", "nightly"):
            for dry_run in ("true", "false"):
                with self.subTest(release_type=release_type, dry_run=dry_run), tempfile.TemporaryDirectory() as temp:
                    directory = Path(temp)
                    self.make_source(directory, release_type=release_type)
                    sha = subprocess.check_output(
                        ["git", "rev-parse", "HEAD"], cwd=directory, text=True
                    ).strip()
                    result, values = run_bash(
                        script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                        TAG_INPUT="", PUSH_INPUT="true", DRY_RUN=dry_run,
                        BUILD_FROM_WORKFLOW_SOURCE="false", OVERWRITE_DOCKERHUB_IMAGE="true",
                        OVERWRITE_DOCKERHUB_REASON="replace defective tag",
                        REGISTRY="both", OVERRIDE_SOURCE_PREFLIGHT="false",
                        GITHUB_EVENT_PATH="/dev/null", GITHUB_RUN_NUMBER="123",
                    )
                    self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                    if release_type == "nightly":
                        self.assertRegex(values["version"], r"^v9\.9\.9-nightly\.\d{8}\.123$")
                    else:
                        suffix = "" if release_type == "stable" else f"-{release_type}"
                        self.assertEqual(values["version"], f"v9.9.9{suffix}")
                    self.assertEqual(values["release_type"], release_type)
                    self.assertEqual(values["source_sha"], sha)
                    self.assertEqual(values["source_is_tag"], "false")
                    self.assertEqual(values["registry"], "docker.io")

    def test_dockerhub_overwrite_requires_explicit_safe_dispatch_settings(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        cases = [
            {"EVENT_NAME": "workflow_call"},
            {"PUSH_INPUT": "false"},
            {"REGISTRY": "ghcr.io"},
            {"BUILD_FROM_WORKFLOW_SOURCE": "true"},
            {"OVERRIDE_SOURCE_PREFLIGHT": "true"},
            {"OVERWRITE_DOCKERHUB_REASON": ""},
        ]
        for overrides in cases:
            with self.subTest(overrides=overrides), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                self.make_source(directory)
                environment = {
                    "EVENT_NAME": "workflow_dispatch",
                    "GIT_REF": "refs/heads/develop",
                    "TAG_INPUT": "v2.4.0",
                    "PUSH_INPUT": "true",
                    "DRY_RUN": "false",
                    "BUILD_FROM_WORKFLOW_SOURCE": "false",
                    "OVERWRITE_DOCKERHUB_IMAGE": "true",
                    "OVERWRITE_DOCKERHUB_REASON": "replace defective tag",
                    "REGISTRY": "docker.io",
                    "OVERRIDE_SOURCE_PREFLIGHT": "false",
                    "GITHUB_EVENT_PATH": "/dev/null",
                    **overrides,
                }
                result, _ = run_bash(script, directory, **environment)
                self.assertNotEqual(result.returncode, 0)

    def test_dockerhub_overwrite_dry_run_uses_workflow_source_without_publishing(self):
        version_script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        policy_script = step("release-docker-image.yml", "prepare-release-context", "push-policy")["run"]
        for dry_run in ("true", "True"):
            with self.subTest(dry_run=dry_run), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                tagged_sha = self.make_source(directory)
                workflow_sha = subprocess.check_output(
                    ["git", "rev-parse", "HEAD"], cwd=directory, text=True
                ).strip()
                result, version = run_bash(
                    version_script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                    TAG_INPUT="v2.4.0-alpha", PUSH_INPUT="true", DRY_RUN=dry_run,
                    BUILD_FROM_WORKFLOW_SOURCE="false", OVERWRITE_DOCKERHUB_IMAGE="true",
                    OVERWRITE_DOCKERHUB_REASON="replace defective tag",
                    REGISTRY="both", OVERRIDE_SOURCE_PREFLIGHT="false", GITHUB_EVENT_PATH="/dev/null",
                )
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertEqual(version["source_sha"], workflow_sha)
                self.assertNotEqual(version["source_sha"], tagged_sha)
                self.assertEqual(version["registry"], "docker.io")
                self.assertIn("dry-run only", result.stdout)
                result, policy = run_bash(
                    policy_script, directory, PUSH_REQUESTED="true", DRY_RUN=dry_run,
                    BUILD_FROM_WORKFLOW_SOURCE="false", OVERWRITE_DOCKERHUB_IMAGE="true",
                    TAG_NAME=version["version"], REGISTRY=version["registry"],
                    INCLUDE_TINYLLAMA="true", LLM_MODEL="tinyllama", LLM_MODEL_URL="",
                    LLM_MODEL_FILE="", FORCE_DOWNLOAD="false",
                    GITHUB_STEP_SUMMARY=str(directory / "summary"),
                )
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertEqual(policy["push_requested"], "false")
                self.assertEqual(policy["dry_run"], "true")
                self.assertNotIn("will replace", result.stdout)
                self.assertIn("### Docker dry-run", (directory / "summary").read_text())
                self.assertNotIn("### Docker Hub image overwrite", (directory / "summary").read_text())

    def test_dockerhub_overwrite_policy_preserves_registry_push(self):
        script = step("release-docker-image.yml", "prepare-release-context", "push-policy")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), PUSH_REQUESTED="true", BUILD_FROM_WORKFLOW_SOURCE="false",
                OVERWRITE_DOCKERHUB_IMAGE="true", TAG_NAME="v2.4.0", DRY_RUN="false",
                REGISTRY="docker.io", INCLUDE_TINYLLAMA="true", LLM_MODEL="tinyllama",
                LLM_MODEL_URL="", LLM_MODEL_FILE="", FORCE_DOWNLOAD="false",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(values["push_requested"], "true")
        self.assertEqual(values["dry_run"], "false")
        self.assertIn("will replace those image tags", result.stdout)

    def test_docker_workflow_source_build_automatically_uses_dry_run(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory, release_type="alpha")
            source_sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            result, values = run_bash(
                script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="v2.4.0-alpha", PUSH_INPUT="true",
                BUILD_FROM_WORKFLOW_SOURCE="true",
                GITHUB_EVENT_PATH="/dev/null",
            )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(values["version"], "v2.4.0-alpha")
        self.assertEqual(values["source_sha"], source_sha)
        self.assertIn("automatically enable dry-run mode", result.stdout)

    def test_docker_workflow_source_build_forces_registry_push_off(self):
        script = step("release-docker-image.yml", "prepare-release-context", "push-policy")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), PUSH_REQUESTED="true", BUILD_FROM_WORKFLOW_SOURCE="true",
                DRY_RUN="false", REGISTRY="ghcr.io", INCLUDE_TINYLLAMA="true",
                LLM_MODEL="tinyllama", LLM_MODEL_URL="", LLM_MODEL_FILE="",
                FORCE_DOWNLOAD="false",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(values["push_requested"], "false")
        self.assertEqual(values["dry_run"], "true")
        self.assertIn("registry publication is disabled", result.stdout)

    def test_docker_dry_run_forces_registry_push_off(self):
        script = step("release-docker-image.yml", "prepare-release-context", "push-policy")["run"]
        with tempfile.TemporaryDirectory() as temp:
            result, values = run_bash(
                script, Path(temp), PUSH_REQUESTED="true", DRY_RUN="true",
                REGISTRY="docker.io", INCLUDE_TINYLLAMA="true", LLM_MODEL="tinyllama",
                LLM_MODEL_URL="", LLM_MODEL_FILE="", FORCE_DOWNLOAD="false",
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(values["push_requested"], "false")
        self.assertEqual(values["dry_run"], "true")
        self.assertIn("registry publication is disabled", result.stdout)

    def test_docker_without_tag_uses_canonical_version_and_release_type(self):
        script = step("release-docker-image.yml", "prepare-release-context", "version")["run"]
        expected_versions = {
            "stable": "v9.9.9",
            "alpha": "v9.9.9-alpha",
            "beta": "v9.9.9-beta",
            "rc": "v9.9.9-rc",
        }
        for release_type, expected_version in expected_versions.items():
            with self.subTest(release_type=release_type), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                self.make_source(directory, release_type=release_type)
                result, values = run_bash(
                    script, directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                    TAG_INPUT="", PUSH_INPUT="false", GITHUB_EVENT_PATH="/dev/null",
                    GITHUB_RUN_NUMBER="123",
                )
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertEqual(values["version"], expected_version)
                self.assertEqual(values["release_type"], release_type)

    def test_docker_without_tag_publishing_resolves_canonical_release_tag(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory, release_type="alpha")
            source_sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            subprocess.run(
                ["git", "tag", "v9.9.9-alpha"], cwd=directory, check=True, capture_output=True
            )
            result, values = run_bash(
                step("release-docker-image.yml", "prepare-release-context", "version")["run"],
                directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="", PUSH_INPUT="true", GITHUB_EVENT_PATH="/dev/null",
                GITHUB_RUN_NUMBER="123",
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertEqual(values["version"], "v9.9.9-alpha")
            self.assertEqual(values["release_type"], "alpha")
            self.assertEqual(values["source_sha"], source_sha)

    def test_docker_without_tag_generates_canonical_nightly_version(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory, release_type="nightly")
            result, values = run_bash(
                step("release-docker-image.yml", "prepare-release-context", "version")["run"],
                directory, EVENT_NAME="workflow_dispatch", GIT_REF="refs/heads/develop",
                TAG_INPUT="", PUSH_INPUT="false", GITHUB_EVENT_PATH="/dev/null",
                GITHUB_RUN_NUMBER="123",
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertRegex(values["version"], r"^v9\.9\.9-nightly\.\d{8}\.123$")
            self.assertEqual(values["release_type"], "nightly")

    def test_prerelease_and_minimal_docker_tags_do_not_overwrite_community_latest(self):
        script = step("release-docker-image.yml", "prepare-release-context", "tags")["run"]
        cases = [
            ("v2.4.0-beta1", "COMMUNITY", "beta", "2.4.0-beta1"),
            ("minimal-v2.4.0", "MINIMAL", "stable", "minimal-2.4.0"),
            ("minimal-v2.4.0-nightly", "MINIMAL", "nightly", "minimal-2.4.0-nightly"),
        ]
        for version, edition, channel, expected_tag in cases:
            with self.subTest(version=version), tempfile.TemporaryDirectory() as temp:
                rendered = script
                for key, value in {"version": version, "edition": edition, "release_type": channel}.items():
                    rendered = rendered.replace("${{ steps.version.outputs." + key + " }}", value)
                result, values = run_bash(
                    rendered, Path(temp), REPOSITORY="makr-code/ThemisDB", TARGET_REGISTRY_INPUT="both",
                    GIT_REF="refs/heads/develop", COMMIT_SHA="a" * 40, RUN_ID="1",
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                tags = values["value"].split(",")
                self.assertIn("ghcr.io/makr-code/themisdb:" + expected_tag, tags)
                self.assertNotIn("ghcr.io/makr-code/themisdb:latest", tags)
                self.assertNotIn("ghcr.io/makr-code/themisdb:nightly", tags)

    def test_manifest_requires_both_distinct_platforms_before_docker_invocation(self):
        script = step("release-docker-image.yml", "merge-image-manifest", "manifest")["run"]
        for platforms, same_digest, should_pass in [
            (["linux-amd64"], False, False), (["linux-amd64", "unexpected"], False, False),
            (["linux-amd64", "linux-arm64"], False, True),
            (["linux-amd64", "linux-arm64"], True, False),
        ]:
            with self.subTest(platforms=platforms), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                digests = directory / "docker-digests"
                digests.mkdir()
                for index, platform in enumerate(platforms):
                    (digests / f"docker-digest-{platform}.txt").write_text(
                        f"ghcr.io/makr-code/themisdb:platform-{index}@sha256:{str(0 if same_digest else index) * 64}\n"
                    )
                binary = directory / "bin"
                binary.mkdir()
                docker = binary / "docker"
                digest = "sha256:" + ("a" * 64)
                docker.write_text(f'#!/bin/sh\necho called >> "$CALL_LOG"\necho \'"{digest}"\'\n')
                docker.chmod(0o755)
                cosign = binary / "cosign"
                write_lf(cosign, "#!/bin/sh\nexit 0\n")
                cosign.chmod(0o755)
                log = directory / "calls"
                result, _ = run_bash(
                    script, directory, PATH=f"{binary}:{os.environ['PATH']}", CALL_LOG=str(log),
                    TAG_LIST="ghcr.io/makr-code/themisdb:2.4.0",
                )
                self.assertEqual(result.returncode == 0, should_pass, result.stderr + result.stdout)
                self.assertEqual(log.exists(), should_pass)

    def test_manifest_retries_only_registry_protocol_errors(self):
        script = step("release-docker-image.yml", "merge-image-manifest", "manifest")["run"]
        cases = [
            ("success", 0, 1, [], True),
            ("protocol", 1, 2, ["5"], True),
            ("protocol", 2, 3, ["5", "10"], True),
            ("protocol", 3, 3, ["5", "10"], False),
            ("denied", 1, 1, [], False),
        ]
        for error, failures, attempts, delays, succeeds in cases:
            with self.subTest(error=error, failures=failures), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                digests = directory / "docker-digests"
                digests.mkdir()
                for index, platform in enumerate(("linux-amd64", "linux-arm64")):
                    (digests / f"docker-digest-{platform}.txt").write_text(
                        f"ghcr.io/example/image:platform-{index}@sha256:{str(index) * 64}\n"
                    )
                binary = directory / "bin"
                binary.mkdir()
                docker = binary / "docker"
                digest = "sha256:" + ("a" * 64)
                docker.write_text(
                    '#!/bin/bash\n'
                    f'if [[ "$3" == "inspect" ]]; then echo \'"{digest}"\'; exit; fi\n'
                    'printf "%s\\n" "$*" >> "$CALL_LOG"\n'
                    'count=$(wc -l < "$CALL_LOG")\n'
                    'if (( count <= FAILURES )); then\n'
                    '  if [[ "$ERROR" == "protocol" ]]; then\n'
                    '    echo "stream error: stream ID 297; PROTOCOL_ERROR; received from peer" >&2\n'
                    '  else echo "denied: access forbidden" >&2; fi\n'
                    '  exit 42\n'
                    'fi\n'
                )
                docker.chmod(0o755)
                cosign = binary / "cosign"
                write_lf(cosign, "#!/bin/sh\nexit 0\n")
                cosign.chmod(0o755)
                sleep = binary / "sleep"
                write_lf(sleep, '#!/bin/sh\necho "$1" >> "$SLEEP_LOG"\n')
                sleep.chmod(0o755)
                calls = directory / "calls"
                sleeps = directory / "sleeps"
                result, values = run_bash(
                    script, directory, PATH=f"{binary}:{os.environ['PATH']}",
                    CALL_LOG=str(calls), SLEEP_LOG=str(sleeps),
                    TAG_LIST="themisdb/themisdb:2.4.0,themisdb/themisdb:2.4",
                    ERROR=error, FAILURES=str(failures),
                )
                self.assertEqual(result.returncode, 0 if succeeds else 42, result.stdout + result.stderr)
                invocations = calls.read_text().splitlines()
                self.assertEqual(len(invocations), attempts + (1 if succeeds else 0))
                candidate_attempts = invocations[:-1] if succeeds else invocations
                self.assertEqual(len(set(candidate_attempts)), 1)
                self.assertEqual(sleeps.read_text().splitlines() if sleeps.exists() else [], delays)
                self.assertEqual(values.get("digest"), digest if succeeds else None)

    def test_release_source_and_edition_are_propagated_to_builds(self):
        packaging = workflow("release-mainline.yml")["jobs"]
        self.assertNotIn("docker-image", packaging)
        self.assertIn("preflight-release-policy", packaging["publish-community"]["needs"])
        self.assertIn("github.event_name == 'workflow_dispatch'", packaging["publish-community"]["if"])
        self.assertNotIn("github.event_name == 'release'", packaging["publish-community"]["if"])
        self.assertEqual(packaging["build-matrix"]["with"]["source_sha"],
                         "${{ needs.preflight-release-policy.outputs.source_sha }}")
        platforms = workflow("release-docker-image.yml")["jobs"]["build-platforms"]["with"]
        self.assertEqual(platforms["source_sha"], "${{ needs.prepare-release-context.outputs.source_sha }}")
        self.assertEqual(platforms["edition"], "${{ needs.prepare-release-context.outputs.edition }}")

    def test_release_version_contract_uses_workflow_revision(self):
        steps = workflow("release-mainline.yml")["jobs"]["preflight-release-policy"]["steps"]
        source_checkout = next(item for item in steps if item.get("name") == "Checkout repository")
        self.assertEqual(
            source_checkout["with"]["ref"],
            "${{ github.event.workflow_run.head_sha || github.event.release.tag_name || github.sha }}",
        )
        self.assertNotIn("inputs.tag_name", source_checkout["with"]["ref"])

        policy_checkout = next(
            item for item in steps if item.get("name") == "Checkout workflow revision for release policy"
        )
        self.assertEqual(policy_checkout["uses"], "actions/checkout@v7")
        self.assertEqual(policy_checkout["with"]["ref"], "${{ github.workflow_sha }}")
        self.assertEqual(policy_checkout["with"]["path"], "release-policy")

        validation = next(
            item for item in steps if item.get("name") == "Validate canonical version contract"
        )
        self.assertEqual(validation["working-directory"], "release-policy")
        self.assertIn(".github/scripts/version-release-type-manager.sh validate", validation["run"])

    def test_packaging_resolves_release_tags_and_rejects_edition_mismatch(self):
        script = step("release-mainline.yml", "preflight-release-policy", "identity")["run"]
        for tag, edition, should_pass in [
            ("2.4.0", "community", True), ("minimal-v2.4.0", "minimal", True),
            ("minimal-v2.4.0", "community", False), ("", "community", False),
        ]:
            with self.subTest(tag=tag, edition=edition), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                sha = self.make_source(directory)
                result, values = run_bash(
                    script, directory, TAG_INPUT=tag, EDITION_INPUT=edition,
                    EVENT_NAME="workflow_dispatch", DRY_RUN="false",
                )
                self.assertEqual(result.returncode == 0, should_pass, result.stderr + result.stdout)
                if should_pass:
                    self.assertEqual(values["source_sha"], sha)
                    self.assertEqual(values["edition"], edition)

    def test_packaging_dispatch_without_tag_defaults_to_dry_run(self):
        workflow_text = (ROOT / ".github/workflows/release-mainline.yml").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            "      dry_run:\n"
            "        description: 'Dry-run for dispatch (build/package/validate only; skip publish/distribution)'\n"
            "        required: false\n"
            "        default: true\n"
            "        type: boolean",
            workflow_text,
        )

        script = step("release-mainline.yml", "preflight-release-policy", "identity")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.make_source(directory)
            (directory / "release-policy").mkdir()
            shutil.copy(ROOT / "VERSION", directory / "release-policy/VERSION")
            sha = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=directory, text=True
            ).strip()
            result, values = run_bash(
                script,
                directory,
                TAG_INPUT="",
                EDITION_INPUT="community",
                EVENT_NAME="workflow_dispatch",
                DRY_RUN="true",
            )

        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(values["tag"], "")
        self.assertEqual(values["source_sha"], sha)
        self.assertEqual(values["edition"], "community")

    def test_packaging_dispatch_can_stage_a_new_tag_from_selected_ref(self):
        script = step("release-mainline.yml", "preflight-release-policy", "identity")["run"]
        for event_name, should_pass in [("workflow_dispatch", True), ("release", False)]:
            with self.subTest(event_name=event_name), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                subprocess.run(["git", "init", "-q"], cwd=directory, check=True)
                subprocess.run(["git", "config", "user.name", "Test"], cwd=directory, check=True)
                subprocess.run(
                    ["git", "config", "user.email", "test@example.invalid"],
                    cwd=directory,
                    check=True,
                )
                (directory / "source.txt").write_text("selected release source\n", encoding="utf-8")
                subprocess.run(["git", "add", "."], cwd=directory, check=True)
                subprocess.run(
                    ["git", "commit", "-qm", "selected release source"],
                    cwd=directory,
                    check=True,
                )
                sha = subprocess.check_output(
                    ["git", "rev-parse", "HEAD"], cwd=directory, text=True
                ).strip()

                result, values = run_bash(
                    script,
                    directory,
                    TAG_INPUT="v2.4.0",
                    EDITION_INPUT="community",
                    EVENT_NAME=event_name,
                    DRY_RUN="false",
                )

                self.assertEqual(result.returncode == 0, should_pass, result.stderr + result.stdout)
                if should_pass:
                    self.assertEqual(values["tag"], "v2.4.0")
                    self.assertEqual(values["source_sha"], sha)
                    self.assertEqual(values["edition"], "community")

    def test_packaging_tracker_reports_staging_failures_as_failures(self):
        script = step("release-mainline.yml", "finalize-release-status", "status")["run"]
        for result in ["success", "failure", "cancelled"]:
            with self.subTest(result=result), tempfile.TemporaryDirectory() as temp:
                process, values = run_bash(
                    script, Path(temp), BUILD_RESULT="success", PACKAGE_RESULT="success",
                    VALIDATE_RESULT="success", COMMUNITY_RESULT=result, PRIVATE_RESULT="skipped",
                    CHANGELOG_RESULT="skipped", WIDGET_RESULT="skipped", LLM_RESULT="skipped",
                )
                self.assertEqual(process.returncode, 0, process.stderr)
                self.assertEqual(values["status_label"], "ci/build-ok" if result == "success" else "ci/build-failed")
                if result == "success":
                    self.assertIn("awaiting", values["status_text"])

    def test_release_approval_preserves_prerelease_suffix_and_checks_assets_before_publication(self):
        steps = workflow("release-mainline-approval.yml")["jobs"]["release_publish_from_issue"]["steps"]
        version_script = next(item["with"]["script"] for item in steps if item.get("id") == "extract_version")
        match_line = next(line for line in version_script.splitlines() if "issueBody.match" in line)
        result = subprocess.run(
            ["node", "-e", "const issueBody = '## Release Version: v2.4.0-beta1\\n';\n" +
             match_line + "\nif (versionMatch[1] !== '2.4.0-beta1') process.exit(1);"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        script = next(item["run"] for item in steps if item.get("id") == "publish_release")
        script = script.replace("${{ github.repository }}", "test/test")
        self.assertLess(next(index for index, item in enumerate(steps) if item.get("id") == "publish_release"),
                        next(index for index, item in enumerate(steps) if item.get("id") == "create_tracking"))
        for valid in [True, False]:
            with self.subTest(valid=valid), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                assets = directory / "assets"
                assets.mkdir()
                (assets / "package.zip").write_bytes(b"release bytes")
                (assets / "RELEASE_MANIFEST.txt").write_text("artifacts:\n  - package.zip\n")
                checksum = hashlib.sha256(b"release bytes").hexdigest() if valid else "0" * 64
                (assets / "SHA256SUMS.txt").write_text(f"{checksum}  package.zip\n")
                binary = directory / "bin"
                binary.mkdir()
                gh = binary / "gh"
                gh.write_text(
                    '#!/bin/sh\nif [ "$2" = "download" ]; then\n'
                    '  while [ "$1" != "--dir" ]; do shift; done\n'
                    '  cp "$ASSETS/"* "$2/"\n'
                    'elif [ "$2" = "edit" ]; then touch "$PUBLISHED"; fi\n'
                )
                gh.chmod(0o755)
                published = directory / "published"
                process, _ = run_bash(
                    script, directory, PATH=f"{binary}:{os.environ['PATH']}", VERSION="2.4.0-beta1",
                    RUNNER_TEMP=str(directory), ASSETS=str(assets), PUBLISHED=str(published),
                )
                self.assertEqual(process.returncode == 0, valid, process.stderr)
                self.assertEqual(published.exists(), valid)

    def test_winget_artifact_transfers_restore_files_in_expected_directory(self):
        jobs = workflow("release-winget.yml")["jobs"]
        uploaded = next(s for s in jobs["download-artifacts"]["steps"] if s.get("uses", "").startswith("actions/upload-artifact"))
        for job in ["generate-checksums", "generate-manifests"]:
            downloads = [s["with"] for s in jobs[job]["steps"] if s.get("uses", "").startswith("actions/download-artifact")]
            self.assertIn({"name": uploaded["with"]["name"], "path": "release-artifacts/"}, downloads)
        for job in ["validate-manifests", "create-fork-pr"]:
            download = next(s for s in jobs[job]["steps"] if s.get("uses", "").startswith("actions/download-artifact"))
            self.assertEqual(download["with"]["path"], "${{ needs.generate-manifests.outputs.manifest-dir }}")
        self.assertIn("new-winget-manifest.ps1", step("release-winget.yml", "generate-manifests", "generate")["run"])
        download_script = next(s["run"] for s in jobs["download-artifacts"]["steps"] if s.get("id") == "download")
        self.assertIn('--repo "${{ github.repository }}"', download_script)
        self.assertIn("${{ needs.detect-release.outputs.tag }}", download_script)
        detect = step("release-winget.yml", "detect-release", "detect")
        self.assertEqual(detect["env"]["REPOSITORY"], "${{ github.repository }}")
        self.assertIn("scripts/release/resolve_release_metadata.py", detect["run"])
        self.assertIn("--validate-runtime-asset windows-zip", detect["run"])
        self.assertIn(
            'if [[ -z "${VERSION}" ]]',
            detect["run"],
        )
        self.assertIn("read-version", detect["run"])
        self.assertIn("read-release-type", detect["run"])
        self.assertIn("--allow-missing-docs-db", detect["run"])
        self.assertIn("$PayloadArgs = @('--allow-missing-docs-db')",
                      step("release-winget.yml", "generate-manifests", "generate")["run"])
        metadata_upload = next(s for s in jobs["detect-release"]["steps"]
                               if s.get("uses", "").startswith("actions/upload-artifact"))
        self.assertIn({"name": metadata_upload["with"]["name"], "path": "release-metadata/"},
                      [s["with"] for s in jobs["generate-manifests"]["steps"]
                       if s.get("uses", "").startswith("actions/download-artifact")])
        self.assertIn("-MetadataPath", step("release-winget.yml", "generate-manifests", "generate")["run"])
        submit_step = next(s for s in jobs["create-fork-pr"]["steps"] if s.get("name") == "Submit WinGet PR")
        self.assertEqual(submit_step["env"]["RELEASE_GH_TOKEN"], "${{ github.token }}")
        self.assertEqual(
            submit_step["env"]["GH_TOKEN"],
            "${{ secrets.WINGET_TOKEN }}",
        )
        self.assertEqual(
            submit_step["env"]["WINGET_TOKEN"],
            "${{ secrets.WINGET_TOKEN }}",
        )
        self.assertNotIn("-GitHubToken", submit_step["run"])
        self.assertIn("WINGET_TOKEN", submit_step["run"])

    def test_winget_submission_resolves_credentials_and_fork_owner(self):
        config = workflow("release-winget.yml")
        secrets = config[True]["workflow_call"]["secrets"]
        self.assertFalse(secrets["WINGET_TOKEN"]["required"])
        self.assertFalse(secrets["WINGET_FORK_PAT"]["required"])
        jobs = config["jobs"]
        submit = next(s for s in jobs["create-fork-pr"]["steps"] if s.get("name") == "Submit WinGet PR")
        self.assertEqual(
            submit["env"]["GH_TOKEN"],
            "${{ secrets.WINGET_TOKEN }}",
        )
        self.assertEqual(
            submit["env"]["WINGET_FORK_OWNER"],
            "${{ inputs.fork_owner || vars.WINGET_FORK_OWNER || github.repository_owner }}",
        )
        self.assertIn("IsNullOrWhiteSpace($env:GH_TOKEN)", submit["run"])
        self.assertIn("IsNullOrWhiteSpace($env:WINGET_FORK_OWNER)", submit["run"])

    def test_winget_dispatch_accepts_ui_start_and_validates_version_in_job(self):
        triggers = workflow("release-winget.yml")[True]
        reusable_version = triggers["workflow_call"]["inputs"]["version"]
        manual_version = triggers["workflow_dispatch"]["inputs"]["version"]

        self.assertTrue(reusable_version["required"])
        self.assertFalse(manual_version["required"])
        detect = step("release-winget.yml", "detect-release", "detect")["run"]
        self.assertIn('if [[ -z "${VERSION}" ]]', detect)
        self.assertIn("read-version", detect)
        self.assertIn("read-release-type", detect)
        self.assertIn("generate-nightly-version", detect)
        self.assertIn("using canonical VERSION/RELEASE_TYPE result", detect)

    def test_winget_manual_dispatch_resolves_canonical_version_and_release_type(self):
        script = step("release-winget.yml", "detect-release", "detect")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            (directory / ".github/scripts").mkdir(parents=True)
            shutil.copy(
                ROOT / ".github/scripts/version-release-type-manager.sh",
                directory / ".github/scripts/version-release-type-manager.sh",
            )
            (directory / "VERSION").write_text("2.4.5\n", encoding="utf-8")
            (directory / "RELEASE_TYPE").write_text("alpha\n", encoding="utf-8")

            result, outputs = run_bash(
                script,
                directory,
                VERSION_INPUT="",
                DRY_RUN="true",
                ALLOW_PRERELEASE="false",
                REPOSITORY="makr-code/ThemisDB",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(outputs["version"], "2.4.5-alpha")
            self.assertEqual(outputs["release-type"], "prerelease")
            self.assertEqual(outputs["should-submit"], "false")

    def test_winget_detection_enforces_opt_in_and_release_status(self):
        script = step("release-winget.yml", "detect-release", "detect")["run"]
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            (directory / "scripts/release").mkdir(parents=True)
            shutil.copy(ROOT / "scripts/release/resolve_release_metadata.py", directory / "scripts/release")
            shutil.copy(ROOT / "scripts/release/validate_runtime_payload.py", directory / "scripts/release")
            shutil.copy(ROOT / "LICENSE", directory)
            package = directory / "runtime.zip"
            model = directory / "tinyllama.gguf"
            with model.open("wb") as stream:
                stream.write(b"GGUF")
                stream.truncate(100_000_001)
            with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("data/docs.db/CURRENT", "MANIFEST-000001\n")
                archive.writestr("data/docs.db/MANIFEST-000001", "manifest")
                archive.writestr("data/docs.db/000002.sst", "documents")
                archive.write(model, "models/tinyllama.gguf")
            binaries = directory / "bin"
            binaries.mkdir()
            gh = binaries / "gh"
            write_lf(
                gh,
                "#!/usr/bin/env python3\n"
                "import json, os, shutil, sys\n"
                "open(os.environ['GH_CALL_LOG'], 'a').write(' '.join(sys.argv[1:]) + '\\n')\n"
                "if sys.argv[1:3] == ['release', 'download']:\n"
                "    name = sys.argv[sys.argv.index('--pattern') + 1]\n"
                "    directory = sys.argv[sys.argv.index('--dir') + 1]\n"
                "    shutil.copyfile('runtime.zip', os.path.join(directory, name)); sys.exit(0)\n"
                "path = sys.argv[-1]\n"
                "repo = 'repos/makr-code/ThemisDB'\n"
                "if path == repo:\n"
                "    print(json.dumps({'html_url': 'https://github.com/makr-code/ThemisDB', 'description': 'ThemisDB',\n"
                "                      'license': {'spdx_id': 'NOASSERTION'}, 'default_branch': 'develop',\n"
                "                      'owner': {'login': 'makr-code'}, 'topics': ['database']}))\n"
                "    sys.exit(0)\n"
                "if path == repo + '/releases?per_page=100':\n"
                "    print(os.environ['GH_RELEASES']); sys.exit(0)\n"
                "if os.environ.get('GH_MISSING') == 'true' or not path.startswith(repo + '/releases/tags/v'):\n"
                "    print('gh: Not Found (HTTP 404)', file=sys.stderr); sys.exit(1)\n"
                "tag = path.rsplit('/', 1)[1]\n"
                "name = f'ThemisDB-COMMUNITY-{tag[1:]}-windows-x64.zip'\n"
                "print(json.dumps({'tag_name': tag, 'html_url': f'https://github.com/makr-code/ThemisDB/releases/tag/{tag}',\n"
                "                  'draft': json.loads(os.environ['GH_DRAFT']), 'prerelease': json.loads(os.environ['GH_PRE']),\n"
                "                  'published_at': json.loads(os.environ['GH_PUBLISHED']), 'body': 'notes',\n"
                "                  'assets': [{'name': name, 'size': 1, 'browser_download_url': 'https://github.com/x/' + name}]}))\n",
            )
            gh.chmod(0o755)
            write_mock_command(
                binaries,
                "gh",
                gh.read_text(encoding="utf-8"),
            )
            environment = {
                "PATH": f"{binaries}{os.pathsep}{os.environ['PATH']}",
                "THEMIS_GH_CLI": str(binaries / ("gh.cmd" if os.name == "nt" else "gh")),
                "GH_CALL_LOG": str(directory / "gh-calls"),
                "GH_DRAFT": "false",
                "GH_PRE": "false",
                "GH_PUBLISHED": '"2026-11-23T00:00:00Z"',
                "REPOSITORY": "makr-code/ThemisDB",
            }

            prerelease, prerelease_outputs = run_bash(
                script, directory, VERSION_INPUT="v2.4.0-alpha", DRY_RUN="true",
                ALLOW_PRERELEASE="false", **environment,
            )
            self.assertEqual(prerelease.returncode, 0, prerelease.stderr)
            self.assertEqual(prerelease_outputs["version"], "2.4.0-alpha")
            self.assertEqual(prerelease_outputs["release-type"], "prerelease")
            self.assertEqual(prerelease_outputs["is-stable"], "false")
            self.assertEqual(prerelease_outputs["should-submit"], "false")
            self.assertFalse((directory / "gh-calls").exists())

            for version, allow, pre, draft, missing, success, submit, identifier in [
                ("2.4.0", "false", "false", "false", "false", True, "true", "ThemisDB.ThemisDB"),
                ("2.4.0", "true", "false", "false", "false", True, "true", "ThemisDB.ThemisDB"),
                ("2.4.0-alpha", "true", "false", "false", "false", True, "true", "ThemisDB.ThemisDB.Preview"),
                ("2.4.0", "true", "true", "false", "false", True, "true", "ThemisDB.ThemisDB.Preview"),
                ("2.4.0", "false", "true", "false", "false", True, "false", "ThemisDB.ThemisDB.Preview"),
                ("2.4.0-alpha", "true", "true", "true", "false", False, None, None),
                ("2.4.0", "true", "false", "true", "false", False, None, None),
                ("2.4.0-alpha", "true", "false", "false", "true", False, None, None),
                ("2.4.0", "true", "false", "false", "true", False, None, None),
                ("2.4.0/../../bad", "true", "false", "false", "false", False, None, None),
            ]:
                with self.subTest(version=version, allow=allow, pre=pre, draft=draft, missing=missing):
                    env = {**environment, "GH_PRE": pre, "GH_DRAFT": draft, "GH_MISSING": missing}
                    result, outputs = run_bash(script, directory, VERSION_INPUT=version,
                                               ALLOW_PRERELEASE=allow, DRY_RUN="true",
                                               **env)
                    self.assertEqual(result.returncode == 0, success, result.stderr)
                    if success:
                        self.assertEqual(outputs["should-submit"], submit)
                        self.assertEqual(outputs["package-identifier"], identifier)
                        self.assertEqual(outputs["is-stable"], str(identifier == "ThemisDB.ThemisDB").lower())
                        self.assertEqual(outputs["release-type"], "stable" if identifier == "ThemisDB.ThemisDB" else "prerelease")
                        self.assertEqual(outputs["tag"], f"v{version}")
                        self.assertEqual(outputs["version-source"], "explicit")
                        metadata = json.loads((directory / "release-metadata/release-metadata.json").read_text())
                        self.assertEqual(metadata["license"], "MIT License with Government Clause")
            for published in ("null", '""', '"today"'):
                result, _ = run_bash(script, directory, VERSION_INPUT="2.4.0-alpha",
                                     ALLOW_PRERELEASE="true", DRY_RUN="true",
                                     **{**environment, "GH_PUBLISHED": published})
                self.assertNotEqual(result.returncode, 0)

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell is required")
    def test_winget_workflow_generates_isolated_preview_and_stable_manifests(self):
        script = step("release-winget.yml", "generate-manifests", "generate")["run"]
        for version, identifier in [("2.4.0", "ThemisDB.ThemisDB"),
                                    ("2.4.0-alpha", "ThemisDB.ThemisDB.Preview"),
                                    ("2.4.0", "ThemisDB.ThemisDB.Preview")]:
            with self.subTest(version=version, identifier=identifier), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                scripts = directory / "scripts/release"
                scripts.mkdir(parents=True)
                shutil.copy(ROOT / "scripts/release/new-winget-manifest.ps1", scripts)
                (scripts / "validate_runtime_payload.py").write_text("pass\n")
                binaries = directory / "bin"
                binaries.mkdir()
                python = binaries / "python3"
                python.write_text(
                    "#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"$PYTHON_ARGS_LOG\"\n"
                    "exit 0\n"
                )
                python.chmod(0o755)
                (binaries / "python3.cmd").write_text(
                    '@echo off\r\necho %*>>%PYTHON_ARGS_LOG%\r\nexit /b 0\r\n',
                    encoding="utf-8",
                )
                artifacts = directory / "release-artifacts"
                artifacts.mkdir()
                archive = artifacts / "ThemisDB-Windows-x64.zip"
                with zipfile.ZipFile(archive, "w") as package:
                    package.writestr("bin/themis_server.exe", b"test")
                digest = hashlib.sha256(archive.read_bytes()).hexdigest()
                (directory / "checksums.json").write_text(json.dumps({"artifacts": [{
                    "filename": archive.name, "sha256": digest
                }]}))
                asset_url = f"https://github.com/example/ThemisDB/releases/download/v{version}/{archive.name}"
                (directory / "release-metadata").mkdir()
                (directory / "release-metadata/release-metadata.json").write_text(json.dumps({
                    "version": version, "tag": f"v{version}",
                    "repository_url": "https://github.com/example/ThemisDB",
                    "homepage": "https://www.example.org", "description": "Hybrid database from GitHub metadata",
                    "license": "MIT License with Government Clause",
                    "license_url": f"https://github.com/example/ThemisDB/blob/v{version}/LICENSE",
                    "publisher": "The ThemisDB Authors", "publisher_url": "https://github.com/example/ThemisDB",
                    "publisher_support_url": "https://github.com/example/ThemisDB/issues",
                    "copyright": "Copyright (c) 2025 The ThemisDB Authors",
                    "release_url": f"https://github.com/example/ThemisDB/releases/tag/v{version}",
                    "release_notes": "Release notes from GitHub", "tags": ["database", "vector"],
                    "winget": {
                        "package_identifier": "ThemisDB.ThemisDB",
                        "preview_package_identifier": "ThemisDB.ThemisDB.Preview",
                        "package_name": "ThemisDB",
                        "preview_package_name": "ThemisDB Preview",
                        "moniker": "themisdb",
                        "preview_moniker": "themisdb-preview",
                        "short_description_de": "Zentrale Multi-Modell-Datenbank",
                        "tags": ["database", "vector", "aql"],
                    },
                    "assets": [{"name": archive.name, "url": asset_url, "size": 1, "sha256": digest}],
                }))
                output = directory / "output"
                output.touch()
                command = (script.replace("${{ needs.detect-release.outputs.version }}", version)
                           .replace("${{ needs.detect-release.outputs.package-identifier }}", identifier)
                           .replace("${{ github.repository }}", "makr-code/ThemisDB"))
                result = subprocess.run(["pwsh", "-NoProfile", "-Command", command], cwd=directory,
                                        env={**os.environ, "PATH": f"{binaries}{os.pathsep}{os.environ['PATH']}",
                                             "GITHUB_OUTPUT": str(output),
                                             "PYTHON_ARGS_LOG": str(directory / "python-args")},
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                payload_args = (directory / "python-args").read_text()
                self.assertIn("--allow-missing-docs-db", payload_args)
                path = Path("packaging/winget/manifests/t") / Path(*identifier.split(".")) / version
                self.assertIn(f"manifest-dir={path.as_posix()}", output.read_text())
                manifests = directory / path
                installer = yaml.safe_load((manifests / f"{identifier}.installer.yaml").read_text())
                locale = yaml.safe_load((manifests / f"{identifier}.locale.en-US.yaml").read_text())
                version_manifest = yaml.safe_load((manifests / f"{identifier}.yaml").read_text())
                self.assertEqual(version_manifest["PackageIdentifier"], identifier)
                self.assertEqual(installer["Installers"][0]["InstallerUrl"], asset_url)
                self.assertEqual(locale["License"], "MIT License with Government Clause")
                self.assertEqual(locale["PackageUrl"], "https://www.example.org")
                self.assertEqual(locale["Publisher"], "The ThemisDB Authors")
                self.assertEqual(locale["ShortDescription"], "Hybrid database from GitHub metadata")
                self.assertEqual(locale["ReleaseNotes"], "Release notes from GitHub")
                self.assertEqual(locale["Tags"], ["database", "vector"])
                self.assertIn("Zentrale Multi-Modell-Datenbank",
                              (manifests / f"{identifier}.locale.de-DE.yaml").read_text())
                metadata_file = directory / "release-metadata/release-metadata.json"
                metadata = json.loads(metadata_file.read_text())
                metadata["assets"][0]["sha256"] = "b" * 64
                metadata_file.write_text(json.dumps(metadata))
                mismatch = subprocess.run(["pwsh", "-NoProfile", "-Command", command], cwd=directory,
                                          env={**os.environ, "GITHUB_OUTPUT": str(output)},
                                          capture_output=True, text=True)
                self.assertNotEqual(mismatch.returncode, 0)
                self.assertIn("does not match downloaded checksum", mismatch.stdout + mismatch.stderr)
                metadata_file.unlink()
                missing = subprocess.run(["pwsh", "-NoProfile", "-Command", command], cwd=directory,
                                         env={**os.environ, "GITHUB_OUTPUT": str(output)},
                                         capture_output=True, text=True)
                self.assertNotEqual(missing.returncode, 0)
                self.assertIn("Resolved release metadata is missing", missing.stdout + missing.stderr)

                preview = identifier.endswith(".Preview")
                self.assertEqual(locale["PackageName"], "ThemisDB Preview" if preview else "ThemisDB")
                self.assertEqual(locale["Moniker"], "themisdb-preview" if preview else "themisdb")
                self.assertEqual(installer["Installers"][0]["NestedInstallerFiles"][0]["PortableCommandAlias"],
                                 "themis_server_preview" if preview else "themis_server")

    def test_distribution_and_docker_workflows_use_shared_release_metadata_resolver(self):
        resolver = "scripts/release/resolve_release_metadata.py"
        for name, job in [("release-windows-distribution.yml", "download-assets"),
                          ("release-linux-distribution.yml", "download-assets")]:
            with self.subTest(name=name):
                steps = workflow(name)["jobs"][job]["steps"]
                self.assertTrue(steps[0]["uses"].startswith("actions/checkout"))
                resolve = next(s for s in steps if resolver in s.get("run", ""))
                self.assertIn('--version "${RELEASE_TAG}"', resolve["run"])
                self.assertEqual(resolve["env"]["REPOSITORY"], "${{ github.repository }}")
        windows = workflow("release-windows-distribution.yml")["jobs"]["prepare-windows-distro-bundle"]
        bundle = next(s["run"] for s in windows["steps"] if s.get("id") == "bundle")
        self.assertNotIn("Apache-2.0", bundle)
        self.assertNotIn("https://github.com/makr-code/ThemisDB", bundle)
        self.assertIn("meta license", bundle)
        linux = workflow("release-linux-distribution.yml")["jobs"]["prepare-linux-distro-bundle"]
        self.assertTrue(any(s.get("uses", "").startswith("actions/download-artifact") for s in linux["steps"]))
        self.assertIn("release-metadata.json", next(s["run"] for s in linux["steps"] if s.get("id") == "bundle"))
        docker = workflow("reusable-docker-image-platform.yml")["jobs"]["build"]["steps"]
        oci = next(s for s in docker if s.get("id") == "oci-metadata")
        self.assertIn("--repository-only", oci["run"])
        build = next(s for s in docker if s.get("id") == "build-candidate")
        self.assertEqual(build["with"]["labels"], "${{ steps.oci-metadata.outputs.labels }}")
        self.assertIn("com.themisdb.release-notes=", oci["run"])
        self.assertIn("org.opencontainers.image.url=", oci["run"])
        self.assertIn('startswith("v")', oci["run"])
        self.assertNotIn(r'startswith(\"v\")', oci["run"])
        self.assertNotIn(r'"v\" + . end', oci["run"])
        release_workflow = workflow("release-docker-image.yml")["jobs"]
        prepare = next(
            item["run"] for item in release_workflow["prepare-release-context"]["steps"]
            if item.get("name") == "Validate Docker Hub release documentation template"
        )
        publish = next(
            item["run"] for item in release_workflow["merge-image-manifest"]["steps"]
            if item.get("name") == "Publish Docker Hub metadata and release README"
        )
        self.assertIn("--dry-run", prepare)
        self.assertIn("publish_dockerhub_description.py", publish)
        self.assertIn("--metadata packaging/PUBLISHING_METADATA.json", publish)
        self.assertIn("--report", publish)
        self.assertNotIn("--token", publish)
        upload = next(
            item for item in release_workflow["merge-image-manifest"]["steps"]
            if item.get("name") == "Upload Docker Hub metadata evidence"
        )
        self.assertIn("docker-hub-metadata-report.json", upload["with"]["path"])
        self.assertEqual(upload["with"]["retention-days"], 90)

    def test_release_consumers_share_one_final_publication_gate(self):
        cases = {
            "release-docker-image.yml": (
                "publication-gate", "merge-image-manifest", "docker-production"
            ),
            "release-winget.yml": (
                "publication-gate", "create-fork-pr", "winget-production"
            ),
            "release-linux-distribution.yml": (
                "publication-gate", "publish-linux-distro-bundle",
                "${{ needs.detect-release.outputs.publish_environment }}",
            ),
            "release-windows-distribution.yml": (
                "publication-gate", "publish-windows-distro-bundle",
                "${{ needs.detect-release.outputs.publish_environment }}",
            ),
        }
        for name, (gate_name, publish_name, environment) in cases.items():
            with self.subTest(workflow=name):
                jobs = workflow(name)["jobs"]
                gate = jobs[gate_name]
                publish = jobs[publish_name]
                self.assertEqual(
                    gate["uses"],
                    "./.github/workflows/reusable-release-publication-gate.yml",
                )
                self.assertEqual(gate["with"]["environment_name"], environment)
                self.assertIn(gate_name, publish["needs"])
                self.assertIn(
                    f"needs.{gate_name}.outputs.approved == 'true'",
                    publish["if"],
                )
                self.assertNotIn("environment", publish)

        docker = workflow("release-docker-image.yml")["jobs"]
        self.assertTrue(docker["publication-gate"]["with"]["overwrite_allowed"])
        self.assertEqual(
            docker["publication-gate"]["with"]["overwrite_requested"],
            "${{ inputs.overwrite_dockerhub_image }}",
        )
        self.assertEqual(
            docker["publication-gate"]["with"]["overwrite_reason"],
            "${{ inputs.overwrite_dockerhub_reason }}",
        )
        platform = workflow("reusable-docker-image-platform.yml")["jobs"]["build"]
        self.assertNotIn("environment", platform)

        approval = workflow("reusable-release-publication-gate.yml")["jobs"]["approve"]
        policy = next(
            step for step in approval["steps"]
            if step.get("name") == "Verify repository-owner approval policy"
        )
        self.assertEqual(
            policy["uses"],
            "./.github/actions/verify-owner-environment",
        )
        self.assertEqual(
            policy["with"]["environment-name"],
            "${{ inputs.environment_name }}",
        )

        direct_publication_environments = {
            ("release-mainline.yml", "publish-community"):
                {"name": "community-release-production"},
            ("release-mainline-approval.yml", "release_publish_from_issue"):
                {"name": "github-release-production"},
            ("release-nightly.yml", "publish-release"):
                {"name": "nightly-release-production"},
            ("release-devdb-vscode.yml", "publish"): "devdb-marketplace-production",
            ("release-wordpress-press.yml", "wordpress-press"):
                {
                    "name": "${{ (github.event_name == 'release' || inputs.dry_run != true) && 'wordpress-production' || 'wordpress-validation' }}"
                },
        }
        for (workflow_name, job_name), expected in direct_publication_environments.items():
            with self.subTest(workflow=workflow_name, job=job_name):
                job = workflow(workflow_name)["jobs"][job_name]
                self.assertEqual(job["environment"], expected)
                verification = next(
                    step for step in job["steps"]
                    if step.get("uses") == "./.github/actions/verify-owner-environment"
                )
                self.assertIn("environment-name", verification["with"])

        action = yaml.safe_load(
            (ROOT / ".github/actions/verify-owner-environment/action.yml").read_text(
                encoding="utf-8"
            )
        )
        script = action["runs"]["steps"][0]["with"]["script"]
        self.assertIn("data.can_admins_bypass !== false", script)
        self.assertIn("reviewers.length !== 1", script)
        self.assertIn("reviewers[0] !== context.repo.owner", script)

    def test_release_docker_cache_has_one_writer_and_legacy_read_fallback(self):
        steps = workflow("reusable-docker-image-platform.yml")["jobs"]["build"]["steps"]
        build = next(step for step in steps if step.get("id") == "build-candidate")
        cache_from = build["with"]["cache-from"]
        cache_to = build["with"]["cache-to"]
        self.assertIn("steps.cache-scope.outputs.shared", cache_from)
        self.assertIn("steps.cache-scope.outputs.lane", cache_from)
        self.assertIn("steps.cache-scope.outputs.shared", cache_to)
        self.assertNotIn("steps.cache-scope.outputs.lane", cache_to)
        self.assertEqual(cache_to.count("type=gha"), 1)

    @unittest.skipIf(os.name == "nt", "requires a native POSIX bash environment")
    def test_publication_gate_requires_reason_for_allowed_overwrite(self):
        gate = workflow("reusable-release-publication-gate.yml")["jobs"]["approve"]
        script = next(
            step["run"] for step in gate["steps"]
            if step.get("id") == "decision"
        )
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            for allowed, reason, succeeds in (
                ("false", "repair", False),
                ("true", "", False),
                ("true", "replace defective image tag", True),
            ):
                with self.subTest(allowed=allowed, reason=reason):
                    output = directory / f"output-{allowed}-{len(reason)}"
                    summary = directory / f"summary-{allowed}-{len(reason)}"
                    output.write_text("")
                    output_arg = output.as_posix()
                    summary_arg = summary.as_posix()
                    if os.name == "nt":
                        output_arg = f"/mnt/{output_arg[0].lower()}{output_arg[2:]}"
                        summary_arg = f"/mnt/{summary_arg[0].lower()}{summary_arg[2:]}"
                    result = subprocess.run(
                        ["bash", "-euo", "pipefail", "-c", script],
                        env={
                            **os.environ,
                            "SUBJECT": "Docker Registry Publication",
                            "VERSION": "v2.4.5",
                            "ENVIRONMENT_NAME": "docker-production",
                            "EVIDENCE": "validated image",
                            "OVERWRITE_REQUESTED": "true",
                            "OVERWRITE_ALLOWED": allowed,
                            "OVERWRITE_REASON": reason,
                            "GITHUB_OUTPUT": output_arg,
                            "GITHUB_STEP_SUMMARY": summary_arg,
                        },
                        capture_output=True,
                        text=True,
                    )
                    self.assertEqual(result.returncode == 0, succeeds, result.stderr)
                    if succeeds:
                        self.assertIn("approved=true", output.read_text())
                        self.assertIn("Overwrite reason", summary.read_text())

    def test_docker_runtime_packages_release_documentation(self):
        ignore = (ROOT / ".dockerignore").read_text(encoding="utf-8").splitlines()
        dockerfile = (ROOT / "docker/Dockerfile.unified").read_text(encoding="utf-8")
        smoke = (ROOT / "scripts/release/runtime_smoke_gate.py").read_text(encoding="utf-8")
        for name in ("README.md", "CHANGELOG.md", "QUICKSTART.md", "SETUP.md",
                     "RELEASE_STRATEGY.md", "VERSIONING.md", "LICENSE"):
            self.assertIn(f"!{name}", ignore)
            self.assertIn(name, dockerfile)
        self.assertIn("/opt/themis/share/doc/", dockerfile)
        self.assertIn("/opt/themis/share/doc/DOCKER.md", dockerfile)
        self.assertIn("/opt/themis/share/doc/$file", smoke)
        zip_packaging = (ROOT / "cmake/packaging/CreateZipPackage.cmake").read_text(encoding="utf-8")
        self.assertIn("LICENSE", zip_packaging)
        self.assertIn("FATAL_ERROR", zip_packaging)
        self.assertNotIn(
            'if(EXISTS "${THEMIS_SOURCE_DIR}/${_doc}")',
            zip_packaging,
        )

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell is required")
    def test_winget_checksums_and_generator_handle_actual_zip_layout(self):
        for executable in ["bin/themis_server.exe", "unexpected-root/bin/themis_server.exe",
                           "missing.exe", "../bin/themis_server.exe"]:
            with self.subTest(executable=executable), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                archive = directory / "ThemisDB-2.4.0-Windows-x64.zip"
                with zipfile.ZipFile(archive, "w") as package:
                    package.writestr(executable, b"test payload")
                output = directory / "output"
                output.touch()
                subprocess.run(
                    ["pwsh", "-NoProfile", "-File", str(ROOT / ".github/scripts/generate-winget-checksums.ps1"),
                     "-ArtifactDir", str(directory), "-OutputDir", str(directory / "checksums")],
                    env={**os.environ, "GITHUB_OUTPUT": str(output)}, check=True, capture_output=True,
                )
                checksum = json.loads((directory / "checksums/checksums.json").read_text(encoding="utf-8-sig"))["artifacts"][0]
                self.assertEqual(checksum["sha256"].lower(), hashlib.sha256(archive.read_bytes()).hexdigest())
                self.assertIn("checksums-json=", output.read_text(encoding="utf-8-sig"))
                result = subprocess.run(
                    ["pwsh", "-NoProfile", "-File", str(ROOT / "scripts/release/new-winget-manifest.ps1"),
                     "-Version", "2.4.0", "-InstallerUrl", "https://example.invalid/" + archive.name,
                     "-InstallerSha256", checksum["sha256"], "-InstallerArchivePath", str(archive),
                     "-OutputRoot", str(directory / "manifests"), "-IncludeGermanLocale"],
                    capture_output=True, text=True,
                )
                if executable in ["missing.exe", "../bin/themis_server.exe"]:
                    self.assertNotEqual(result.returncode, 0)
                    continue
                self.assertEqual(result.returncode, 0, result.stderr)
                manifests = directory / "manifests/t/ThemisDB/ThemisDB/2.4.0"
                for filename, manifest_type in [
                    ("ThemisDB.ThemisDB.yaml", "version"),
                    ("ThemisDB.ThemisDB.installer.yaml", "installer"),
                    ("ThemisDB.ThemisDB.locale.en-US.yaml", "defaultLocale"),
                ]:
                    manifest = yaml.safe_load((manifests / filename).read_text())
                    self.assertEqual(manifest["ManifestType"], manifest_type)
                    self.assertEqual(manifest["ManifestVersion"], "1.6.0")
                    if manifest_type == "installer":
                        installer = manifest["Installers"][0]
                        self.assertEqual(installer["NestedInstallerType"], "portable")
                        self.assertEqual(installer["NestedInstallerFiles"][0]["RelativeFilePath"],
                                         executable.replace("/", "\\"))

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell is required")
    def test_winget_submission_propagates_native_pr_creation_failure(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            scripts = directory / "scripts/release"
            scripts.mkdir(parents=True)
            shutil.copy(ROOT / "scripts/release/submit-winget-pkgs.ps1", scripts)
            manifests = directory / "packaging/winget/manifests/t/ThemisDB/ThemisDB/2.4.0"
            manifests.mkdir(parents=True)
            for filename in ["ThemisDB.ThemisDB.yaml", "ThemisDB.ThemisDB.installer.yaml",
                             "ThemisDB.ThemisDB.locale.en-US.yaml"]:
                (manifests / filename).write_text("PackageVersion: 2.4.0\n")
            binary = directory / "bin"
            binary.mkdir()
            commands = {
                "winget": "#!/bin/sh\nexit 0\n",
                "gh": ('#!/bin/sh\n'
                       'if [ "$1 $2" = "release view" ]; then '
                       'echo \'{"isDraft":false,"isPrerelease":false,"publishedAt":"2026-11-23T00:00:00Z"}\'; fi\n'
                       'if [ "$1 $2" = "pr create" ]; then exit 1; fi\nexit 0\n'),
                "git": '#!/bin/sh\nif [ "$1" = "clone" ]; then mkdir -p "$3"; fi\nexit 0\n',
            }
            for name, command in commands.items():
                write_mock_command(binary, name, command)
            result = subprocess.run(
                ["pwsh", "-NoProfile", "-File", str(scripts / "submit-winget-pkgs.ps1"),
                 "-Version", "2.4.0", "-ForkOwner", "test"],
                env={**os.environ, "PATH": f"{binary}{os.pathsep}{os.environ['PATH']}", "TEMP": str(directory),
                     "GH_TOKEN": "test-only"},
                capture_output=True, text=True,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("WinGet pull request creation failed", result.stderr)

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell is required")
    def test_winget_submission_paths_and_input_validation(self):
        for identifier, version in [("ThemisDB.ThemisDB", "2.4.0"),
                                    ("ThemisDB.ThemisDB.Preview", "2.4.0-alpha"),
                                    ("ThemisDB.ThemisDB.Preview", "2.4.0")]:
            with self.subTest(identifier=identifier, version=version), tempfile.TemporaryDirectory() as temp:
                directory = Path(temp)
                scripts = directory / "scripts/release"
                scripts.mkdir(parents=True)
                shutil.copy(ROOT / "scripts/release/submit-winget-pkgs.ps1", scripts)
                relative = Path("manifests/t") / Path(*identifier.split(".")) / version
                manifests = directory / "packaging/winget" / relative
                manifests.mkdir(parents=True)
                for suffix in [".yaml", ".installer.yaml", ".locale.en-US.yaml"]:
                    (manifests / f"{identifier}{suffix}").write_text(f"PackageIdentifier: {identifier}\n")
                binary = directory / "bin"
                binary.mkdir()
                commands = {
                    "winget": "#!/bin/sh\nexit 0\n",
                    "gh": ('#!/bin/sh\nprintf "%s\\n" "$@" >> "$GH_CALL_LOG"\n'
                           'if [ "$1 $2" = "release view" ]; then '
                           'echo \'{"isDraft":false,"isPrerelease":false,"publishedAt":"2026-11-23T00:00:00Z"}\'; fi\n'
                           'exit 0\n'),
                    "git": '#!/bin/sh\nif [ "$1" = "clone" ]; then mkdir -p "$3"; fi\nexit 0\n',
                }
                for name, command in commands.items():
                    write_mock_command(binary, name, command)
                env = {**os.environ,
                       "PATH": f"{binary}{os.pathsep}{os.environ['PATH']}",
                       "TEMP": str(directory),
                       "GH_TOKEN": "test-only", "GH_CALL_LOG": str(directory / "gh-calls")}
                cmd = ["pwsh", "-NoProfile", "-File", str(scripts / "submit-winget-pkgs.ps1"),
                       "-Version", version, "-ForkOwner", "test", "-PackageIdentifier", identifier]
                result = subprocess.run(cmd, env=env, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                clone_name = f"winget-pkgs-submit-{'Preview-' if identifier.endswith('.Preview') else ''}{version}"
                clone = directory / clone_name
                self.assertTrue((clone / relative / f"{identifier}.yaml").is_file())
                gh_calls = (directory / "gh-calls").read_text()
                self.assertIn(f"**Package Identifier:** `{identifier}`", gh_calls)
                self.assertIn("--draft", gh_calls)
                for bad_version, bad_id in [("../2.4.0", identifier), ("2.4.0", "../ThemisDB"),
                                            ("2.4.0-alpha", "ThemisDB.ThemisDB")]:
                    result = subprocess.run(
                        ["pwsh", "-NoProfile", "-File", str(scripts / "submit-winget-pkgs.ps1"),
                         "-Version", bad_version, "-ForkOwner", "test", "-PackageIdentifier", bad_id],
                        env=env, capture_output=True, text=True,
                    )
                    self.assertNotEqual(result.returncode, 0)

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell is required")
    def test_winget_standalone_checks_release_and_preserves_positional_arguments(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            scripts = directory / "scripts/release"
            scripts.mkdir(parents=True)
            shutil.copy(ROOT / "scripts/release/submit-winget-pkgs.ps1", scripts)
            for identifier in ("ThemisDB.ThemisDB", "ThemisDB.ThemisDB.Preview"):
                manifests = directory / "packaging/winget/manifests/t" / Path(*identifier.split(".")) / "2.4.0"
                manifests.mkdir(parents=True)
                for suffix in (".yaml", ".installer.yaml", ".locale.en-US.yaml"):
                    (manifests / f"{identifier}{suffix}").write_text(f"PackageIdentifier: {identifier}\n")
            binary = directory / "bin"
            binary.mkdir()
            commands = {
                "winget": '#!/bin/sh\necho winget >> "$ACTION_LOG"\nexit 0\n',
                "git": '#!/bin/sh\necho git >> "$ACTION_LOG"\n'
                       'if [ "$1" = "clone" ]; then mkdir -p "$3"; fi\nexit 0\n',
                "gh": '#!/bin/sh\n'
                      'if [ "$1 $2" = "release view" ]; then\n'
                      '  printf "release %s %s\\n" "$GH_TOKEN" "$5" >> "$ACTION_LOG"\n'
                      '  [ "$GH_MISSING" = true ] && exit 1\n'
                      '  printf "%s\\n" "$RELEASE_JSON"\n'
                      'else\n'
                      '  printf "gh %s %s %s\\n" "$1" "$2" "$GH_TOKEN" >> "$ACTION_LOG"\n'
                      'fi\nexit 0\n',
            }
            for name, command in commands.items():
                write_mock_command(binary, name, command)
            env = {**os.environ,
                   "PATH": f"{binary}{os.pathsep}{os.environ['PATH']}",
                   "TEMP": str(directory),
                   "GH_TOKEN": "", "RELEASE_GH_TOKEN": "release-token", "GH_MISSING": "false",
                   "ACTION_LOG": str(directory / "actions")}
            stable = '{"isDraft":false,"isPrerelease":false,"publishedAt":"2026-11-23T00:00:00Z"}'
            preview = '{"isDraft":false,"isPrerelease":true,"publishedAt":"2026-11-23T00:00:00Z"}'
            cases = [
                (stable, "false", "ThemisDB.ThemisDB", True),
                (preview, "false", "ThemisDB.ThemisDB", False),
                (preview, "false", "ThemisDB.ThemisDB.Preview", True),
                ('{"isDraft":true,"isPrerelease":false,"publishedAt":"2026-11-23T00:00:00Z"}', "false", "ThemisDB.ThemisDB", False),
                ('{"isDraft":false,"isPrerelease":false,"publishedAt":null}', "false", "ThemisDB.ThemisDB", False),
                ('{"isDraft":false,"isPrerelease":false,"publishedAt":"today"}', "false", "ThemisDB.ThemisDB", False),
                ('{"isDraft":false,"isPrerelease":false}', "false", "ThemisDB.ThemisDB", False),
                ('{"isDraft":"false","isPrerelease":false,"publishedAt":"today"}', "false", "ThemisDB.ThemisDB", False),
                ("not json", "false", "ThemisDB.ThemisDB", False),
                (stable, "true", "ThemisDB.ThemisDB", False),
            ]
            for metadata, missing, identifier, succeeds in cases:
                with self.subTest(metadata=metadata, missing=missing, identifier=identifier):
                    log = directory / "actions"
                    log.unlink(missing_ok=True)
                    result = subprocess.run(
                        ["pwsh", "-NoProfile", "-File", str(scripts / "submit-winget-pkgs.ps1"),
                         "2.4.0", "test", "fork-token", "-PackageIdentifier", identifier],
                        env={**env, "RELEASE_JSON": metadata, "GH_MISSING": missing},
                        capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode == 0, succeeds, result.stdout + result.stderr)
                    actions = log.read_text()
                    self.assertIn("gh auth setup-git fork-token", actions)
                    self.assertIn("release release-token makr-code/ThemisDB", actions)
                    if succeeds:
                        self.assertIn("winget", actions)
                        self.assertIn("gh pr create fork-token", actions)
                    else:
                        self.assertNotIn("winget", actions)
                        self.assertNotIn("git\n", actions)
                        self.assertNotIn("gh repo", actions)
                        self.assertNotIn("gh pr", actions)


@unittest.skipUnless(
    shutil.which("cmake") and (
        (shutil.which("gcc") and shutil.which("g++")) or
        (shutil.which("clang") and shutil.which("clang++"))
    ),
    "CMake and GNU or Clang C/C++ compilers required",
)
class GgmlErrnoWorkaroundTests(unittest.TestCase):
    def configure(self, directory, apple, target=True, explicit_cerrno=False):
        dependencies = (ROOT / "cmake/Dependencies.cmake").read_text()
        after_fetch = dependencies.split(
            'add_subdirectory("${PROJECT_SOURCE_DIR}/llama.cpp" "${CMAKE_BINARY_DIR}/llama_cpp")', 1
        )[1]
        start = "if(APPLE AND TARGET ggml-base)"
        self.assertIn(start, after_fetch)
        block = start + after_fetch.split(start, 1)[1].split("endif()", 1)[0] + "endif()"
        header = "#include <cerrno>\n" if explicit_cerrno else ""
        (directory / "gguf.cpp").write_text(
            header + "#include <cstring>\nint gguf_errno() { return errno; }\n"
        )
        (directory / "helper.c").write_text("int helper(void) { return 0; }\n")
        (directory / "consumer.cpp").write_text(
            "#include <cerrno>\nint consumer_errno() { return errno; }\n"
        )
        targets = (
            "add_library(ggml-base STATIC gguf.cpp helper.c)\n"
            "add_library(consumer STATIC consumer.cpp)\n"
            "target_link_libraries(consumer PRIVATE ggml-base)\n"
        ) if target else ""
        (directory / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.16)\nproject(errno_regression LANGUAGES C CXX)\n"
            "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n"
            f"set(APPLE {'TRUE' if apple else 'FALSE'})\n" + targets + block + "\n"
        )
        cc, cxx = ("gcc", "g++") if shutil.which("gcc") and shutil.which("g++") else (
            "clang", "clang++"
        )
        result = subprocess.run(
            ["cmake", "-S", str(directory), "-B", str(directory / "build"),
             "-G", "Unix Makefiles", f"-DCMAKE_C_COMPILER={shutil.which(cc)}",
             f"-DCMAKE_CXX_COMPILER={shutil.which(cxx)}"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def build(self, directory):
        return subprocess.run(
            ["cmake", "--build", str(directory / "build")],
            capture_output=True, text=True,
        )

    def test_apple_force_include_is_cxx_only_and_private(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, apple=True)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            self.assertEqual({Path(item["file"]).name for item in commands},
                             {"gguf.cpp", "helper.c", "consumer.cpp"})
            for item in commands:
                with self.subTest(source=Path(item["file"]).name):
                    words = item["command"].split()
                    if Path(item["file"]).name == "gguf.cpp":
                        self.assertIn("-include", words)
                        self.assertEqual(words[words.index("-include") + 1], "cerrno")
                    else:
                        self.assertNotIn("-include", words)
                        self.assertNotIn("cerrno", words)

    def test_nonapple_has_no_force_include(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, apple=False, explicit_cerrno=True)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            for item in commands:
                self.assertNotIn("-include", item["command"].split())
                self.assertNotIn("cerrno", item["command"].split())

    def test_apple_without_ggml_base_configures_safely(self):
        with tempfile.TemporaryDirectory() as temp:
            self.configure(Path(temp), apple=True, target=False)

    def test_missing_cerrno_fails_without_workaround(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, apple=False)
            result = self.build(directory)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("errno", result.stdout + result.stderr)


@unittest.skipUnless(
    shutil.which("cmake") and shutil.which("clang") and shutil.which("clang++"),
    "CMake and Clang C/C++ compilers required",
)
class GgmlAppleBackendWorkaroundTests(unittest.TestCase):
    def configure(self, directory, apple=True, targets=True, compiler_id="Clang",
                  supported=True, explicit_memory=False, sdk_enum=False, cpu_target=True):
        dependencies = (ROOT / "cmake/Dependencies.cmake").read_text()
        block = dependencies.split(
            "    # The pinned ggml-metal.cpp uses std::unique_ptr without including <memory>.\n", 1
        )[1].split("    # =========================================================================", 1)[0]
        header = "#include <memory>\n" if explicit_memory else ""
        (directory / "metal.cpp").write_text(
            header + "int metal() { std::unique_ptr<int> p(new int(7)); return *p; }\n"
        )
        sdk_header = (
            "enum class SDKEnum : unsigned;\n"
            "typedef enum SDKEnum : unsigned SDKEnum;\n"
        ) if sdk_enum else ""
        (directory / "cpu.cpp").write_text(sdk_header + "int cpu() { return 0; }\n")
        (directory / "blas.cpp").write_text(sdk_header + "int blas() { return 0; }\n")
        (directory / "helper.c").write_text("int helper(void) { return 0; }\n")
        (directory / "consumer.cpp").write_text("int consumer() { return 0; }\n")
        target_definitions = (
            "add_library(ggml-metal STATIC metal.cpp helper.c)\n"
            "add_library(ggml-cpu STATIC cpu.cpp helper.c)\n"
            "add_library(ggml-blas STATIC blas.cpp helper.c)\n"
            "add_library(consumer STATIC consumer.cpp)\n"
            "target_link_libraries(consumer PRIVATE ggml-metal ggml-cpu ggml-blas)\n"
        ) if targets else ""
        if targets and not cpu_target:
            target_definitions = target_definitions.replace(
                "add_library(ggml-cpu STATIC cpu.cpp helper.c)\n", ""
            ).replace("ggml-metal ggml-cpu ggml-blas", "ggml-metal ggml-blas")
        (directory / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.16)\n"
            "project(apple_backends LANGUAGES C CXX)\n"
            "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n"
            f"set(APPLE {'TRUE' if apple else 'FALSE'})\n"
            f'set(CMAKE_CXX_COMPILER_ID "{compiler_id}")\n'
            + (f"set(_THEMIS_HAVE_ELABORATED_ENUM_BASE {'TRUE' if supported else 'FALSE'})\n"
               if supported is not None else "")
            + target_definitions + block
        )
        result = subprocess.run(
            ["cmake", "-S", str(directory), "-B", str(directory / "build"),
             "-G", "Unix Makefiles", f"-DCMAKE_C_COMPILER={shutil.which('clang')}",
             f"-DCMAKE_CXX_COMPILER={shutil.which('clang++')}"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def build(self, directory):
        return subprocess.run(
            ["cmake", "--build", str(directory / "build")],
            capture_output=True, text=True,
        )

    def test_apple_backend_flags_are_private_and_cxx_only(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            for item in commands:
                source = Path(item["file"]).name
                words = item["command"].split()
                with self.subTest(source=source):
                    self.assertEqual("-include" in words, source == "metal.cpp")
                    if source == "metal.cpp":
                        self.assertEqual(words[words.index("-include") + 1], "memory")
                    self.assertEqual(
                        "-Wno-error=elaborated-enum-base" in words,
                        source in {"cpu.cpp", "blas.cpp"},
                    )

    def test_nonapple_build_has_no_workaround_flags(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, apple=False, explicit_memory=True)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            for item in commands:
                self.assertNotIn("-include", item["command"].split())
                self.assertNotIn("-Wno-error=elaborated-enum-base", item["command"].split())

    def test_missing_memory_fails_without_workaround(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, apple=False)
            result = self.build(directory)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unique_ptr", result.stdout + result.stderr)

    def test_sdk_enum_error_becomes_warning_only_with_workaround(self):
        for supported in (False, True):
            with self.subTest(workaround=supported):
                with tempfile.TemporaryDirectory() as temp:
                    directory = Path(temp)
                    self.configure(directory, supported=supported, sdk_enum=True)
                    result = self.build(directory)
                    output = result.stdout + result.stderr
                    if supported:
                        self.assertEqual(result.returncode, 0, output)
                        self.assertIn("warning: non-defining declaration of enumeration", output)
                        self.assertNotIn("error:", output)
                    else:
                        self.assertNotEqual(result.returncode, 0, output)
                        self.assertIn("error: non-defining declaration of enumeration", output)
                    self.assertIn("-Welaborated-enum-base", output)

    def test_missing_backend_targets_configure_safely(self):
        with tempfile.TemporaryDirectory() as temp:
            self.configure(Path(temp), targets=False)

    def test_blas_sdk_enum_exception_does_not_require_cpu_target(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, cpu_target=False, supported=None, sdk_enum=True)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            blas = next(item for item in commands if Path(item["file"]).name == "blas.cpp")
            self.assertIn("-Wno-error=elaborated-enum-base", blas["command"].split())

    def test_sdk_flag_is_detected_by_compiler_probe(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            self.configure(directory, supported=None, sdk_enum=True)
            result = self.build(directory)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            commands = json.loads((directory / "build/compile_commands.json").read_text())
            for source in ("cpu.cpp", "blas.cpp"):
                item = next(item for item in commands if Path(item["file"]).name == source)
                self.assertIn("-Wno-error=elaborated-enum-base", item["command"].split())

    def test_sdk_flag_requires_supported_homebrew_clang(self):
        for compiler_id, supported in (("AppleClang", True), ("GNU", True), ("Clang", False)):
            with self.subTest(compiler=compiler_id, supported=supported):
                with tempfile.TemporaryDirectory() as temp:
                    directory = Path(temp)
                    self.configure(directory, compiler_id=compiler_id, supported=supported)
                    commands = json.loads((directory / "build/compile_commands.json").read_text())
                    for item in commands:
                        self.assertNotIn(
                            "-Wno-error=elaborated-enum-base", item["command"].split()
                        )


if __name__ == "__main__":
    unittest.main()
