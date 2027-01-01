#!/usr/bin/env python3
from __future__ import annotations

import os
import json
import sys
import subprocess
from pathlib import Path

import yaml
import pytest

_HERE = Path(__file__).resolve().parent
_TOOLS = _HERE.parent
_CI = _TOOLS / "ci"

for _p in (_TOOLS, _CI):
    if str(_p) not in sys.path:
        sys.path.insert(0, str(_p))

import check_workflow_boundaries as guard  # noqa: E402


def _write_workflow(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content.strip() + "\n", encoding="utf-8")


def _read_output_json(path: Path, name: str):
    outputs = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        key, separator, value = line.partition("=")
        if separator:
            outputs[key] = value
    return json.loads(outputs[name])


def test_reactivated_workflow_requires_docs_updates(tmp_path: Path):
    _write_workflow(
        tmp_path / ".github" / "workflows" / "09-pr-gates_test.yml",
        """
name: Test Guard
on:
  workflow_dispatch:
  pull_request:
    branches: [main]
    paths:
      - '.github/workflows/**'
permissions:
  contents: read
concurrency:
  group: ${{ github.workflow }}-${{ github.ref }}
  cancel-in-progress: true
jobs:
  guard:
    runs-on: ubuntu-latest
    steps:
      - run: echo ok
""",
    )
    _write_workflow(
        tmp_path / ".github" / "no_workflows" / "09-pr-gates_test.yml",
        "name: Old Guard\non: workflow_dispatch\n",
    )

    violations = guard.evaluate(
        [{
            "status": "R100",
            "old": ".github/no_workflows/09-pr-gates_test.yml",
            "new": ".github/workflows/09-pr-gates_test.yml",
        }],
        tmp_path,
    )

    assert any("WORKFLOW_GUIDELINES" in violation for violation in violations)
    assert any("WORKFLOW_REGISTRY" in violation for violation in violations)


def test_pull_request_paths_must_not_be_repo_wide(tmp_path: Path):
    workflow = tmp_path / ".github" / "workflows" / "guard.yml"
    _write_workflow(
       workflow,
       """
name: Broad Guard
on:
  pull_request:
    branches: [main]
    paths:
      - 'src/**'
permissions:
  contents: read
concurrency:
  group: test
  cancel-in-progress: true
jobs:
  guard:
    runs-on: ubuntu-latest
    steps:
      - run: echo ok
""",
    )

    violations = guard.validate_workflow_file(workflow)
    assert any("too broad" in violation for violation in violations)


def test_repository_size_gates_may_run_without_path_filter():
    violations = guard.validate_workflow_file(Path(".github/workflows/gate-pr-file-size.yml"))
    assert not any("must define paths" in violation for violation in violations)


def test_other_pull_request_workflows_still_require_paths(tmp_path: Path):
    workflow = tmp_path / ".github" / "workflows" / "guard.yml"
    _write_workflow(
        workflow,
        """
name: Other Gate
on:
  pull_request:
    branches: [develop]
permissions:
  contents: read
concurrency:
  group: other-${{ github.ref }}
  cancel-in-progress: true
jobs:
  guard:
    runs-on: ubuntu-latest
    steps:
      - run: echo ok
""",
    )

    violations = guard.validate_workflow_file(workflow)
    assert any("must define paths" in violation for violation in violations)


def test_pull_request_concurrency_group_must_not_use_run_id(tmp_path: Path):
    workflow = tmp_path / ".github" / "workflows" / "guard.yml"
    _write_workflow(
        workflow,
        """
name: Guard
on:
  pull_request:
    branches: [main]
    paths:
      - '.github/workflows/**'
permissions:
  contents: read
concurrency:
  group: ${{ github.workflow }}-${{ github.ref }}-${{ github.run_id }}
  cancel-in-progress: true
jobs:
  guard:
    runs-on: ubuntu-latest
    steps:
      - run: echo ok
""",
    )

    violations = guard.validate_workflow_file(workflow)
    assert any("github.run_id" in violation for violation in violations)


def test_reactivated_workflow_with_manual_dispatch_and_docs_passes(tmp_path: Path):
    workflow = tmp_path / ".github" / "workflows" / "09-pr-gates_test.yml"
    _write_workflow(
        workflow,
        """
name: Workflow Boundary Guard
on:
  pull_request:
    branches: [main, develop]
    paths:
      - '.github/workflows/**'
      - '.github/no_workflows/**'
      - '.github/WORKFLOW_GUIDELINES.md'
      - '.github/WORKFLOW_REGISTRY.md'
      - 'tools/ci/check_workflow_boundaries.py'
      - 'tools/tests/test_check_workflow_boundaries.py'
  workflow_dispatch:
permissions:
  contents: read
concurrency:
  group: ${{ github.workflow }}-${{ github.event.pull_request.number || github.ref }}
  cancel-in-progress: true
jobs:
  guard:
    runs-on: ubuntu-latest
    steps:
      - run: echo ok
""",
    )
    _write_workflow(
        tmp_path / ".github" / "no_workflows" / "09-pr-gates_test.yml",
        "name: Old Guard\non: workflow_dispatch\n",
    )
    (tmp_path / ".github" / "WORKFLOW_GUIDELINES.md").write_text("updated\n", encoding="utf-8")
    (tmp_path / ".github" / "WORKFLOW_REGISTRY.md").write_text("updated\n", encoding="utf-8")

    violations = guard.evaluate(
        [
            {
                "status": "R100",
                "old": ".github/no_workflows/09-pr-gates_test.yml",
                "new": ".github/workflows/09-pr-gates_test.yml",
            },
            {"status": "M", "path": ".github/WORKFLOW_GUIDELINES.md"},
            {"status": "M", "path": ".github/WORKFLOW_REGISTRY.md"},
        ],
        tmp_path,
    )

    assert violations == []


def test_non_yaml_workflow_directory_changes_are_not_parsed(tmp_path: Path):
    audit = tmp_path / ".github" / "workflows" / "cmake-reuse-audit.csv"
    audit.parent.mkdir(parents=True)
    audit.write_text("workflow,reusable,direct\n", encoding="utf-8")

    violations = guard.evaluate(
        [{"status": "M", "path": ".github/workflows/cmake-reuse-audit.csv"}],
        tmp_path,
    )

    assert violations == []


def test_main_returns_zero_for_irrelevant_changes(tmp_path: Path):
    diff = tmp_path / "changes.txt"
    diff.write_text("M\tREADME.md\n", encoding="utf-8")

    rc = guard.main(["--repo-root", str(tmp_path), "--diff-file", str(diff)])
    assert rc == 0


@pytest.mark.parametrize(
    "checkout",
    [
        [],
        [{"uses": "actions/checkout@v5", "if": "false"}],
        [{"uses": "actions/checkout@v5", "continue-on-error": True}],
        [{"uses": "actions/checkout@v5", "with": {"path": "other"}}],
        [{"uses": "actions/checkout@v5", "with": {"repository": "other/repo"}}],
    ],
)
def test_local_summary_requires_unconditional_checkout_in_same_job(tmp_path: Path, checkout):
    workflow = tmp_path / "summary.yml"
    workflow.write_text(
        yaml.safe_dump({
            "name": "Summary",
            "on": {"workflow_dispatch": None},
            "permissions": {"contents": "read"},
            "jobs": {
                "build": {"steps": [{"uses": "actions/checkout@v5"}]},
                "summary": {
                    "steps": checkout + [
                        {"uses": "./.github/actions/write-run-summary"},
                        {"uses": "actions/checkout@v5"},
                    ],
                },
            },
        }),
        encoding="utf-8",
    )
    violations = guard.validate_workflow_file(workflow)
    assert len(violations) == 1
    assert "job summary must check out the repository" in violations[0]


