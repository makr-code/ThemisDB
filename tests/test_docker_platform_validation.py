import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import yaml


REPO_ROOT = Path(__file__).resolve().parents[1]
VALIDATOR = REPO_ROOT / "tests" / "test_docker_runtime_package_regressions.py"
WORKFLOW = REPO_ROOT / ".github" / "workflows" / "reusable-docker-image-platform.yml"
RELEASE_WORKFLOW = REPO_ROOT / ".github" / "workflows" / "release-docker-image.yml"
NIGHTLY_WORKFLOW = REPO_ROOT / ".github" / "workflows" / "release-nightly.yml"


class DockerPlatformValidationTests(unittest.TestCase):
    def test_docker_builds_include_release_type_in_cmake_source(self) -> None:
        rules = [
            line.strip() for line in (REPO_ROOT / ".dockerignore").read_text(
                encoding="utf-8"
            ).splitlines() if line.strip() and not line.lstrip().startswith("#")
        ]
        self.assertEqual(rules[0], "*")
        self.assertIn("!RELEASE_TYPE", rules)
        self.assertNotIn("RELEASE_TYPE", rules)
        for dockerfile in ("Dockerfile", "docker/Dockerfile.unified"):
            with self.subTest(dockerfile=dockerfile):
                text = (REPO_ROOT / dockerfile).read_text(encoding="utf-8")
                build = text.split("FROM deps AS build\n", 1)[1].split("\nFROM ", 1)[0]
                copies = [
                    line.split()[1:-1] for line in build.splitlines()
                    if line.startswith("COPY ") and not line.startswith("COPY --")
                    and line.endswith(" ./")
                ]
                self.assertTrue(any("VERSION" in copy and "RELEASE_TYPE" in copy
                                    for copy in copies))
                check = 'if [ "$(cat /src/RELEASE_TYPE)" = "nightly" ]; then'
                self.assertIn(check, build)
                self.assertLess(build.index("cmake "), build.index(check))
                self.assertLess(build.index(check), build.index("cmake --build"))

    def test_docker_release_type_is_resolved_by_cmake(self) -> None:
        cases = (
            ("2.4.0", "alpha", "alpha", True),
            ("2.4.0", "nightly", "nightly", True),
            ("2.4.0", "stable", "stable", True),
            ("2.4.0-alpha", "stable", "alpha", True),
            ("2.4.0-alpha", "nightly", "alpha", False),
        )
        for version, channel, expected, passes in cases:
            with self.subTest(version=version, channel=channel), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                (root / "RELEASE_TYPE").write_text(channel + "\n", encoding="utf-8")
                (root / "VERSION").write_text(version + "\n", encoding="utf-8")
                (root / "CMakeLists.txt").write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    "project(DockerReleaseType NONE)\n"
                    f'include("{(REPO_ROOT / "cmake/Versions.cmake").as_posix()}")\n'
                    'file(WRITE "${CMAKE_BINARY_DIR}/channel" "${THEMIS_VERSION_TYPE}")\n',
                    encoding="utf-8",
                )
                result = subprocess.run(
                    ["cmake", "-S", str(root), "-B", str(root / "build")],
                    capture_output=True, text=True, timeout=30,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual((root / "build/channel").read_text(), expected)
                for dockerfile in ("Dockerfile", "docker/Dockerfile.unified"):
                    with self.subTest(dockerfile=dockerfile):
                        text = (REPO_ROOT / dockerfile).read_text(encoding="utf-8")
                        check = re.search(
                            r'if \[ "\$\(cat /src/RELEASE_TYPE\)" = "nightly" \]; then \\\n'
                            r'.*?    fi(?= &&)', text, re.DOTALL,
                        )
                        self.assertIsNotNone(check)
                        command = (check.group(0).replace("${THEMIS_BUILD_DIR}", "build")
                                   .replace("/src", str(root)))
                        verify = subprocess.run(
                            ["sh", "-eu", "-c", command],
                            capture_output=True, text=True, timeout=10,
                        )
                        self.assertEqual(verify.returncode == 0, passes, verify.stderr)
                        if not passes:
                            self.assertIn("CMake did not select the nightly", verify.stderr)

    def test_trivy_external_monitoring_is_advisory_with_scoped_gate(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        steps = workflow["jobs"]["build"]["steps"]
        scan = next(step for step in steps if step.get("name") == "Trivy vulnerability scan")
        upload = next(step for step in steps if step.get("name") == "Upload Docker vulnerability reports")
        self.assertNotIn("continue-on-error", scan)
        self.assertIn("set -euo pipefail", scan["run"])
        self.assertIn('"${SCAN[@]}" --exit-code 0', scan["run"])
        self.assertIn("--skip-files usr/local/bin/prometheus", scan["run"])
        self.assertIn("--skip-dirs usr/share/grafana", scan["run"])
        self.assertIn("--exit-code 1", scan["run"])
        self.assertEqual(scan["run"].count("--skip-files"), 1)
        self.assertEqual(scan["run"].count("--skip-dirs"), 1)
        self.assertNotIn("|| true", scan["run"])
        self.assertEqual(upload["if"], "always() && (inputs.push_to_registry || inputs.dry_run)")
        self.assertIn("trivy-full-", upload["with"]["path"])
        self.assertIn("trivy-gate-", upload["with"]["path"])
        self.assertEqual(upload["with"]["retention-days"], 30)
        self.assertLess(steps.index(scan), steps.index(upload))
        self.assertLess(steps.index(upload), next(
            index for index, step in enumerate(steps) if step.get("name") == "Write digest artifact"
        ))
        for dockerfile in (REPO_ROOT / "Dockerfile", REPO_ROOT / "docker/Dockerfile.unified"):
            text = dockerfile.read_text(encoding="utf-8")
            self.assertIn("COPY --from=prometheus-upstream /bin/prometheus /usr/local/bin/prometheus", text)
            self.assertIn("COPY --from=grafana-upstream /usr/share/grafana /usr/share/grafana", text)

    def test_trivy_reports_findings_but_fails_on_gate_and_operational_errors(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        scan = next(
            step for step in workflow["jobs"]["build"]["steps"]
            if step.get("name") == "Trivy vulnerability scan"
        )
        functions = """
docker() {
    printf '%s\\n' "$*" >> "$CALLS"
    case "$1" in
        image) return "$INSPECT_EXIT" ;;
        save) [ "$SAVE_EMPTY" = true ] || printf image > "$4" ;;
        run)
            if [[ " $* " == *" --exit-code 0 "* ]]; then
                printf 'HIGH upstream monitoring vulnerability\\n'
                return "$FULL_EXIT"
            fi
            printf 'Scoped gate report\\n'
            return "$GATE_EXIT"
            ;;
    esac
}
"""
        for full_exit, gate_exit, inspect_exit, save_empty, success, scans in (
            (0, 0, 0, False, True, 2),
            (0, 1, 0, False, False, 2),
            (0, 2, 0, False, False, 2),
            (2, 0, 0, False, False, 1),
            (0, 0, 1, False, False, 0),
            (0, 0, 0, True, False, 0),
        ):
            with self.subTest(full_exit=full_exit, gate_exit=gate_exit,
                              inspect_exit=inspect_exit, save_empty=save_empty):
                with tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    bash_env = root / "functions"
                    bash_env.write_text(functions, encoding="utf-8")
                    result = subprocess.run(
                        ["bash", "-euo", "pipefail", "-c", scan["run"]],
                        env={**os.environ, "BASH_ENV": str(bash_env), "RUNNER_TEMP": tmp,
                             "CALLS": str(root / "calls"), "IMAGE_REF": "image",
                             "PLATFORM_TAG": "linux-amd64", "FULL_EXIT": str(full_exit),
                             "GATE_EXIT": str(gate_exit), "INSPECT_EXIT": str(inspect_exit),
                             "SAVE_EMPTY": str(save_empty).lower()},
                        capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode == 0, success, result.stderr)
                    calls = (root / "calls").read_text(encoding="utf-8").splitlines()
                    runs = [call for call in calls if call.startswith("run ")]
                    self.assertEqual(len(runs), scans)
                    if scans:
                        self.assertNotIn("--skip-", runs[0])
                        self.assertIn("--exit-code 0", runs[0])
                        self.assertIn("HIGH upstream", (root / "trivy-full-linux-amd64.txt").read_text())
                    if scans == 2:
                        self.assertIn("--skip-files usr/local/bin/prometheus", runs[1])
                        self.assertIn("--skip-dirs usr/share/grafana", runs[1])
                        self.assertIn("--exit-code 1", runs[1])
                        self.assertTrue((root / "trivy-gate-linux-amd64.txt").is_file())

    def test_monitoring_gate_blocks_release_before_digest_upload(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        steps = workflow["jobs"]["build"]["steps"]
        gate = next(step for step in steps if step.get("name") == "Validate bundled monitoring")
        digest = next(step for step in steps if step.get("name") == "Write digest artifact")
        self.assertLess(steps.index(gate), steps.index(digest))
        self.assertNotIn("if", gate)
        self.assertEqual(gate["env"]["WORKFLOW_SHA"], "${{ github.sha }}")
        self.assertIn('git show "${WORKFLOW_SHA}:scripts/release/smoke-docker-monitoring.sh"', gate["run"])
        self.assertIn('bash "$VALIDATOR" "$IMAGE_ID"', gate["run"])

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            functions = root / "functions"
            functions.write_text(
                'git() { if [ "$MISSING_SCRIPT" = true ]; then return 1; fi; '
                'printf "exit %s\\n" "$VALIDATOR_EXIT"; }\n'
                'docker() { if [ "$INSPECT_OK" = true ]; then echo sha256:local; '
                'else return 1; fi; }\n',
                encoding="utf-8",
            )
            for missing, inspect_ok, validator_exit, success in (
                (False, True, 0, True),
                (True, True, 0, False),
                (False, False, 0, False),
                (False, True, 1, False),
            ):
                with self.subTest(missing=missing, inspect_ok=inspect_ok, validator_exit=validator_exit):
                    result = subprocess.run(
                        ["bash", "-euo", "pipefail", "-c", gate["run"]],
                        env={**os.environ, "BASH_ENV": str(functions), "RUNNER_TEMP": tmp,
                             "WORKFLOW_SHA": "workflow-sha", "IMAGE_REF": "image",
                             "MISSING_SCRIPT": str(missing).lower(),
                             "INSPECT_OK": str(inspect_ok).lower(),
                             "VALIDATOR_EXIT": str(validator_exit)},
                        capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode == 0, success, result.stderr)

    def test_nightly_monitoring_gate_precedes_validated_digest(self) -> None:
        workflow = yaml.safe_load(NIGHTLY_WORKFLOW.read_text(encoding="utf-8"))
        job = workflow["jobs"]["publish-docker"]
        steps = job["steps"]
        gate = next(step for step in steps if step.get("name") == "Validate bundled monitoring")
        digest = next(step for step in steps if step.get("name") == "Record validated platform digest")
        runtime = next(step for step in steps if step.get("id") == "runtime-validation")
        self.assertLess(steps.index(runtime), steps.index(gate))
        self.assertLess(steps.index(gate), steps.index(digest))
        self.assertNotIn("if", gate)
        self.assertIn('bash scripts/release/smoke-docker-monitoring.sh "$IMAGE_REF"', gate["run"])
        self.assertEqual(gate["env"]["IMAGE_REF"], "${{ steps.runtime-validation.outputs.image_ref }}")
        self.assertIn("publish-docker", workflow["jobs"]["publish-docker-manifest"]["needs"])
        self.assertEqual({lane["arch"] for lane in job["strategy"]["matrix"]["include"]}, {"amd64", "arm64"})

    def test_nightly_docker_uses_upstream_source_and_architecture_cache(self) -> None:
        workflow = yaml.safe_load(NIGHTLY_WORKFLOW.read_text(encoding="utf-8"))
        job = workflow["jobs"]["publish-docker"]
        self.assertIn("always()", job["if"])
        self.assertIn("!cancelled()", job["if"])
        self.assertIn("needs.generate-metadata.result == 'success'", job["if"])
        steps = {step["name"]: step for step in job["steps"]}
        self.assertEqual(
            steps["Checkout"]["with"]["ref"],
            "${{ github.event.workflow_run.head_sha || github.sha }}",
        )
        context = steps["Prepare Docker build context"]["run"]
        for submodule in ("whisper.cpp", "stable-diffusion.cpp", "ffmpeg", "external/GIUF"):
            self.assertIn(submodule, context)
        self.assertIn("git submodule update --init", context)
        self.assertIn("test_docker_runtime_package_regressions.py",
                      steps["Validate Docker dependency providers and runtime packages"]["run"])
        build = steps["Build staged Docker runtime candidate"]["with"]
        for cache in ("cache-from", "cache-to"):
            self.assertIn("themisdb-docker-unified-linux-${{ matrix.arch }}-tinyllama",
                          build[cache])
        manifest = workflow["jobs"]["publish-docker-manifest"]
        self.assertIn("always()", manifest["if"])
        self.assertIn("!cancelled()", manifest["if"])
        self.assertIn("needs.generate-metadata.result == 'success'", manifest["if"])
        self.assertIn("needs.publish-docker.result == 'success'", manifest["if"])
        self.assertIn("inputs.dry_run != true", manifest["if"])

    def test_release_dry_run_is_available_for_dispatch_and_workflow_calls(self) -> None:
        workflow = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))
        for trigger in ("workflow_dispatch", "workflow_call"):
            with self.subTest(trigger=trigger):
                dry_run = workflow[True][trigger]["inputs"]["dry_run"]
                self.assertEqual(dry_run["type"], "boolean")
                self.assertIs(dry_run["default"], True)
                workflow_source = workflow[True][trigger]["inputs"]["build_from_workflow_source"]
                self.assertEqual(workflow_source["type"], "boolean")
                self.assertIs(workflow_source["default"], False)

        jobs = workflow["jobs"]
        version_step = next(
            step for step in jobs["prepare-release-context"]["steps"]
            if step.get("id") == "version"
        )
        self.assertEqual(
            version_step["env"]["BUILD_FROM_WORKFLOW_SOURCE"],
            "${{ inputs.build_from_workflow_source }}",
        )
        self.assertIn("automatically enable dry-run mode", version_step["run"])
        push_policy = next(
            step for step in jobs["prepare-release-context"]["steps"]
            if step.get("id") == "push-policy"
        )
        self.assertEqual(
            push_policy["env"]["DRY_RUN"],
            "${{ inputs.dry_run }}",
        )
        self.assertEqual(
            push_policy["env"]["BUILD_FROM_WORKFLOW_SOURCE"],
            "${{ inputs.build_from_workflow_source }}",
        )
        build = jobs["build-platforms"]["with"]
        self.assertEqual(
            build["dry_run"],
            "${{ needs.prepare-release-context.outputs.dry_run == 'true' }}",
        )
        self.assertIn("inputs.dry_run != true", jobs["mark-release-pending"]["if"])
        self.assertIn("inputs.dry_run != true", jobs["finalize-release-status"]["if"])
        self.assertIn("inputs.build_from_workflow_source != true", jobs["mark-release-pending"]["if"])
        self.assertIn("inputs.build_from_workflow_source != true", jobs["finalize-release-status"]["if"])
        self.assertIn(
            "inputs.tag_name != ''",
            jobs["prepare-release-context"]["steps"][
                next(
                    index for index, step in enumerate(jobs["prepare-release-context"]["steps"])
                    if step.get("id") == "docker-source-preflight"
                )
            ]["if"],
        )

    def test_reusable_dry_run_builds_and_scans_without_registry_publication(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        inputs = workflow[True]["workflow_call"]["inputs"]
        self.assertEqual(inputs["dry_run"]["type"], "boolean")
        self.assertIs(inputs["dry_run"]["default"], True)

        steps = workflow["jobs"]["build"]["steps"]
        by_name = {step["name"]: step for step in steps}
        self.assertNotIn("Log in to Docker Hub", by_name)
        self.assertEqual(
            by_name["Log in to GitHub Container Registry (OIDC)"]["if"],
            "inputs.push_to_registry && !inputs.dry_run",
        )
        build = by_name["Build platform image once for local scan and optional registry push"]["with"]
        self.assertIn("!inputs.dry_run", build["push"])
        self.assertIn("!inputs.dry_run", build["load"])
        self.assertIn("!inputs.dry_run", build["provenance"])
        self.assertEqual(by_name["Trivy vulnerability scan"]["if"], "inputs.push_to_registry || inputs.dry_run")
        self.assertEqual(
            by_name["Validate Docker vcpkg bootstrap architecture"]["if"],
            "${{ inputs.platform == 'linux/arm64' && (inputs.push_to_registry || inputs.dry_run) }}",
        )
        self.assertIn("!inputs.dry_run", by_name["Write digest artifact"]["if"])
        self.assertIn("!inputs.dry_run", by_name["Upload platform digest"]["if"])

    def test_published_candidate_is_pulled_by_digest_before_scanning(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        steps = workflow["jobs"]["build"]["steps"]
        pull = next(step for step in steps if step.get("name") == "Pull pushed image locally for release-gate scan")
        self.assertEqual(pull["env"]["IMAGE_DIGEST"], "${{ steps.build-candidate.outputs.digest }}")
        self.assertLess(steps.index(pull), next(
            i for i, step in enumerate(steps) if step.get("name") == "Trivy vulnerability scan"
        ))
        for digest in ("sha256:published-manifest", ""):
            with self.subTest(digest=digest), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                bash_env = root / "functions"
                bash_env.write_text('docker() { printf "%s\\n" "$*" >> "$CALLS"; }\n', encoding="utf-8")
                tag = "example.invalid/themisdb:84-linux-arm64"
                result = subprocess.run(
                    ["bash", "-euo", "pipefail", "-c", pull["run"]],
                    env={**os.environ, "BASH_ENV": str(bash_env), "CALLS": str(root / "calls"),
                         "REGISTRY_TAG": tag, "IMAGE_DIGEST": digest},
                    capture_output=True, text=True,
                )
                if digest:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    calls = (root / "calls").read_text(encoding="utf-8").splitlines()
                    self.assertEqual(calls, [
                        f"pull {tag}@{digest}",
                        f"tag {tag}@{digest} {tag}",
                        f"image inspect {tag}",
                    ])
                else:
                    self.assertNotEqual(result.returncode, 0)
                    self.assertFalse((root / "calls").exists())

    def test_runtime_gate_uses_local_image_id_not_build_manifest_digest(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        step = next(
            step for step in workflow["jobs"]["build"]["steps"]
            if step.get("name") == "Validate final image runtime without build-host libraries"
        )
        self.assertNotIn("IMAGE_DIGEST", step["env"])
        for platform in ("linux-amd64", "linux-arm64"):
            for inspect_ok in (True, False):
                with self.subTest(platform=platform, inspect_ok=inspect_ok), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    bash_env = root / "functions"
                    bash_env.write_text(
                        'git() { :; }\n'
                        'docker() { printf "%s\\n" "$*" >> "$CALLS"; '
                        'if [ "$INSPECT_OK" = true ]; then echo sha256:local-image-id; '
                        'else return 1; fi; }\n'
                        'python3() { printf "%s\\n" "$*" >> "$CALLS"; }\n',
                        encoding="utf-8",
                    )
                    run = step["run"].replace("${{ steps.platform-tag.outputs.value }}", platform)
                    image = f"example.invalid/themisdb:84-{platform}"
                    result = subprocess.run(
                        ["bash", "-euo", "pipefail", "-c", run],
                        env={**os.environ, "BASH_ENV": str(bash_env), "CALLS": str(root / "calls"),
                             "INSPECT_OK": str(inspect_ok).lower(), "RUNNER_TEMP": tmp,
                             "WORKFLOW_SHA": "source-sha", "IMAGE_REF": image,
                             "IMAGE_DIGEST": "sha256:unpublished-manifest"},
                        capture_output=True, text=True,
                    )
                    calls = (root / "calls").read_text(encoding="utf-8")
                    self.assertIn(f"image inspect --format {{{{.Id}}}} {image}", calls)
                    if inspect_ok:
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertIn("--image sha256:local-image-id", calls)
                        self.assertNotIn("sha256:unpublished-manifest", calls)
                    else:
                        self.assertNotEqual(result.returncode, 0)
                        self.assertNotIn("--image", calls)

    def test_release_forwards_source_preflight_override_to_platforms(self) -> None:
        jobs = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))["jobs"]
        build = jobs["build-platforms"]
        self.assertEqual(
            build["uses"], "./.github/workflows/reusable-docker-image-platform.yml"
        )
        self.assertEqual(
            build["with"]["override_docker_source_preflight"],
            "${{ inputs.override_docker_source_preflight }}",
        )
        self.assertEqual(
            build["with"]["source_sha"],
            "${{ needs.prepare-release-context.outputs.source_sha }}",
        )

    def test_platform_source_preflight_defaults_to_enabled(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        # PyYAML's YAML 1.1 loader parses the workflow's "on" key as True.
        inputs = workflow[True]["workflow_call"]["inputs"]
        override = inputs["override_docker_source_preflight"]
        self.assertEqual(override["type"], "boolean")
        self.assertIs(override["default"], False)
        self.assertIs(override["required"], False)
        steps = workflow["jobs"]["build"]["steps"]
        validation = next(
            step for step in steps
            if step.get("name") == "Validate Docker dependency providers and runtime packages"
        )
        warning = next(
            step for step in steps
            if step.get("name") == "Report Docker source preflight override"
        )
        # Exact native boolean expressions: omitted/false validates; only true warns.
        self.assertEqual(validation["if"], "${{ !inputs.override_docker_source_preflight }}")
        self.assertEqual(warning["if"], "${{ inputs.override_docker_source_preflight }}")

    def test_source_preflight_scopes_checks_to_dependency_and_runtime_contract(self) -> None:
        release = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))
        release_step = next(
            step
            for step in release["jobs"]["prepare-release-context"]["steps"]
            if step.get("id") == "docker-source-preflight"
        )
        platform = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        platform_step = next(
            step
            for step in platform["jobs"]["build"]["steps"]
            if step.get("name") == "Validate Docker dependency providers and runtime packages"
        )

        for step in (release_step, platform_step):
            with self.subTest(step=step["name"]):
                self.assertIn(
                    "--selected-source-preflight",
                    step["run"],
                )
                self.assertNotIn(
                    "test_build_uses_validated_llama_source_at_project_root",
                    step["run"],
                )
                self.assertNotIn('python3 "$VALIDATOR" -v', step["run"])

    def test_platform_override_warning_uses_environment_for_source_and_platform(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        warning = next(
            step for step in workflow["jobs"]["build"]["steps"]
            if step.get("name") == "Report Docker source preflight override"
        )
        self.assertEqual(warning["env"], {
            "RELEASE_VERSION": "${{ inputs.version }}",
            "SOURCE_SHA": "${{ inputs.source_sha || github.sha }}",
            "PLATFORM": "${{ inputs.platform }}",
        })
        self.assertNotIn("${{", warning["run"])
        subprocess.run(["bash", "-n", "-c", warning["run"]], check=True)
        version = "v2.4.0-alpha'; $(exit 91)"
        for platform in ("linux/amd64", "linux/arm64"):
            with self.subTest(platform=platform):
                result = subprocess.run(
                    ["bash", "-euo", "pipefail", "-c", warning["run"]],
                    env={**os.environ, "RELEASE_VERSION": version,
                         "SOURCE_SHA": "old-source-sha", "PLATFORM": platform},
                    check=True, capture_output=True, text=True,
                )
                self.assertIn("::warning::", result.stdout)
                self.assertIn(version, result.stdout)
                self.assertIn("old-source-sha", result.stdout)
                self.assertIn(platform, result.stdout)
                self.assertIn("broken image", result.stdout)
                self.assertIn("selected source commit was not changed", result.stdout)

    def test_platform_override_does_not_bypass_other_guards(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        build = workflow["jobs"]["build"]
        self.assertNotIn("override_docker_source_preflight", build["if"])
        steps = build["steps"]
        for name, condition in (
            ("Validate Dockerfile model-case syntax", None),
            ("Validate Docker Python autoreconf prerequisites", None),
            (
                "Validate Docker vcpkg bootstrap architecture",
                "${{ inputs.platform == 'linux/arm64' && (inputs.push_to_registry || inputs.dry_run) }}",
            ),
            ("Enforce public edition boundary", None),
            ("Build platform image once for local scan and optional registry push", None),
            ("Trivy vulnerability scan", "inputs.push_to_registry || inputs.dry_run"),
            ("Validate final image runtime without build-host libraries", None),
        ):
            with self.subTest(step=name):
                step = next(step for step in steps if step.get("name") == name)
                self.assertEqual(step.get("if"), condition)
        override_steps = [
            step["name"] for step in steps
            if "override_docker_source_preflight" in step.get("if", "")
        ]
        self.assertEqual(override_steps, [
            "Validate Docker dependency providers and runtime packages",
            "Report Docker source preflight override",
        ])

    def test_workflow_uses_workflow_validator_without_changing_source_revision(self) -> None:
        workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
        steps = workflow["jobs"]["build"]["steps"]
        checkout = next(step for step in steps if step.get("name") == "Checkout")
        validation = next(
            step for step in steps
            if step.get("name") == "Validate Docker dependency providers and runtime packages"
        )
        self.assertEqual(checkout["with"]["ref"], "${{ inputs.source_sha || github.sha }}")
        self.assertEqual(validation["env"]["WORKFLOW_SHA"], "${{ github.sha }}")
        self.assertEqual(validation["env"]["THEMIS_SOURCE_ROOT"], "${{ github.workspace }}")
        self.assertIn('git fetch --no-tags origin "$WORKFLOW_SHA"', validation["run"])
        self.assertIn(
            'git show "${WORKFLOW_SHA}:tests/test_docker_runtime_package_regressions.py"',
            validation["run"],
        )
        self.assertIn(
            'python3 "$VALIDATOR" --selected-source-preflight -v',
            validation["run"],
        )
        subprocess.run(["bash", "-n", "-c", validation["run"]], check=True)

    def test_relocated_validator_checks_source_without_test_file(self) -> None:
        self._run_relocated_validator(invalid_runtime=False)

    def test_relocated_validator_still_rejects_invalid_source(self) -> None:
        self._run_relocated_validator(invalid_runtime=True)

    def test_relocated_validator_rejects_missing_docker_configure_preset(self) -> None:
        self._run_relocated_validator(False, invalid_preset=True)

    def test_workflow_does_not_apply_source_layout_checks_to_package_preflight(self) -> None:
        self._run_relocated_validator(False, invalid_preset=True, execute_workflow=True)

    def test_bootstrap_gate_accepts_native_bootstrap_in_older_checkout(self) -> None:
        self._run_relocated_validator(False, execute_workflow=True, bootstrap_gate=True)

    def test_bootstrap_gate_rejects_x86_binary_without_changing_source(self) -> None:
        self._run_relocated_validator(
            False, execute_workflow=True, bootstrap_gate=True, invalid_bootstrap=True,
        )

    def test_autoreconf_gate_accepts_required_packages_in_older_checkout(self) -> None:
        self._run_relocated_validator(False, execute_workflow=True, autoreconf_gate=True)

    def test_autoreconf_gate_rejects_missing_archive_without_changing_source(self) -> None:
        self._run_relocated_validator(
            False, execute_workflow=True, autoreconf_gate=True, invalid_autoreconf=True,
        )

    def test_autoreconf_gate_runs_before_buildx_without_override_condition(self) -> None:
        steps = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))["jobs"]["build"]["steps"]
        names = [step.get("name") for step in steps]
        gate = steps[names.index("Validate Docker Python autoreconf prerequisites")]
        self.assertNotIn("if", gate)
        self.assertLess(names.index(gate["name"]), names.index("Set up Docker Buildx"))
        self.assertEqual(gate["env"]["WORKFLOW_SHA"], "${{ github.sha }}")
        self.assertEqual(gate["env"]["THEMIS_SOURCE_ROOT"], "${{ github.workspace }}")

    def test_workflow_validates_older_checkout_without_validator(self) -> None:
        self._run_relocated_validator(invalid_runtime=False, execute_workflow=True)

    def test_workflow_rejects_invalid_older_checkout_without_validator(self) -> None:
        self._run_relocated_validator(invalid_runtime=True, execute_workflow=True)

    def test_release_preflight_runs_after_source_selection_before_platform_jobs(self) -> None:
        jobs = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))["jobs"]
        steps = jobs["prepare-release-context"]["steps"]
        ids = [step.get("id") for step in steps]
        self.assertLess(ids.index("version"), ids.index("docker-source-preflight"))
        self.assertLess(ids.index("docker-source-preflight"), ids.index("tags"))
        self.assertIn("prepare-release-context", jobs["build-platforms"]["needs"])
        preflight = next(step for step in steps if step.get("id") == "docker-source-preflight")
        self.assertEqual(
            preflight["if"],
            "${{ steps.version.outputs.requires_source_preflight == 'true' || steps.version.outputs.source_is_tag == 'true' || github.ref_type == 'tag' || inputs.tag_name != '' || github.event_name == 'release' || inputs.overwrite_dockerhub_image }}",
        )
        self.assertEqual(
            preflight["env"]["OVERRIDE_SOURCE_PREFLIGHT"],
            "${{ inputs.override_docker_source_preflight }}",
        )
        self.assertEqual(preflight["env"]["WORKFLOW_SHA"], "${{ github.sha }}")
        self.assertEqual(preflight["env"]["THEMIS_SOURCE_ROOT"], "${{ github.workspace }}")
        self.assertIn("TESTS=(--selected-source-preflight)", preflight["run"])
        subprocess.run(["bash", "-n", "-c", preflight["run"]], check=True)

    def test_release_preflight_ignores_newer_optional_files_in_older_source(self) -> None:
        self._run_relocated_validator(
            False,
            execute_workflow=True,
            release_preflight=True,
            omit_optional_source_features=True,
        )

    def test_release_preflight_ignores_newer_documentation_build_context_contract(
        self,
    ) -> None:
        self._run_relocated_validator(
            False,
            execute_workflow=True,
            release_preflight=True,
            legacy_documentation_build_context=True,
        )

    def test_release_source_preflight_covers_tagged_prereleases_without_publication(self) -> None:
        jobs = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))["jobs"]
        steps = jobs["prepare-release-context"]["steps"]
        preflight = next(step for step in steps if step.get("id") == "docker-source-preflight")
        warning = next(
            step for step in steps
            if step.get("name") == "Report Docker source preflight override"
        )

        for step in (preflight, warning):
            with self.subTest(step=step.get("id", step.get("name"))):
                self.assertNotIn("release_type", step["if"])
                self.assertNotIn("push_to_registry", step["if"])
                self.assertNotIn("dry_run", step["if"])
                self.assertIn("github.ref_type == 'tag'", step["if"])
                self.assertIn("inputs.tag_name != ''", step["if"])
                self.assertIn("github.event_name == 'release'", step["if"])
                self.assertIn("steps.version.outputs.source_is_tag == 'true'", step["if"])

        condition = preflight["if"].removeprefix("${{ ").removesuffix(" }}")
        condition = condition.replace("steps.version.outputs.source_is_tag", '"$SOURCE_IS_TAG"')
        condition = condition.replace("github.ref_type", '"$REF_TYPE"')
        condition = condition.replace("inputs.tag_name", '"$TAG_NAME"')
        condition = condition.replace("github.event_name", '"$EVENT_NAME"')
        condition = condition.replace("inputs.overwrite_dockerhub_image", '"$OVERWRITE" == "true"')
        for channel in ("stable", "alpha", "beta", "rc", "nightly"):
            tag = "v2.4.0" if channel == "stable" else f"v2.4.0-{channel}"
            for ref_type, tag_name, event, source_is_tag, overwrite, expected in (
                ("branch", tag, "workflow_dispatch", "false", "false", True),
                ("tag", "", "workflow_dispatch", "true", "false", True),
                ("branch", "", "release", "true", "false", True),
                ("branch", "", "workflow_dispatch", "true", "false", True),
                ("branch", "", "workflow_call", "true", "false", True),
                ("branch", "", "workflow_dispatch", "false", "true", True),
                ("branch", "", "workflow_dispatch", "false", "false", False),
                ("branch", "", "workflow_call", "false", "false", False),
            ):
                with self.subTest(channel=channel, ref_type=ref_type, tag=tag_name,
                                  event=event, source_is_tag=source_is_tag, overwrite=overwrite):
                    result = subprocess.run(
                        ["bash", "-c", f"[[ {condition} ]]"],
                        env={**os.environ, "REF_TYPE": ref_type, "TAG_NAME": tag_name,
                             "EVENT_NAME": event, "SOURCE_IS_TAG": source_is_tag, "OVERWRITE": overwrite},
                        capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode, 0 if expected else 1, result.stderr)

    def test_release_preflight_accepts_valid_tagged_source_without_validator(self) -> None:
        self._run_relocated_validator(False, execute_workflow=True, release_preflight=True)

    def test_release_preflight_rejects_obsolete_tag_without_changing_source(self) -> None:
        self._run_relocated_validator(True, execute_workflow=True, release_preflight=True)

    def test_release_override_accepts_native_bootstrap(self) -> None:
        self._run_relocated_validator(
            False, execute_workflow=True, release_preflight=True, bootstrap_gate=True,
        )

    def test_release_override_rejects_x86_bootstrap_before_platform_dispatch(self) -> None:
        self._run_relocated_validator(
            False, execute_workflow=True, release_preflight=True,
            bootstrap_gate=True, invalid_bootstrap=True,
        )

    def test_release_override_skips_only_dependency_and_runtime_checks(self) -> None:
        self._run_relocated_validator(
            True, execute_workflow=True, release_preflight=True, bootstrap_gate=True,
        )

    def test_release_override_rejects_missing_python_autoreconf_prerequisites(self) -> None:
        self._run_relocated_validator(
            False, execute_workflow=True, release_preflight=True,
            bootstrap_gate=True, invalid_autoreconf=True,
        )

    def _run_relocated_validator(
        self, invalid_runtime: bool, execute_workflow: bool = False,
        release_preflight: bool = False,
        bootstrap_gate: bool = False, invalid_bootstrap: bool = False,
        invalid_preset: bool = False,
        autoreconf_gate: bool = False, invalid_autoreconf: bool = False,
        omit_optional_source_features: bool = False,
        legacy_documentation_build_context: bool = False,
    ) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "source"
            (source / "docker").mkdir(parents=True)
            for name in ("Dockerfile.unified", "vcpkg-community.json"):
                shutil.copyfile(REPO_ROOT / "docker" / name, source / "docker" / name)
            monitoring_entrypoint = (
                REPO_ROOT / "docker" / "monitoring" / "entrypoint.sh"
            )
            relocated_entrypoint = (
                source / "docker" / "monitoring" / "entrypoint.sh"
            )
            relocated_entrypoint.parent.mkdir(parents=True)
            shutil.copy2(monitoring_entrypoint, relocated_entrypoint)
            if not omit_optional_source_features:
                shutil.copyfile(
                    REPO_ROOT / "docker" / "docker-compose.devdb-gemma4.yml",
                    source / "docker" / "docker-compose.devdb-gemma4.yml",
                )
            for name in ("Dockerfile", "docker-compose.yml"):
                shutil.copyfile(REPO_ROOT / name, source / name)
            shutil.copyfile(REPO_ROOT / ".dockerignore", source / ".dockerignore")
            shutil.copyfile(REPO_ROOT / "CMakePresets.json", source / "CMakePresets.json")
            optional_paths = (
                () if omit_optional_source_features
                else ("scripts/start-devdb-gemma4.ps1",)
            )
            for relative_path in ("cmake/Dependencies.cmake", *optional_paths):
                destination = source / relative_path
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(REPO_ROOT / relative_path, destination)
            for directory in ("docs", "ai_context"):
                (source / directory).mkdir()
                (source / directory / ".gitkeep").touch()
            if legacy_documentation_build_context:
                dockerfile = source / "docker" / "Dockerfile.unified"
                dockerfile.write_text(
                    dockerfile.read_text(encoding="utf-8").replace(
                        "COPY docs ./docs\nCOPY ai_context ./ai_context\n", ""
                    ),
                    encoding="utf-8",
                )
                dockerignore = source / ".dockerignore"
                rules = [
                    rule for rule in dockerignore.read_text(encoding="utf-8").splitlines()
                    if rule not in ("!docs/", "!docs/**", "!ai_context/", "!ai_context/**")
                ]
                dockerignore.write_text(".git\n" + "\n".join(rules) + "\n", encoding="utf-8")
            if invalid_autoreconf:
                dockerfile = source / "docker" / "Dockerfile.unified"
                dockerfile.write_text(
                    dockerfile.read_text(encoding="utf-8").replace(" autoconf-archive", ""),
                    encoding="utf-8",
                )
            if invalid_preset:
                dockerfile = source / "docker" / "Dockerfile.unified"
                dockerfile.write_text(
                    dockerfile.read_text(encoding="utf-8").replace(
                        "cmake --preset linux-release", "cmake --preset docker-release",
                    ),
                    encoding="utf-8",
                )
            manifest = source / "scripts/release/runtime-dependencies-ubuntu-24.04.txt"
            manifest.parent.mkdir(parents=True)
            shutil.copyfile(REPO_ROOT / manifest.relative_to(source), manifest)
            if invalid_bootstrap:
                dockerfile = source / "docker" / "Dockerfile.unified"
                dockerfile.write_text(
                    dockerfile.read_text(encoding="utf-8").replace(
                        "${VCPKG_ROOT}/bootstrap-vcpkg.sh -disableMetrics",
                        "install -m 0755 /tmp/vcpkg-glibc ${VCPKG_ROOT}/vcpkg",
                    ),
                    encoding="utf-8",
                )
            if invalid_runtime:
                dockerfile = source / "docker" / "Dockerfile.unified"
                dockerfile.write_text(
                    dockerfile.read_text(encoding="utf-8").replace("librocksdb8.9", "librocksdb7"),
                    encoding="utf-8",
                )
                manifest.write_text(
                    manifest.read_text(encoding="utf-8").replace("librocksdb8.9", "librocksdb7"),
                    encoding="utf-8",
                )
            validator = root / "validator.py"
            shutil.copyfile(VALIDATOR, validator)
            self.assertFalse((source / "tests").exists())
            command = [sys.executable, str(validator), "-v"]
            env = {**os.environ, "THEMIS_SOURCE_ROOT": str(source)}
            if execute_workflow:
                def git(directory: Path, *args: str) -> str:
                    return subprocess.run(
                        ["git", "-C", str(directory), *args],
                        check=True, capture_output=True, text=True,
                    ).stdout.strip()

                git(source, "init")
                git(source, "config", "user.name", "Regression Test")
                git(source, "config", "user.email", "test@example.invalid")
                git(source, "add", "Dockerfile", "docker-compose.yml", "docker",
                    "scripts", "cmake", "CMakePresets.json", ".dockerignore", "docs", "ai_context")
                git(source, "commit", "-m", "Source without validator")
                source_sha = git(source, "rev-parse", "HEAD")
                (source / "tests").mkdir()
                shutil.copyfile(VALIDATOR, source / "tests" / VALIDATOR.name)
                git(source, "add", "tests")
                git(source, "commit", "-m", "Workflow validator")
                workflow_sha = git(source, "rev-parse", "HEAD")
                if release_preflight and (invalid_runtime or invalid_bootstrap or invalid_autoreconf):
                    dockerfile = source / "docker" / "Dockerfile.unified"
                    shutil.copyfile(REPO_ROOT / "docker" / "Dockerfile.unified", dockerfile)
                    shutil.copyfile(REPO_ROOT / manifest.relative_to(source), manifest)
                    git(source, "add", "docker", "scripts")
                    git(source, "commit", "-m", "Fix Docker packages after release")
                    workflow_sha = git(source, "rev-parse", "HEAD")
                git(source, "tag", "v2.4.0-alpha", source_sha)

                checkout = root / "checkout"
                checkout.mkdir()
                git(checkout, "init")
                git(checkout, "remote", "add", "origin", str(source))
                git(checkout, "fetch", "--depth=1", "origin", source_sha)
                git(checkout, "checkout", "--detach", "FETCH_HEAD")
                self.assertFalse((checkout / "tests").exists())
                workflow = yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))
                validation = next(
                    step for step in workflow["jobs"]["build"]["steps"]
                    if step.get("name") == (
                        "Validate Docker Python autoreconf prerequisites" if autoreconf_gate
                        else "Validate Docker vcpkg bootstrap architecture" if bootstrap_gate
                        else "Validate Docker dependency providers and runtime packages"
                    )
                )
                if release_preflight:
                    release = yaml.safe_load(RELEASE_WORKFLOW.read_text(encoding="utf-8"))
                    validation = next(
                        step for step in release["jobs"]["prepare-release-context"]["steps"]
                        if step.get("id") == "docker-source-preflight"
                    )
                    git(checkout, "fetch", "origin", workflow_sha)
                    git(checkout, "fetch", "origin", "tag", "v2.4.0-alpha")
                command = ["bash", "-c", validation["run"]]
                env.update(
                    WORKFLOW_SHA=workflow_sha,
                    THEMIS_SOURCE_ROOT=str(checkout),
                    RUNNER_TEMP=str(root),
                    RELEASE_VERSION="v2.4.0-alpha",
                    SOURCE_SHA=source_sha,
                    OVERRIDE_SOURCE_PREFLIGHT="true" if bootstrap_gate else "false",
                )
            result = subprocess.run(
                command,
                cwd=checkout if execute_workflow else root,
                env=env,
                capture_output=True,
                text=True,
            )
            if execute_workflow:
                self.assertEqual(git(checkout, "rev-parse", "HEAD"), source_sha)
                self.assertFalse((checkout / "tests").exists())
                if release_preflight:
                    self.assertEqual(
                        git(checkout, "rev-parse", "v2.4.0-alpha^{commit}"), source_sha
                    )
                    self.assertFalse(list(root.glob("docker-release-source-*.py")))
            if autoreconf_gate:
                self.assertFalse(list(root.glob("docker-autoreconf-*.py")))
            if invalid_autoreconf:
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("autoconf-archive", result.stderr)
                self.assertIn("Publish a new release tag", result.stdout)
                if release_preflight:
                    self.assertIn(source_sha, result.stdout)
            elif invalid_preset:
                if execute_workflow:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertIn("OK", result.stderr)
                else:
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("Docker configure preset 'docker-release' does not exist", result.stderr)
            elif invalid_bootstrap:
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("builds vcpkg natively on ARM64", result.stderr)
                self.assertNotIn("ValueError: substring not found", result.stderr)
                if release_preflight:
                    self.assertIn(
                        "The selected Docker source must bootstrap vcpkg natively",
                        result.stderr,
                    )
                self.assertIn("Publish a new release tag", result.stderr)
                self.assertFalse(list(root.glob("docker-vcpkg-bootstrap-*.py")))
                if release_preflight:
                    self.assertIn("Publish a new release tag", result.stdout)
                    self.assertIn(source_sha, result.stdout)
                    self.assertIn("build_from_workflow_source=true", result.stdout)
            elif invalid_runtime and not (release_preflight and bootstrap_gate):
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("librocksdb7", result.stderr)
                if release_preflight:
                    self.assertIn("Publish a new release tag", result.stdout)
                    self.assertIn(source_sha, result.stdout)
            else:
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("OK", result.stderr)


if __name__ == "__main__":
    unittest.main()
