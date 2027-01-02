import ast
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
WORKFLOWS = ROOT / ".github" / "workflows"

SARIF_UPLOAD_POLICY_CASES = (
    ("scheduled", "schedule", True, False, True),
    ("direct internal PR", "pull_request", None, True, True),
    ("direct fork PR", "pull_request", None, False, False),
    ("reusable PR default dry-run", "pull_request", True, True, False),
    ("reusable internal PR live", "pull_request", False, True, True),
    ("reusable fork PR live input", "pull_request", False, False, False),
    ("manual default dry-run", "workflow_dispatch", True, True, False),
    ("manual live scan", "workflow_dispatch", False, True, True),
    ("reusable push default dry-run", "push", True, True, False),
    ("reusable push live scan", "push", False, True, True),
)


def load_workflow(name: str) -> dict:
    return yaml.safe_load((WORKFLOWS / name).read_text(encoding="utf-8"))


def evaluate_sarif_upload_condition(
    condition: str,
    event_name: str,
    dry_run: bool | None,
    same_repository_pr: bool,
) -> bool:
    replacements = {
        "always()": "True",
        "github.event.pull_request.head.repo.full_name == github.repository": str(same_repository_pr),
        "github.event_name == 'schedule'": str(event_name == "schedule"),
        "github.event_name == 'pull_request'": str(event_name == "pull_request"),
        "github.event_name != 'pull_request'": str(event_name != "pull_request"),
        "inputs.dry_run != true": str(dry_run is not True),
    }
    for token in sorted(replacements, key=len, reverse=True):
        condition = condition.replace(token, replacements[token])
    condition = condition.replace("&&", " and ").replace("||", " or ")
    tree = ast.parse(condition, mode="eval")

    def evaluate(node: ast.AST) -> bool:
        if isinstance(node, ast.Expression):
            return evaluate(node.body)
        if isinstance(node, ast.Constant) and isinstance(node.value, bool):
            return node.value
        if isinstance(node, ast.BoolOp) and isinstance(node.op, (ast.And, ast.Or)):
            values = [evaluate(value) for value in node.values]
            return all(values) if isinstance(node.op, ast.And) else any(values)
        raise AssertionError(f"Unsupported SARIF condition expression: {ast.dump(node)}")

    return evaluate(tree)