def test_local_summary_accepts_prior_checkout(tmp_path: Path):
    workflow = tmp_path / "summary.yml"
    _write_workflow(
        workflow,
        """
name: Summary
on:
  workflow_dispatch:
permissions:
  contents: read
jobs:
  summary:
    steps:
      - uses: actions/checkout@v5
        with:
          persist-credentials: false
      - uses: ./.github/actions/write-run-summary
""",
    )
    assert guard.validate_workflow_file(workflow) == []


@pytest.mark.parametrize(
    ("cancel", "accepted"),
    [
        ("${{ github.event_name == 'pull_request' }}", True),
        ("${{ github.event_name != 'pull_request' }}", False),
        (False, False),
    ],
)
def test_mixed_workflows_cancel_only_pull_requests(tmp_path: Path, cancel, accepted):
    workflow = tmp_path / "mixed.yml"
    workflow.write_text(
        yaml.safe_dump({
            "name": "Mixed workflow",
            "on": {
                "pull_request": {
                    "branches": ["develop"],
                    "paths": [".github/workflows/mixed.yml"],
                },
                "workflow_dispatch": None,
            },
            "permissions": {"contents": "read"},
            "concurrency": {"group": "mixed-${{ github.ref }}", "cancel-in-progress": cancel},
            "jobs": {"check": {"steps": [{"run": "echo ok"}]}},
        }),
        encoding="utf-8",
    )
    violations = guard.validate_workflow_file(workflow)
    assert (violations == []) is accepted


def test_repository_summary_jobs_check_out_local_action():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    violations = []
    summary_jobs = 0
    for workflow in sorted(workflows.glob("*.yml")):
        data = yaml.safe_load(workflow.read_text(encoding="utf-8"))
        summary_jobs += sum(
            step.get("uses") == "./.github/actions/write-run-summary"
            for job in data.get("jobs", {}).values()
            for step in job.get("steps", [])
        )
        guard._validate_summary_checkout(data, str(workflow), violations)
    assert summary_jobs > 0
    assert violations == []


@pytest.mark.parametrize(
    "step",
    [
        {
            "uses": "actions/checkout@v5",
            "with": {"ref": "${{ github.event.pull_request.head.sha }}"},
        },
        {
            "run": "git fetch origin ${{ github.event.pull_request.head.sha }}",
        },
        {
            "uses": "actions/checkout@v5",
            "with": {"ref": "${{ inputs.source_ref }}"},
        },
        {
            "uses": "actions/checkout@v5",
            "with": {"ref": "${{ github.base_ref || inputs.source_ref }}"},
        },
        {
            "uses": "example/action@v1",
            "with": {"source": "${{ github.event.pull_request.head.repo.clone_url }}"},
        },
        {
            "name": "Use untrusted PR head in environment",
            "env": {"SOURCE_REF": "${{ github.event.pull_request.head.ref }}"},
            "run": "git checkout \"$SOURCE_REF\"",
        },
    ],
)
def test_pull_request_target_rejects_pr_head_checkout_or_execution(tmp_path: Path, step):
    workflow = tmp_path / "unsafe.yml"
    workflow.write_text(
        yaml.safe_dump(
            {
                "name": "Unsafe target workflow",
                "on": {"pull_request_target": {"branches": ["develop"]}},
                "permissions": {"contents": "read"},
                "jobs": {"scan": {"steps": [step]}},
            }
        ),
        encoding="utf-8",
    )

    violations = guard.validate_workflow_file(workflow)
    assert any("pull_request_target" in violation and "PR-head" in violation for violation in violations)


def test_pull_request_target_allows_base_ref_only_checkout(tmp_path: Path):
    workflow = tmp_path / "safe.yml"
    workflow.write_text(
        yaml.safe_dump(
            {
                "name": "Safe target workflow",
                "on": {"pull_request_target": {"branches": ["develop"]}},
                "permissions": {"contents": "read"},
                "jobs": {
                    "scan": {
                        "steps": [
                            {
                                "uses": "actions/checkout@v5",
                                "with": {"ref": "refs/heads/${{ github.event.pull_request.base.ref }}"},
                            },
                            {"run": "git diff ${{ github.event.pull_request.base.sha }}"},
                        ]
                    }
                },
            }
        ),
        encoding="utf-8",
    )

    violations = guard.validate_workflow_file(workflow)
    assert violations == []


def test_repository_wide_validation_rejects_pull_request_target_head_checkout(tmp_path: Path):
    workflows = tmp_path / ".github" / "workflows"
    _write_workflow(
        workflows / "unsafe.yml",
        """
name: Unsafe Target
on:
  pull_request_target:
    branches: [develop]
permissions:
  contents: read
jobs:
  unsafe:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v5
        with:
          ref: ${{ github.event.pull_request.head.sha }}
""",
    )

    violations = guard.validate_all_pull_request_target_workflows(tmp_path)

    assert len(violations) == 2
    assert any("references PR-head" in violation for violation in violations)
    assert any("checks out PR-head" in violation for violation in violations)


def test_repository_wide_validation_allows_base_only_target_checkout(tmp_path: Path):
    workflows = tmp_path / ".github" / "workflows"
    _write_workflow(
        workflows / "safe.yml",
        """
name: Safe Target
on:
  pull_request_target:
    branches: [develop]
permissions:
  contents: read
jobs:
  safe:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v5
        with:
          ref: ${{ github.event.pull_request.base.sha || github.sha }}
""",
    )

    assert guard.validate_all_pull_request_target_workflows(tmp_path) == []


def test_core_gate_delegates_issue_permissions_to_build_components():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    core = yaml.safe_load((workflows / "gate-pr-core.yml").read_text(encoding="utf-8"))
    assert core["concurrency"]["cancel-in-progress"] == "${{ github.event_name == 'pull_request' }}"
    assert core["jobs"]["build-components-gate"]["permissions"]["issues"] == "write"
    rag = yaml.safe_load((workflows / "reusable-rag-phase-gate.yml").read_text(encoding="utf-8"))
    assert rag["permissions"] == {"contents": "read"}
    phase_permissions = rag["jobs"]["phase_validation"]["permissions"]
    assert phase_permissions["pull-requests"] == "write"
    assert phase_permissions["issues"] == "write"
    for phase in range(7, 11):
        caller = yaml.safe_load((workflows / f"gate-pr-rag-phase{phase}.yml").read_text(encoding="utf-8"))
        assert caller["permissions"] == {"contents": "read"}
        caller_permissions = caller["jobs"][f"phase{phase}_validation"]["permissions"]
        assert caller_permissions["pull-requests"] == "write"
        assert caller_permissions["issues"] == "write"


def test_sanitizer_gates_use_supported_ubuntu_runner():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    sanitizer = yaml.safe_load(
        (workflows / "build-sanitizer-nightly.yml").read_text(encoding="utf-8")
    )
    assert sanitizer["jobs"]["sanitizer-build"]["with"]["runs_on"] == "ubuntu-24.04"
    assert sanitizer["jobs"]["sanitizer-build"]["with"]["timeout_minutes"] == (
        "${{ github.event_name == 'pull_request' && '45' || '90' }}"
    )
    assert sanitizer["jobs"]["tsan-build"]["with"]["runs_on"] == "ubuntu-24.04"


def test_core_gate_avoids_duplicate_release_critical_build():
    root = Path(__file__).resolve().parents[2]
    core = yaml.safe_load((root / ".github/workflows/gate-pr-core.yml").read_text())
    components = yaml.safe_load(
        (root / ".github/workflows/reusable-pr-build-components-gate.yml").read_text()
    )
    assert "quality-test-build" not in core["jobs"]
    assert "quality-test-gate" not in core["jobs"]
    assert "release-critical-tests" in components["jobs"]
    assert "build-components-gate" in core["jobs"]


def test_cmake_cache_retries_disable_forced_launcher_without_resetting_toolchain():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "reusable-cmake-build.yml"
    steps = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["build"]["steps"]
    for name in ("Configure", "Build"):
        script = next(step["run"] for step in steps if step.get("name") == name)
        retry = next(line for line in script.splitlines() if 'cmake "$BUILD_DIR"' in line)
        assert "-DTHEMIS_ENABLE_COMPILER_CACHE=OFF" in retry
        assert "-DCMAKE_C_COMPILER_LAUNCHER=" in retry
        assert "-DCMAKE_CXX_COMPILER_LAUNCHER=" in retry
        assert "-DCMAKE_TOOLCHAIN_FILE=" not in retry
    scripts = "\n".join(step.get("run", "") for step in steps)
    assert 'vcpkg_binary_sources="clear;files,${vcpkg_cache_dir},readwrite"' in scripts
    assert ";nuget," not in scripts


@pytest.mark.parametrize("stage", ["Configure", "Build"])
@pytest.mark.parametrize("retry_status", [0, 9])
@pytest.mark.parametrize("nested_error", [False, True])
def test_cmake_cache_recovery_propagates_status(tmp_path: Path, stage, retry_status, nested_error):
    if nested_error and stage == "Build":
        pytest.skip("vcpkg compiler detection runs during configure")
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "reusable-cmake-build.yml"
    steps = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["build"]["steps"]
    script = next(step["run"] for step in steps if step.get("name") == stage)
    build_dir = tmp_path / "build"
    build_dir.mkdir()
    script = script.replace("${{ steps.resolve_mode.outputs.resolved_build_dir }}", str(build_dir))
    cmake = tmp_path / "cmake"
    cmake.write_text(
        '#!/bin/bash\n'
        'echo "$*" >> "$CALLS_FILE"\n'
        'if [[ "$*" == *"-DTHEMIS_ENABLE_COMPILER_CACHE=OFF"* ]]; then\n'
        '  if [[ -v CMAKE_C_COMPILER_LAUNCHER || -v CMAKE_CXX_COMPILER_LAUNCHER ]]; then exit 8; fi\n'
        '  # Arrow rediscovers sccache after the compiler-probe retry clears launchers.\n'
        '  if [[ "$SCCACHE_GHA_ENABLED" != false ]]; then\n'
        '    echo "sccache: error: Server startup failed: cache storage failed to read"\n'
        '    exit 8\n'
        '  fi\n'
        '  touch "$RETRY_DONE"\n'
        '  exit "$RETRY_STATUS"\n'
        'fi\n'
        'if [[ "$1" == "--build" && -f "$RETRY_DONE" ]]; then exit 0; fi\n'
        'if [[ "$NESTED_ERROR" == True ]]; then\n'
        '  touch -d "2000-01-01 UTC" "$RUNNER_TEMP/cmake-build-configure-start"\n'
        '  mkdir -p vcpkg/buildtrees/detect_compiler\n'
        '  echo "sccache: error: Server startup failed" > vcpkg/buildtrees/detect_compiler/config-x64-linux-rel-err.log\n'
        '  echo "error: vcpkg was unable to detect the active compiler information"\n'
        'else\n'
        '  echo "sccache: error: Server startup failed"\n'
        'fi\n'
        'exit 1\n',
        encoding="utf-8",
    )
    cmake.chmod(0o755)
    calls = tmp_path / "calls"
    env = {
        **os.environ,
        "PATH": f"{tmp_path}:{os.environ['PATH']}",
        "WORKING_DIRECTORY": str(tmp_path),
        "RUNNER_TEMP": str(tmp_path),
        "RUNNER_ARCH": "X64",
        "BUILD_DIR": str(build_dir),
        "CONFIGURE_COMMAND": "cmake --preset check",
        "BUILD_COMMAND": f"cmake --build {build_dir}",
        "CALLS_FILE": str(calls),
        "RETRY_DONE": str(tmp_path / "retry-done"),
        "RETRY_STATUS": str(retry_status),
        "TEST_STAGE": stage,
        "NESTED_ERROR": str(nested_error),
        "CMAKE_C_COMPILER_LAUNCHER": "sccache",
        "CMAKE_CXX_COMPILER_LAUNCHER": "sccache",
        "SCCACHE_GHA_ENABLED": "true",
        "GITHUB_ENV": str(tmp_path / "github-env"),
        "GITHUB_OUTPUT": str(tmp_path / "github-output"),
    }
    result = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True)
    assert result.returncode == retry_status, result.stdout + result.stderr
    commands = calls.read_text(encoding="utf-8").splitlines()
    assert len(commands) == (3 if stage == "Build" and retry_status == 0 else 2)
    assert "-DTHEMIS_ENABLE_COMPILER_CACHE=OFF" in commands[1]
    assert "-DCMAKE_TOOLCHAIN_FILE=" not in commands[1]
    assert (tmp_path / "github-env").read_text(encoding="utf-8") == "SCCACHE_GHA_ENABLED=false\n"
    if nested_error:
        assert "config-x64-linux-rel-err.log" in result.stdout
        assert "sccache: error: Server startup failed" in result.stdout