class WorkflowDryRunContractTests(unittest.TestCase):
    def test_wave_a_gpu_build_disables_unrelated_llm_in_both_modes(self) -> None:
        workflow = load_workflow("wave-a-gpu-ci-execution.yml")
        steps = workflow["jobs"]["phase2-build-gpu-module"]["steps"]
        configure = next(
            step["run"] for step in steps
            if step.get("name") == "Configure CMake (GPU optional, CPU fallback)"
        )
        gpu, cpu = configure.split("\nelse\n", 1)
        for mode, expected in ((gpu, "ON"), (cpu, "OFF")):
            self.assertIn(f"-DTHEMIS_ENABLE_GPU={expected}", mode)
            self.assertIn(f"-DTHEMIS_ENABLE_CUDA={expected}", mode)
            self.assertIn("-DTHEMIS_ENABLE_LLM=OFF", mode)
        for job_name in ("phase2-build-gpu-module", "phase3-test-execution"):
            setup = next(
                step["run"]
                for step in workflow["jobs"][job_name]["steps"]
                if step.get("name") in {"Setup build environment", "Setup test environment"}
            )
            self.assertIn("libyaml-cpp-dev", setup)

    def test_mainline_full_suite_runs_for_each_develop_push(self) -> None:
        triggers = load_workflow("build-mainline.yml").get(
            True, load_workflow("build-mainline.yml").get("on", {})
        )
        self.assertIn("push", triggers)
        self.assertEqual(triggers["push"]["branches"], ["develop"])
        self.assertIn("CMakeLists.txt", triggers["push"]["paths"])
        self.assertIn("src/**", triggers["push"]["paths"])
        self.assertNotIn(".github/workflows/**", triggers["push"]["paths"])
        workflow = load_workflow("build-mainline.yml")
        self.assertIn("github.event_name == 'push'", workflow["concurrency"]["cancel-in-progress"])
        self.assertIn("github.event_name == 'push'", workflow["concurrency"]["group"])

    def test_long_soak_is_manual_and_bounded(self) -> None:
        workflow = load_workflow("build-benchmarks.yml")
        soak = workflow["jobs"]["wave-d-soak-tests"]
        self.assertEqual(soak["timeout-minutes"], 720)
        self.assertNotIn("github.event_name == 'schedule'", soak["if"])
        self.assertIn("github.event_name == 'workflow_dispatch'", soak["if"])

    def test_post_merge_heavy_scans_are_build_path_scoped(self) -> None:
        codeql = load_workflow("security-codeql.yml").get(
            True, load_workflow("security-codeql.yml").get("on", {})
        )
        self.assertNotIn("push", codeql)
        self.assertIn("schedule", codeql)
        self.assertIn("workflow_dispatch", codeql)

    def test_pr_core_heavy_steps_are_changed_scope_gated(self) -> None:
        workflow = load_workflow("gate-pr-core.yml")
        steps = workflow["jobs"]["preflight-ci-policy"]["steps"]
        by_name = {step.get("name"): step for step in steps}
        self.assertIn("Classify changed files for focused PR checks", by_name)
        for name, output in (
            ("Test test-registration guard", "cmake"),
            ("Test CMake registration contracts", "cmake"),
            ("Validate centralized publishing metadata", "publishing"),
            ("Test final runtime inference gate configuration", "runtime"),
            ("Test transaction evidence gate", "transaction"),
            ("Test deployment runtime and package guards", "deployment"),
        ):
            self.assertIn(
                f"steps.scope.outputs.{output}",
                by_name[name]["if"],
            )
        self.assertIn(
            "steps.scope.outputs.workflow",
            by_name["Test workflow automation contracts"]["if"],
        )
        self.assertIn(
            "steps.scope.outputs.automation",
            by_name["Test roadmap issue automation"]["if"],
        )
        self.assertEqual(
            workflow["jobs"]["build-components-gate"]["if"],
            "github.event_name == 'pull_request' && needs.preflight-ci-policy.outputs.build == 'true'",
        )

    def test_mainline_status_projector_skips_cancelled_source_runs(self) -> None:
        workflow = load_workflow("reusable-mainline-job-status.yml")
        self.assertEqual(
            workflow["jobs"]["project"]["if"],
            "github.event.workflow_run.conclusion == 'success'",
        )

    def test_wave_a_runner_disables_llm_and_external_toolchain_fallback(self) -> None:
        script = (ROOT / "scripts" / "run_wave_a_gpu_tests.sh").read_text(
            encoding="utf-8"
        )
        self.assertIn('set -euo pipefail', script)
        self.assertIn("-DTHEMIS_BUILD_TESTS=ON", script)
        self.assertIn("-DTHEMIS_ENABLE_LLM=OFF", script)
        self.assertIn('ctest --test-dir "$build_dir"', script)
        self.assertIn("--output", script)
        self.assertNotIn("|| true", script)

    def test_heavy_analysis_uses_periodic_triggers_not_all_pushes(self) -> None:
        for name in ("msvc.yml", "build-sanitizer-nightly.yml", "wave-a-gpu-ci-execution.yml"):
            triggers = load_workflow(name).get(
                True, load_workflow(name).get("on", {})
            )
            self.assertNotIn("push", triggers)
            self.assertNotIn("pull_request", triggers)
            self.assertIn("schedule", triggers)
            self.assertIn("workflow_dispatch", triggers)

    def test_dependency_scan_is_manifest_scoped_on_pr_and_weekly(self) -> None:
        triggers = load_workflow("crda.yml").get(
            True, load_workflow("crda.yml").get("on", {})
        )
        self.assertEqual(
            triggers["pull_request"]["types"],
            ["opened", "synchronize", "reopened", "ready_for_review"],
        )
        self.assertIn("vcpkg.json", triggers["pull_request"]["paths"])
        self.assertIn("**/package-lock.json", triggers["pull_request"]["paths"])
        self.assertIn("schedule", triggers)

    def test_dast_security_tooling_is_immutable(self) -> None:
        workflow_text = (
            WORKFLOWS / "security-dast-zap.yml"
        ).read_text(encoding="utf-8")
        for action in ("action-api-scan", "action-full-scan"):
            match = re.search(
                rf"zaproxy/{action}@([0-9a-f]{{40}})",
                workflow_text,
            )
            self.assertIsNotNone(match)
        self.assertIn(
            "ghcr.io/zaproxy/zaproxy@sha256:d0fa70b1d435b883ed66ab97f8b50a5406dc75e9fbaeef80a8884293c8f9437c",
            workflow_text,
        )
        self.assertNotIn("ghcr.io/zaproxy/zaproxy:stable", workflow_text)

    def test_ctest_evidence_monitor_fails_closed_for_missing_or_expired_artifacts(self) -> None:
        workflow = load_workflow("maintenance-ctest-evidence-monitor.yml")
        triggers = workflow.get(True, workflow.get("on", {}))
        self.assertEqual(triggers["schedule"], [{"cron": "5 12 * * *"}])
        self.assertEqual(workflow["permissions"], {"actions": "read", "contents": "read"})
        job = workflow["jobs"]["inspect-latest-develop-evidence"]
        script = job["steps"][0]["run"]
        self.assertIn("Current develop commit", script)
        self.assertNotIn(".head_sha == $sha", script)
        self.assertIn("Evidence commit", script)
        self.assertIn("Missing required CTest evidence artifact", script)
        self.assertIn("expired or has no expiry metadata", script)
        self.assertIn("for platform in linux windows", script)

    def test_latest_ci_failure_contracts_are_explicit(self) -> None:
        coverage = (
            WORKFLOWS / "coverage-report-nightly.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("libtbb-dev", coverage)

        sanitizer = load_workflow("build-sanitizer-nightly.yml")
        self.assertIs(sanitizer["concurrency"]["cancel-in-progress"], False)
        sanitizer_text = (WORKFLOWS / "build-sanitizer-nightly.yml").read_text(
            encoding="utf-8"
        )
        self.assertIn("--parallel 4", sanitizer_text)
        self.assertNotIn("--parallel 8", sanitizer_text)

        governance = (
            WORKFLOWS / "compliance-governance-gates.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("--observe-only", governance)

        cmake_dependencies = (
            ROOT / "cmake" / "Dependencies.cmake"
        ).read_text(encoding="utf-8")
        self.assertIn("oneTBB is required when THEMIS_ENABLE_LLM=ON", cmake_dependencies)

    def test_mainline_windows_ctest_scopes_pushes_and_preserves_scheduled_full_suite(self) -> None:
        workflow = load_workflow("reusable-mainline-validation-gates.yml")
        lane = workflow["jobs"]["windows-ctest"]["with"]
        self.assertEqual(lane["runs_on"], "windows-latest")
        self.assertEqual(lane.get("ctest_preset", ""), "")
        self.assertEqual(lane["artifact_retention_days"], "90")
        self.assertEqual(
            lane["artifact_name"],
            "ctest-evidence-windows-${{ github.sha }}-${{ github.run_id }}",
        )
        self.assertIn("cmake --build --preset windows-debug", lane["build_command"])
        self.assertIn("themis_release_critical_tests", lane["build_command"])
        self.assertIn("inputs.windows_full_suite", lane["build_command"])
        self.assertIn("THEMIS_CTEST_DISABLE_ON_DEMAND_BUILD=1", lane["validation_command"])
        self.assertIn("--label-regex release_critical", lane["validation_command"])
        self.assertIn("inputs.windows_full_suite", lane["validation_command"])
        self.assertEqual(
            lane["ctest_label_filter"],
            "${{ inputs.windows_full_suite && '' || 'release_critical' }}",
        )
        self.assertIn("--no-tests=error", lane["validation_command"])
        self.assertIn("--output-junit", lane["validation_command"])

        evidence_chain = load_workflow("release-evidence-chain.yml")
        artifact_check = next(
            step["run"]
            for step in evidence_chain["jobs"]["capture-evidence"]["steps"]
            if step.get("name") == "Resolve artifact and SBOM digests"
        )
        self.assertIn("for platform in linux windows", artifact_check)

    def test_mainline_linux_ctest_and_benchmarks_scope_push_runs(self) -> None:
        workflow = load_workflow("reusable-mainline-validation-gates.yml")
        linux = workflow["jobs"]["linux-ctest"]["with"]
        benchmarks = workflow["jobs"]["benchmarks"]["with"]

        self.assertIn("inputs.linux_full_suite", linux["build_command"])
        self.assertIn("themis_release_critical_tests", linux["build_command"])
        self.assertIn("inputs.linux_full_suite", linux["validation_command"])
        self.assertIn("--label-regex release_critical", linux["validation_command"])
        self.assertEqual(
            linux["ctest_label_filter"],
            "${{ inputs.linux_full_suite && '' || 'release_critical' }}",
        )
        self.assertIn("inputs.benchmark_full_suite", benchmarks["build_targets"])
        self.assertIn("themis_benchmarks_all_eligible", benchmarks["build_targets"])
        self.assertIn(
            "themis_wave_a_server_query_storage_transaction_benchmarks",
            benchmarks["build_targets"],
        )
        self.assertIn(
            "themis_wave_a_search_index_tensor_graph_llm_benchmarks",
            benchmarks["build_targets"],
        )

        cmake_workflow = load_workflow("reusable-cmake-build.yml")
        summary_step = next(
            step
            for step in cmake_workflow["jobs"]["build"]["steps"]
            if step.get("name") == "Validate and summarize full CTest evidence"
        )
        self.assertEqual(
            summary_step["env"]["PYTHON"],
            "${{ runner.os == 'Windows' && 'python' || 'python3' }}",
        )
        self.assertIn('"$PYTHON" tools/ci/summarize_ctest_evidence.py', summary_step["run"])
        self.assertIn("windows_ctest_result", workflow["jobs"]["gate-summary"]["outputs"])

    def test_privileged_release_builds_restore_but_do_not_write_caches(self) -> None:
        for name in ("release-mainline.yml", "release-nightly.yml"):
            workflow = load_workflow(name)
            matrix = workflow["jobs"]["build-matrix"]
            self.assertIn("cache_write_enabled", matrix["with"])
            if name == "release-nightly.yml":
                self.assertIs(matrix["with"]["cache_write_enabled"], True)
                self.assertIn("inputs.source_run_id == ''", matrix["if"])
            else:
                self.assertIn(
                    "github.event_name != 'workflow_run'",
                    matrix["with"]["cache_write_enabled"],
                )

        matrix = load_workflow("release-build-matrix.yml")
        self.assertIn("cache_write_enabled", matrix[True]["workflow_call"]["inputs"])
        self.assertEqual(
            matrix["jobs"]["release-platform-matrix"]["with"]["cache_write_enabled"],
            "${{ inputs.cache_write_enabled }}",
        )

        reusable = load_workflow("reusable-cmake-build.yml")
        save = next(
            step for step in reusable["jobs"]["build"]["steps"]
            if step.get("name") == "Save updated compiler and dependency cache"
        )
        self.assertIn("inputs.cache_write_enabled", save["if"])

    def test_nightly_docker_timeout_leaves_summary_headroom(self) -> None:
        workflow = load_workflow("release-nightly.yml")
        job = workflow["jobs"]["publish-docker"]
        build = next(
            step for step in job["steps"]
            if step.get("id") == "build-candidate"
        )
        self.assertLessEqual(job["timeout-minutes"], 240)
        self.assertLessEqual(build["timeout-minutes"], job["timeout-minutes"] - 15)

    def test_nightly_release_is_explicitly_dispatched_by_package_gate(self) -> None:
        nightly = load_workflow("release-nightly.yml")
        guard = next(
            step for step in nightly["jobs"]["check-changes"]["steps"]
            if step.get("name") == "Validate scheduled Mainline dispatch identity"
        )
        self.assertEqual(
            guard["if"],
            "inputs.source_run_id != ''",
        )
        self.assertIn("inputs.source_run_id", guard["env"]["SOURCE_RUN_ID"])
        self.assertIn('.event == "schedule"', guard["run"])
        self.assertIn('.head_branch == "develop"', guard["run"])
        self.assertIn('.head_sha == $sha', guard["run"])
        self.assertIn("exit 1", guard["run"])
        triggers = nightly.get(True, nightly.get("on", {}))
        self.assertNotIn("workflow_run", triggers)
        mainline = load_workflow("build-mainline.yml")
        dispatch = mainline["jobs"]["dispatch-nightly-release"]
        self.assertIn("github.event_name == 'schedule'", dispatch["if"])
        self.assertIn(
            "needs.step2-platform-matrix.outputs.runtime_gate_result == 'success'",
            dispatch["if"],
        )

    def test_nightly_reuses_exact_mainline_run_packages(self) -> None:
        nightly = load_workflow("release-nightly.yml")
        jobs = nightly["jobs"]
        build = jobs["build-matrix"]
        reuse = jobs["reuse-mainline-packages"]
        self.assertIn("inputs.source_run_id == ''", build["if"])
        self.assertIn("inputs.source_run_id != ''", reuse["if"])
        download = next(
            step for step in reuse["steps"]
            if step.get("name") == "Download exact Mainline package artifacts"
        )
        self.assertIn("inputs.source_run_number", download["with"]["pattern"])
        self.assertEqual(download["with"]["run-id"], "${{ inputs.source_run_id }}")
        verify = next(
            step for step in reuse["steps"]
            if step.get("name") == "Verify reusable package identity"
        )
        self.assertIn("inputs.source_sha", verify["env"]["SOURCE_SHA"])
        self.assertIn("reused-runtime-evidence", verify["run"])
        self.assertIn("runtime-smoke.json", verify["run"])
        self.assertIn('raw_artifact.replace("\\\\", "/")', verify["run"])
        self.assertIn("PurePosixPath", verify["run"])

        mainline = load_workflow("build-mainline.yml")
        evidence = mainline["jobs"]["update-nightly-release-evidence"]
        self.assertIn("dispatch-nightly-release", evidence["needs"])
        self.assertIn("validation-gates", evidence["needs"])
        script = evidence["steps"][0]["with"]["script"]
        self.assertIn("release-evidence-${tag}.json", script)
        self.assertIn("deleteReleaseAsset", script)
        self.assertIn("uploadReleaseAsset", script)
        self.assertIn("immutable release package set", script)
        self.assertNotIn("packages-", script)

    def test_specialized_builds_install_required_contract_dependencies(self) -> None:
        wave_a = load_workflow("wave-a-gpu-ci-execution.yml")
        phase2 = next(
            step for step in wave_a["jobs"]["phase2-build-gpu-module"]["steps"]
            if step.get("name") == "Setup build environment"
        )
        self.assertIn("libtbb-dev", phase2["run"])

        benchmarks = load_workflow("reusable-benchmark-runner.yml")
        dependencies = next(
            step for step in benchmarks["jobs"]["run-benchmarks"]["steps"]
            if step.get("name") == "Install system dependencies"
        )
        self.assertIn("libprotobuf-dev", dependencies["run"])
        self.assertIn("protobuf-compiler-grpc", dependencies["run"])

        wave_b = load_workflow("build-wave-b-transaction.yml")
        phase4 = wave_b["jobs"]["phase4-benchmark-baseline"]
        benchmark_deps = next(
            step for step in phase4["steps"]
            if step.get("name") == "Setup benchmark build environment"
        )
        self.assertIn("libgtest-dev", benchmark_deps["run"])
        run_benchmark = next(
            step for step in phase4["steps"]
            if step.get("name") == "Run Phase 4 benchmark baseline"
        )
        self.assertIn(
            '"$BUILD_DIR/bin/bench_transaction_phase4"',
            run_benchmark["run"],
        )

        supply_chain = load_workflow("compliance-supply-chain.yml")
        soc2 = supply_chain["jobs"]["soc2-evidence"]["steps"]
        self.assertTrue(
            any(
                "git submodule update --init --depth 1 -- llama.cpp"
                in step.get("run", "")
                for step in soc2
            )
        )

        msvc = load_workflow("msvc.yml")["jobs"]["analyze"]["steps"]
        ensure_deps = next(
            step for step in msvc if step.get("name") == "Ensure sccache is available"
        )
        self.assertIn("tbb", ensure_deps["run"])
        self.assertIn("$hasTbb", ensure_deps["run"])

        for name, job in (
            ("gate-pr-rag-version.yml", "reindex_decision_tests"),
            ("gate-pr-rag-security.yml", "isolation_tests"),
        ):
            reusable = load_workflow(name)["jobs"][job]["with"]
            self.assertIn("libtbb-dev", reusable["setup_command"])

    def test_scheduled_coverage_push_failures_are_visible(self) -> None:
        workflow = load_workflow("coverage-report-nightly.yml")
        step = next(
            item for item in workflow["jobs"]["coverage-collection"]["steps"]
            if item.get("name") == "Update baseline on develop"
        )
        self.assertNotIn('git push || echo', step["run"])
        self.assertIn("git push", step["run"])

    def test_release_dispatch_scope_profiles_are_user_facing_and_safe(self) -> None:
        workflow = load_workflow("release-mainline.yml")
        inputs = workflow[True]["workflow_dispatch"]["inputs"]
        self.assertEqual(inputs["scope_profile"]["default"], "standard")
        self.assertEqual(
            inputs["scope_profile"]["options"],
            ["standard", "linux-only", "windows-only", "arm64-only", "custom"],
        )
        matrix = workflow["jobs"]["build-matrix"]["with"]
        self.assertIn("inputs.scope_profile", matrix["build_matrix"])
        self.assertIn("inputs.scope_profile", matrix["os"])
        self.assertIn("inputs.scope_profile", matrix["architecture"])
        for name in ("build_matrix", "os", "architecture"):
            self.assertIn("scope_profile=custom", inputs[name]["description"])

        nightly = load_workflow("release-nightly.yml")
        build = next(
            step for step in nightly["jobs"]["publish-docker"]["steps"]
            if step.get("id") == "build-candidate"
        )
        self.assertIs(build["with"]["pull"], False)

    def test_release_packages_are_attested_and_verified_before_publication(self) -> None:
        workflow = load_workflow("release-mainline.yml")
        package = workflow["jobs"]["package"]
        self.assertEqual(package["permissions"]["id-token"], "write")
        self.assertEqual(package["permissions"]["attestations"], "write")
        attest = next(
            step for step in package["steps"]
            if step.get("name") == "Attest final release packages"
        )
        self.assertIn("attest-build-provenance", attest["uses"])
        self.assertIn("release/*.zip", attest["with"]["subject-path"])

        validate = workflow["jobs"]["validate-release-manifest"]
        self.assertEqual(validate["permissions"]["attestations"], "read")
        verification = next(
            step for step in validate["steps"]
            if step.get("name") == "Validate artifacts, checksums, and metadata"
        )
        self.assertIn("gh attestation verify", verification["run"])

    @unittest.skipUnless(os.name == "posix" and shutil.which("timeout"), "requires POSIX timeout")
    def test_linux_ctest_build_falls_back_when_github_sccache_is_unavailable(self) -> None:
        gate = load_workflow("reusable-mainline-validation-gates.yml")["jobs"]["linux-ctest"]["with"]
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            cache = root / "sccache"
            cache.write_text(
                '#!/bin/sh\n'
                'echo "$1" >> "$CALLS"\n'
                'case "$1" in\n'
                '  --show-stats) exit 0 ;;\n'
                '  --zero-stats) [ "$CACHE_HEALTHY" = true ] ;;\n'
                'esac\n',
                encoding="utf-8",
            )
            cache.chmod(0o755)
            cmake = root / "cmake"
            cmake.write_text(
                '#!/bin/sh\n'
                'echo "$*:$SCCACHE_GHA_ENABLED" >> "$CALLS"\n'
                'exit "$BUILD_STATUS"\n',
                encoding="utf-8",
            )
            cmake.chmod(0o755)
            for enabled, healthy, build_status in (
                (True, True, 0), (True, True, 7), (True, False, 0),
                (True, False, 7), (False, False, 0), (False, False, 7)
            ):
                with self.subTest(enabled=enabled, healthy=healthy, build_status=build_status):
                    calls = root / "calls"
                    github_env = root / "github-env"
                    calls.write_text("")
                    github_env.write_text("")
                    env = {
                        **os.environ,
                        "PATH": f"{root}{os.pathsep}{os.environ['PATH']}",
                        "SCCACHE_PATH": str(cache),
                        "SCCACHE_GHA_ENABLED": str(enabled).lower(),
                        "GITHUB_ENV": str(github_env),
                        "CALLS": str(calls),
                        "CACHE_HEALTHY": str(healthy).lower(),
                        "BUILD_STATUS": str(build_status),
                    }
                    result = subprocess.run(
                        ["bash", "-c", gate["build_command"].replace(
                            "${{ inputs.linux_full_suite }}", "true"
                        )],
                        cwd=root, env=env, capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode, build_status, result.stderr)
                    expected = ["--zero-stats"] if enabled else []
                    if enabled and not healthy:
                        expected.append("--stop-server")
                    expected.append(
                        f"--build build-mainline-ctest --parallel 16:{str(enabled and healthy).lower()}"
                    )
                    self.assertEqual(calls.read_text().splitlines(), expected)
                    self.assertEqual(
                        github_env.read_text(),
                        "SCCACHE_GHA_ENABLED=false\n" if enabled and not healthy else "",
                    )

    @unittest.skipUnless(
        os.name == "posix" and all(shutil.which(tool) for tool in ("bash", "cmake", "ninja", "cc", "ctest")),
        "requires bash, CMake, Ninja, a C compiler and CTest",
    )
    def test_linux_full_ctest_gate_builds_before_running_all_registered_labels(self) -> None:
        gate = load_workflow("reusable-mainline-validation-gates.yml")["jobs"]["linux-ctest"]["with"]
        runner = (ROOT / "tests" / "cmake" / "RunRegisteredTest.cmake").as_posix()
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "runner.c"
            source.write_text("int main(void) { return 0; }\n", encoding="utf-8")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(evidence_fixture C)\n"
                "enable_testing()\n"
                "add_executable(runner runner.c)\n"
                'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/runner.target-file.txt" '
                'CONTENT "$<TARGET_FILE:runner>")\n'
                "foreach(name IN ITEMS normal benchmark)\n"
                '  add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"\n'
                '    "-DTARGET_NAME=runner"\n'
                '    "-DTARGET_FILE_MANIFEST=${CMAKE_BINARY_DIR}/runner.target-file.txt"\n'
                f'    "-DBUILD_DIR=${{CMAKE_BINARY_DIR}}" -P "{runner}")\n'
                "endforeach()\n"
                'set_tests_properties(benchmark PROPERTIES LABELS "tier:benchmark")\n',
                encoding="utf-8",
            )
            build_dir = root / "build-mainline-ctest"
            subprocess.run(
                ["cmake", "-S", str(root), "-B", str(build_dir), "-G", "Ninja"],
                check=True, capture_output=True, text=True,
            )
            env = os.environ.copy()
            env["GITHUB_WORKSPACE"] = str(root)
            env["SCCACHE_GHA_ENABLED"] = "false"

            def run(command: str) -> subprocess.CompletedProcess:
                return subprocess.run(
                    ["bash", "-c", command.replace(
                        "${{ inputs.linux_full_suite }}", "true"
                    )],
                    cwd=root,
                    env=env,
                    capture_output=True,
                    text=True,
                )

            built = run(gate["build_command"])
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            tested = run(gate["validation_command"])
            self.assertEqual(tested.returncode, 0, tested.stdout + tested.stderr)
            junit = build_dir / "ctest-results.xml"
            self.assertEqual(
                {case.attrib["name"] for case in ET.parse(junit).iter("testcase")},
                {"normal", "benchmark"},
            )

            executable = build_dir / "runner"
            executable.unlink()
            missing = run(gate["validation_command"])
            self.assertNotEqual(missing.returncode, 0)
            self.assertRegex(missing.stdout + missing.stderr, r"On-demand builds are\s+disabled")
            self.assertFalse(executable.exists())

            source.write_text("this is not valid C\n", encoding="utf-8")
            failed_build = run(gate["build_command"])
            self.assertNotEqual(failed_build.returncode, 0)
            self.assertFalse(executable.exists())

    def test_run_summary_jobs_cover_all_workflow_jobs(self) -> None:
        expected = {
            "build-content-regression.yml": {"content-regression", "wave-d-soak"},
            "gate-pr-benchmark-ctest.yml": {"benchmark-ctest-coverage", "gate-feedback"},
            "maintenance-ci-health.yml": {"ci-health-dashboard", "update-chronic-issue"},
            "maintenance-workflow-guardrails-observe.yml": {"workflow-guardrails"},
            "security-consolidated.yml": {"trivy", "gitleaks", "kubesec"},
            "security-dast-zap.yml": {
                "validate-inputs",
                "zap-baseline",
                "zap-api-scan",
                "zap-full-scan",
            },
        }

        for workflow_name, expected_dependencies in expected.items():
            with self.subTest(workflow=workflow_name):
                jobs = load_workflow(workflow_name)["jobs"]
                summary_job = jobs["run-summary"]
                self.assertEqual(set(summary_job["needs"]), expected_dependencies)
                self.assertEqual(summary_job["if"], "always()")
                self.assertEqual(summary_job["permissions"], {"contents": "read"})

                steps = summary_job["steps"]
                self.assertEqual(steps[0]["uses"], "actions/checkout@v7")
                self.assertIs(steps[0]["with"]["persist-credentials"], False)
                self.assertEqual(steps[1]["uses"], "./.github/actions/write-run-summary")
                self.assertEqual(steps[1]["with"]["job-results"], "${{ toJSON(needs) }}")

    def test_workflow_inputs_declare_types_and_descriptions(self) -> None:
        for workflow_path in sorted(WORKFLOWS.glob("*.yml")):
            workflow = yaml.safe_load(workflow_path.read_text(encoding="utf-8")) or {}
            triggers = workflow.get(True, workflow.get("on", {})) or {}
            for trigger_name in ("workflow_dispatch", "workflow_call"):
                trigger = triggers.get(trigger_name, {}) or {}
                inputs = trigger.get("inputs", {}) or {}
                for input_name, spec in inputs.items():
                    with self.subTest(workflow=workflow_path.name, trigger=trigger_name, input=input_name):
                        self.assertIn("type", spec)
                        self.assertTrue(str(spec.get("description", "")).strip())
                        if spec["type"] == "choice":
                            self.assertTrue(spec.get("options"))

    def test_side_effect_entry_points_default_to_dry_run(self) -> None:
        manual_workflows = (
            "maintenance-ai-working.yml",
            "maintenance-architecture-ci.yml",
            "maintenance-compendium-sync.yml",
            "maintenance-housekeeping.yml",
            "maintenance-build-issues.yml",
            "maintenance-ci-health.yml",
            "maintenance-issues.yml",
            "maintenance-docs.yml",
            "maintenance-pr-failure-diagnosis.yml",
            "maintenance-soll-ist-gap-issues.yml",
            "maintenance-developer-diaries.yml",
            "publish-wiki.yml",
            "compliance-governance-gates.yml",
            "compliance-supply-chain.yml",
            "release-devdb-vscode.yml",
            "build-widget.yml",
            "build-mainline.yml",
            "build-llm-inference.yml",
            "release-docker-image.yml",
            "release-nightly.yml",
            "release-promote.yml",
            "release-rollback.yml",
            "release-evidence-chain.yml",
            "release-linux-distribution.yml",
            "release-windows-distribution.yml",
            "release-winget.yml",
        )
        reusable_workflows = (
            "release-changelog.yml",
            "release-docker-image.yml",
            "release-linux-distribution.yml",
            "release-windows-distribution.yml",
            "release-mainline.yml",
            "reusable-docker-image-platform.yml",
            "release-winget.yml",
        )

        for name in manual_workflows:
            with self.subTest(workflow=name, entry_point="workflow_dispatch"):
                workflow = load_workflow(name)
                triggers = workflow.get(True, workflow.get("on"))
                inputs = triggers["workflow_dispatch"]["inputs"]
                dry_run = next(spec for key, spec in inputs.items() if key.lower().replace("-", "_") == "dry_run")
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

        for name in reusable_workflows:
            with self.subTest(workflow=name, entry_point="workflow_call"):
                inputs = load_workflow(name)[True]["workflow_call"]["inputs"]
                dry_run = next(spec for key, spec in inputs.items() if key.lower().replace("-", "_") == "dry_run")
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

    def test_new_manual_mutation_guards_suppress_dispatch_writes(self) -> None:
        governance = load_workflow("compliance-governance-gates.yml")
        for job_name in ("waiver-expiration-check", "branch-protection-drift"):
            write_steps = [
                step for step in governance["jobs"][job_name]["steps"]
                if "status-flags-and-issues" in str(step.get("uses", ""))
            ]
            self.assertTrue(write_steps)
            for step in write_steps:
                self.assertIn("inputs.dry_run != true", step.get("if", ""))

        supply = load_workflow("compliance-supply-chain.yml")
        freshness = supply["jobs"]["dependency-freshness"]
        mutating_steps = [
            step for step in freshness["steps"]
            if "status-flags-and-issues" in str(step.get("uses", ""))
            or "upload-sarif" in str(step.get("uses", ""))
        ]
        self.assertTrue(mutating_steps)
        for step in mutating_steps:
            self.assertIn("inputs.dry_run != true", step.get("if", ""))

        diaries = load_workflow("maintenance-developer-diaries.yml")
        self.assertIn("inputs.dry_run != true", diaries["jobs"]["issue-sync"]["if"])
        self.assertIn("inputs.dry_run != true", diaries["jobs"]["documentation-pr"]["if"])

        devdb = load_workflow("release-devdb-vscode.yml")
        self.assertIn("inputs.dry_run != true", devdb["jobs"]["publish"]["if"])

    def test_ai_working_maintenance_write_permissions_are_job_scoped(self) -> None:
        workflow = load_workflow("maintenance-ai-working.yml")

        self.assertEqual(workflow["permissions"], {"contents": "read"})
        self.assertEqual(
            workflow["jobs"]["ai-working-compact"]["permissions"],
            {"contents": "write"},
        )
        self.assertEqual(
            workflow["jobs"]["llm-wiki-sync"]["permissions"],
            {"contents": "write"},
        )

    def test_developer_diary_workflow_is_preview_first_and_splits_write_permissions(self) -> None:
        workflow = load_workflow("maintenance-developer-diaries.yml")
        triggers = workflow.get(True, workflow.get("on", {}))
        manual = triggers["workflow_dispatch"]["inputs"]
        self.assertIs(manual["dry_run"]["default"], True)
        self.assertIs(manual["create_docs_pr"]["default"], False)
        self.assertIs(manual["sync_issues"]["default"], False)
        self.assertEqual(manual["max_new_issues"]["default"], "10")
        self.assertEqual(
            manual["max_new_issues"]["options"],
            ["0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"],
        )
        self.assertEqual(
            triggers["schedule"],
            [
                {"cron": "15 3 * * 2"},
                {"cron": "15 3 * * 0,1,3,4,5,6"},
            ],
        )
        self.assertEqual(workflow["permissions"], {"contents": "read"})
        self.assertEqual(workflow["concurrency"]["cancel-in-progress"], False)

        jobs = workflow["jobs"]
        self.assertEqual(jobs["scan"]["steps"][0]["with"]["ref"], "develop")
        self.assertEqual(
            jobs["copilot-summary"]["permissions"],
            {
                "actions": "read",
                "copilot-requests": "write",
            },
        )
        self.assertEqual(jobs["copilot-summary"]["needs"], ["scan"])
        copilot_command = "\n".join(step.get("run", "") for step in jobs["copilot-summary"]["steps"])
        self.assertIn("--disable-builtin-mcps", copilot_command)
        self.assertIn("--available-tools=", copilot_command)
        self.assertNotIn("--allow-all-tools", copilot_command)
        self.assertEqual(
            jobs["issue-preview"]["permissions"],
            {"actions": "read", "contents": "read", "issues": "read"},
        )
        self.assertEqual(
            jobs["issue-sync"]["permissions"],
            {"actions": "read", "contents": "read", "issues": "write"},
        )
        self.assertIn(
            "always() && needs.issue-preview.result == 'success'",
            jobs["issue-sync"]["if"],
        )
        self.assertIn("inputs.dry_run != true", jobs["issue-sync"]["if"])
        activation = jobs["issue-sync"]["steps"][0]
        self.assertEqual(activation["id"], "activation")
        self.assertIn("SYNC_INPUT", activation["env"])
        self.assertIn("DRY_RUN_INPUT", activation["env"])
        self.assertIn(
            "vars.DEVELOPER_DIARY_ISSUE_SYNC_ENABLED",
            activation["env"]["SYNC_ENABLED"],
        )
        self.assertTrue(
            all(
                step.get("if") == "steps.activation.outputs.enabled == 'true'"
                for step in jobs["issue-sync"]["steps"][1:]
            )
        )
        checkout = jobs["issue-sync"]["steps"][1]
        self.assertIn("github.ref_name", checkout["with"]["ref"])
        self.assertEqual(
            jobs["documentation-pr"]["permissions"],
            {"actions": "read", "contents": "read"},
        )
        self.assertIn(
            "github.event.schedule == '15 3 * * 2'",
            jobs["documentation-pr"]["if"],
        )
        pr_step = next(
            step for step in jobs["documentation-pr"]["steps"]
            if step.get("uses") == "peter-evans/create-pull-request@v8.1.1"
        )
        self.assertEqual(pr_step["with"]["base"], "develop")
        self.assertIn(
            "actions/create-github-app-token@v3",
            {step.get("uses") for step in jobs["documentation-pr"]["steps"]},
        )
        self.assertEqual(jobs["run-summary"]["if"], "always()")

    def test_copilot_roadmap_queue_is_serialized_and_human_gated(self) -> None:
        workflow = load_workflow("maintenance-copilot-roadmap-queue.yml")
        triggers = workflow.get(True, workflow.get("on", {}))
        self.assertEqual(
            triggers["schedule"],
            [{"cron": "0 */2 * * *"}],
        )
        self.assertIs(
            triggers["workflow_dispatch"]["inputs"]["dry_run"]["default"],
            True,
        )
        self.assertNotIn("pull_request", triggers)
        self.assertNotIn("issue_comment", triggers)
        self.assertEqual(triggers["push"], {"branches": ["develop"]})
        self.assertEqual(
            triggers["workflow_run"],
            {
                "workflows": [
                    "Gate: PR Core",
                    "Gate: PR File Size",
                    "Gate: PR Doc Metadata",
                    "Gate: Workflow Guidelines Compliance",
                    "Security: CodeQL",
                ],
                "types": ["completed"],
            },
        )
        self.assertEqual(workflow["concurrency"]["group"], "copilot-roadmap-queue")
        self.assertTrue(workflow["concurrency"]["cancel-in-progress"])

        job = workflow["jobs"]["queue"]
        self.assertEqual(job["steps"][0]["with"]["ref"], "develop")
        self.assertEqual(
            job["permissions"],
            {
                "contents": "read",
                "issues": "write",
                "pull-requests": "write",
                "actions": "read",
            },
        )
        advance = next(
            step for step in job["steps"]
            if step.get("name") == "Inspect or advance serialized queue"
        )
        self.assertNotIn("github.event_name == 'pull_request'", advance["run"])
        self.assertIn("github.event_name == 'push'", advance["run"])
        self.assertIn("github.event_name == 'workflow_run'", advance["run"])
        self.assertIn("inputs.dry_run == false", advance["run"])
        self.assertIn("--apply", advance["run"])
        self.assertEqual(advance["env"]["GH_TOKEN"], "${{ secrets.THEMIS_TOKEN }}")
        self.assertEqual(
            advance["env"]["COPILOT_OAUTH_TOKEN"],
            "${{ secrets.THEMIS_TOKEN }}",
        )
        self.assertIn("COPILOT_ROADMAP_QUEUE_ENABLED", job["if"])
        self.assertIn("github.event_name == 'push'", job["if"])
        self.assertIn(
            "github.event.workflow_run.pull_requests[0].head.repo.full_name == github.repository",
            job["if"],
        )

    def test_copilot_setup_steps_follow_github_cloud_agent_contract(self) -> None:
        workflow = load_workflow("copilot-setup-steps.yml")
        triggers = workflow.get(True, workflow.get("on", {}))
        self.assertIn("workflow_dispatch", triggers)
        self.assertIn("pull_request", triggers)
        self.assertEqual(
            set(workflow["jobs"]),
            {"copilot-setup-steps"},
        )

        setup = workflow["jobs"]["copilot-setup-steps"]
        self.assertLessEqual(setup["timeout-minutes"], 59)
        self.assertEqual(setup["permissions"], {"contents": "read"})
        steps = setup["steps"]
        self.assertTrue(
            any(
                step.get("uses") == "actions/cache@v5"
                and ".cache/vcpkg/archives" in step["with"]["path"]
                for step in steps
            )
        )
        self.assertTrue(
            any(
                "run-changed-scope.ps1" not in step.get("run", "")
                and "pytest" in step.get("run", "")
                for step in steps
            )
        )
        self.assertTrue(
            any(
                "vcpkg" in step.get("run", "")
                and "bootstrap-vcpkg.sh" in step.get("run", "")
                for step in steps
            )
        )
        submodule_step = next(
            step
            for step in steps
            if "Initialize pinned development toolchains" == step.get("name")
        )
        for submodule in (
            "vcpkg",
            "llama.cpp",
            "whisper.cpp",
            "stable-diffusion.cpp",
            "ffmpeg",
            "external/GIUF",
        ):
            self.assertIn(submodule, submodule_step["run"])

        agent = yaml.safe_load(
            (
                ROOT
                / ".github"
                / "agents"
                / "themisdb-roadmap-implementer.agent.md"
            )
            .read_text(encoding="utf-8")
            .split("---", 2)[1]
        )
        self.assertIs(agent["user-invocable"], True)
        self.assertIs(agent["disable-model-invocation"], True)

    def test_copilot_templates_require_research_plan_todo_execute_verify(self) -> None:
        templates = [
            ROOT / ".github" / "pull_request_template.md",
            ROOT / ".github" / "PULL_REQUEST_TEMPLATE" / "ci-fix.md",
            ROOT / ".github" / "PULL_REQUEST_TEMPLATE" / "epic-branch-flow.md",
            ROOT / ".github" / "copilot" / "PR_AI_REPORT_TEMPLATE.md",
        ]
        for template in templates:
            with self.subTest(template=template.name):
                text = template.read_text(encoding="utf-8")
                self.assertRegex(text, r"(?i)research")
                self.assertRegex(text, r"(?i)plan")
                self.assertRegex(text, r"(?i)todo")
                self.assertRegex(text, r"(?i)execut")
                self.assertRegex(text, r"(?i)validat")

    def test_canonical_metadata_workflows_publish_run_summaries(self) -> None:
        for name in (
            "maintenance-label-aliases.yml",
            "maintenance-labels-canonical.yml",
            "maintenance-milestones-canonical.yml",
        ):
            with self.subTest(workflow=name):
                workflow = load_workflow(name)
                text = (ROOT / ".github" / "workflows" / name).read_text(
                    encoding="utf-8",
                )
                self.assertIn("GITHUB_STEP_SUMMARY", text)
                jobs = workflow["jobs"]
                self.assertTrue(
                    any(
                        "GITHUB_STEP_SUMMARY" in step.get("run", "")
                        for job in jobs.values()
                        for step in job.get("steps", [])
                    )
                )

    def test_mainline_and_llm_manual_dry_runs_preserve_validation_and_suppress_tracker_writes(self) -> None:
        mainline = load_workflow("build-mainline.yml")
        mainline_triggers = mainline.get(True, mainline.get("on"))
        mainline_dry_run = mainline_triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertIs(mainline_dry_run["default"], True)
        self.assertEqual(mainline["permissions"], {"contents": "read", "actions": "read"})

        mainline_jobs = mainline["jobs"]
        self.assertEqual(
            mainline_jobs["mark-build-pending"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        self.assertEqual(
            mainline_jobs["update-build-labels"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        pending_steps = mainline_jobs["mark-build-pending"]["steps"]
        pending_preview = next(step for step in pending_steps if step.get("name") == "Preview build tracker pending label")
        self.assertIn("inputs.dry_run", pending_preview["if"])
        self.assertIn("$GITHUB_STEP_SUMMARY", pending_preview.get("run", ""))
        update_steps = mainline_jobs["update-build-labels"]["steps"]
        tracker_steps = [
            step for step in update_steps
            if step.get("uses") == "./.github/actions/status-flags-and-issues"
        ]
        self.assertEqual(len(tracker_steps), 3)
        self.assertTrue(all("inputs.dry_run != true" in step["if"] for step in tracker_steps))
        preview = next(step for step in update_steps if step.get("name") == "Preview build tracker status")
        self.assertIn("inputs.dry_run", preview["if"])
        self.assertIn("$GITHUB_STEP_SUMMARY", preview["run"])
        self.assertNotIn("build", mainline_jobs)
        self.assertEqual(
            mainline_jobs["step2-platform-matrix"]["uses"],
            "./.github/workflows/release-build-matrix.yml",
        )
        self.assertTrue(
            load_workflow("reusable-mainline-validation-gates.yml")["jobs"]["macos-kqueue"]["steps"]
        )

        llm = load_workflow("build-llm-inference.yml")
        llm_triggers = llm.get(True, llm.get("on"))
        llm_dry_run = llm_triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertIs(llm_dry_run["default"], True)
        self.assertEqual(llm["permissions"], {"contents": "read"})

        report = llm["jobs"]["report"]
        self.assertEqual(report["permissions"], {"contents": "read", "issues": "write"})
        report_steps = report["steps"]
        preview = next(step for step in report_steps if step.get("name") == "Preview failure tracker update")
        self.assertIn("inputs.dry_run", preview["if"])
        self.assertIn("$GITHUB_STEP_SUMMARY", preview["run"])
        llm_writes = [
            step for step in report_steps
            if step.get("uses") == "./.github/actions/status-flags-and-issues"
        ]
        self.assertEqual(len(llm_writes), 4)
        self.assertTrue(all("inputs.dry_run != true" in step["if"] for step in llm_writes))
        self.assertTrue(llm["jobs"]["run-inference-suite"]["steps"])
        self.assertTrue(llm["jobs"]["run-rag-suite"]["steps"])
        self.assertTrue(llm["jobs"]["run-adalora-suite"]["steps"])

    def test_doxygen_tracker_recovery_only_updates_existing_issue(self) -> None:
        workflow = load_workflow("gate-pr-doxygen-governance.yml")
        steps = workflow["jobs"]["doxygen-governance"]["steps"]

        for name in (
            "Open tracker issue on Doxygen FAIL",
            "Open tracker issue on Doxygen WARN",
            "Resolve tracker issue on Doxygen PASS",
        ):
            step = next(step for step in steps if step.get("name") == name)
            self.assertEqual(step["with"]["operation"], "upsert_issue")
            self.assertNotIn("status-group", step["with"])

        recovery = next(
            step
            for step in steps
            if step.get("name") == "Resolve tracker issue on Doxygen PASS"
        )
        self.assertEqual(recovery["with"]["allow-missing"], "true")

        expected_normalizations = {
            "Normalize Doxygen FAIL tracker labels": (
                "quality/doxygen-failed,status/needs-attention",
                False,
            ),
            "Normalize Doxygen WARN tracker labels": (
                "quality/doxygen-warning,status/needs-attention",
                False,
            ),
            "Normalize Doxygen PASS tracker labels": (
                "status/resolved",
                True,
            ),
        }
        for name, (labels, allow_missing) in expected_normalizations.items():
            step = next(step for step in steps if step.get("name") == name)
            self.assertEqual(step["with"]["operation"], "replace_status_group")
            self.assertEqual(step["with"]["labels-to-add"], labels)
            if allow_missing:
                self.assertEqual(step["with"]["allow-missing"], "true")

        action_text = (
            ROOT / ".github" / "actions" / "status-flags-and-issues" / "action.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("if (!issue && allowMissing)", action_text)
        self.assertLess(
            action_text.index("if (!issue && allowMissing)"),
            action_text.index("if (!issueTitle)"),
        )
        upsert_start = action_text.index("if (op === 'upsert_issue')")
        missing_guard = action_text.index("if (!issue && allowMissing)", upsert_start)
        first_label_write = action_text.index(
            "for (const label of finalLabelsToAdd)",
            upsert_start,
        )
        self.assertLess(missing_guard, first_label_write)

    def test_llm_real_model_lane_uses_verified_cache_and_fails_closed(self) -> None:
        llm = load_workflow("build-llm-inference.yml")
        cache = load_workflow("reusable-llm-model-cache.yml")

        model_setup = llm["jobs"]["setup-and-download"]
        self.assertEqual(
            model_setup["uses"], "./.github/workflows/reusable-llm-model-cache.yml"
        )
        self.assertIs(model_setup["with"]["publish_model_artifact"], True)
        self.assertEqual(model_setup["with"]["llm_model"], "tinyllama")

        self.assertGreaterEqual(
            llm["jobs"]["build-with-llm-tests"]["timeout-minutes"], 90
        )

        cache_triggers = cache.get(True, cache.get("on", {}))
        cache_inputs = cache_triggers["workflow_call"]["inputs"]
        self.assertIs(cache_inputs["publish_model_artifact"]["default"], False)
        cache_prepare = cache["jobs"]["prepare"]
        self.assertIn(
            "scripts/ci-download-tinyllama.sh",
            cache_prepare["steps"][1]["run"],
        )
        self.assertIn("MODEL_SCRIPT_HASH", cache_prepare["steps"][1]["run"])
        self.assertIn(
            "scripts/ci-download-tinyllama.sh",
            (ROOT / ".github" / "scripts" / "prepare-llm-model-cache.sh").read_text(
                encoding="utf-8"
            ),
        )

        build_steps = llm["jobs"]["build-with-llm-tests"]["steps"]
        build_command = next(step["run"] for step in build_steps if step.get("name") == "Build")
        for target in (
            "module_llm_test_real_embeddings_focused",
            "module_llm_test_lora_adapters_focused",
            "module_llm_test_wiki_index_store_phase_b_focused",
        ):
            self.assertIn(target, build_command)
        build_step_names = {step.get("name") for step in build_steps}
        self.assertIn("Test reusable TinyLlama cache integrity", build_step_names)
        self.assertIn("Test LLM skip-budget enforcement", build_step_names)
        artifact_check = next(
            step["run"] for step in build_steps if step.get("name") == "Verify test artifact contents"
        )
        for label in ("llm_inference", "llm_rag_doku", "adalora_training"):
            self.assertIn(label, artifact_check)
        artifact = next(
            step for step in build_steps if step.get("name") == "Upload build artifacts"
        )
        self.assertIn("${{ env.LLM_TEST_DIR }}/CTestTestfile.cmake", artifact["with"]["path"])
        self.assertIn("${{ env.LLM_TEST_BIN_DIR }}/module_llm_*_focused", artifact["with"]["path"])
        self.assertIn("${{ env.LLM_TEST_BIN_DIR }}/themisdb_rag_golden_dataset.yaml", artifact["with"]["path"])
        self.assertEqual(llm["env"]["THEMIS_CTEST_EMIT_TEST_OUTPUT"], "1")
        self.assertEqual(llm["env"]["THEMIS_CTEST_DISABLE_ON_DEMAND_BUILD"], "1")

        for job_name in ("run-inference-suite", "run-rag-suite", "run-adalora-suite"):
            with self.subTest(job=job_name):
                job = llm["jobs"][job_name]
                commands = "\n".join(step.get("run", "") for step in job["steps"])
                self.assertIn('ctest --test-dir "${{ env.LLM_TEST_DIR }}"', commands)
                self.assertIn("chmod +x ${{ env.LLM_TEST_BIN_DIR }}/module_llm_*_focused", commands)
                self.assertIn("scripts/ci-check-llm-skip-budget.sh", "\n".join(
                    step.get("run", "") for step in job["steps"]
                ))
        inference_steps = {
            step.get("name") for step in llm["jobs"]["run-inference-suite"]["steps"]
        }
        self.assertIn("Run real embedding provider tests", inference_steps)
        self.assertIn("Run real-model LoRA adapter failure tests", inference_steps)
        self.assertIn("Run WikiIndexStore Phase B integration tests", inference_steps)
        self.assertIn("setup-and-download", llm["jobs"]["run-rag-suite"]["needs"])

        report = llm["jobs"]["report"]
        fail_closed = next(
            step for step in report["steps"]
            if step.get("name") == "Fail if a required suite did not succeed"
        )
        self.assertEqual(fail_closed["if"], "always()")
        self.assertIn('!= "success"', fail_closed["run"])

    def test_cmake_reusable_callers_allow_required_read_permissions(self) -> None:
        expected = {"contents": "read", "actions": "read"}
        cases = {
            "gate-pr-rag-eval.yml": ("release_critical_rag_tests",),
            "gate-pr-rag-security.yml": ("isolation_tests",),
            "gate-pr-rag-version.yml": ("reindex_decision_tests",),
            "benchmark-gate.yml": ("build-wave4-release-gates",),
            "security-fuzzing.yml": ("parser-smoke", "afl-fuzz"),
        }
        core = load_workflow("gate-pr-core.yml")
        self.assertEqual(
            core["jobs"]["build-components-gate"]["uses"],
            "./.github/workflows/reusable-pr-build-components-gate.yml",
        )
        reusable = load_workflow("reusable-cmake-build.yml")
        self.assertEqual(reusable["permissions"], expected)
        for name, jobs in cases.items():
            workflow = load_workflow(name)
            for job in jobs:
                with self.subTest(workflow=name, job=job):
                    caller = workflow["jobs"][job]
                    self.assertEqual(caller["uses"], "./.github/workflows/reusable-cmake-build.yml")
                    self.assertEqual(caller["permissions"], expected)

    def test_pr_afl_findings_are_packaged_before_artifact_upload(self) -> None:
        job = load_workflow("security-fuzzing.yml")["jobs"]["pr-fuzz"]
        steps = job["steps"]
        package = next(
            step for step in steps
            if step.get("name") == "Package AFL findings for portable artifact upload"
        )
        upload = next(step for step in steps if step.get("name") == "Upload AFL findings")
        self.assertLess(steps.index(package), steps.index(upload))
        self.assertIn("tar -C build-fuzz -czf", package["run"])
        self.assertEqual(
            upload["with"]["path"],
            "build-fuzz/portable-artifacts/afl-findings.tar.gz",
        )

    def test_pr_gate_feedback_permissions_are_scoped_to_mutating_jobs(self) -> None:
        workflow_permissions = {"contents": "read"}
        issue_and_pr_permissions = {
            "contents": "read",
            "issues": "write",
            "pull-requests": "write",
        }

        for name in (
            "gate-pr-doc-metadata.yml",
            "gate-pr-doxygen-governance.yml",
            "gate-pr-primary-doc-structure.yml",
            "gate-pr-plugin-boundary.yml",
            "gate-pr-edition-license.yml",
        ):
            with self.subTest(workflow=name):
                workflow = load_workflow(name)
                self.assertEqual(workflow["permissions"], workflow_permissions)

        for name in ("gate-pr-hash-sbom.yml", "gate-pr-community-failclosed.yml"):
            with self.subTest(workflow=name):
                workflow = load_workflow(name)
                self.assertEqual(workflow["permissions"], workflow_permissions)
                validation_job = next(
                    job for job in workflow["jobs"].values()
                    if job.get("name", "").endswith("Validation")
                )
                self.assertEqual(
                    validation_job["permissions"],
                    {"contents": "read", "pull-requests": "write"},
                )
                self.assertEqual(
                    workflow["jobs"]["human-loop-escalation"]["permissions"],
                    {"contents": "read", "issues": "write"},
                )
                self.assertEqual(
                    workflow["jobs"]["human-loop-resolution"]["permissions"],
                    {"contents": "read", "issues": "write"},
                )

        merge_readiness = load_workflow("gate-pr-merge-readiness.yml")
        self.assertEqual(merge_readiness["permissions"], workflow_permissions)
        expected_reusable_permissions = {
            "contents": "read",
            "pull-requests": "write",
            "issues": "write",
        }
        for caller in (
            "call-community-failclosed",
            "call-edition-license",
            "call-hash-sbom",
            "call-plugin-boundary",
        ):
            with self.subTest(caller=caller):
                self.assertEqual(
                    merge_readiness["jobs"][caller]["permissions"],
                    expected_reusable_permissions,
                )
        self.assertEqual(
            merge_readiness["jobs"]["call-final-runtime-api"]["permissions"],
            {"contents": "read"},
        )
        self.assertEqual(
            merge_readiness["jobs"]["merge-readiness"]["permissions"],
            expected_reusable_permissions,
        )

        version_targeting = load_workflow("gate-pr-version-targeting.yml")
        self.assertEqual(
            version_targeting["permissions"],
            {"contents": "read", "pull-requests": "read"},
        )
        self.assertEqual(
            version_targeting["jobs"]["gate-feedback"]["permissions"],
            {"pull-requests": "write", "issues": "write"},
        )

        for name, validation_job in (
            ("gate-pr-doc-metadata.yml", "doc-metadata-gate"),
            ("gate-pr-doxygen-governance.yml", "doxygen-governance"),
        ):
            with self.subTest(workflow=name, job=validation_job):
                jobs = load_workflow(name)["jobs"]
                self.assertEqual(jobs[validation_job]["permissions"], issue_and_pr_permissions)
                writes = [
                    step for step in jobs[validation_job]["steps"]
                    if step.get("uses") == "./.github/actions/status-flags-and-issues"
                ]
                self.assertTrue(writes)
                self.assertTrue(
                    all("github.event_name == 'pull_request'" in step["if"] for step in writes)
                )

        for name in ("gate-distributed-knowledge.yml", "test-helm-chart.yml"):
            with self.subTest(nonblocking_feedback=name):
                feedback = load_workflow(name)["jobs"]["gate-feedback"]
                self.assertEqual(
                    feedback["permissions"],
                    {"issues": "write", "pull-requests": "write"},
                )
                mutations = [
                    step for step in feedback["steps"]
                    if step.get("id", "").startswith("feedback-")
                ]
                self.assertTrue(mutations)
                self.assertTrue(all("continue-on-error" not in step for step in mutations))
                self.assertIs(feedback["continue-on-error"], True)
                self.assertTrue(
                    any(step.get("name") == "Record feedback limitations"
                        for step in feedback["steps"])
                )

        primary_feedback = load_workflow("gate-pr-primary-doc-structure.yml")["jobs"]["gate-feedback"]
        self.assertEqual(
            primary_feedback["permissions"],
            {"pull-requests": "write", "issues": "write"},
        )
        self.assertIn("github.event_name == 'pull_request'", primary_feedback["if"])

        for name, validation_job in (
            ("gate-pr-plugin-boundary.yml", "private-plugin-boundary-check"),
            ("gate-pr-edition-license.yml", "edition-license-validation"),
        ):
            with self.subTest(workflow=name, job=validation_job):
                jobs = load_workflow(name)["jobs"]
                self.assertEqual(
                    jobs[validation_job]["permissions"],
                    {"contents": "read", "pull-requests": "write"},
                )
                for feedback_job in ("human-loop-escalation", "human-loop-resolution"):
                    self.assertEqual(
                        jobs[feedback_job]["permissions"],
                        {"contents": "read", "issues": "write"},
                    )
                    self.assertIn("github.event_name == 'pull_request'", jobs[feedback_job]["if"])

    def test_pr_version_targeting_accepts_qualified_semver_milestones(self) -> None:
        workflow = load_workflow("gate-pr-version-targeting.yml")
        validation_step = next(
            step for step in workflow["jobs"]["validate-target-version"]["steps"]
            if step.get("name") == "Validate Target Version format"
        )
        match = re.search(r"(?m)^\s*PATTERN='([^']+)'$", validation_step["run"])
        self.assertIsNotNone(match)
        pattern = match.group(1).replace("[[:space:]]", r"\s")

        for target in (
            "v3.0.0",
            "v3.0.0 (M2 / Multi-Node Beta)",
            "v2.5.0-rc1 (Release Candidate)",
            "Q4 2026",
            "[Unreleased]",
        ):
            with self.subTest(target=target):
                self.assertIsNotNone(re.fullmatch(pattern, target))

        for target in ("v3.0", "v3.0.0 (unfinished", "v3.0.0 extra"):
            with self.subTest(target=target):
                self.assertIsNone(re.fullmatch(pattern, target))

    def test_rag_test_lanes_report_unimplemented_registrations_and_fail_closed(self) -> None:
        cases = {
            "gate-pr-rag-security.yml": {
                "test_job": "isolation_tests",
                "validation_job": "security_guardrails_validation",
                "targets": ("module_security_test_retrieval_policy_focused",),
                "filter": "tenant_isolation|policy_enforcement",
                "noncritical_labels": ("rag-security-required", "quality/security"),
                "withheld_reason": "tenant-isolation test lane",
            },
            "gate-pr-rag-version.yml": {
                "test_job": "reindex_decision_tests",
                "validation_job": "version_governance_validation",
                "targets": (
                    "module_ingestion_test_reindex_decision_engine_focused",
                    "module_rag_test_model_promoter_focused",
                ),
                "reindex_test": "test_reindex_decision_engine_ingestion_FocusedTests",
                "filter": "embedding_canary",
                "noncritical_labels": ("rag-version-required", "quality/versioning"),
                "withheld_reason": "reindex/canary test lane",
            },
        }

        for workflow_name, contract in cases.items():
            with self.subTest(workflow=workflow_name):
                workflow = load_workflow(workflow_name)
                test_job = workflow["jobs"][contract["test_job"]]
                self.assertEqual(
                    test_job["uses"],
                    "./.github/workflows/reusable-cmake-build.yml",
                )
                build_script = test_job["with"]["build_command"]
                self.assertIn("--target help", build_script)
                for target in contract["targets"]:
                    self.assertIn(target, build_script)
                self.assertIn("UNIMPLEMENTED/BLOCKED", build_script)
                self.assertIn("exit 1", build_script)
                self.assertNotRegex(build_script, r"\|\|\s*\{")

                registration_script = test_job["with"]["validation_command"]
                self.assertIn("ctest", registration_script)
                self.assertIn("-N -L", registration_script)
                self.assertIn(contract["filter"], registration_script)
                self.assertIn("UNIMPLEMENTED/BLOCKED", registration_script)
                self.assertIn("exit 1", registration_script)

                self.assertIn(f'-L "{contract["filter"]}"', registration_script)
                if "reindex_test" in contract:
                    self.assertIn(contract["reindex_test"], registration_script)
                gate_status = workflow["jobs"]["gate_status"]
                self.assertIn(contract["test_job"], gate_status["needs"])
                self.assertNotIn("if", test_job)
                status_script = gate_status["steps"][0]["run"]
                self.assertIn("tests_result", status_script)
                self.assertIn('"success"', status_script)
                self.assertNotIn('"skipped"', status_script)
                self.assertIn('if [ "${tests_result}" != "success" ]', status_script)

                validation_label_step = next(
                    step for step in workflow["jobs"][contract["validation_job"]]["steps"]
                    if step.get("name") == "Apply Gate Label"
                )
                validation_labels = validation_label_step["with"]["script"]
                for label in contract["noncritical_labels"]:
                    self.assertIn(label, validation_labels)
                self.assertNotIn("'release_critical'", validation_labels)

                release_label_job = workflow["jobs"]["apply-release-critical-label"]
                self.assertEqual(
                    set(release_label_job["needs"]),
                    {contract["validation_job"], contract["test_job"], "gate_status"},
                )
                release_label_condition = release_label_job["if"]
                for required_job in (contract["validation_job"], contract["test_job"], "gate_status"):
                    self.assertIn(
                        f"needs.{required_job}.result == 'success'",
                        release_label_condition,
                    )
                release_label_script = release_label_job["steps"][0]["with"]["script"]
                self.assertIn("'release_critical'", release_label_script)

                run_summary = workflow["jobs"]["run-summary"]
                self.assertIn("apply-release-critical-label", run_summary["needs"])
                self.assertEqual(
                    run_summary["steps"][-1]["with"]["job-results"],
                    "${{ toJSON(needs) }}",
                )
                withheld_summary = next(
                    step for step in run_summary["steps"]
                    if step.get("name") == "Report release_critical label decision"
                )
                self.assertIn(
                    f"needs.{contract['test_job']}.result != 'success'",
                    withheld_summary["if"],
                )
                self.assertIn("release_critical was withheld", withheld_summary["run"])
                self.assertIn(contract["withheld_reason"], withheld_summary["run"])

    def test_rag_phase_gate_fails_when_validation_is_cancelled(self) -> None:
        gate = load_workflow("reusable-rag-phase-gate.yml")["jobs"]["gate_status"]
        self.assertEqual(gate["needs"], ["phase_validation"])
        self.assertEqual(gate["if"], "always()")

        status_script = gate["steps"][0]["run"]
        self.assertIn('if [ "$result" = "success" ]; then', status_script)
        self.assertIn('echo "❌ ${{ inputs.phase_title }} Gate: FAIL"', status_script)
        self.assertIn("exit 1", status_script)
        self.assertNotIn('"cancelled"', status_script)

    def test_benchmark_ctest_feedback_permissions_are_pr_only(self) -> None:
        workflow = load_workflow("gate-pr-benchmark-ctest.yml")
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        validation = workflow["jobs"]["benchmark-ctest-coverage"]
        self.assertEqual(validation["permissions"], {"contents": "read"})
        self.assertEqual(
            validation["outputs"]["gate_status"],
            "${{ steps.gate_logic.outputs.gate_status }}",
        )

        feedback = workflow["jobs"]["gate-feedback"]
        self.assertEqual(feedback["permissions"], {
            "issues": "write",
            "pull-requests": "write",
        })
        self.assertIn("github.event_name == 'pull_request'", feedback["if"])
        self.assertEqual(feedback["needs"], ["benchmark-ctest-coverage"])
        self.assertIn("gate-feedback", workflow["jobs"]["run-summary"]["needs"])
        self.assertTrue(
            all(
                step.get("uses") == "actions/github-script@v7"
                for step in feedback["steps"]
            )
        )
        audit = next(
            step for step in validation["steps"]
            if step.get("name") == "Run benchmark coverage audit"
        )
        self.assertIn("PIPESTATUS[0]", audit["run"])
        self.assertIn("-s /tmp/audit_report.json", audit["run"])
        inventory = next(
            step for step in validation["steps"]
            if step.get("name") == "Inventory test and benchmark standard migration"
        )
        self.assertNotIn("--strict", inventory["run"])

    def test_release_benchmark_summary_preserves_audit_findings_as_gate_inputs(self) -> None:
        workflow = load_workflow("gate-release-benchmark-validation.yml")
        audit_job = workflow["jobs"]["audit_benchmarks"]
        audit = next(
            step for step in audit_job["steps"]
            if step.get("name") == "Run benchmark coverage audit"
        )
        self.assertIn("audit_exit=$?", audit["run"])
        self.assertIn("-s /tmp/audit_report.json", audit["run"])
        decision = workflow["jobs"]["release_gate_decision"]
        self.assertIn(
            "exit 1",
            next(
                step for step in decision["steps"]
                if step.get("name") == "Parse gate status"
            )["run"],
        )
        summary = workflow["jobs"]["gate_summary"]["steps"][0]["run"]
        self.assertIn("needs.audit_benchmarks.outputs.gate_status", summary)

    def test_winget_e2e_dry_run_preserves_validation_and_suppresses_submission(self) -> None:
        workflow = load_workflow("build-widget.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("without pushing", dry_run["description"])
        self.assertEqual(workflow["permissions"], {"contents": "read", "actions": "read"})

        jobs = workflow["jobs"]
        resolve_version = next(
            step for step in jobs["download-release-assets"]["steps"]
            if step.get("name") == "Resolve version from tag"
        )
        self.assertEqual(resolve_version["env"]["TAG_INPUT"], "${{ inputs.tag_name }}")
        self.assertIn("unsupported characters", resolve_version["run"])
        self.assertNotIn("${{ inputs.tag_name }}", resolve_version["run"])

        validate = jobs["validate-manifests"]
        winget_validate = next(step for step in validate["steps"] if step.get("name") == "Validate with winget")
        self.assertIn("winget validate --manifest", winget_validate["run"])
        self.assertNotIn("inputs.dry_run", str(validate.get("if", "")))

        submit = jobs["submit-winget-pr"]
        self.assertIn("needs.validate-manifests.outputs.validated == 'true'", submit["if"])
        self.assertIn("inputs.dry_run != true", submit["if"])
        submit_script = next(step for step in submit["steps"] if "run" in step)
        self.assertIn("git push origin \"$BRANCH\" --force-with-lease", submit_script["run"])
        self.assertIn("gh pr create", submit_script["run"])

        report = next(step for step in jobs["notify"]["steps"] if step.get("name") == "Report")
        self.assertIn("$GITHUB_STEP_SUMMARY", report["run"])
        self.assertIn("No fork branch push or upstream pull request was attempted.", report["run"])
        self.assertEqual(report["env"]["SOURCE_WORKFLOW"], "${{ inputs.source_workflow }}")
        self.assertNotIn("${{ inputs.source_workflow }}", report["run"])

    def test_nightly_manual_dry_run_validates_without_publishing_or_updating_issues(self) -> None:
        workflow = load_workflow("release-nightly.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("scheduled runs still publish", dry_run["description"])

        jobs = workflow["jobs"]
        self.assertIn("inputs.dry_run != true", jobs["mark-release-pending"]["if"])
        self.assertIn("inputs.source_run_id != ''", jobs["reuse-mainline-packages"]["if"])

        release_steps = jobs["publish-release"]["steps"]
        create_release = next(step for step in release_steps if step.get("name") == "Create GitHub Release")
        preview_release = next(
            step for step in release_steps if step.get("name") == "Preview GitHub Release publication"
        )
        self.assertIn("inputs.dry_run != true", create_release["if"])
        self.assertIn("inputs.dry_run", preview_release["if"])
        self.assertIn("$GITHUB_STEP_SUMMARY", preview_release["run"])

        docker_steps = jobs["publish-docker"]["steps"]
        by_name = {step["name"]: step for step in docker_steps}
        for login_name in ("Log in to Docker Hub", "Log in to GitHub Container Registry (OIDC)"):
            with self.subTest(login=login_name):
                self.assertIn("inputs.dry_run != true", by_name[login_name]["if"])

        build = by_name["Build staged Docker runtime candidate"]["with"]
        self.assertIn("inputs.dry_run != true", build["push"])
        self.assertIn("inputs.dry_run", build["load"])
        smoke = by_name["Validate default container startup before publication"]
        self.assertIn("inputs.dry_run", smoke["env"]["DRY_RUN"])
        self.assertIn("runtime_smoke_gate.py", smoke["run"])
        self.assertIn('if [ "${DRY_RUN}" = "true" ]', smoke["run"])
        self.assertIn("docker pull", smoke["run"])

        self.assertIn("inputs.dry_run != true", jobs["publish-docker-manifest"]["if"])
        self.assertIn("inputs.dry_run != true", jobs["finalize-release-status"]["if"])
        notify = jobs["notify"]["steps"][0]
        self.assertIn("$GITHUB_STEP_SUMMARY", notify["run"])
        self.assertIn("publication and issue updates were suppressed", notify["run"])

    def test_release_promotion_manual_dry_run_previews_without_github_writes(self) -> None:
        workflow = load_workflow("release-promote.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dispatch = triggers["workflow_dispatch"]
        dry_run = dispatch["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)

        jobs = workflow["jobs"]
        self.assertEqual(workflow["permissions"], {"contents": "read", "actions": "read"})
        self.assertIn("should-run", jobs["update-changelog"]["if"])

        create_pr = jobs["create-release-pr"]
        self.assertIn("inputs.dry_run != true", create_pr["if"])
        self.assertIn("github.event_name != 'workflow_dispatch'", create_pr["if"])
        self.assertEqual(create_pr["permissions"]["contents"], "write")
        self.assertEqual(create_pr["permissions"]["pull-requests"], "write")
        self.assertEqual(create_pr["permissions"]["issues"], "write")

        notify = jobs["notify"]
        self.assertIn("always()", notify["if"])
        self.assertIn(
            "needs.create-release-pr.result == 'success'",
            notify["steps"][0]["if"],
        )
        report = notify["steps"][1]
        self.assertIn("inputs.dry_run", report["env"]["DRY_RUN"])
        self.assertIn("GitHub writes suppressed", report["run"])
        self.assertIn("$GITHUB_STEP_SUMMARY", report["run"])

    def test_release_rollback_dry_run_validates_and_suppresses_mutations(self) -> None:
        workflow = load_workflow("release-rollback.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dispatch = triggers["workflow_dispatch"]
        dry_run = dispatch["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertEqual(
            workflow["permissions"],
            {"contents": "read", "actions": "read"},
        )

        jobs = workflow["jobs"]
        self.assertEqual(
            set(jobs["run-summary"]["needs"]),
            {
                "validate-rollback",
                "delete-github-release",
                "delete-docker-tags",
                "revert-version",
                "create-rollback-pr",
                "notify-rollback",
            },
        )
        validate = jobs["validate-rollback"]["steps"][0]
        self.assertEqual(validate["env"]["VERSION"], "${{ inputs.version }}")
        self.assertIn("semantic version", validate["run"])
        self.assertIn("No rollback actions selected", validate["run"])
        self.assertIn("previous-version must differ", validate["run"])

        delete_release = jobs["delete-github-release"]
        self.assertIn("inputs.dry_run != true", delete_release["if"])
        self.assertEqual(delete_release["permissions"], {"contents": "write"})
        self.assertIn("process.env.VERSION", delete_release["steps"][0]["with"]["script"])
        self.assertIn("if (e.status === 404)", delete_release["steps"][0]["with"]["script"])

        docker_cleanup = jobs["delete-docker-tags"]
        self.assertNotIn("permissions", docker_cleanup)
        self.assertIn("not automated", docker_cleanup["steps"][0]["run"])
        self.assertIn("no registry mutation was attempted", docker_cleanup["steps"][0]["run"])

        version_plan = jobs["revert-version"]
        self.assertNotIn("permissions", version_plan)
        self.assertIn("Dry-run: no files were changed", version_plan["steps"][0]["run"])
        rollback_pr = jobs["create-rollback-pr"]
        self.assertIn("inputs.dry_run != true", rollback_pr["if"])
        self.assertEqual(
            rollback_pr["permissions"],
            {"contents": "write", "pull-requests": "write"},
        )
        notify = jobs["notify-rollback"]["steps"][0]
        self.assertIn("$GITHUB_STEP_SUMMARY", notify["run"])
        self.assertIn("No rollback side effects were started", notify["run"])

    def test_wordpress_manual_dry_run_suppresses_tracker_issue_mutations(self) -> None:
        workflow = load_workflow("release-wordpress-press.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        jobs = workflow["jobs"]
        live_run = "github.event_name == 'release' || (github.event_name == 'workflow_dispatch' && inputs.dry_run != true)"
        self.assertEqual(jobs["mark-release-pending"]["if"], live_run)
        self.assertEqual(
            jobs["finalize-release-status"]["if"],
            f"always() && ({live_run})",
        )
        self.assertEqual(
            jobs["mark-release-pending"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        self.assertEqual(
            jobs["finalize-release-status"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        publish = next(
            step for step in jobs["wordpress-press"]["steps"]
            if step.get("name") == "Publish post to WordPress"
        )
        self.assertIn("steps.dry-run.outputs.enabled != 'true'", publish["if"])
        summary = next(
            step for step in jobs["wordpress-press"]["steps"]
            if step.get("name") == "Write workflow summary"
        )
        self.assertIn("GitHub release tracker updates: suppressed", summary["run"])

    def test_winget_dry_run_validates_manifests_without_external_or_issue_writes(self) -> None:
        workflow = load_workflow("release-winget.yml")
        triggers = workflow.get(True, workflow.get("on"))
        for trigger_name in ("workflow_dispatch", "workflow_call"):
            dry_run = triggers[trigger_name]["inputs"]["dry_run"]
            with self.subTest(trigger=trigger_name):
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)
                allow_prerelease = triggers[trigger_name]["inputs"]["allow_prerelease"]
                self.assertEqual(allow_prerelease["type"], "boolean")
                self.assertIs(allow_prerelease["default"], False)

        self.assertEqual(
            workflow["permissions"],
            {"contents": "read", "packages": "read", "actions": "read"},
        )
        jobs = workflow["jobs"]
        live_run = "github.event_name == 'release' || inputs.dry_run != true"
        self.assertEqual(jobs["mark-release-pending"]["if"], live_run)
        self.assertEqual(
            jobs["finalize-release-status"]["if"],
            f"always() && ({live_run})",
        )
        for job_name in ("mark-release-pending", "finalize-release-status"):
            with self.subTest(job=job_name):
                self.assertEqual(
                    jobs[job_name]["permissions"],
                    {"contents": "read", "issues": "write"},
                )

        manifest_validation = jobs["validate-manifests"]
        self.assertNotIn("dry_run", manifest_validation["if"])
        submit = jobs["create-fork-pr"]
        self.assertIn("inputs.dry_run != true", submit["if"])
        self.assertIn("needs.detect-release.outputs.should-submit == 'true'", submit["if"])
        self.assertNotIn("environment", submit)
        self.assertIn("publication-gate", submit["needs"])
        self.assertIn("needs.publication-gate.outputs.approved == 'true'", submit["if"])
        self.assertEqual(
            jobs["publication-gate"]["uses"],
            "./.github/workflows/reusable-release-publication-gate.yml",
        )
        self.assertEqual(
            jobs["publication-gate"]["with"]["environment_name"],
            "winget-production",
        )
        self.assertEqual(submit["permissions"], {"contents": "read"})
        notify = jobs["notify"]["steps"][0]
        self.assertIn("no WinGet PR or GitHub issue update was attempted", notify["run"])
        self.assertIn("$GITHUB_STEP_SUMMARY", notify["run"])
        self.assertIn("Manifest validation:", notify["run"])
        self.assertIn("${VALIDATE_RESULT}", notify["run"])
        self.assertIn("dry-run; submission and issue updates suppressed", jobs["run-summary"]["steps"][1]["with"]["scope"])

        approval = load_workflow("release-publication-approval.yml")
        approval_step = approval["jobs"]["winget-publish"]
        self.assertIn('"dry_run":false', approval_step["with"]["dispatch_inputs_json"])

    def test_linux_distro_dry_run_prepares_bundle_without_publish_or_issue_writes(self) -> None:
        workflow = load_workflow("release-linux-distribution.yml")
        triggers = workflow.get(True, workflow.get("on"))
        for trigger_name in ("workflow_dispatch", "workflow_call"):
            dry_run = triggers[trigger_name]["inputs"]["dry_run"]
            with self.subTest(trigger=trigger_name):
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

        jobs = workflow["jobs"]
        live_run = "github.event_name == 'release' || ((github.event_name == 'workflow_dispatch' || github.event_name == 'workflow_call') && inputs.dry_run != true)"
        self.assertEqual(jobs["mark-release-pending"]["if"], live_run)
        self.assertEqual(
            jobs["finalize-release-status"]["if"],
            f"always() && ({live_run})",
        )
        detect = jobs["detect-release"]
        detect_step = next(step for step in detect["steps"] if step.get("id") == "detect")
        self.assertEqual(detect_step["env"]["DRY_RUN_INPUT"], "${{ inputs.dry_run }}")
        self.assertIn('DRY_RUN_ENABLED="true"', detect_step["run"])
        self.assertIn("dry_run_enabled", detect["outputs"])

        self.assertEqual(
            jobs["prepare-linux-distro-bundle"]["if"],
            "needs.detect-release.outputs.should_prepare == 'true'",
        )
        publish = jobs["publish-linux-distro-bundle"]
        self.assertEqual(
            publish["if"],
            "needs.detect-release.outputs.publish_requested == 'true' && "
            "needs.detect-release.outputs.dry_run_enabled != 'true' && "
            "needs.publication-gate.outputs.approved == 'true'",
        )
        self.assertIn("publication-gate", publish["needs"])
        summary = jobs["run-summary"]["steps"][1]["with"]["scope"]
        self.assertIn("dry-run; external writes suppressed", summary)
        self.assertIn("needs.detect-release.outputs.publish_requested", summary)

        approval = load_workflow("release-publication-approval.yml")
        approval_step = approval["jobs"]["linux-distro-publish"]
        self.assertIn('"dry_run":false', approval_step["with"]["dispatch_inputs_json"])

    def test_windows_distro_dry_run_prepares_bundle_without_publish_or_issue_writes(self) -> None:
        workflow = load_workflow("release-windows-distribution.yml")
        triggers = workflow.get(True, workflow.get("on"))
        for trigger_name in ("workflow_dispatch", "workflow_call"):
            dry_run = triggers[trigger_name]["inputs"]["dry_run"]
            with self.subTest(trigger=trigger_name):
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

        jobs = workflow["jobs"]
        live_run = "github.event_name == 'release' || ((github.event_name == 'workflow_dispatch' || github.event_name == 'workflow_call') && inputs.dry_run != true)"
        self.assertEqual(jobs["mark-release-pending"]["if"], live_run)
        self.assertEqual(
            jobs["finalize-release-status"]["if"],
            f"always() && ({live_run})",
        )
        detect = jobs["detect-release"]
        detect_step = next(step for step in detect["steps"] if step.get("id") == "detect")
        self.assertEqual(detect_step["env"]["DRY_RUN_INPUT"], "${{ inputs.dry_run }}")
        self.assertIn('DRY_RUN_ENABLED="true"', detect_step["run"])
        self.assertIn("dry_run_enabled", detect["outputs"])

        self.assertEqual(
            jobs["prepare-windows-distro-bundle"]["if"],
            "always() && needs.detect-release.result != 'failure'",
        )
        publish = jobs["publish-windows-distro-bundle"]
        self.assertIn("needs.detect-release.outputs.publish_requested == 'true'", publish["if"])
        self.assertIn("needs.detect-release.outputs.dry_run_enabled != 'true'", publish["if"])
        summary = jobs["run-summary"]["steps"][1]["with"]["scope"]
        self.assertIn("dry-run; external writes suppressed", summary)
        self.assertIn("needs.detect-release.outputs.publish_requested", summary)

        approval = load_workflow("release-publication-approval.yml")
        approval_step = approval["jobs"]["windows-distro-publish"]
        self.assertIn('"dry_run":false', approval_step["with"]["dispatch_inputs_json"])

    def test_release_approval_permissions_are_scoped_to_mutating_jobs(self) -> None:
        wrapper_jobs = {
            "linux-distro-publish": "linux-distro-publish",
            "windows-distro-publish": "windows-distro-publish",
            "winget-publish": "winget-publish",
        }
        reusable_permissions = {
            "contents": "read",
            "issues": "write",
            "actions": "write",
        }

        workflow = load_workflow("release-publication-approval.yml")
        self.assertEqual(workflow["permissions"], {"contents": "read"})
        for approval_job_name in wrapper_jobs.values():
            with self.subTest(approval_job=approval_job_name):
                approval_job = workflow["jobs"][approval_job_name]
                self.assertEqual(approval_job["permissions"], reusable_permissions)
                self.assertIn('"dry_run":false', approval_job["with"]["dispatch_inputs_json"])
        self.assertEqual(workflow["jobs"]["summary"]["permissions"], {"contents": "read"})

        reusable = load_workflow("reusable-release-approval-comment-gate.yml")
        self.assertEqual(reusable["permissions"], {"contents": "read"})
        self.assertEqual(reusable["jobs"]["approval-gate"]["permissions"], reusable_permissions)
        self.assertEqual(
            reusable["jobs"]["human-loop-escalation"]["permissions"],
            {"contents": "read", "issues": "write"},
        )

    def test_mainline_and_docker_approval_permissions_are_scoped(self) -> None:
        mainline = load_workflow("release-mainline-approval.yml")
        self.assertEqual(mainline["permissions"], {"contents": "read"})
        self.assertEqual(
            mainline["jobs"]["release_publish_from_issue"]["permissions"],
            {"contents": "write", "issues": "write"},
        )
        self.assertEqual(mainline["jobs"]["run-summary"]["permissions"], {"contents": "read"})

        docker = load_workflow("release-publication-approval.yml")
        self.assertEqual(docker["permissions"], {"contents": "read"})
        self.assertEqual(
            docker["jobs"]["docker-publish"]["permissions"],
            {"contents": "read", "issues": "write", "actions": "write"},
        )
        self.assertEqual(docker["jobs"]["summary"]["permissions"], {"contents": "read"})
        dispatch_inputs = docker["jobs"]["docker-publish"]["with"]["dispatch_inputs_json"]
        self.assertIn('"push_to_registry":"true"', dispatch_inputs)
        self.assertIn('"dry_run":false', dispatch_inputs)

    def test_release_approval_callers_inherit_target_workflow_configuration(self) -> None:
        approval_router = load_workflow("release-publication-approval.yml")
        docker_inputs = json.loads(
            approval_router["jobs"]["docker-publish"]["with"]["dispatch_inputs_json"]
        )
        self.assertEqual(docker_inputs, {"push_to_registry": "true", "dry_run": False})

        docker_target = load_workflow("release-docker-image.yml")
        docker_triggers = docker_target.get(True, docker_target.get("on", {}))
        docker_defaults = docker_triggers["workflow_call"]["inputs"]
        self.assertEqual(docker_defaults["registry"]["default"], "ghcr.io")
        self.assertIs(docker_defaults["include_tinyllama"]["default"], True)
        self.assertEqual(docker_defaults["llm_model"]["default"], "tinyllama")

        linux = approval_router
        linux_inputs = json.loads(
            linux["jobs"]["linux-distro-publish"]["with"]["dispatch_inputs_json"]
        )
        self.assertEqual(linux_inputs, {"publish_bundle": "true", "dry_run": False})

        linux_target = load_workflow("release-linux-distribution.yml")
        linux_triggers = linux_target.get(True, linux_target.get("on", {}))
        self.assertEqual(
            linux_triggers["workflow_call"]["inputs"]["channel"]["default"], "stable"
        )

    def test_reusable_release_approval_rejects_bad_dispatch_json_and_extracts_prerelease(self) -> None:
        reusable = load_workflow("reusable-release-approval-comment-gate.yml")
        approval_steps = reusable["jobs"]["approval-gate"]["steps"]
        extract = next(step for step in approval_steps if step.get("id") == "extract_version")
        dispatch = next(step for step in approval_steps if step.get("name") == "Dispatch target workflow")

        self.assertIn("Invalid dispatch_inputs_json; expected a JSON object.", dispatch["with"]["script"])
        self.assertIn("Array.isArray(extraInputs)", dispatch["with"]["script"])
        version_pattern = re.search(r"const match = body\.match\((/[^;\n]+/)\);", extract["with"]["script"])
        self.assertIsNotNone(version_pattern)
        node_script = (
            "const pattern = " + version_pattern.group(1) + ";\n"
            "const cases = ["
            "['## Release Version: v2.4.0', '2.4.0'],"
            "['## Release Version: v2.4.0-beta1', '2.4.0-beta1'],"
            "['## Release Version: 2.4.0-rc.1', '2.4.0-rc.1'],"
            "['## Release Version: v2.4.0invalid', null]"
            "];\n"
            "for (const [body, expected] of cases) {"
            "const match = body.match(pattern);"
            "if ((match ? match[1] : null) !== expected) process.exit(1);"
            "}"
        )
        result = subprocess.run(["node", "-e", node_script], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_release_evidence_dry_run_verifies_ledger_without_manual_artifact_upload(self) -> None:
        workflow = load_workflow("release-evidence-chain.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)

        steps = workflow["jobs"]["capture-evidence"]["steps"]
        generate = next(step for step in steps if step.get("name") == "Append evidence record to ledger")
        verify = next(step for step in steps if step.get("name") == "Verify full ledger chain")
        upload = next(step for step in steps if step.get("name") == "Upload ledger artifacts")
        summary = next(step for step in steps if step.get("name") == "Publish evidence summary")["run"]
        self.assertNotIn("if", generate)
        self.assertNotIn("if", verify)
        self.assertEqual(
            upload["if"],
            "always() && (github.event_name != 'workflow_dispatch' || inputs.dry_run != true)",
        )
        self.assertIn("artifact upload suppressed", summary)

    def test_wiki_dry_run_still_builds_and_validates_without_mutation(self) -> None:
        workflow = load_workflow("publish-wiki.yml")
        build_job = workflow["jobs"]["build-wiki"]
        steps = build_job["steps"]
        build = next(step for step in steps if step.get("id") == "build")
        validation = next(step for step in steps if step.get("id") == "linkcheck")

        self.assertIn("--output /tmp/wiki-staging", build["run"])
        self.assertEqual(
            steps[0]["with"]["ref"],
            "${{ github.event.workflow_run.head_sha || github.sha }}",
        )
        self.assertNotIn("--dry-run", build["run"])
        self.assertNotIn("if", validation)
        self.assertEqual(build_job["permissions"], {"contents": "read"})
        artifact = next(
            step for step in steps if step.get("name") == "Upload validated wiki staging"
        )
        self.assertEqual(artifact["uses"], "actions/upload-artifact@v5")
        self.assertEqual(artifact["with"]["path"], "/tmp/wiki-publication/")
        self.assertNotIn("issues: write", str(build_job))

        publish_job = workflow["jobs"]["publish-wiki"]
        self.assertEqual(publish_job["environment"], {"name": "wiki-production"})
        self.assertIn("inputs.dry_run != true", publish_job["if"])
        self.assertEqual(publish_job["needs"], "build-wiki")
        self.assertEqual(publish_job["permissions"], {"contents": "write", "actions": "read"})
        policy = publish_job["steps"][1]
        self.assertEqual(
            policy["uses"],
            "./.github/actions/verify-owner-environment",
        )
        self.assertEqual(policy["with"]["environment-name"], "wiki-production")
        download = publish_job["steps"][2]
        self.assertEqual(download["uses"], "actions/download-artifact@v5")
        self.assertEqual(
            download["with"]["name"],
            "${{ needs.build-wiki.outputs.staging_artifact }}",
        )
        publish = next(step for step in publish_job["steps"] if step.get("id") == "publish")
        self.assertIn('WIKI_STAGING_DIR="/tmp/wiki-approved/staging"', publish["run"])
        self.assertNotIn("build_wiki.py", publish["run"])

    def test_architecture_dry_run_still_generates_and_validates(self) -> None:
        workflow = load_workflow("maintenance-architecture-ci.yml")
        jobs = workflow["jobs"]
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        generation = jobs["generate-architecture"]
        self.assertEqual(generation["permissions"], {"contents": "read"})
        self.assertEqual(
            generation["outputs"]["changed"],
            "${{ steps.diff.outputs.changed }}",
        )
        steps = generation["steps"]
        checkout = next(step for step in steps if step.get("name") == "Checkout repository")
        self.assertIs(checkout["with"]["persist-credentials"], False)
        generate = next(step for step in steps if step.get("id") == "generate")
        validate = next(step for step in steps if step.get("id") == "validation")
        self.assertNotIn("--dry-run", generate["run"])
        self.assertNotIn("if", validate)
        self.assertNotIn("git push", "\n".join(step.get("run", "") for step in steps))
        artifact = next(step for step in steps if step.get("name") == "Upload validated architecture outputs")
        self.assertEqual(artifact["uses"], "actions/upload-artifact@v5")

        publish = jobs["publish-architecture"]
        self.assertEqual(
            publish["permissions"],
            {"contents": "write", "pull-requests": "write"},
        )
        self.assertIn("needs.generate-architecture.outputs.changed == 'true'", publish["if"])
        self.assertIn("github.event_name != 'workflow_dispatch'", publish["if"])
        self.assertIn("inputs.dry_run != true", publish["if"])
        self.assertEqual(
            set(publish["needs"]),
            {"generate-architecture"},
        )
        publish_checkout = next(step for step in publish["steps"] if step.get("name") == "Checkout source revision")
        self.assertEqual(publish_checkout["with"]["ref"], "${{ github.sha }}")
        self.assertNotIn("persist-credentials", publish_checkout["with"])
        download = next(step for step in publish["steps"] if step.get("name") == "Download validated architecture outputs")
        self.assertEqual(download["with"]["name"], "architecture-outputs-${{ github.run_id }}")
        branch_script = next(step for step in publish["steps"] if step.get("id") == "branch")["run"]
        self.assertIn('git push origin "$BRANCH"', branch_script)
        self.assertNotIn("--force", branch_script)
        pr_step = next(step for step in publish["steps"] if step.get("name") == "Open or update pull request")
        self.assertEqual(pr_step["uses"], "./.github/actions/status-flags-and-issues")
        self.assertEqual(pr_step["with"]["operation"], "upsert_pr")
        self.assertEqual(pr_step["with"]["pr-draft"], "true")
        self.assertIn("github.event_name == 'workflow_dispatch' && inputs.dry_run", steps[-1]["env"]["DRY_RUN"])
        self.assertEqual(set(jobs["run-summary"]["needs"]), {"generate-architecture", "publish-architecture"})

    def test_architecture_publish_fast_forwards_and_rejects_unrelated_conflicts(self) -> None:
        workflow = load_workflow("maintenance-architecture-ci.yml")
        steps = workflow["jobs"]["publish-architecture"]["steps"]
        script = next(step["run"] for step in steps if step.get("id") == "branch")
        script = script.replace("${{ github.event_name }}", "push")
        branch = "chore/update-architecture-model"

        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            remote = root / "remote.git"
            work = root / "work"
            work.mkdir()

            def git(*args: str, cwd: Path = work) -> str:
                return subprocess.run(
                    ["git", *args], cwd=cwd, check=True, capture_output=True, text=True
                ).stdout.strip()

            git("init", "--bare", str(remote), cwd=root)
            git(f"--git-dir={remote}", "config", "receive.denyNonFastForwards", "true")
            git("init")
            git("config", "user.name", "Test")
            git("config", "user.email", "test@example.com")
            git("remote", "add", "origin", str(remote))
            for name in ("ARCHITECTURE.JSON", "ARCHITECTURE.md", "other.txt"):
                (work / name).write_text("base\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-m", "source")
            base = git("rev-parse", "HEAD")
            artifacts = work / "architecture-outputs"
            artifacts.mkdir()
            for name in ("ARCHITECTURE.JSON", "ARCHITECTURE.md"):
                (artifacts / name).write_text("generated one\n", encoding="utf-8")

            bash = shutil.which("bash")
            if os.name == "nt":
                git_bash = Path(os.environ.get("ProgramFiles", "")) / "Git" / "bin" / "bash.exe"
                if git_bash.is_file():
                    bash = str(git_bash)
            self.assertIsNotNone(bash, "A POSIX bash executable is required for this workflow test")

            def publish() -> subprocess.CompletedProcess:
                return subprocess.run(
                    [bash, "-e", "-c", script], cwd=work, capture_output=True, text=True,
                    env={**os.environ, "GITHUB_OUTPUT": str(root / "output")},
                )

            first = publish()
            self.assertEqual(first.returncode, 0, first.stderr)
            first_tip = git("rev-parse", f"refs/remotes/origin/{branch}")
            git("checkout", "--detach", base)
            for name in ("ARCHITECTURE.JSON", "ARCHITECTURE.md"):
                (work / name).write_text("source change\n", encoding="utf-8")
                (artifacts / name).write_text("generated two\n", encoding="utf-8")
            (work / "other.txt").write_text("source change\n", encoding="utf-8")
            git("add", "ARCHITECTURE.JSON", "ARCHITECTURE.md", "other.txt")
            git("commit", "-m", "new source")
            source = git("rev-parse", "HEAD")

            second = publish()
            self.assertEqual(second.returncode, 0, second.stderr)
            second_tip = git("rev-parse", f"refs/remotes/origin/{branch}")
            git("merge-base", "--is-ancestor", first_tip, second_tip)
            git("merge-base", "--is-ancestor", source, second_tip)
            self.assertEqual((work / "ARCHITECTURE.JSON").read_text(), "generated two\n")
            self.assertEqual((work / "ARCHITECTURE.md").read_text(), "generated two\n")
            self.assertEqual((work / "other.txt").read_text(), "source change\n")

            git("checkout", "--detach", source)
            repeated = publish()
            self.assertEqual(repeated.returncode, 0, repeated.stderr)
            self.assertEqual(git("rev-parse", f"refs/remotes/origin/{branch}"), second_tip)

            (work / "other.txt").write_text("branch change\n", encoding="utf-8")
            git("add", "other.txt")
            git("commit", "-m", "branch change")
            git("push", "origin", branch)
            branch_tip = git("rev-parse", "HEAD")
            git("checkout", "--detach", source)
            (work / "other.txt").write_text("conflicting source change\n", encoding="utf-8")
            git("add", "other.txt")
            git("commit", "-m", "conflicting source change")
            conflict = publish()
            self.assertNotEqual(conflict.returncode, 0)
            self.assertIn("unrelated conflicts", conflict.stdout)
            self.assertEqual(git("rev-parse", f"refs/remotes/origin/{branch}"), branch_tip)

    def test_housekeeping_dry_run_previews_recommendation_comments(self) -> None:
        workflow = load_workflow("maintenance-housekeeping.yml")
        self.assertEqual(workflow["permissions"], {})
        expected_job_permissions = {
            "run-summary": {"contents": "read"},
            "recommend-closures": {"issues": "write", "pull-requests": "read"},
        }
        for job_name, permissions in expected_job_permissions.items():
            with self.subTest(job=job_name):
                self.assertEqual(workflow["jobs"][job_name]["permissions"], permissions)
        workflow_text = (WORKFLOWS / "maintenance-housekeeping.yml").read_text(encoding="utf-8")
        self.assertIn("if (dryRun)", workflow_text)
        self.assertIn("[dry-run] would post closure recommendation", workflow_text)

    def test_housekeeping_pull_request_target_uses_trusted_base_context(self) -> None:
        workflow = load_workflow("maintenance-housekeeping.yml")
        workflow_text = (WORKFLOWS / "maintenance-housekeeping.yml").read_text(encoding="utf-8")
        triggers = workflow.get(True, workflow.get("on"))
        self.assertNotIn("pull_request", triggers)
        self.assertNotIn("pull_request_target", triggers)
        self.assertNotIn("issues", triggers)

        base_ref = "${{ github.event.pull_request.base.sha || github.sha }}"
        for job_name in ("run-summary",):
            with self.subTest(job=job_name):
                checkout = next(
                    step for step in workflow["jobs"][job_name]["steps"]
                    if step.get("uses") == "actions/checkout@v7"
                )
                self.assertEqual(checkout["with"]["ref"], base_ref)
                self.assertIs(checkout["with"]["persist-credentials"], False)

        self.assertIn(
            "github.event.pull_request.number || github.ref",
            workflow["concurrency"]["group"],
        )

    def test_canonical_label_and_milestone_workflows_are_separate_and_safe(self) -> None:
        labels = load_workflow("maintenance-labels-canonical.yml")
        milestones = load_workflow("maintenance-milestones-canonical.yml")
        for workflow in (labels, milestones):
            triggers = workflow.get(True, workflow.get("on", {}))
            self.assertIn("schedule", triggers)
            self.assertIn("workflow_dispatch", triggers)
            self.assertNotIn("issues", triggers)
            self.assertNotIn("pull_request_target", triggers)
        label_job = labels["jobs"]["sync"]
        self.assertEqual(label_job["permissions"]["issues"], "write")
        label_script = next(
            step for step in label_job["steps"]
            if step.get("name") == "Sync canonical labels and report drift"
        )["run"]
        self.assertIn("sync_canonical_metadata.py", label_script)
        self.assertIn("labels", label_script)
        milestone_job = milestones["jobs"]["sync"]
        milestone_steps = milestone_job["steps"]
        registry = next(
            step for step in milestone_steps if step.get("name") == "Sync registry milestones"
        )
        assignment = next(
            step
            for step in milestone_steps
            if step.get("name") == "Assign only missing milestones from trusted labels"
        )
        self.assertIn("milestones", registry["run"])
        self.assertIn("assign-milestones", assignment["run"])
        aliases = load_workflow("maintenance-label-aliases.yml")
        alias_triggers = aliases.get(True, aliases.get("on", {}))
        self.assertIn("schedule", alias_triggers)
        alias_step = next(
            step
            for step in aliases["jobs"]["migrate"]["steps"]
            if step.get("name") == "Migrate canonical aliases"
        )
        self.assertIn("migrate-label-aliases", alias_step["run"])
        self.assertIn("--limit", alias_step["run"])
        self.assertNotIn("github.event.pull_request.head", str(workflow["jobs"]))
        self.assertNotIn("github.head_ref", str(workflow["jobs"]))

    def test_compendium_sync_uses_safe_version_resolution_and_fail_closed_scan(self) -> None:
        workflow = load_workflow("maintenance-compendium-sync.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dispatch = triggers["workflow_dispatch"]
        self.assertIs(dispatch["inputs"]["dry_run"]["default"], True)
        self.assertEqual(dispatch["inputs"]["target_version"]["default"], "")
        self.assertIn("CHAPTER_ROADMAP_MAPPING.yml", dispatch["inputs"]["target_version"]["description"])
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        jobs = workflow["jobs"]
        scan_job = jobs["drift-scan"]
        self.assertEqual(scan_job["permissions"], {"contents": "read"})
        self.assertEqual(
            scan_job["outputs"]["target_version"],
            "${{ steps.scan.outputs.target_version }}",
        )
        params = next(step for step in scan_job["steps"] if step.get("id") == "params")
        self.assertEqual(params["env"]["TARGET_VERSION_OVERRIDE"], "${{ inputs.target_version }}")
        self.assertIn("CHAPTER_ROADMAP_MAPPING.yml", params["run"])
        self.assertIn("re.fullmatch", params["run"])

        scan = next(step for step in scan_job["steps"] if step.get("id") == "scan")
        self.assertNotIn("|| true", scan["run"])
        self.assertIn("scan_status", scan["run"])
        self.assertIn("total_issues", scan["run"])
        self.assertIn("TARGET_VERSION", scan["env"])

        for job_name in ("open-tracker-issue", "no-drift-close-issue"):
            with self.subTest(job=job_name):
                job = jobs[job_name]
                self.assertEqual(job["permissions"], {"contents": "read", "issues": "write"})
                self.assertIn("github.event_name != 'workflow_dispatch'", job["if"])
                self.assertIn("inputs.dry_run != true", job["if"])
                self.assertIn("${{ needs.drift-scan.outputs.target_version }}", job["steps"][-1]["with"]["issue-marker"])
        execution_summary = next(
            step for step in scan_job["steps"] if step.get("name") == "Write scan execution summary"
        )
        self.assertIn("tracker issue writes were suppressed", execution_summary["run"])

    def test_manual_pr_failure_diagnosis_dry_run_previews_without_comment_writes(self) -> None:
        workflow = load_workflow("maintenance-pr-failure-diagnosis.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)

        steps = workflow["jobs"]["diagnose-pr-failure"]["steps"]
        diagnosis = next(step for step in steps if step.get("name") == "Generate and publish recommend-only diagnosis comment")
        script = diagnosis["with"]["script"]
        self.assertEqual(diagnosis["env"]["DRY_RUN"], "${{ inputs.dry_run }}")
        self.assertIn("context.eventName === 'workflow_dispatch' && process.env.DRY_RUN === 'true'", script)
        self.assertIn("plannedActions.push", script)
        self.assertIn("if (dryRun)", script)
        self.assertIn("comment writes: suppressed", script)
        self.assertEqual(triggers["workflow_run"]["types"], ["completed"])

    def test_ci_health_manual_dry_run_preserves_analysis_and_suppresses_issue_writes(self) -> None:
        workflow = load_workflow("maintenance-ci-health.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dispatch = triggers["workflow_dispatch"]
        self.assertEqual(dispatch["inputs"]["lookback_days"]["type"], "number")
        self.assertEqual(dispatch["inputs"]["lookback_days"]["default"], 7)
        dry_run = dispatch["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("scheduled runs remain live", dry_run["description"].lower())

        jobs = workflow["jobs"]
        analysis = jobs["ci-health-dashboard"]
        self.assertEqual(analysis["permissions"], {"contents": "read", "actions": "read"})
        self.assertIn("lookback_days", analysis["outputs"])
        stats = next(step for step in analysis["steps"] if step.get("id") == "stats")
        self.assertEqual(stats["env"]["LOOKBACK_DAYS"], "${{ inputs.lookback_days || 7 }}")
        self.assertIn("Number.isInteger(lookbackDays)", stats["with"]["script"])
        self.assertIn("lookbackDays > 90", stats["with"]["script"])
        self.assertNotIn("${{ inputs.lookback_days", stats["with"]["script"])
        self.assertIn("metrics and artifacts were still generated", stats["with"]["script"])
        self.assertIn("would be upserted", stats["with"]["script"])
        self.assertLess(
            stats["with"]["script"].index("const chronic ="),
            stats["with"]["script"].index("md.push(chronic.length > 0"),
        )

        issue_job = jobs["update-chronic-issue"]
        self.assertEqual(issue_job["permissions"], {"contents": "read", "issues": "write"})
        self.assertIn("github.event_name != 'workflow_dispatch'", issue_job["if"])
        self.assertIn("inputs.dry_run != true", issue_job["if"])
        self.assertIn("needs.ci-health-dashboard.result == 'success'", issue_job["if"])
        issue_steps = [step for step in issue_job["steps"] if step.get("uses") == "./.github/actions/status-flags-and-issues"]
        self.assertEqual(
            {step["with"]["operation"] for step in issue_steps},
            {"upsert_issue", "replace_status_group", "comment_issue"},
        )
        self.assertIn("${LOOKBACK_DAYS} days", issue_job["steps"][1]["run"])

    @unittest.skipUnless(shutil.which("node"), "requires Node.js")
    def test_status_action_upserts_pending_tracker(self) -> None:
        action = yaml.safe_load(
            (ROOT / ".github" / "actions" / "status-flags-and-issues" / "action.yml").read_text(
                encoding="utf-8"
            )
        )
        script = action["runs"]["steps"][0]["with"]["script"]
        harness = r"""
        const assert = require('node:assert/strict');
        const AsyncFunction = Object.getPrototypeOf(async function() {}).constructor;
        const run = new AsyncFunction('github', 'context', 'core', 'require', process.env.SCRIPT);
        const calls = [];
        const outputs = {};
        const existing = process.env.SCENARIO === 'update'
          ? [{number: 42, title: 'tracker', body: 'marker', labels: [{name: 'other'}]}]
          : [];
        const issues = {
          listForRepo() {},
          async getLabel() {},
          async create(data) { calls.push(['create', data]); return {data: {number: 43}}; },
          async update(data) { calls.push(['update', data]); },
        };
        const github = {rest: {issues}, async paginate() { return existing; }};
        const core = {
          setOutput(key, value) { outputs[key] = value; },
          setFailed(message) { throw new Error(message); },
          warning(message) { throw new Error(message); },
        };
        const context = {repo: {owner: 'owner', repo: 'repo'}, workflow: 'Build', runId: 123, sha: 'abcdef123'};
        (async () => {
          await run(github, context, core, require);
          if (process.env.SCENARIO === 'missing') {
            assert.deepEqual(calls, []);
            assert.equal(outputs.action_result, 'unchanged');
            return;
          }
          assert.equal(calls.length, 1);
          assert.equal(calls[0][0], process.env.SCENARIO === 'update' ? 'update' : 'create');
          assert.match(calls[0][1].body, /^marker\npending\n\n---\nsource_workflow: Build/);
          assert.deepEqual(calls[0][1].labels,
            process.env.SCENARIO === 'update' ? ['other', 'status/build-pending'] : ['status/build-pending']);
          assert.equal(outputs.issue_number, process.env.SCENARIO === 'update' ? '42' : '43');
          assert.equal(outputs.action_result, process.env.SCENARIO === 'update' ? 'updated' : 'created');
          assert.equal(outputs.applied_labels, 'status/build-pending');
        })().catch(error => { console.error(error); process.exitCode = 1; });
        """
        for scenario in ("create", "update", "missing"):
            with self.subTest(scenario=scenario):
                result = subprocess.run(
                    ["node", "-e", harness],
                    env={
                        **os.environ,
                        "SCRIPT": script,
                        "SCENARIO": scenario,
                        "INPUT_OPERATION": "upsert_issue",
                        "INPUT_ISSUE_TITLE": "tracker",
                        "INPUT_ISSUE_BODY": "marker\npending",
                        "INPUT_ISSUE_MARKER": "marker",
                        "INPUT_LABELS_TO_ADD": "status/build-pending",
                        "INPUT_ALLOW_MISSING": str(scenario == "missing").lower(),
                        "INPUT_ISSUE_NUMBER": "",
                        "INPUT_ISSUE_BODY_FILE": "",
                        "INPUT_STATUS_GROUP": "",
                        "INPUT_SOURCE_WORKFLOW": "",
                        "INPUT_SOURCE_RUN_ID": "",
                        "INPUT_SOURCE_SHA": "",
                    },
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    @unittest.skipUnless(shutil.which("node"), "requires Node.js")
    def test_status_action_executes_build_tracker_operations(self) -> None:
        action = yaml.safe_load(
            (ROOT / ".github" / "actions" / "status-flags-and-issues" / "action.yml").read_text(
                encoding="utf-8"
            )
        )
        script = action["runs"]["steps"][0]["with"]["script"]
        harness = r"""
const assert = require('node:assert/strict');
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor;
const run = new AsyncFunction('github', 'context', 'core', 'require', process.env.SCRIPT);
const context = {repo: {owner: 'owner', repo: 'repo'}, workflow: 'Build', runId: 123, sha: 'abcdef0123'};

async function exercise(operation, existing, allowMissing = false, existingState = 'open') {
  const writes = [];
  const outputs = {};
  Object.assign(process.env, {
    INPUT_OPERATION: operation,
    INPUT_ISSUE_TITLE: 'Build tracker',
    INPUT_ISSUE_BODY: 'Build status',
    INPUT_ISSUE_MARKER: '<!-- tracker -->',
    INPUT_LABELS_TO_ADD: 'ci/build-ok',
    INPUT_STATUS_GROUP: operation === 'replace_status_group' ? 'ci/build-ok,ci/build-failed' : '',
    INPUT_ALLOW_MISSING: String(allowMissing),
    INPUT_ISSUE_STATE: process.env.INPUT_ISSUE_STATE || '',
  });
  const issue = {number: 42, title: 'Build tracker', body: '<!-- tracker -->',
                 labels: [{name: 'ci/build-failed'}, {name: 'keep'}],
                 state: existingState};
  const github = {
    paginate: async () => existing ? [issue] : [],
    rest: {issues: {
      listForRepo: () => {},
      getLabel: async () => {},
      update: async request => writes.push({method: 'update', ...request}),
      create: async request => { writes.push({method: 'create', ...request}); return {data: {number: 43}}; },
    }},
  };
  const core = {
    setOutput: (name, value) => { outputs[name] = value; },
    setFailed: message => { throw new Error(message); },
    warning: message => { throw new Error(message); },
  };
  await run(github, context, core, require);
  return {writes, outputs};
}

(async () => {
  for (const [existing, method, result] of [[false, 'create', 'created'], [true, 'update', 'updated']]) {
    const {writes, outputs} = await exercise('upsert_issue', existing);
    assert.equal(outputs.action_result, result);
    assert.equal(writes.length, 1);
    assert.equal(writes[0].method, method);
    assert.match(writes[0].body, /^Build status\n\n---\nsource_workflow: Build\nsource_run: 123/);
    assert.match(writes[0].body, /source_sha: abcdef0$/);
  }
  const missing = await exercise('upsert_issue', false, true);
  assert.equal(missing.outputs.action_result, 'unchanged');
  assert.deepEqual(missing.writes, []);
  process.env.INPUT_ISSUE_STATE = 'closed';
  const closed = await exercise('upsert_issue', true);
  assert.equal(closed.writes[0].state, 'closed');
  process.env.INPUT_ISSUE_STATE = 'open';
  const reopened = await exercise('upsert_issue', true, false, 'closed');
  assert.equal(reopened.writes[0].state, 'open');
  process.env.INPUT_ISSUE_STATE = 'invalid';
  await assert.rejects(() => exercise('upsert_issue', true), /invalid issue-state/);
  process.env.INPUT_ISSUE_STATE = '';
  const replaced = await exercise('replace_status_group', true);
  assert.equal(replaced.outputs.action_result, 'labels-updated');
  assert.deepEqual(replaced.writes[0].labels, ['keep', 'ci/build-ok']);
})().catch(error => { console.error(error); process.exitCode = 1; });
"""
        result = subprocess.run(
            ["node", "-e", harness],
            env={**os.environ, "SCRIPT": script},
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_recovered_gate_upserts_do_not_create_missing_tracker_issues(self) -> None:
        action = yaml.safe_load(
            (ROOT / ".github" / "actions" / "status-flags-and-issues" / "action.yml").read_text(
                encoding="utf-8"
            )
        )
        script = action["runs"]["steps"][0]["with"]["script"]
        upsert = script[
            script.index("if (op === 'upsert_issue')"):
            script.index("const issue = await resolveIssue();")
        ]
        self.assertIn("if (!issue && allowMissing)", upsert)
        self.assertIn("out.action_result = 'unchanged'", upsert)

        for workflow_name, step_name in (
            ("gate-pr-doc-metadata.yml", "Update tracker issue on metadata PASS"),
            ("gate-pr-doxygen-governance.yml", "Resolve tracker issue on Doxygen PASS"),
        ):
            workflow = load_workflow(workflow_name)
            step = next(
                step
                for job in workflow["jobs"].values()
                for step in job.get("steps", [])
                if step.get("name") == step_name
            )
            with self.subTest(workflow=workflow_name):
                self.assertEqual(step["with"]["operation"], "upsert_issue")
                self.assertEqual(step["with"]["allow-missing"], "true")

    def test_build_error_manual_dry_run_suppresses_mutations_and_preserves_analysis(self) -> None:
        workflow = load_workflow("maintenance-build-issues.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)

        steps = workflow["jobs"]["aggregate-build-errors"]["steps"]
        write_steps = (
            "Resolve existing chronic build failure issue",
            "Normalize chronic build issue labels",
            "Append latest chronic build errors as issue comment",
            "Send Slack notification for chronic errors",
            "Send Discord notification for chronic errors",
            "Publish Error Dashboard",
        )
        dry_run_guard = "github.event_name != 'workflow_dispatch' || inputs.dry_run != true"
        for name in write_steps:
            step = next(step for step in steps if step.get("name") == name)
            with self.subTest(step=name):
                self.assertIn(dry_run_guard, step["if"])

        chronic = next(step for step in steps if step.get("name") == "Resolve existing chronic build failure issue")
        self.assertIn("steps.previous-state.outputs.issue_number != ''", chronic["if"])
        self.assertIn("resolveChronicIssueForUpdate", chronic["with"]["script"])
        evidence = next(step for step in steps if step.get("id") == "evidence")
        self.assertEqual(evidence["env"]["DRY_RUN"], "${{ github.event_name == 'workflow_dispatch' && inputs.dry_run == true }}")
        self.assertIn("dryRun: process.env.DRY_RUN === 'true'", evidence["with"]["script"])

        pr_comment = next(step for step in steps if step.get("name") == "Post build failure comment on triggering PR")
        self.assertIn("github.event_name == 'workflow_run'", pr_comment["if"])
        self.assertIn("github.event.workflow_run.conclusion == 'failure'", pr_comment["if"])

        fetch = next(step for step in steps if step.get("name") == "Fetch failed workflow runs and error artifacts")
        aggregate = next(step for step in steps if step.get("name") == "Aggregate errors from artifacts")
        metrics = next(step for step in steps if step.get("name") == "Collect error metrics for Prometheus/Grafana")
        metrics_upload = next(step for step in steps if step.get("name") == "Upload metrics artifacts")
        self.assertNotIn("if", fetch)
        self.assertNotIn("if", aggregate)
        self.assertEqual(metrics["if"], "always()")
        self.assertEqual(metrics_upload["if"], "always()")
        comment_preview = next(step for step in steps if step.get("name") == "Prepare chronic build issue comment body")
        self.assertEqual(comment_preview["if"], "steps.aggregate.outputs.chronic_errors > 0")

        summary = next(step for step in steps if step.get("name") == "Print error aggregation summary")
        self.assertEqual(summary["env"]["DRY_RUN_ENABLED"], "${{ github.event_name == 'workflow_dispatch' && inputs.dry_run }}")
        self.assertIn("Build Error Dry-Run Preview", summary["run"])
        self.assertIn("Planned action:", summary["run"])
        run_summary_scope = workflow["jobs"]["run-summary"]["steps"][1]["with"]["scope"]
        self.assertIn("manual dry-run", run_summary_scope)

    def test_soll_ist_manual_dry_run_suppresses_issue_mutations_but_schedule_syncs(self) -> None:
        workflow = load_workflow("maintenance-soll-ist-gap-issues.yml")
        triggers = workflow.get(True, workflow.get("on"))
        inputs = triggers["workflow_dispatch"]["inputs"]
        self.assertIs(inputs["dry_run"]["default"], True)
        self.assertEqual(inputs["apply_changes"]["type"], "boolean")
        self.assertIs(inputs["apply_changes"]["default"], False)
        self.assertEqual(inputs["close_resolved"]["type"], "boolean")
        self.assertIs(inputs["close_resolved"]["default"], False)

        steps = workflow["jobs"]["soll_ist_sync"]["steps"]
        sync = next(step for step in steps if step["name"] == "Sync issues (idempotent)")
        upload = next(step for step in steps if step["name"] == "Upload issue sync result")
        for step in (sync, upload):
            with self.subTest(step=step["name"]):
                self.assertIn("github.event_name == 'schedule'", step["if"])
                self.assertIn("github.event.inputs.apply_changes == 'true'", step["if"])
                self.assertIn("github.event.inputs.dry_run != 'true'", step["if"])

    def test_issue_and_wiki_publish_write_permissions_are_job_scoped(self) -> None:
        issue_sync = load_workflow("maintenance-soll-ist-gap-issues.yml")
        self.assertEqual(issue_sync["permissions"], {"contents": "read"})
        self.assertEqual(
            issue_sync["jobs"]["soll_ist_sync"]["permissions"],
            {"contents": "read", "issues": "write"},
        )
        self.assertEqual(issue_sync["jobs"]["run-summary"]["permissions"], {"contents": "read"})

        wiki_publish = load_workflow("publish-wiki.yml")
        self.assertEqual(wiki_publish["permissions"], {"contents": "read"})
        self.assertEqual(
            wiki_publish["jobs"]["publish-wiki"]["permissions"],
            {"contents": "write", "actions": "read"},
        )

    def test_maintenance_issue_triage_dry_run_preserves_analysis_and_scheduled_writes(self) -> None:
        workflow = load_workflow("maintenance-issues.yml")
        triggers = workflow.get(True, workflow.get("on"))
        self.assertEqual(
            [entry["cron"] for entry in triggers["schedule"]],
            ["5 4 * * 2", "5 4 * * 4"],
        )
        jobs = workflow["jobs"]
        self.assertIn("github.event.schedule == '5 4 * * 2'", jobs["gs3-gap-triage"]["if"])
        self.assertIn("github.event.schedule == '5 4 * * 2'", jobs["doxygen-header-update"]["if"])
        self.assertIn("github.event.schedule == '5 4 * * 4'", jobs["security-alert-triage"]["if"])
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("scheduled runs remain live", dry_run["description"].lower())

        mutation_guard = "github.event_name != 'workflow_dispatch' || inputs.dry_run != true"
        gs3 = jobs["gs3-gap-triage"]["steps"]
        gs3_write_steps = {
            "Upsert consolidated GS3 issue",
            "Normalize GS3 labels when open",
            "Post GS3 recovery update when clean",
            "Normalize GS3 labels on recovery",
            "Upsert scanner failure issue",
            "Normalize scanner runtime failure labels",
            "Post scanner recovery update",
        }
        for step in gs3:
            if step.get("name") in gs3_write_steps:
                with self.subTest(job="gs3", step=step["name"]):
                    self.assertIn(mutation_guard, step["if"])
        self.assertIn(
            "Preview GS3 tracker changes (manual dry-run)",
            {step.get("name") for step in gs3},
        )
        gs3_preview = next(step for step in gs3 if step.get("name") == "Preview GS3 tracker changes (manual dry-run)")
        self.assertIn("inputs.dry_run == true", gs3_preview["if"])

        security = jobs["security-alert-triage"]["steps"]
        security_write_steps = {
            "Open/update SLA issue for high/critical alerts",
            "Normalize security label group",
            "Post security recovery update",
            "Normalize security labels on recovery",
        }
        for step in security:
            if step.get("name") in security_write_steps:
                with self.subTest(job="security", step=step["name"]):
                    self.assertIn(mutation_guard, step["if"])
                    if "recovery" in step["name"].lower():
                        self.assertIn("steps.query.outcome == 'success'", step["if"])
        query = next(step for step in security if step.get("name") == "Query code scanning alerts for SLA breaches")
        self.assertEqual(query["env"]["SLA_DAYS"], "${{ env.SLA_DAYS }}")
        self.assertIn("process.env.SLA_DAYS", query["with"]["script"])
        self.assertNotIn("${{ inputs.sla_days", query["with"]["script"])
        self.assertIn("Job summary", {step.get("name") for step in security})

        doxygen = jobs["doxygen-header-update"]["steps"]
        for name in ("Configure git for PR commit", "Create and push PR branch"):
            step = next(step for step in doxygen if step.get("name") == name)
            with self.subTest(job="doxygen", step=name):
                self.assertIn(mutation_guard, step["if"])
        preview = next(step for step in doxygen if step.get("name") == "Preview Doxygen PR publication (manual dry-run)")
        self.assertIn("inputs.dry_run == true", preview["if"])
        self.assertIn("No branch was pushed", preview["run"])
        pr_step = next(step for step in doxygen if step.get("name") == "Open or update Doxygen pull request")
        self.assertEqual(pr_step["uses"], "./.github/actions/status-flags-and-issues")
        self.assertEqual(pr_step["with"]["operation"], "upsert_pr")
        self.assertEqual(pr_step["with"]["pr-draft"], "true")
        self.assertIn(mutation_guard, pr_step["if"])
        checkout = next(step for step in doxygen if step.get("name") == "Checkout repository")
        self.assertIn("persist-credentials", checkout["with"])

    def test_maintenance_docs_dry_run_preserves_checks_and_suppresses_mutations(self) -> None:
        workflow = load_workflow("maintenance-docs.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("scheduled and push runs remain live", dry_run["description"].lower())
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        mutation_guard = "github.event_name != 'workflow_dispatch' || inputs.dry_run != true"
        issue_action = "./.github/actions/status-flags-and-issues"
        issue_steps = [
            (job_name, step)
            for job_name, job in workflow["jobs"].items()
            for step in job.get("steps", [])
            if step.get("uses") == issue_action
        ]
        self.assertGreaterEqual(len(issue_steps), 10)
        for job_name, step in issue_steps:
            with self.subTest(job=job_name, step=step.get("name")):
                self.assertIn(mutation_guard, step["if"])

        jobs = workflow["jobs"]
        for job_name in ("ai-context-sync", "developer-llm-wiki"):
            run = next(step for step in jobs[job_name]["steps"] if step.get("name") in (
                "Run AI context lint",
                "Run developer LLM wiki sync/check",
            ))["run"]
            with self.subTest(job=job_name):
                self.assertIn("inputs.dry_run", run)
                self.assertIn("--apply-updates", run)

        commit_job = jobs["code-maturity-commit"]
        self.assertIn("inputs.dry_run != true", commit_job["if"])

        seed_job = jobs["docs-audit-issue-seed"]
        seed = next(step for step in seed_job["steps"] if step.get("name") == "Validate: Seed docs-audit issues")
        self.assertIn('inputs.dry_run', seed["run"])
        self.assertIn("--create", seed["run"])
        self.assertIn("GITHUB_STEP_SUMMARY", seed["run"])

        module_seed = next(
            step for step in jobs["roadmap-status-drift"]["steps"]
            if step.get("name") == "Validate: Create module-wise roadmap drift issues"
        )
        self.assertIn("--dry-run", module_seed["run"])

        doxygen_job = jobs["doxygen-api-extraction"]
        commit = next(step for step in doxygen_job["steps"] if step.get("name") == "Commit API reference artifacts")
        self.assertIn(mutation_guard, commit["if"])
        self.assertIn("Manual dry-run", next(step for step in doxygen_job["steps"] if step.get("name") == "Write job summary")["run"])
        self.assertIn("persist-credentials", next(step for step in doxygen_job["steps"] if step.get("name") == "Checkout repository")["with"])

    def test_maintenance_docs_splits_daily_light_and_weekly_heavy_lanes(self) -> None:
        workflow = load_workflow("maintenance-docs.yml")
        triggers = workflow.get(True, workflow.get("on"))
        self.assertIn(
            ".github/actions/setup-ci-python/action.yml",
            triggers["push"]["paths"],
        )
        crons = {entry["cron"] for entry in triggers["schedule"]}
        self.assertEqual(crons, {"5 7 * * *", "10 5 * * 1"})

        jobs = workflow["jobs"]
        self.assertEqual(
            {name for name, job in jobs.items() if "if" not in job},
            {"ai-context-sync", "ai-working-hygiene"},
        )

        weekly_gate = (
            "github.event_name != 'schedule' || "
            "github.event.schedule == '10 5 * * 1'"
        )
        for job_name in (
            "developer-llm-wiki",
            "code-maturity",
            "code-maturity-commit",
            "docs-orphan-check",
            "root-docs-hygiene",
            "src-docs-alignment",
            "doxygen-api-extraction",
        ):
            with self.subTest(job=job_name):
                self.assertIn(weekly_gate, jobs[job_name]["if"])

        self.assertEqual(
            jobs["docs-audit-issue-seed"]["if"],
            "github.event_name == 'workflow_dispatch' && inputs.seed_docs_audit_issues == true",
        )
        for job_name in ("roadmap-status-drift", "docs-reconciliation"):
            self.assertEqual(
                jobs[job_name]["if"],
                "github.event_name == 'workflow_dispatch' || github.event.schedule == '10 5 * * 1'",
            )

    def test_maintenance_docs_reuses_local_setup_ci_python_action(self) -> None:
        workflow_text = (
            WORKFLOWS / "maintenance-docs.yml"
        ).read_text(encoding="utf-8")
        self.assertNotIn("uses: actions/setup-python@", workflow_text)

        action_path = ROOT / ".github" / "actions" / "setup-ci-python" / "action.yml"
        action = yaml.safe_load(action_path.read_text(encoding="utf-8"))
        self.assertEqual(action["runs"]["using"], "composite")
        self.assertTrue(action["inputs"]["python-version"]["required"])
        self.assertEqual(len(action["runs"]["steps"]), 1)
        setup_step = action["runs"]["steps"][0]
        self.assertEqual(
            setup_step["uses"],
            "actions/setup-python@e797f83bcb11b83ae66e0230d6156d7c80228e7c",
        )
        self.assertEqual(
            setup_step["with"]["python-version"],
            "${{ inputs.python-version }}",
        )

        local_setup_steps = [
            step
            for job in load_workflow("maintenance-docs.yml")["jobs"].values()
            for step in job.get("steps", [])
            if step.get("uses") == "./.github/actions/setup-ci-python"
        ]
        self.assertEqual(len(local_setup_steps), 12)
        for step in local_setup_steps:
            self.assertEqual(step["with"]["python-version"], "3.11")

    def test_maintenance_docs_tracker_mutations_require_successful_scan_outputs(self) -> None:
        jobs = load_workflow("maintenance-docs.yml")["jobs"]
        expected_output_guards = {
            ("developer-llm-wiki", "Open tracker issue for wiki drift findings"): (
                "steps.wiki_drift.outputs.findings_count != ''",
            ),
            ("docs-orphan-check", "Open tracker issue for orphan findings"): (
                "steps.orphan_scan.outputs.orphan_module_dirs != ''",
                "steps.orphan_scan.outputs.broken_primary_references != ''",
            ),
            ("docs-orphan-check", "Validate: Mark orphan tracker issue resolved when clean"): (
                "steps.orphan_scan.outputs.orphan_module_dirs != ''",
                "steps.orphan_scan.outputs.broken_primary_references != ''",
            ),
            ("root-docs-hygiene", "Open tracker issue for hygiene findings"): (
                "steps.root_hygiene.outputs.findings != ''",
            ),
            ("src-docs-alignment", "Validate: Build module finding comment payload"): (
                "steps.align_scan.outputs.undocumented_modules != ''",
            ),
            ("src-docs-alignment", "Open tracker issue for alignment findings"): (
                "steps.align_scan.outputs.undocumented_modules != ''",
            ),
            ("src-docs-alignment", "Validate: Comment module findings on existing alignment issue"): (
                "steps.align_scan.outputs.undocumented_modules != ''",
                "steps.align_tracker.outputs.issue-number != ''",
            ),
            ("src-docs-alignment", "Validate: Mark src/include alignment tracker issue resolved when clean"): (
                "steps.align_scan.outputs.undocumented_modules != ''",
            ),
            ("roadmap-status-drift", "Open tracker issue for ROADMAP drift"): (
                "steps.roadmap_drift.outputs.suspected_items != ''",
            ),
            ("docs-reconciliation", "Validate: Open tracker issue for reconciliation findings"): (
                "steps.reconcile.outputs.out_json != ''",
                "steps.reconcile.outputs.attention_count != ''",
            ),
            ("docs-reconciliation", "Validate: Mark reconciliation tracker issue resolved when clean"): (
                "steps.reconcile.outputs.out_json != ''",
                "steps.reconcile.outputs.attention_count != ''",
            ),
            ("ai-working-hygiene", "Open tracker issue for ai_working stale + ai_context orphan findings"): (
                "steps.hygiene.outputs.stale_count != ''",
                "steps.hygiene.outputs.orphan_ctx_count != ''",
            ),
        }
        for (job_name, step_name), expected_guards in expected_output_guards.items():
            step = next(
                item for item in jobs[job_name]["steps"]
                if item.get("name") == step_name
            )
            with self.subTest(job=job_name, step=step_name):
                for guard in expected_guards:
                    self.assertIn(guard, step["if"])

        reconciliation = next(
            step for step in jobs["docs-reconciliation"]["steps"]
            if step.get("name") == "Validate: Run issue/PR/docs reconciliation"
        )
        self.assertIn("set -o pipefail", reconciliation["run"])

    def test_nightly_coverage_manual_dry_run_preserves_validation_and_suppresses_baseline_push(self) -> None:
        workflow = load_workflow("coverage-report-nightly.yml")
        triggers = workflow.get(True, workflow.get("on"))
        dispatch_inputs = triggers["workflow_dispatch"]["inputs"]
        dry_run = dispatch_inputs["dry_run"]
        self.assertEqual(dry_run["type"], "boolean")
        self.assertIs(dry_run["default"], True)
        self.assertIn("scheduled runs remain live", dry_run["description"])
        self.assertEqual(workflow["permissions"], {"contents": "read"})

        job = workflow["jobs"]["coverage-collection"]
        self.assertEqual(job["permissions"], {"contents": "write"})
        steps = job["steps"]
        baseline_update = next(step for step in steps if step.get("name") == "Update baseline on develop")
        self.assertIn("github.event_name == 'schedule'", baseline_update["if"])
        self.assertIn("github.event.inputs.generate_baseline == 'true'", baseline_update["if"])
        self.assertIn("github.event.inputs.dry_run != 'true'", baseline_update["if"])
        self.assertIn("steps.focused_tests.outcome == 'success'", baseline_update["if"])
        self.assertIn("steps.critical_tests.outcome == 'success'", baseline_update["if"])
        self.assertIn("git push", baseline_update["run"])
        test_failure_gate = next(step for step in steps if step.get("name") == "Fail workflow when required tests fail")
        self.assertIn("steps.focused_tests.outcome == 'failure'", test_failure_gate["if"])
        self.assertIn("steps.critical_tests.outcome == 'failure'", test_failure_gate["if"])
        self.assertIn("exit 1", test_failure_gate["run"])

        for step_name in ("CMake configure (with coverage enabled)", "Build (with coverage)",
                          "Run focused tests (Tier A priority)", "Run release-critical tests (Tier A subset)"):
            step = next(step for step in steps if step.get("name") == step_name)
            with self.subTest(step=step_name):
                self.assertNotIn("dry_run", step.get("if", ""))

        artifact_upload = next(step for step in steps if step.get("name") == "Upload coverage artifacts")
        self.assertNotIn("dry_run", artifact_upload.get("if", ""))
        summary = next(step for step in steps if step.get("name") == "Workflow summary")
        self.assertEqual(summary["if"], "always()")
        self.assertIn("no commit or push was performed", summary["run"])
        self.assertIn("BASELINE_UPDATE_OUTCOME", summary["env"])

    def test_benchmark_workflow_block_limits_manual_and_workflow_write_scopes(self) -> None:
        performance = load_workflow("benchmark-performance-gate.yml")
        performance_triggers = performance.get(True, performance.get("on"))
        dispatch_inputs = performance_triggers["workflow_dispatch"]["inputs"]
        self.assertEqual(dispatch_inputs["dry_run"]["type"], "boolean")
        self.assertIs(dispatch_inputs["dry_run"]["default"], True)
        self.assertIs(dispatch_inputs["force_create_issue"]["default"], False)
        self.assertEqual(performance["permissions"], {"contents": "read"})

        report = performance["jobs"]["report"]
        self.assertEqual(report["permissions"], {"contents": "read", "issues": "write"})
        steps = report["steps"]
        upsert = next(step for step in steps if step.get("name") == "Upsert benchmark results tracker issue")
        comment = next(step for step in steps if step.get("name") == "Post full comparison report as issue comment")
        for step in (upsert, comment):
            with self.subTest(step=step["name"]):
                condition = step["if"]
                guarded = (
                    "!(github.event_name == 'workflow_dispatch' && inputs.dry_run == true)" in condition
                    or "github.event_name != 'workflow_dispatch' || inputs.dry_run != true" in condition
                )
                self.assertTrue(guarded, condition)
        mode_summary = next(step for step in steps if step.get("name") == "Summarize tracker write mode")
        self.assertEqual(mode_summary["if"], "always()")
        self.assertIn("Manual dry run", mode_summary["run"])
        self.assertIn("suppressed", mode_summary["run"])
        self.assertIn("comparison, report generation, and artifact uploads still run", mode_summary["run"])
        for name in ("Verify artifact presence", "Compare results against PERFORMANCE_EXPECTATIONS.md",
                     "Upload comparison report artifact"):
            self.assertTrue(any(step.get("name") == name for step in steps), name)

        benchmarks = load_workflow("build-benchmarks.yml")
        self.assertEqual(benchmarks["permissions"], {"contents": "read"})
        self.assertNotIn("git push", (WORKFLOWS / "build-benchmarks.yml").read_text(encoding="utf-8"))
        preflight = benchmarks["jobs"]["preflight-build-status"]
        self.assertEqual(preflight["permissions"], {"contents": "read", "issues": "write"})
        bootstrap = next(step for step in preflight["steps"] if step.get("name") == "Bootstrap build tracker issue (schedule gate)")
        self.assertEqual(bootstrap["if"], "github.event_name == 'schedule'")

        for job_name in (
            "wave-a-flow-benchmark-gates",
            "nightly-benchmark-sweep",
            "gpu-bench-cpu-fallback",
        ):
            dependency_step = next(
                step for step in benchmarks["jobs"][job_name]["steps"]
                if step.get("name") == "Install build dependencies"
            )
            self.assertIn("libcpp-httplib-dev", dependency_step["run"])
        flow_deps = next(
            step for step in benchmarks["jobs"]["wave-a-flow-benchmark-gates"]["steps"]
            if step.get("name") == "Install build dependencies"
        )
        self.assertIn("libgtest-dev", flow_deps["run"])
        cpu_build = next(
            step for step in benchmarks["jobs"]["gpu-bench-cpu-fallback"]["steps"]
            if step.get("name") == "Build GPU benchmark targets (CPU fallback)"
        )
        self.assertNotIn("exit 0", cpu_build["run"])
        tests_cmake = (ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        for matrix_row in benchmarks["jobs"]["wave-a-longrun-evidence"]["strategy"]["matrix"]["include"]:
            self.assertIn(
                f"add_custom_target({matrix_row['build_target']}",
                tests_cmake,
            )

        gpu = load_workflow("build-wave-a-gpu.yml")
        self.assertEqual(gpu["permissions"], {"contents": "read"})

        transaction = load_workflow("build-wave-b-transaction.yml")
        self.assertEqual(transaction["permissions"], {"contents": "read"})
        transaction_job = transaction["jobs"]["full-transaction-test-suite"]
        self.assertEqual(transaction_job["permissions"], {"contents": "read", "pull-requests": "write"})
        pr_comment = next(step for step in transaction_job["steps"] if step.get("name") == "Post test summary to PR")
        self.assertEqual(pr_comment["if"], "always() && github.event_name == 'pull_request'")

    def test_manual_boolean_toggles_have_explicit_types_and_preserved_defaults(self) -> None:
        expected = {
            "build-wave-a-gpu.yml": ("run_representative_hardware", False),
            "coverage-report-nightly.yml": ("generate_baseline", False),
            "nightly-governance-audit.yml": ("include_pr_validation", True),
        }
        for workflow_name, (input_name, default) in expected.items():
            with self.subTest(workflow=workflow_name, input=input_name):
                workflow = load_workflow(workflow_name)
                triggers = workflow.get(True, workflow.get("on"))
                input_spec = triggers["workflow_dispatch"]["inputs"][input_name]
                self.assertEqual(input_spec["type"], "boolean")
                self.assertIs(input_spec["default"], default)

        coverage = load_workflow("coverage-report-nightly.yml")
        update = next(
            step for step in coverage["jobs"]["coverage-collection"]["steps"]
            if step.get("name") == "Update baseline on develop"
        )
        self.assertIn("github.event_name == 'schedule'", update["if"])
        self.assertIn("github.event.inputs.generate_baseline == 'true'", update["if"])

    def test_manual_parameter_inputs_have_explicit_types_and_supported_choices(self) -> None:
        expected = {
            "build-benchmarks.yml": {
                "backend_filter": ("choice", ["all", "cuda", "hip", "vulkan"]),
                "benchmark_filter": ("string", None),
            },
            "build-content-regression.yml": {
                "soak_duration_multiplier": ("number", None),
            },
            "build-wave-a-gpu.yml": {
                "phase": ("choice", ["all", "baseline", "fallback", "memory", "determinism"]),
                "parallel_jobs": ("number", None),
                "representative_cuda_arch": ("string", None),
            },
            "compliance-governance-gates.yml": {"rc_tag": ("string", None)},
            "compliance-supply-chain.yml": {"evidence_window_days": ("number", None)},
            "ga-promotion-signoff.yml": {
                "payload_path": ("string", None),
                "ref": ("string", None),
                "signed_at": ("string", None),
            },
            "maintenance-soll-ist-gap-issues.yml": {"source_gap_glob": ("string", None)},
            "release-evidence-chain.yml": {
                "event_type": ("string", None),
                "commit_sha": ("string", None),
                "tag": ("string", None),
                "version": ("string", None),
                "artifact_digest_sha256": ("string", None),
                "sbom_digest_sha256": ("string", None),
                "approver_identity": ("string", None),
                "approver_role": ("string", None),
                "approval_scope": ("string", None),
                "environment": ("string", None),
                "source_workflow": ("string", None),
                "source_run_id": ("string", None),
            },
            "security-pentest-quarterly.yml": {"scope": ("choice", ["quick-scan"])},
        }

        for workflow_name, input_specs in expected.items():
            workflow = load_workflow(workflow_name)
            triggers = workflow.get(True, workflow.get("on"))
            dispatch_inputs = triggers["workflow_dispatch"]["inputs"]
            for input_name, (input_type, options) in input_specs.items():
                with self.subTest(workflow=workflow_name, input=input_name):
                    input_spec = dispatch_inputs[input_name]
                    self.assertEqual(input_spec["type"], input_type)
                    if options is not None:
                        self.assertEqual(input_spec["options"], options)

    def test_security_scanner_dry_run_defaults_and_upload_policy(self) -> None:
        dispatch_workflows = (
            "crda.yml",
            "security-codeql.yml",
            "security-consolidated.yml",
            "security-dast-zap.yml",
            "security-fortify.yml",
        )
        reusable_workflows = ("crda.yml", "security-dast-zap.yml")

        for workflow_name in dispatch_workflows:
            workflow = load_workflow(workflow_name)
            triggers = workflow.get(True, workflow.get("on"))
            dry_run = triggers["workflow_dispatch"]["inputs"]["dry_run"]
            with self.subTest(workflow=workflow_name, trigger="workflow_dispatch"):
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

        for workflow_name in reusable_workflows:
            workflow = load_workflow(workflow_name)
            triggers = workflow.get(True, workflow.get("on"))
            dry_run = triggers["workflow_call"]["inputs"]["dry_run"]
            with self.subTest(workflow=workflow_name, trigger="workflow_call"):
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)

        codeql = load_workflow("security-codeql.yml")
        self.assertIn("schedule", codeql.get(True, codeql.get("on")))
        self.assertEqual(codeql["permissions"], {"contents": "read", "actions": "read"})
        expected_upload = (
            "${{ github.event_name == 'workflow_dispatch' && inputs.dry_run == true "
            "&& 'never' || 'always' }}"
        )
        expected_database_upload = (
            "${{ github.event_name != 'workflow_dispatch' || inputs.dry_run != true }}"
        )
        manual_dry_run = (
            "always() && github.event_name == 'workflow_dispatch' && inputs.dry_run == true"
        )
        for job_name in ("analyze", "analyze-csharp", "analyze-rust"):
            with self.subTest(codeql_job=job_name):
                self.assertEqual(
                    codeql["jobs"][job_name]["permissions"]["security-events"],
                    "write",
                )
                steps = codeql["jobs"][job_name]["steps"]
                analyze = next(step for step in steps if "codeql-action/analyze@" in step.get("uses", ""))
                self.assertEqual(analyze["with"]["upload"], expected_upload)
                self.assertEqual(analyze["with"]["upload-database"], expected_database_upload)
                artifact = next(
                    step for step in steps
                    if step.get("name", "").startswith("Upload CodeQL ")
                )
                self.assertEqual(artifact["if"], manual_dry_run)
                self.assertEqual(artifact["uses"], "actions/upload-artifact@v5")
                self.assertEqual(artifact["with"]["path"], analyze["with"]["output"])
                self.assertEqual(artifact["with"]["if-no-files-found"], "warn")
                self.assertEqual(artifact["with"]["retention-days"], 30)

        consolidated = load_workflow("security-consolidated.yml")
        consolidated_triggers = consolidated.get(True, consolidated.get("on"))
        self.assertIn("schedule", consolidated_triggers)
        self.assertNotIn("pull_request", consolidated_triggers)
        for job_name, report_path, sarif_name in (
            ("trivy", "trivy-results.sarif", "Upload Trivy SARIF artifact for manual dry-run"),
            ("gitleaks", "gitleaks.sarif", "Upload Gitleaks SARIF artifact for manual dry-run"),
        ):
            with self.subTest(consolidated_job=job_name):
                job = consolidated["jobs"][job_name]
                self.assertIn("github.event_name == 'schedule'", job["if"])
                artifact = next(step for step in job["steps"] if step.get("name") == sarif_name)
                self.assertEqual(artifact["if"], manual_dry_run)
                self.assertEqual(artifact["with"]["path"], report_path)
                self.assertEqual(artifact["with"]["retention-days"], 30)
                upload = next(
                    step for step in job["steps"]
                    if "codeql-action/upload-sarif@" in step.get("uses", "")
                )
                self.assertIn("github.event_name != 'workflow_dispatch'", upload["if"])
                self.assertIn("inputs.dry_run != true", upload["if"])

        crda = load_workflow("crda.yml")
        crda_upload = next(
            step for step in crda["jobs"]["crda-scan"]["steps"]
            if "codeql-action/upload-sarif@" in step.get("uses", "")
        )
        self.assertIn("github.event_name == 'schedule'", crda_upload["if"])
        self.assertIn("github.event_name != 'pull_request'", crda_upload["if"])
        self.assertIn("github.event.pull_request.head.repo.full_name == github.repository", crda_upload["if"])
        self.assertIn("inputs.dry_run != true", crda_upload["if"])
        for condition_name, condition in (
            ("CRDA", crda_upload["if"]),
            (
                "DAST",
                next(
                    step["if"]
                    for step in load_workflow("security-dast-zap.yml")["jobs"]["zap-baseline"]["steps"]
                    if step.get("name") == "Upload ZAP Baseline SARIF to GitHub Security tab"
                ),
            ),
        ):
            for case_name, event_name, dry_run, same_repository_pr, expected in SARIF_UPLOAD_POLICY_CASES:
                with self.subTest(condition=condition_name, case=case_name):
                    self.assertEqual(
                        evaluate_sarif_upload_condition(
                            condition,
                            event_name,
                            dry_run,
                            same_repository_pr,
                        ),
                        expected,
                    )

        fortify = load_workflow("security-fortify.yml")
        self.assertIn("schedule", fortify.get(True, fortify.get("on")))
        fortify_steps = fortify["jobs"]["Fortify-AST-Scan"]["steps"]
        scanner = next(step for step in fortify_steps if "fortify/github-action@" in step.get("uses", ""))
        self.assertIn(
            "steps.fortify-provider.outputs.available == 'true'",
            scanner["if"],
        )
        self.assertIn(
            "github.event_name != 'workflow_dispatch' || inputs.dry_run != true",
            scanner["if"],
        )
        provider = next(
            step for step in fortify_steps
            if step.get("id") == "fortify-provider"
        )
        self.assertIn("FOD_TENANT", provider["env"])
        self.assertIn("SSC_TOKEN", provider["env"])
        self.assertIn("DEBRICKED_TOKEN", provider["env"])
        self.assertIn("${DEBRICKED_TOKEN:-}", provider["run"])
        self.assertFalse(any(
            "Require configured Fortify provider" in step.get("name", "")
            for step in fortify_steps
        ))
        self.assertIn(
            "available=false",
            provider["run"],
        )
        self.assertIn(
            "vendor scan is skipped",
            provider["run"],
        )
        self.assertEqual(
            {name: scanner["env"][name] for name in (
                "FOD_TENANT", "FOD_USER", "FOD_PASSWORD", "SSC_URL",
                "SSC_TOKEN", "SC_SAST_TOKEN", "DEBRICKED_TOKEN",
            )},
            {
                "FOD_TENANT": "${{ secrets.FOD_TENANT }}",
                "FOD_USER": "${{ secrets.FOD_USER }}",
                "FOD_PASSWORD": "${{ secrets.FOD_PAT }}",
                "SSC_URL": "${{ vars.SSC_URL }}",
                "SSC_TOKEN": "${{ secrets.SSC_TOKEN }}",
                "SC_SAST_TOKEN": "${{ secrets.SC_CLIENT_AUTH_TOKEN }}",
                "DEBRICKED_TOKEN": "${{ secrets.DEBRICKED_TOKEN }}",
            },
        )
        skipped = next(step for step in fortify_steps if step.get("name") == "Report intentional vendor-scan skip")
        self.assertEqual(
            skipped["if"],
            "github.event_name == 'workflow_dispatch' && inputs.dry_run == true",
        )
        self.assertIn("intentionally skipped", skipped["run"])
        self.assertIn("otherwise they skip successfully", skipped["run"])

    @unittest.skipIf(os.name == "nt", "Bash script execution is covered by Linux CI")
    def test_dast_dry_run_retains_reports_and_rejects_unsupported_modes(self) -> None:
        workflow = load_workflow("security-dast-zap.yml")
        triggers = workflow.get(True, workflow.get("on"))
        self.assertNotIn("target_url", str(triggers).lower())
        self.assertEqual(workflow["env"]["TARGET_URL"], "http://localhost:18080")
        self.assertEqual(
            triggers["workflow_dispatch"]["inputs"]["scan_mode"]["options"],
            ["baseline", "api-scan", "full-scan"],
        )
        self.assertEqual(triggers["workflow_call"]["inputs"]["scan_mode"]["default"], "baseline")

        validator = workflow["jobs"]["validate-inputs"]
        validation_step = validator["steps"][0]
        self.assertEqual(
            validation_step["env"]["SCAN_MODE"],
            "${{ github.event_name == 'schedule' && 'baseline' || inputs.scan_mode }}",
        )
        validation_script = validation_step["run"]
        self.assertIn("baseline|api-scan|full-scan", validation_script)
        self.assertIn("full-scan", validation_script)
        self.assertIn('"${EVENT_NAME}" != "workflow_dispatch"', validation_script)

        cases = (
            ("baseline", "schedule", True),
            ("api-scan", "workflow_call", True),
            ("full-scan", "workflow_dispatch", True),
            ("unsupported", "workflow_call", False),
            ("", "workflow_call", False),
            ("full-scan", "workflow_call", False),
            ("full-scan", "schedule", False),
        )
        for scan_mode, event_name, accepted in cases:
            with self.subTest(scan_mode=scan_mode, event=event_name):
                portable_script = "\n".join(
                    validation_script.splitlines()[1:]
                )
                result = subprocess.run(
                    ["bash"],
                    input=portable_script.encode("utf-8"),
                    capture_output=True,
                    env={
                        **os.environ,
                        "SCAN_MODE": scan_mode,
                        "EVENT_NAME": event_name,
                        "GITHUB_OUTPUT": os.devnull,
                    },
                )
                self.assertEqual(
                    result.returncode == 0,
                    accepted,
                    result.stderr.decode("utf-8", errors="replace"),
                )

    def test_dast_builds_reuse_one_shared_gha_cache_scope(self) -> None:
        workflow = load_workflow("security-dast-zap.yml")
        builds = []
        for job_id in ("zap-baseline", "zap-api-scan", "zap-full-scan"):
            step = next(
                step
                for step in workflow["jobs"][job_id]["steps"]
                if step.get("name") == "Build ThemisDB image (Community, CPU-only, no tests)"
            )
            builds.append(step["run"])

        for command in builds:
            self.assertIn(
                "--cache-from type=gha,scope=themisdb-dast-amd64-community",
                command,
            )
            self.assertIn(
                "--cache-to type=gha,mode=max,scope=themisdb-dast-amd64-community",
                command,
            )

        jobs = workflow["jobs"]
        for job_name, upload_name, artifact_name in (
            ("zap-baseline", "Upload ZAP Baseline SARIF to GitHub Security tab", "Upload ZAP Baseline report artifacts"),
            ("zap-api-scan", "Upload ZAP API Scan SARIF to GitHub Security tab", "Upload ZAP API Scan report artifacts"),
            ("zap-full-scan", "Upload ZAP Full Scan SARIF to GitHub Security tab", "Upload ZAP Full Scan report artifacts"),
        ):
            with self.subTest(dast_job=job_name):
                job = jobs[job_name]
                self.assertEqual(job["needs"], "validate-inputs")
                sarif_upload = next(step for step in job["steps"] if step.get("name") == upload_name)
                self.assertIn("github.event_name == 'schedule'", sarif_upload["if"])
                self.assertIn("github.event_name != 'pull_request'", sarif_upload["if"])
                self.assertIn(
                    "github.event.pull_request.head.repo.full_name == github.repository",
                    sarif_upload["if"],
                )
                self.assertIn("inputs.dry_run != true", sarif_upload["if"])
                artifact = next(step for step in job["steps"] if step.get("name") == artifact_name)
                self.assertEqual(artifact["if"], "always()")
                self.assertIn("report_sarif.json", artifact["with"]["path"])
                self.assertIn("report_json.json", artifact["with"]["path"])
                self.assertEqual(artifact["with"]["retention-days"], 90)

        for job_name, upload_name in (
            ("zap-baseline", "Upload ZAP Baseline SARIF to GitHub Security tab"),
            ("zap-api-scan", "Upload ZAP API Scan SARIF to GitHub Security tab"),
            ("zap-full-scan", "Upload ZAP Full Scan SARIF to GitHub Security tab"),
        ):
            upload_condition = next(
                step["if"] for step in jobs[job_name]["steps"]
                if step.get("name") == upload_name
            )
            for case_name, event_name, dry_run, same_repository_pr, expected in SARIF_UPLOAD_POLICY_CASES:
                with self.subTest(dast_job=job_name, case=case_name):
                    self.assertEqual(
                        evaluate_sarif_upload_condition(
                            upload_condition,
                            event_name,
                            dry_run,
                            same_repository_pr,
                        ),
                        expected,
                    )

        self.assertEqual(jobs["run-summary"]["if"], "always()")
        self.assertIn("validate-inputs", jobs["run-summary"]["needs"])


if __name__ == "__main__":
    unittest.main()