@pytest.mark.parametrize("configure_status,stale_log", [(0, False), (23, False), (23, True)])
def test_cmake_compiler_diagnostics_do_not_retry_unrelated_errors(tmp_path: Path, configure_status, stale_log):
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "reusable-cmake-build.yml"
    steps = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["build"]["steps"]
    script = next(step["run"] for step in steps if step.get("name") == "Configure")
    build_dir = tmp_path / "build"
    build_dir.mkdir()
    script = script.replace("${{ steps.resolve_mode.outputs.resolved_build_dir }}", str(build_dir))
    log = tmp_path / "vcpkg" / "buildtrees" / "detect_compiler" / "config-x64-linux-rel-err.log"
    log.parent.mkdir(parents=True)
    if stale_log:
        log.write_text("sccache: error: Server startup failed\n", encoding="utf-8")
        os.utime(log, (1, 1))
    # Ensure synthetic fresh logs compare newer even on coarse-resolution filesystems.
    command = "" if stale_log else (
        'touch -d "2000-01-01 UTC" "$RUNNER_TEMP/cmake-build-configure-start"; '
        'echo "compiler syntax error" > "$COMPILER_LOG"; '
    )
    env = {
        **os.environ,
        "WORKING_DIRECTORY": str(tmp_path),
        "RUNNER_TEMP": str(tmp_path),
        "RUNNER_ARCH": "X64",
        "CONFIGURE_COMMAND": command + f"exit {configure_status}",
        "COMPILER_LOG": str(log),
        "SCCACHE_GHA_ENABLED": "true",
        "GITHUB_ENV": str(tmp_path / "github-env"),
        "GITHUB_OUTPUT": str(tmp_path / "github-output"),
    }
    result = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True)
    assert result.returncode == configure_status, result.stdout + result.stderr
    assert ("compiler syntax error" in result.stdout) == (configure_status != 0 and not stale_log)
    assert "sccache: error: Server startup failed" not in result.stdout
    assert "Transient sccache backend failure" not in result.stdout
    assert not (tmp_path / "github-env").exists()


@pytest.mark.parametrize("directory", ["", "build-fast", "/tmp/rag-build"])
def test_cmake_resolver_honors_explicit_binary_directory(tmp_path: Path, directory):
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "reusable-cmake-build.yml"
    steps = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["build"]["steps"]
    step = next(step for step in steps if step.get("id") == "resolve_mode")
    output = tmp_path / "outputs"
    env = {
        **os.environ,
        **{key: "" for key in step["env"]},
        "PRESET": "check",
        "BUILD_DIRECTORY": directory,
        "GITHUB_OUTPUT": str(output),
    }
    subprocess.run(["bash", "-c", step["run"]], env=env, check=True, capture_output=True)
    expected = directory or "build-check"
    assert f"resolved_build_dir={expected}\n" in output.read_text(encoding="utf-8")
    assert f"cmake -S . -B {expected} -G Ninja" in output.read_text(encoding="utf-8")


def test_release_matrix_honors_sccache_backend_selection():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    workflow = yaml.safe_load((workflows / "release-build-matrix.yml").read_text(encoding="utf-8"))
    plan_step = workflow["jobs"]["prepare-release-matrix"]["steps"][0]
    matrix_script = plan_step["run"]
    assert '"id": "linux-amd64",\n        "enable_sccache_gha": True' in matrix_script
    assert '"id": "linux-arm64",\n        "enable_sccache_gha": True' in matrix_script
    assert '"id": "windows-amd64",\n        "enable_sccache_gha": True' in matrix_script
    assert '"id": "macos-arm64",\n        "enable_sccache_gha": True' in matrix_script
    assert (
        workflow["jobs"]["release-platform-matrix"]["with"]["enable_sccache_gha"]
        == "${{ matrix.enable_sccache_gha }}"
    )


def test_linux_amd64_release_uses_native_sccache_backend(tmp_path: Path):
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    matrix = yaml.safe_load((workflows / "release-build-matrix.yml").read_text(encoding="utf-8"))
    plan = matrix["jobs"]["prepare-release-matrix"]["steps"][0]
    output = tmp_path / "outputs"
    env = {
        **os.environ,
        "BUILD_MATRIX": "linux-amd64-only",
        "OS_SELECTOR": "all",
        "ARCH_SELECTOR": "all",
        "EDITION": "community",
        "BUILD_TYPE": "Release",
        "PACKAGING": "auto",
        "DISTRIBUTION": "all",
        "RUN_NUMBER": "1",
        "SOURCE_SHA": "a" * 40,
        "GITHUB_OUTPUT": str(output),
    }
    subprocess.run(["bash", "-c", plan["run"]], env=env, check=True, capture_output=True)
    lane, = _read_output_json(output, "matrix")["include"]
    assert lane["id"] == "linux-amd64"
    assert lane["release_manifest"]["source_sha"] == env["SOURCE_SHA"]
    assert lane["enable_sccache_gha"] is True
    assert "pkg-config ccache" in lane["setup_command"]
    assert "pkg-config sccache ccache" not in lane["setup_command"]
    for command in ("configure_command", "build_command"):
        assert "CMAKE_C_COMPILER_LAUNCHER=sccache" in lane[command]
        assert "CMAKE_CXX_COMPILER_LAUNCHER=sccache" in lane[command]

    reusable = yaml.safe_load((workflows / "reusable-cmake-build.yml").read_text(encoding="utf-8"))
    install = next(step for step in reusable["jobs"]["build"]["steps"]
                   if step.get("name") == "Install sccache")
    assert "inputs.enable_sccache_gha" in install["if"]
    assert matrix["jobs"]["release-platform-matrix"]["with"]["enable_sccache_gha"] == (
        "${{ matrix.enable_sccache_gha }}"
    )


def test_cache_snapshot_inventory_detects_growth_without_timestamp_churn(tmp_path: Path):
    script = Path(__file__).resolve().parents[2] / ".github/scripts/cache-directory-fingerprint.sh"
    archive_dir = tmp_path / "archives with spaces"
    downloads = tmp_path / "downloads"

    def fingerprint():
        return subprocess.run(
            ["bash", str(script), str(archive_dir), str(downloads)],
            check=True, capture_output=True, text=True,
        ).stdout.strip()

    empty = fingerprint()
    archive_dir.mkdir()
    assert fingerprint() == empty
    archive = archive_dir / "abi.zip"
    archive.write_bytes(b"completed package")
    populated = fingerprint()
    assert populated != empty
    os.utime(archive, (1, 1))
    assert fingerprint() == populated
    archive.write_bytes(b"larger completed package")
    assert fingerprint() != populated
    archive.unlink()
    assert fingerprint() == empty
    downloads.mkdir()
    (downloads / "source.tar.gz").write_bytes(b"download")
    assert fingerprint() != empty


@pytest.mark.parametrize(
    ("name", "expected_count", "share_across_jobs"),
    [("build-wave-a-gpu.yml", 4, False),
     ("build-wave-b-transaction.yml", 6, True),
     ("build-benchmarks.yml", 3, False)],
)
def test_specialized_sccache_restore_prefixes_match_source_change_keys(
    name, expected_count, share_across_jobs
):
    root = Path(__file__).resolve().parents[2]
    workflow = yaml.safe_load(
        (root / ".github/workflows" / name).read_text(encoding="utf-8")
    )
    count = 0
    for job_name, job in workflow["jobs"].items():
        for step in job.get("steps", []):
            cache = step.get("with", {})
            key = cache.get("key", "")
            if not key.startswith("sccache-"):
                continue
            count += 1
            prefix = cache["restore-keys"].strip()
            assert key.startswith(prefix), (name, job_name, key, prefix)
            assert "${{ runner.os }}" in prefix
            assert "${{ runner.arch }}" in prefix
            if share_across_jobs:
                assert "${{ github.job }}" not in prefix
                assert key.split("${{ hashFiles", 1)[0] == (
                    prefix + "${{ github.job }}-"
                )
            else:
                assert "${{ github.job }}" in prefix
                assert key.split("${{ hashFiles", 1)[0] == prefix
            assert "hashFiles" not in prefix
    assert count == expected_count


def test_pinned_release_sources_use_workflow_revision_cache_tooling():
    root = Path(__file__).resolve().parents[2]
    job = yaml.safe_load((root / ".github/workflows/reusable-cmake-build.yml").read_text())["jobs"]["build"]
    checkout = next(step for step in job["steps"]
                    if step.get("name") == "Checkout cache tooling for pinned release sources")
    assert checkout["if"] == "inputs.source_sha != ''"
    assert checkout["with"]["ref"] == "${{ github.workflow_sha }}"
    assert checkout["with"]["path"] == ".ci-cache-tools"
    assert checkout["with"]["persist-credentials"] is False
    assert set(checkout["with"]["sparse-checkout"].splitlines()) == {
        ".github/scripts/cache-directory-fingerprint.sh",
        ".github/source-provenance-policy.json",
        ".github/actions/build-telemetry/action.yml",
        "tools/ci/install_build_telemetry_wrappers.py",
        "tools/ci/build_telemetry_wrapper.py",
        "scripts/ci/release_provenance.py",
        "scripts/ci/release_build_artifact.py",
        "scripts/prepare-windows-dependencies.py",
        "triplets/x64-windows.cmake",
    }
    assert "inputs.source_sha != ''" in job["env"]["THEMIS_CACHE_TOOLS_PREFIX"]
    for name in ("cache_before", "cache_after"):
        inventory = next(step for step in job["steps"] if step.get("id") == name)
        assert "${THEMIS_CACHE_TOOLS_PREFIX}.github/scripts/" in inventory["run"]
        assert job["steps"].index(checkout) < job["steps"].index(inventory)


@pytest.mark.parametrize(
    ("runner_os", "compiler", "expected"),
    [("Windows", "msvc", "msvc-14.44.35207"),
     ("Windows", "", "msvc-14.44.35207"),
     ("Linux", "gcc", "gcc-13.3.0"),
     ("macOS", "clang", "Apple_clang_version_17.0.0")],
)
def test_cache_identity_uses_selected_compiler(tmp_path, runner_os, compiler, expected):
    root = Path(__file__).resolve().parents[2]
    steps = yaml.safe_load((root / ".github/workflows/reusable-cmake-build.yml").read_text())["jobs"]["build"]["steps"]
    initialize = next(step for step in steps if step.get("name") == "Initialize compiler and dependency cache environment")
    msvc = next(step for step in steps if step.get("name") == "Setup MSVC environment (Windows only)")
    assert steps.index(msvc) < steps.index(initialize)
    values = {
        "inputs.cache_arch": "x64", "runner.arch": "X64",
        "inputs.cache_compiler": compiler, "inputs.vcpkg_triplet": "test-triplet",
        "runner.os": runner_os, "inputs.build_mode": "default",
        "inputs.preset": "", "inputs.configure_flags": "",
        "inputs.windows_dependency_mode": "off",
    }
    script = initialize["run"]
    for key, value in values.items():
        script = script.replace("${{ " + key + " }}", value)
    assert "${{" not in script
    bin_dir = tmp_path / "bin"
    bin_dir.mkdir()
    for name, body in {
        "gcc": 'test "$1" = -dumpfullversion || exit 1\necho 13.3.0',
        "clang": 'echo "Apple clang version 17.0.0"\necho "Target: arm64-apple-darwin"',
    }.items():
        command = bin_dir / name
        command.write_text("#!/bin/bash\n" + body + "\n")
        command.chmod(0o755)
    output = tmp_path / "env"
    subprocess.run(
        ["bash", "-c", script], cwd=root,
        env={**os.environ, "PATH": f"{bin_dir}{os.pathsep}{os.environ['PATH']}",
             "VCToolsVersion": "14.44.35207", "GITHUB_WORKSPACE": str(tmp_path),
             "GITHUB_ENV": str(output)}, check=True, capture_output=True,
    )
    assert f"THEMIS_COMPILER_VERSION={expected}\n" in output.read_text()
    assert "THEMIS_VCPKG_REVISION=" in output.read_text()
    restore = next(step for step in steps if step.get("id") == "restore_cmake_cache")
    assert "env.THEMIS_VCPKG_REVISION" in restore["with"]["key"]
    for name in ("reusable-cmake-build.yml", "msvc.yml"):
        job = "build" if name.startswith("reusable") else "analyze"
        workflow = yaml.safe_load((root / ".github/workflows" / name).read_text())
        restore = next(step for step in workflow["jobs"][job]["steps"]
                       if step.get("uses") == "actions/cache/restore@v5")
        assert "'ports/**'" in restore["with"]["key"]
        assert "'triplets/**'" in restore["with"]["key"]


@pytest.mark.parametrize(
    ("workflow_name", "job_name", "restore_id", "save_name", "next_step"),
    [
        ("reusable-cmake-build.yml", "build", "restore_cmake_cache",
         "Save updated compiler and dependency cache", "Validation"),
        ("msvc.yml", "analyze", "restore_vcpkg_cache",
         "Save updated vcpkg cache before analysis", "Ensure sccache is available"),
    ],
)
def test_cache_snapshots_save_only_growth_before_downstream_failures(
    workflow_name, job_name, restore_id, save_name, next_step
):
    workflows = Path(__file__).resolve().parents[2] / ".github/workflows"
    steps = yaml.safe_load((workflows / workflow_name).read_text())["jobs"][job_name]["steps"]
    restore = next(step for step in steps if step.get("id") == restore_id)
    save = next(step for step in steps if step.get("name") == save_name)
    assert restore["uses"] == "actions/cache/restore@v5"
    assert save["uses"] == "actions/cache/save@v5"
    assert save["with"]["path"] == restore["with"]["path"]
    save_key = save["with"]["key"]
    assert "steps." + restore_id + ".outputs.cache-primary-key" in save_key
    assert "!cancelled()" in save["if"]
    assert "steps.cache_after.outputs.fingerprint != steps.cache_before.outputs.fingerprint" in save["if"]
    assert steps.index(save) < next(i for i, step in enumerate(steps) if step.get("name") == next_step)
    if workflow_name == "reusable-cmake-build.yml":
        assert "github.run_id" not in restore["with"]["key"]
        assert "github.run_attempt" not in restore["with"]["key"]
        assert "THEMIS_CACHE_GENERATION" in restore["with"]["key"]
        assert "inputs.enable_sccache_gha" in restore["with"]["key"]
        assert "-gha-" in restore["with"]["key"]
        assert "-gha-" in restore["with"]["restore-keys"]
        assert "cache-hit != 'true'" in save["if"]
        after = next(step for step in steps if step.get("id") == "cache_after")
        assert "steps.configure.outcome == 'failure'" in after["if"]
        assert len(restore["with"]["restore-keys"].strip().splitlines()) == 2
        sccache_path = next(step for step in steps if step.get("name") == "Prioritize the configured sccache binary")
        assert 'dirname "${SCCACHE_PATH}" >> "$GITHUB_PATH"' in sccache_path["run"]
        assert 'echo "SCCACHE_DISABLE=1" >> "$GITHUB_ENV"' in sccache_path["run"]
        cache_backend = next(
            step for step in steps if step.get("name") == "Detect active compiler cache backend"
        )
        assert "Cache location[: ]+" in cache_backend["run"]
        assert "100 * hits / requests" in cache_backend["run"]
    else:
        assert "github.run_id" not in restore["with"]["key"]
        assert "github.run_attempt" not in restore["with"]["key"]
        assert "steps.vcpkg.outputs.generation" in restore["with"]["key"]
        after = next(step for step in steps if step.get("id") == "cache_after")
        assert "steps.prepare_vcpkg.outcome == 'success'" in after["if"]
        prepare = next(step for step in steps if step.get("id") == "prepare_vcpkg")
        assert "$PSNativeCommandUseErrorActionPreference = $true" in prepare["run"]
        for variable in ("VCPKG_DOWNLOADS", "VCPKG_DEFAULT_BINARY_CACHE", "VCPKG_BINARY_SOURCES"):
            assert "$env:" + variable + " =" in prepare["run"]
            assert prepare["run"].index("$env:" + variable + " =") < prepare["run"].index(
                'Invoke-WithRetry -Command { & "$env:GITHUB_WORKSPACE/vcpkg/bootstrap-vcpkg.bat"'
            )


def test_windows_release_keeps_github_sccache_backend_enabled(tmp_path: Path):
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    workflow = yaml.safe_load((workflows / "release-build-matrix.yml").read_text(encoding="utf-8"))
    plan = workflow["jobs"]["prepare-release-matrix"]["steps"][0]
    output = tmp_path / "outputs"
    env = {
        **os.environ,
        "BUILD_MATRIX": "windows-amd64-only",
        "OS_SELECTOR": "all",
        "ARCH_SELECTOR": "all",
        "EDITION": "community",
        "BUILD_TYPE": "Release",
        "PACKAGING": "auto",
        "DISTRIBUTION": "all",
        "RUN_NUMBER": "1",
        "SOURCE_SHA": "a" * 40,
        "GITHUB_OUTPUT": str(output),
    }
    subprocess.run(["bash", "-c", plan["run"]], env=env, check=True, capture_output=True)
    lane = _read_output_json(output, "windows_lane")

    assert lane["id"] == "windows-amd64"
    assert lane["release_manifest"]["source_sha"] == env["SOURCE_SHA"]
    assert lane["enable_sccache_gha"] is True
    for command in ("configure_command", "build_command"):
        assert "SCCACHE_GHA_ENABLED=false" not in lane[command]
        assert "CMAKE_C_COMPILER_LAUNCHER=sccache" in lane[command]
        assert "CMAKE_CXX_COMPILER_LAUNCHER=sccache" in lane[command]


def test_vcpkg_cache_paths_match_the_installation_modes():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    reusable = yaml.safe_load((workflows / "reusable-cmake-build.yml").read_text(encoding="utf-8"))
    dependency_cache = next(
        step for step in reusable["jobs"]["build"]["steps"]
        if step.get("id") == "restore_cmake_cache"
    )
    assert "${{ env.THEMIS_VCPKG_CACHE_DIR }}" in dependency_cache["with"]["path"]
    assert "${{ env.THEMIS_VCPKG_DOWNLOADS_DIR }}" in dependency_cache["with"]["path"]
    assert "${{ github.workspace }}/vcpkg_installed" not in dependency_cache["with"]["path"]

    msvc = yaml.safe_load((workflows / "msvc.yml").read_text(encoding="utf-8"))
    steps = msvc["jobs"]["analyze"]["steps"]
    submodule_step = next(i for i, step in enumerate(steps) if step.get("id") == "vcpkg")
    cache_step = next(i for i, step in enumerate(steps) if step.get("id") == "restore_vcpkg_cache")
    assert submodule_step < cache_step
    assert "${{ github.workspace }}/vcpkg/installed" in steps[cache_step]["with"]["path"]
    assert "${{ github.workspace }}/.vcpkg-binary-cache" in steps[cache_step]["with"]["path"]
    assert "${{ steps.vcpkg.outputs.commit }}" in steps[cache_step]["with"]["key"]


@pytest.mark.parametrize(
    ("build_matrix", "os_selector", "arch_selector", "lane_id", "runs_on", "gha_enabled"),
    [
        ("linux-amd64-only", "all", "all", "linux-amd64", "ubuntu-24.04", True),
        ("os", "linux", "amd64", "linux-amd64", "ubuntu-24.04", True),
        ("linux-arm64-only", "all", "all", "linux-arm64", "ubuntu-24.04-arm", True),
        ("os", "linux", "arm64", "linux-arm64", "ubuntu-24.04-arm", True),
    ],
)
def test_linux_release_commands_keep_configured_sccache_backend(
    tmp_path: Path, build_matrix: str, os_selector: str, arch_selector: str,
    lane_id: str, runs_on: str, gha_enabled: bool
):
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    matrix = yaml.safe_load((workflows / "release-build-matrix.yml").read_text(encoding="utf-8"))
    plan = matrix["jobs"]["prepare-release-matrix"]["steps"][0]
    output = tmp_path / "outputs"
    env = {
        **os.environ,
        "BUILD_MATRIX": build_matrix,
        "OS_SELECTOR": os_selector,
        "ARCH_SELECTOR": arch_selector,
        "EDITION": "community",
        "BUILD_TYPE": "Release",
        "PACKAGING": "auto",
        "DISTRIBUTION": "all",
        "RUN_NUMBER": "1",
        "SOURCE_SHA": "a" * 40,
        "GITHUB_OUTPUT": str(output),
    }
    subprocess.run(["bash", "-c", plan["run"]], env=env, check=True, capture_output=True)
    lanes = _read_output_json(output, "matrix")["include"]
    assert len(lanes) == 1
    lane = lanes[0]
    assert lane["id"] == lane_id
    assert lane["release_manifest"]["source_sha"] == env["SOURCE_SHA"]
    assert lane["runs_on"] == runs_on
    assert lane["enable_sccache_gha"] is gha_enabled
    assert "pkg-config ccache" in lane["setup_command"]
    assert "pkg-config sccache ccache" not in lane["setup_command"]

    reusable = yaml.safe_load((workflows / "reusable-cmake-build.yml").read_text(encoding="utf-8"))
    job = reusable["jobs"]["build"]
    assert job["env"]["SCCACHE_GHA_ENABLED"] == "${{ inputs.enable_sccache_gha }}"
    configure_sccache = next(
        step for step in job["steps"] if step.get("name") == "Configure sccache environment"
    )
    install_sccache = next(step for step in job["steps"] if step.get("name") == "Install sccache")
    assert configure_sccache["if"] == (
        "steps.reuse_validate.outcome != 'success' && inputs.enable_sccache_gha"
    )
    assert install_sccache["if"] == (
        "steps.reuse_validate.outcome != 'success' && inputs.enable_sccache_gha "
        "&& !(runner.os == 'Windows' "
        "&& inputs.windows_dependency_mode == 'prepare')"
    )

    bin_dir = tmp_path / "bin"
    bin_dir.mkdir()
    cmake = bin_dir / "cmake"
    cmake.write_text(
        '#!/bin/bash\n'
        'test "$SCCACHE_GHA_ENABLED" = "$EXPECTED_SCCACHE_GHA_ENABLED" || exit 1\n'
        'test "$CMAKE_C_COMPILER_LAUNCHER" = sccache || exit 1\n'
        'test "$CMAKE_CXX_COMPILER_LAUNCHER" = sccache || exit 1\n'
        'echo "configured sccache backend preserved"\n',
        encoding="utf-8",
    )
    cmake.chmod(0o755)
    env.update({
        "GITHUB_WORKSPACE": str(tmp_path),
        "PATH": f"{bin_dir}{os.pathsep}{os.environ['PATH']}",
        "SCCACHE_GHA_ENABLED": str(lane["enable_sccache_gha"]).lower(),
        "EXPECTED_SCCACHE_GHA_ENABLED": str(gha_enabled).lower(),
    })
    for command in ("configure_command", "build_command"):
        result = subprocess.run(
            ["bash", "-c", lane[command]], cwd=tmp_path, env=env,
            check=True, capture_output=True, text=True,
        )
        assert "configured sccache backend preserved" in result.stdout


def test_custom_cmake_callers_declare_binary_directories():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    expected = {
        "build-clang-fast.yml": {"build-clang-fast"},
        "build-sanitizer-nightly.yml": {"build-sanitizer", "build-tsan"},
        "edition-hyperscaler-ci.yml": {"build-hyperscaler"},
        "gate-pr-rag-eval.yml": {"/tmp/rag-build"},
        "security-fuzzing.yml": {"build-afl", "build-fuzz"},
    }
    for name, directories in expected.items():
        jobs = yaml.safe_load((workflows / name).read_text(encoding="utf-8"))["jobs"]
        actual = {
            job["with"]["build_directory"]
            for job in jobs.values()
            if job.get("uses") == "./.github/workflows/reusable-cmake-build.yml"
        }
        assert actual == directories
    matrix = yaml.safe_load((workflows / "release-build-matrix.yml").read_text(encoding="utf-8"))
    assert any(
        job.get("with", {}).get("build_directory") == "${{ matrix.build_directory }}"
        for job in matrix["jobs"].values()
    )


def test_docker_nested_concurrency_groups_do_not_collide():
    workflows = Path(__file__).resolve().parents[2] / ".github" / "workflows"
    platform = yaml.safe_load((workflows / "reusable-docker-image-platform.yml").read_text(encoding="utf-8"))
    cache = yaml.safe_load((workflows / "reusable-llm-model-cache.yml").read_text(encoding="utf-8"))
    parent = yaml.safe_load((workflows / "release-docker-image.yml").read_text(encoding="utf-8"))
    assert parent["jobs"]["build-platforms"]["strategy"]["matrix"]["platform"] == [
        "linux/amd64", "linux/arm64",
    ]

    def resolve_group(workflow, target):
        group = workflow["concurrency"]["group"]
        for expression, value in {
            "github.workflow": "Release: Docker Image Consumer",
            "github.ref": "refs/heads/develop",
            "inputs.platform": target,
            "inputs.llm_model": "tinyllama",
            "inputs.cache_key_suffix": "develop",
        }.items():
            group = group.replace("${{ " + expression + " }}", value)
        assert "${{" not in group
        assert workflow["concurrency"]["cancel-in-progress"] is False
        return group

    amd64 = resolve_group(platform, "linux/amd64")
    arm64 = resolve_group(platform, "linux/arm64")
    model = resolve_group(cache, "linux/amd64")
    assert len({amd64, arm64, model}) == 3
    assert model == resolve_group(cache, "linux/arm64")
    assert not any(group.startswith("docker-image-") for group in (amd64, arm64, model))


def test_docker_local_export_avoids_attestation_manifest_and_uses_native_runners():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "reusable-docker-image-platform.yml"
    build = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["build"]
    assert build["runs-on"] == "${{ inputs.platform == 'linux/arm64' && 'ubuntu-24.04-arm' || 'ubuntu-24.04' }}"
    candidate = next(step for step in build["steps"] if step.get("id") == "build-candidate")["with"]
    push = "${{ (inputs.push_to_registry == true || inputs.push_to_registry == 'true') && !inputs.dry_run }}"
    assert candidate["push"] == candidate["provenance"] == candidate["sbom"] == push
    assert candidate["load"] == "${{ ! ((inputs.push_to_registry == true || inputs.push_to_registry == 'true') && !inputs.dry_run) }}"
    assert candidate["target"] == "runtime"


def test_wave4_smoke_runs_benchmark_with_build_runtime_and_transfers_results():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "benchmark-gate.yml"
    jobs = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]
    build = jobs["build-wave4-release-gates"]["with"]
    assert "--preset linux-release" in build["configure_command"]
    assert "-DTHEMIS_BUILD_BENCHMARKS=ON" in build["configure_command"]
    assert "--target bench_w4a_release_gates" in build["build_command"]
    results = Path(build["artifact_paths"])
    assert results == Path("benchmark-artifacts/w4a_release_gates.json")
    assert "./build-linux-release/bin/bench_w4a_release_gates" in build["validation_command"]
    assert f"--benchmark_out={results.as_posix()}" in build["validation_command"]
    assert "BENCHMARK_SEED=42" in build["validation_command"]
    steps = jobs["run-wave4-release-gates"]["steps"]
    download = next(step for step in steps if step.get("uses", "").startswith("actions/download-artifact@"))
    assert download["with"]["name"] == build["artifact_name"]
    assert download["with"]["path"] == results.parent.as_posix()
    compare = next(step["run"] for step in steps if "report_variance.py" in step.get("run", ""))
    assert f"--input {results.as_posix()}" in compare
    assert "--no-gates" in compare
    assert "--baseline" not in compare
    assert "validate_benchmark_smoke.py" in compare
    assert "--wave4-manifest benchmarks/wave4/release_gate_manifest.json" in compare
    assert "not a performance gate" in yaml.safe_load(workflow.read_text(encoding="utf-8"))["name"]


def test_expectations_diagnostic_cannot_succeed_on_incomplete_or_failed_execution():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "benchmark-performance-gate.yml"
    data = yaml.safe_load(workflow.read_text(encoding="utf-8"))
    assert "not a performance gate" in data["name"]
    report = data["jobs"]["report"]
    assert "always()" in report["if"]
    assert "skipped" not in report["if"]
    steps = report["steps"]
    conclusion = next(step for step in steps if step["name"] == "Enforce diagnostic completeness")
    assert "always()" in conclusion["if"]
    assert '!= "success"' in conclusion["run"]
    assert '!= "PASS"' in conclusion["run"]


def test_coverage_installs_real_test_and_storage_dependencies():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "coverage-report-nightly.yml"
    data = yaml.safe_load(workflow.read_text(encoding="utf-8"))
    assert data["env"]["THEMIS_ALLOW_MISSING_ROCKSDB"] == "OFF"
    steps = data["jobs"]["coverage-collection"]["steps"]
    install = next(step["run"] for step in steps if step.get("name") == "Install coverage tools")
    for package in ("librocksdb-dev", "nlohmann-json3-dev", "libgtest-dev", "libgmock-dev", "libpugixml-dev"):
        assert package in install.split()
    configure = next(step["run"] for step in steps if step.get("name") == "CMake configure (with coverage enabled)")
    assert "-DTHEMIS_BUILD_TESTS=ON" in configure
    assert "-DTHEMIS_ALLOW_MISSING_ROCKSDB=OFF" in configure


def test_rag_version_gate_installs_test_dependencies():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "gate-pr-rag-version.yml"
    job = yaml.safe_load(workflow.read_text(encoding="utf-8"))["jobs"]["reindex_decision_tests"]
    assert job["uses"] == "./.github/workflows/reusable-cmake-build.yml"
    install = job["with"]["setup_command"]
    for package in ("libgtest-dev", "libgmock-dev"):
        assert package in install.split()
    configure = job["with"]["configure_command"]
    assert "-DTHEMIS_BUILD_TESTS=ON" in configure


def test_rag_version_label_job_has_write_permissions():
    workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "gate-pr-rag-version.yml"
    data = yaml.safe_load(workflow.read_text(encoding="utf-8"))
    label_permissions = data["jobs"]["apply-release-critical-label"]["permissions"]
    assert label_permissions["issues"] == "write"
    assert label_permissions["pull-requests"] == "write"


@pytest.mark.parametrize(
    ("body", "introduced", "exit_code"),
    [
        ("uses: ./.github/workflows/reusable.yml", True, 0),
        ("steps:\n      - uses: ./.github/actions/local", True, 0),
        ("steps:\n      - uses: vendor/action@" + "a" * 40 + " # pinned", True, 0),
        ("steps:\n      - uses: vendor/action@v1", True, 1),
        ("steps:\n      - uses: vendor/action@v1", False, 0),
        ("steps:\n      - run: |\n          git push origin HEAD", True, 1),
        ("steps:\n      - run: git push origin HEAD", True, 1),
        ('steps:\n      - run: "git push origin HEAD"', True, 1),
        ("steps:\n      - run: 'git push origin HEAD'", True, 1),
        ("steps:\n      - run: |\n          git push origin HEAD", False, 0),
        ("steps:\n      - run: echo check\n        continue-on-error: true", True, 1),
        ("steps:\n      - continue-on-error: true\n        run: echo check", True, 1),
        ("steps:\n      - run: echo check\n        continue-on-error: true", False, 0),
    ],
)
def test_core_preflight_local_refs_comments_and_new_policy_violations(
    tmp_path: Path, monkeypatch, body, introduced, exit_code
):
    source = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "gate-pr-core.yml"
    data = yaml.safe_load(source.read_text(encoding="utf-8"))
    step = next(
        step for step in data["jobs"]["preflight-ci-policy"]["steps"]
        if step.get("name") == "Run workflow preflight checks"
    )
    code = step["run"].split("python3 - <<'PY'\n", 1)[1].rsplit("\nPY", 1)[0]
    workflow = tmp_path / ".github" / "workflows" / "test.yml"
    text = "name: Test\non: workflow_dispatch\npermissions:\n  contents: read\njobs:\n  check:\n    " + body + "\n"
    _write_workflow(workflow, text)
    changed = tmp_path / "changed-files.txt"
    changed.write_text(".github/workflows/test.yml\n", encoding="utf-8")
    code = code.replace('"/tmp/changed_files.txt"', repr(str(changed)))
    diff = "\n".join("+" + line for line in text.splitlines()) if introduced else ""
    monkeypatch.setattr(
        subprocess, "run",
        lambda *args, **kwargs: subprocess.CompletedProcess(args[0], 0, stdout=diff),
    )
    monkeypatch.setenv("BASE_SHA", "base-sha")
    monkeypatch.chdir(tmp_path)
    try:
        exec(compile(code, str(source), "exec"), {})
    except SystemExit as exc:
        assert exc.code == exit_code
    else:
        assert exit_code == 0


def test_core_preflight_uses_event_base_sha():
    source = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "gate-pr-core.yml"
    data = yaml.safe_load(source.read_text(encoding="utf-8"))
    step = next(
        step for step in data["jobs"]["preflight-ci-policy"]["steps"]
        if step.get("name") == "Run workflow preflight checks"
    )
    run = step["run"]

    assert 'github.event.pull_request.base.sha' in run
    assert 'github.event.before' in run
    assert 'git diff --name-only "${BASE_SHA}" HEAD' in run
    assert "os.environ['BASE_SHA']" in run


def test_merge_readiness_requires_final_runtime_api_gate(tmp_path: Path):
    workflow = tmp_path / ".github" / "workflows" / "gate-pr-merge-readiness.yml"
    workflow.parent.mkdir(parents=True, exist_ok=True)
    workflow.write_text(
        """
name: "Gate: PR Merge Readiness"
on:
  pull_request:
    branches: [develop, community]
    paths:
      - '.github/workflows/**'
      - '.github/WORKFLOW_GUIDELINES.md'
permissions:
  contents: read
concurrency:
  group: ${{ github.event.pull_request.number || github.ref }}
  cancel-in-progress: true
jobs:
  call-community-failclosed:
    uses: ./.github/workflows/gate-pr-community-failclosed.yml
  call-final-runtime-api:
    if: github.event_name == 'pull_request' && (github.base_ref == 'develop' || github.base_ref == 'community')
    uses: ./.github/workflows/gate-pr-final-runtime-api.yml
  merge-readiness:
    needs:
      - call-community-failclosed
      - call-final-runtime-api
    if: always() && github.event_name == 'pull_request'
    runs-on: ubuntu-latest
    steps:
      - name: Evaluate gate outcomes
        id: evaluate
        run: |
          runtime_result="${{ needs.call-final-runtime-api.result }}"
          runtime_icon=$( [[ "$runtime_result" == 'success' || "$runtime_result" == 'skipped' ]] && echo '✅' || echo '❌' )
          echo "runtime_icon=${runtime_icon}" >> "$GITHUB_OUTPUT"
      - name: Post merge readiness comment
        uses: ./.github/actions/post-failure-comment
        with:
          checklist: |
            - ${{ steps.evaluate.outputs.runtime_icon }} Final Runtime API (`${{ needs.call-final-runtime-api.result }}`)
""".strip() + "\n",
        encoding="utf-8",
    )

    violations = guard.validate_workflow_file(workflow)
    assert not violations

    text = workflow.read_text(encoding="utf-8")
    parsed = yaml.safe_load(text)
    jobs = parsed["jobs"]
    assert "call-final-runtime-api" in jobs
    assert jobs["call-final-runtime-api"]["uses"] == "./.github/workflows/gate-pr-final-runtime-api.yml"
    assert "call-final-runtime-api" in jobs["merge-readiness"]["needs"]
    assert "needs.call-final-runtime-api.result" in text
    assert "Final Runtime API" in text

    repo_workflow = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "gate-pr-merge-readiness.yml"
    if not repo_workflow.exists():
        pytest.skip(f"real workflow not available at {repo_workflow}")
    repo_text = repo_workflow.read_text(encoding="utf-8")
    repo_parsed = yaml.safe_load(repo_text)
    needs_list = repo_parsed["jobs"]["merge-readiness"].get("needs", [])
    if isinstance(needs_list, str):
        needs_list = [needs_list]
    assert "call-final-runtime-api" in repo_parsed["jobs"]
    assert "call-final-runtime-api" in needs_list
    assert "needs.call-final-runtime-api.result" in repo_text
    assert "Final Runtime API" in repo_text