#!/usr/bin/env python3

import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(
    os.environ.get("THEMIS_SOURCE_ROOT", Path(__file__).resolve().parent.parent)
).resolve()
DOCKERFILE = REPO_ROOT / "docker" / "Dockerfile.unified"

EXPECTED_UBUNTU_2404_RUNTIME_PACKAGE_TOKENS = frozenset(
    {
        "librocksdb8.9",
        "libgrpc++1.51t64",
        "libprotobuf32t64",
        "libcurl4t64",
    }
)
LEGACY_UBUNTU_2204_RUNTIME_PACKAGE_TOKENS = frozenset(
    {
        # Exact package tokens only: the Ubuntu 24.04 Noble runtime/debug stages
        # intentionally use the distinct t64 package names instead.
        # In particular, libprotobuf32 and libprotobuf32t64 are treated as
        # different exact tokens by this regression guard.
        "librocksdb7",
        "libgrpc++1",
        "libprotobuf32",
        # Exact-token guard: keep the bare libcurl4 package token out of the
        # Noble runtime/debug stages so the Dockerfile stays pinned to the
        # explicit Ubuntu 24.04 t64 package family.
        "libcurl4",
    }
)

SELECTED_SOURCE_PREFLIGHT_TESTS = (
    "DockerRuntimePackageRegressionTests.test_vcpkg_bootstrap_supports_native_arm64",
    "DockerRuntimePackageRegressionTests.test_base_installs_python_autoreconf_prerequisites",
    "DockerRuntimePackageRegressionTests.test_docker_cmake_openssl_configuration",
    "DockerRuntimePackageRegressionTests.test_docker_cmake_curl_configuration_is_quiet",
    "DockerRuntimePackageRegressionTests.test_community_logging_dependencies_use_system_packages",
    "DockerRuntimePackageRegressionTests.test_community_manifest_includes_boost_required_by_cmake",
    "DockerRuntimePackageRegressionTests.test_community_dependency_guard_rejects_mixed_logging_providers",
    "DockerRuntimePackageRegressionTests.test_unified_llama_stage_builds_runtime_libraries_only",
    "DockerRuntimePackageRegressionTests.test_runtime_stage_uses_ubuntu_2404_runtime_packages",
    "DockerRuntimePackageRegressionTests.test_runtime_apt_refresh_recovers_and_fails_closed",
    "DockerRuntimePackageRegressionTests.test_runtime_checks_linker_and_rootless_loader_before_publishing",
    "DockerRuntimePackageRegressionTests.test_runtime_and_debug_include_modular_libraries_and_numa",
    "DockerRuntimePackageRegressionTests.test_debug_stage_uses_ubuntu_2404_runtime_packages",
    "DockerRuntimePackageRegressionTests.test_runtime_and_debug_stages_do_not_reintroduce_legacy_runtime_packages",
)


def match_stage(
    text: str, stage_name: str, base_image: str | None = None
) -> re.Match[str]:
    if base_image is None:
        image_pattern = r"\S+"
    else:
        digest_suffix = (
            r"(?:@sha256:[0-9a-f]{64})?"
            if base_image.startswith("ubuntu:")
            else ""
        )
        image_pattern = re.escape(base_image) + digest_suffix
    match = re.search(
        rf"^[ \t]*FROM[ \t]+(?:--platform=\S+[ \t]+)?{image_pattern}"
        rf"[ \t]+AS[ \t]+{re.escape(stage_name)}[ \t]*\r?\n"
        rf"(?P<body>.*?)(?=^[ \t]*FROM[ \t]+|\Z)",
        text,
        re.MULTILINE | re.DOTALL | re.IGNORECASE,
    )
    if match is None:
        raise AssertionError(f"Could not find Docker stage {stage_name!r}")
    return match


def extract_stage(text: str, stage_name: str, base_image: str | None = None) -> str:
    return match_stage(text, stage_name, base_image).group("body")


def extract_installed_packages(stage_text: str, stage_name: str) -> set[str]:
    packages: set[str] = set()
    if "xargs -r apt-get install" in stage_text:
        manifest = REPO_ROOT / "scripts/release/runtime-dependencies-ubuntu-24.04.txt"
        packages.update(manifest.read_text(encoding="utf-8").split())
    lines = stage_text.splitlines()

    for index, line in enumerate(lines):
        if "apt-get install" not in line:
            continue

        inline_tail = line.split("apt-get install", 1)[1].strip().rstrip("\\")
        for token in inline_tail.split():
            if not token.startswith("-"):
                packages.add(token)

        continuation_open = line.rstrip().endswith("\\")
        for candidate in lines[index + 1 :]:
            if not continuation_open:
                break

            stripped = candidate.strip()
            if not stripped:
                continuation_open = False
                break

            cleaned = stripped.rstrip("\\").strip()
            before_and = cleaned.split("&&", 1)[0].strip()
            if before_and:
                packages.update(token for token in before_and.split() if not token.startswith("-"))
            if "&&" in cleaned:
                break
            continuation_open = stripped.endswith("\\")

    if not packages:
        raise AssertionError(f"Docker stage {stage_name!r} did not yield any parsed apt package tokens")
    return packages


class DockerRuntimePackageRegressionTests(unittest.TestCase):
    @staticmethod
    def _dockerfile_text() -> str:
        return DOCKERFILE.read_text(encoding="utf-8")

    def test_extract_stage_accepts_pinned_ubuntu_releases(self) -> None:
        digest = "a" * 64
        dockerfile = (
            f"FROM ubuntu:26.04@sha256:{digest} AS runtime\nRUN true\n"
            f"FROM ubuntu:24.04@sha256:{digest} AS debug\nRUN false\n"
            f"from ghcr.io/example/base@sha256:{digest} as tools\nRUN test -n \"$PWD\"\n"
        )

        self.assertEqual(extract_stage(dockerfile, "runtime"), "RUN true\n")
        self.assertEqual(extract_stage(dockerfile, "debug"), "RUN false\n")
        self.assertEqual(extract_stage(dockerfile, "tools"), 'RUN test -n "$PWD"\n')

    def test_extract_stage_accepts_non_ubuntu_bases(self) -> None:
        dockerfile = (
            "FROM --platform=$BUILDPLATFORM ghcr.io/themisdb/runtime-base:latest AS runtime\n"
            "RUN true\n"
        )

        self.assertEqual(extract_stage(dockerfile, "runtime"), "RUN true\n")

    def test_root_build_does_not_require_untracked_internal_directory(self) -> None:
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        build = extract_stage(root, "build", base_image="deps")
        self.assertNotRegex(build, r"(?m)^COPY\s+internal(?:/|\s)")

    def test_mcp_build_argument_is_enabled_and_forwarded(self) -> None:
        unified = extract_stage(self._dockerfile_text(), "build", base_image="deps")
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        with self.subTest(dockerfile="Dockerfile.unified"):
            self.assertRegex(unified, r"(?m)^ARG ENABLE_MCP=ON$")
            self.assertIn('-DTHEMIS_ENABLE_MCP="${ENABLE_MCP}"', unified)
        with self.subTest(dockerfile="Dockerfile"):
            self.assertRegex(root, r"(?m)^ARG ENABLE_MCP=ON$")
            build = extract_stage(root, "build", base_image="deps")
            self.assertRegex(build, r"(?m)^ARG ENABLE_MCP$")
            self.assertIn("-DTHEMIS_ENABLE_MCP=${ENABLE_MCP}", build)

    def test_root_build_persists_sccache_by_target_architecture(self) -> None:
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        build = extract_stage(root, "build", base_image="deps")
        self.assertIn(
            "--mount=type=cache,id=themis-sccache-${TARGETARCH},"
            "target=/root/.cache/themisdb/sccache,sharing=locked",
            build,
        )

    def test_root_build_uses_validated_llama_submodule(self) -> None:
        dockerfile = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        dependencies = (REPO_ROOT / "cmake" / "Dependencies.cmake").read_text(
            encoding="utf-8"
        )
        rules = (REPO_ROOT / ".dockerignore").read_text(encoding="utf-8").splitlines()
        build = extract_stage(dockerfile, "build", base_image="deps")
        self.assertIn("COPY . ./", build)
        self.assertIn("!llama.cpp/", rules)
        self.assertIn("!llama.cpp/**", rules)
        self.assertIn(
            'themis_validate_llama_submodule("${PROJECT_SOURCE_DIR}/llama.cpp"',
            dependencies,
        )
        self.assertIn('add_subdirectory("${PROJECT_SOURCE_DIR}/llama.cpp"', dependencies)

    def test_unified_llama_stage_builds_runtime_libraries_only(self) -> None:
        llama = extract_stage(self._dockerfile_text(), "llama", base_image="base")
        self.assertEqual(llama.count("-DBUILD_SHARED_LIBS=ON"), 1)
        for option in (
            "LLAMA_BUILD_APP",
            "LLAMA_BUILD_TOOLS",
            "LLAMA_BUILD_COMMON",
            "LLAMA_BUILD_SERVER",
            "LLAMA_BUILD_EXAMPLES",
            "LLAMA_BUILD_TESTS",
        ):
            with self.subTest(option=option):
                self.assertIn(f"-D{option}=OFF", llama)
                self.assertEqual(llama.count(f"-D{option}=OFF"), 1)
        self.assertEqual(llama.count("-DBUILD_SHARED_LIBS=ON"), 1)
        self.assertNotIn("-DLLAMA_BUILD_SHARED_LIB=", llama)
        self.assertIn(
            'ninja -C build -j"${CMAKE_BUILD_PARALLEL_LEVEL:-4}" llama',
            llama,
        )

    def test_selected_source_preflight_references_existing_tests(self) -> None:
        for test_name in SELECTED_SOURCE_PREFLIGHT_TESTS:
            class_name, method_name = test_name.split(".", 1)
            with self.subTest(test_name=test_name):
                self.assertEqual(class_name, self.__class__.__name__)
                self.assertTrue(hasattr(self.__class__, method_name))

    def test_selected_source_preflight_excludes_fixture_mutation_tests(self) -> None:
        self.assertNotIn(
            "DockerRuntimePackageRegressionTests."
            "test_selected_source_preflight_rejects_missing_runtime_dependencies",
            SELECTED_SOURCE_PREFLIGHT_TESTS,
        )

    def test_root_runtime_includes_built_llm_shared_libraries(self) -> None:
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        build = extract_stage(root, "build", base_image="deps")
        runtime = extract_stage(root, "runtime")
        self.assertIn('if [ "${ENABLE_LLM}" = "ON" ]', build)
        self.assertIn("find /src/build", build)
        self.assertIn("-name 'libllama.so*'", build)
        self.assertIn("-name 'libggml*.so*'", build)
        self.assertIn("-exec cp -a -t /src/runtime-llm-libs -- {} +", build)
        self.assertIn("COPY --from=build /src/runtime-llm-libs/ /opt/themis/lib/", runtime)

    def test_ubuntu_stages_are_pinned_to_2404(self) -> None:
        for dockerfile in (REPO_ROOT / "Dockerfile", REPO_ROOT / "docker" / "Dockerfile.unified"):
            with self.subTest(dockerfile=dockerfile.name):
                images = re.findall(
                    r"^FROM[ \t]+(ubuntu:\S+)[ \t]+AS[ \t]+\S+[ \t]*$",
                    dockerfile.read_text(encoding="utf-8"),
                    re.MULTILINE,
                )
                self.assertTrue(images, "Expected at least one Ubuntu Docker stage")
                self.assertTrue(
                    all(
                        re.fullmatch(r"ubuntu:24\.04@sha256:[0-9a-f]{64}", image)
                        for image in images
                    ),
                    f"Ubuntu Docker stages must stay on pinned 24.04 images: {images}",
                )

    def test_root_runtime_data_directory_owned_by_runtime_user(self) -> None:
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        runtime = extract_stage(root, "runtime", base_image="ubuntu:24.04")
        self.assertIn("mkdir -p /data/runtime /data/logs /data/db /data/provenance", runtime)
        self.assertIn("chown -R themis:themis /data", runtime)
        self.assertLess(runtime.index("chown -R themis:themis /data"), runtime.index("USER themis"))

    def test_mcp_runtime_contains_stdio_adapter_when_enabled(self) -> None:
        root = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        for dockerfile, text, destination in (
            ("Dockerfile", root, "/opt/themis/bin/themisdb-devdb-mcp.py"),
            ("Dockerfile.unified", self._dockerfile_text(), "/app/bin/themisdb-devdb-mcp.py"),
        ):
            with self.subTest(dockerfile=dockerfile):
                runtime = extract_stage(text, "runtime")
                self.assertIn("apt-get install -y --no-install-recommends python3", runtime)
                self.assertIn(f"COPY tools/themisdb-devdb-mcp/themisdb_devdb_mcp.py {destination}", runtime)
                self.assertIn('if [ "${ENABLE_MCP}" != "ON" ]', runtime)
                self.assertIn(f"rm {destination}", runtime)
                self.assertIn('!= "MINIMAL"', runtime)

    def test_gemma4_devdb_isolated_and_uses_read_only_local_model(self) -> None:
        compose = (REPO_ROOT / "docker" / "docker-compose.devdb-gemma4.yml").read_text(
            encoding="utf-8"
        )
        self.assertIn("container_name: themisdb-devdb-gemma4", compose)
        self.assertIn("THEMIS_LLM_DEFAULT_MODEL_PATH: /models/gemma4.gguf", compose)
        self.assertIn("- devdb-gemma4-models:/models:ro", compose)
        self.assertIn("external: true", compose)
        self.assertIn("name: ${THEMIS_DEVDB_GEMMA4_MODEL_VOLUME:-themisdb-devdb-gemma4-models}", compose)
        self.assertIn("name: themisdb-devdb-gemma4-data", compose)
        self.assertIn("127.0.0.1:${THEMIS_DEVDB_GEMMA4_HTTP_PORT:-28083}", compose)
        self.assertNotIn("devdb-llm-models", compose)

    def test_gemma4_launcher_validates_local_gguf_without_downloading(self) -> None:
        launcher_path = REPO_ROOT / "scripts" / "start-devdb-gemma4.ps1"
        if not launcher_path.is_file():
            self.skipTest(
                "Optional Gemma 4 development launcher is absent from the selected release source"
            )
        launcher = launcher_path.read_text(encoding="utf-8")
        self.assertIn("ollama show --modelfile $ModelTag", launcher)
        self.assertIn('$header -ne "GGUF"', launcher)
        self.assertIn("docker cp", launcher)
        self.assertIn("sha256sum /models/gemma4.gguf", launcher)
        self.assertIn("THEMIS_DEVDB_GEMMA4_MODEL_VOLUME", launcher)
        self.assertNotIn("ollama pull", launcher)

    def test_gemma4_launcher_check_accepts_older_release_source(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            result = subprocess.run(
                [
                    sys.executable,
                    str(Path(__file__).resolve()),
                    "DockerRuntimePackageRegressionTests."
                    "test_gemma4_launcher_validates_local_gguf_without_downloading",
                ],
                env={**os.environ, "THEMIS_SOURCE_ROOT": temporary},
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("skipped", result.stderr.lower())

    def test_documentation_payload_sources_are_in_build_context(self) -> None:
        rules = [
            line.strip()
            for line in (REPO_ROOT / ".dockerignore").read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.lstrip().startswith("#")
        ]
        self.assertEqual(rules[0], "*", "Keep the build context deny-by-default")
        build = extract_stage(self._dockerfile_text(), "build", base_image="deps")
        for directory in ("docs", "ai_context"):
            with self.subTest(directory=directory):
                self.assertTrue((REPO_ROOT / directory).is_dir())
                self.assertIn(f"COPY {directory} ./{directory}", build)
                self.assertIn(f"!{directory}/", rules)
                self.assertIn(f"!{directory}/**", rules)
                self.assertNotIn(f"{directory}/", rules)
                self.assertNotIn(f"{directory}/**", rules)

    def test_build_configure_preset_exists(self) -> None:
        build = extract_stage(self._dockerfile_text(), "build", base_image="deps")
        invocations = re.findall(r"\bcmake --preset ([\w-]+)", build)
        self.assertTrue(invocations, "Docker build must use a configure preset")
        presets = json.loads(
            (REPO_ROOT / "CMakePresets.json").read_text(encoding="utf-8")
        )["configurePresets"]
        available = {preset["name"] for preset in presets if not preset.get("hidden", False)}
        for name in invocations:
            with self.subTest(preset=name):
                self.assertIn(
                    name, available,
                    f"Docker configure preset {name!r} does not exist in the selected source. "
                    "Build a source revision containing the canonical Linux preset migration.",
                )

    def test_build_uses_validated_llama_source_at_project_root(self) -> None:
        text = self._dockerfile_text()
        llama = extract_stage(text, "llama", base_image="base")
        build = extract_stage(text, "build", base_image="deps")
        self.assertIn("cp -a /tmp/build-context/llama.cpp/. /opt/llama.cpp/", llama)
        self.assertIn("test -f /opt/llama.cpp/CMakeLists.txt", llama)
        self.assertIn("LLAMA_THEMIS_TRAINABLE_LORA", llama)
        self.assertIn("exit 1", llama)
        copies = re.findall(r"^COPY\s+--from=llama\s+(\S+)\s+(\S+)\s*$",
                            build, re.MULTILINE)
        self.assertIn(("/opt/llama.cpp", "/src/llama.cpp"), copies)
        self.assertEqual(
            sum(destination.rstrip("/") == "/src/llama.cpp"
                for _, destination in copies), 1
        )
        self.assertLess(
            build.index("COPY --from=llama /opt/llama.cpp /src/llama.cpp"),
            build.index("cmake --preset"),
        )

    def test_llama_stage_builds_only_required_libraries(self) -> None:
        llama = extract_stage(self._dockerfile_text(), "llama", base_image="base")
        self.assertIn("-DBUILD_SHARED_LIBS=ON", llama)
        self.assertIn(
            'ninja -C build -j"${CMAKE_BUILD_PARALLEL_LEVEL:-4}" llama',
            llama,
        )
        for option in ("TESTS", "COMMON", "TOOLS", "EXAMPLES", "SERVER", "APP"):
            with self.subTest(option=option):
                self.assertIn(f"-DLLAMA_BUILD_{option}=OFF", llama)
        self.assertIn(
            'ninja -C build -j"${CMAKE_BUILD_PARALLEL_LEVEL:-4}" llama',
            llama,
        )

    def test_selected_source_preflight_rejects_wrong_llama_destination(self) -> None:
        dockerfile = self._dockerfile_text()
        expected = "COPY --from=llama /opt/llama.cpp /src/llama.cpp"
        self.assertEqual(dockerfile.count(expected), 1)
        for wrong_destination in (False, True):
            with self.subTest(wrong_destination=wrong_destination), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                (root / "docker").mkdir()
                selected = dockerfile.replace(
                    expected, "COPY --from=llama /opt/llama.cpp /opt/llama.cpp"
                ) if wrong_destination else dockerfile
                (root / "docker/Dockerfile.unified").write_text(selected, encoding="utf-8")
                result = subprocess.run(
                    [sys.executable, str(Path(__file__).resolve()),
                     "DockerRuntimePackageRegressionTests.test_build_uses_validated_llama_source_at_project_root"],
                    env={**os.environ, "THEMIS_SOURCE_ROOT": str(root)},
                    capture_output=True, text=True, timeout=10,
                )
                self.assertEqual(result.returncode == 0, not wrong_destination, result.stderr)

    def test_build_directory_matches_preset_and_image_copies(self) -> None:
        text = self._dockerfile_text()
        build = extract_stage(text, "build", base_image="deps")
        invocation = re.search(r"\bcmake --preset ([\w-]+)", build)
        self.assertIsNotNone(invocation)
        presets = json.loads(
            (REPO_ROOT / "CMakePresets.json").read_text(encoding="utf-8")
        )["configurePresets"]
        preset = next(
            (preset for preset in presets if preset["name"] == invocation.group(1)), None
        )
        self.assertIsNotNone(preset, "Docker configure preset is missing from selected source")
        directory = re.search(r"^ARG THEMIS_BUILD_DIR=(\S+)$", build, re.MULTILINE)
        self.assertIsNotNone(directory)
        self.assertEqual(preset["binaryDir"], "${sourceDir}/" + directory.group(1))
        self.assertIn('cmake --build "${THEMIS_BUILD_DIR}"', build)
        self.assertIn('cmake --install "${THEMIS_BUILD_DIR}"', build)
        for stage_name in ("runtime", "debug"):
            with self.subTest(stage=stage_name):
                self.assertIn(
                    f"COPY --from=build /src/{directory.group(1)}/bin/themis_server ",
                    extract_stage(text, stage_name),
                )

    def test_vcpkg_bootstrap_supports_native_arm64(self) -> None:
        dockerfile = self._dockerfile_text()
        for ubuntu_release in ("24.04", "26.04"):
            with self.subTest(ubuntu_release=ubuntu_release):
                text = dockerfile.replace("ubuntu:24.04", f"ubuntu:{ubuntu_release}")
                base = extract_stage(text, "base")
                self.assertIn(
                    "${VCPKG_ROOT}/bootstrap-vcpkg.sh -disableMetrics", base,
                    "Use the pinned vcpkg bootstrap script: it builds vcpkg natively on ARM64. "
                    "Publish a new release tag containing the corrected Dockerfile.",
                )
                self.assertNotRegex(
                    base, r"(?m)^ADD\s+https://\S+/vcpkg-glibc\s",
                    "vcpkg-glibc is x86-64-only and fails with Exec format error on ARM64.",
                )

    def test_base_installs_python_autoreconf_prerequisites(self) -> None:
        base = extract_stage(self._dockerfile_text(), "base")
        bootstrap_command = "${VCPKG_ROOT}/bootstrap-vcpkg.sh"
        self.assertIn(
            bootstrap_command,
            base,
            "The selected Docker source must bootstrap vcpkg natively before "
            "the autoreconf prerequisites can be validated. Publish a new "
            "release tag containing the corrected Dockerfile.",
        )
        bootstrap = base.index(bootstrap_command)
        packages = extract_installed_packages(
            base[:bootstrap], "base"
        )
        for package in ("autoconf", "automake", "autoconf-archive", "pkg-config"):
            with self.subTest(package=package):
                self.assertIn(
                    package, packages,
                    "Install Python autoreconf prerequisites before vcpkg bootstrap. "
                    "Without autoconf-archive, CPython 3.11 configure.ac cannot expand "
                    "AX_C_FLOAT_WORDS_BIGENDIAN and autoreconf exits with status 1. "
                    "Build a source revision containing this package fix.",
                )

    def test_docker_cmake_openssl_configuration(self) -> None:
        dockerfile = self._dockerfile_text()
        base = extract_stage(dockerfile, "base")
        packages = extract_installed_packages(base, "base")
        self.assertIn(
            "libssl-dev",
            packages,
            "The llama stage inherits base, not deps, and CMake needs OpenSSL "
            "headers and crypto libraries while configuring its bundled cpp-httplib.",
        )
        llama = extract_stage(dockerfile, "llama", base_image="base")
        self.assertIn("-DLLAMA_BUILD_APP=OFF", llama)
        self.assertIn("-DLLAMA_BUILD_TOOLS=OFF", llama)
        self.assertIn("-DBUILD_SHARED_LIBS=ON", llama)
        self.assertNotIn("-DLLAMA_BUILD_SHARED_LIB=", llama)
        self.assertNotIn("-DOPENSSL_ROOT_DIR=", llama)
        self.assertNotIn("-DOpenSSL_DIR=", llama)
        build = extract_stage(dockerfile, "build", base_image="deps")
        self.assertNotIn("-DOPENSSL_ROOT_DIR=", build)
        self.assertNotIn("-DOpenSSL_DIR=", build)

    def test_docker_cmake_curl_configuration_is_quiet(self) -> None:
        cmake_path = REPO_ROOT / "cmake" / "CMakeLists.txt"
        if not cmake_path.exists():
            self.skipTest("Selected source predates cmake/CMakeLists.txt")
        cmake = cmake_path.read_text(encoding="utf-8")
        self.assertRegex(
            cmake,
            r"find_package\(CURL QUIET MODULE\)",
        )
        self.assertNotRegex(
            cmake,
            r"find_package\(CURL[^)]*\bCONFIG\b[^)]*\)",
        )

    def test_curl_preflight_requires_quiet_module_discovery(self) -> None:
        for discovery, accepted in (
            ("find_package(CURL QUIET MODULE)\n", True),
            ("find_package(CURL MODULE)\n", False),
            ("find_package(CURL QUIET)\n", False),
            ("find_package(CURL QUIET CONFIG)\n", False),
            (
                "find_package(CURL QUIET CONFIG)\n"
                "if(NOT CURL_FOUND)\n  find_package(CURL QUIET)\nendif()\n",
                False,
            ),
            (
                "find_package(CURL CONFIG)\n"
                "find_package(CURL QUIET MODULE)\n",
                False,
            ),
            (
                "find_package(CURL QUIET CONFIG)\n"
                "find_package(CURL QUIET MODULE)\n",
                False,
            ),
        ):
            with self.subTest(discovery=discovery), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                (root / "cmake").mkdir()
                (root / "cmake" / "CMakeLists.txt").write_text(discovery, encoding="utf-8")
                result = subprocess.run(
                    [
                        sys.executable,
                        str(Path(__file__).resolve()),
                        "DockerRuntimePackageRegressionTests."
                        "test_docker_cmake_curl_configuration_is_quiet",
                    ],
                    env={**os.environ, "THEMIS_SOURCE_ROOT": str(root)},
                    text=True,
                    capture_output=True,
                    check=False,
                )
                self.assertEqual(
                    result.returncode, 0 if accepted else 1,
                    result.stdout + result.stderr,
                )

    def test_compose_base_installs_python_autoreconf_prerequisites(self) -> None:
        compose = (REPO_ROOT / "docker-compose.yml").read_text(encoding="utf-8")
        self.assertIn("dockerfile: Dockerfile", compose)

        dockerfile = (REPO_ROOT / "Dockerfile").read_text(encoding="utf-8")
        base = extract_stage(dockerfile, "base")
        bootstrap_command = "./bootstrap-vcpkg.sh"
        self.assertIn(
            bootstrap_command,
            base,
            "The Compose Dockerfile must bootstrap vcpkg natively before "
            "the autoreconf prerequisites can be validated.",
        )
        bootstrap = base.index(bootstrap_command)
        packages = extract_installed_packages(base[:bootstrap], "base")
        for package in ("autoconf", "automake", "autoconf-archive", "pkg-config"):
            with self.subTest(package=package):
                self.assertIn(
                    package,
                    packages,
                    "The Compose build must install Python autoreconf prerequisites "
                    "before vcpkg bootstrap.",
                )

    def test_base_configures_bounded_apt_retries_before_update(self) -> None:
        base = extract_stage(self._dockerfile_text(), "base")
        retry_config = r"""printf '%s\n' 'Acquire::Retries "3";' > /etc/apt/apt.conf.d/80-retries"""
        self.assertIn(retry_config, base)
        self.assertLess(base.index(retry_config), base.index("apt-get update"))

    @unittest.skipUnless(Path("/bin/sh").is_file(), "Requires the Docker build's POSIX shell")
    def test_runtime_apt_refresh_recovers_and_fails_closed(self) -> None:
        stage = extract_stage(self._dockerfile_text(), "runtime")
        match = re.search(
            r"^RUN --mount=type=cache,id=apt-cache-runtime-[^\n]*\\\n"
            r"\s*--mount=[^\n]*\\\n(?P<body>(?:[^\n]*\\\n)*[^\n]*)",
            stage, re.MULTILINE,
        )
        self.assertIsNotNone(match, "Missing runtime APT installation step")
        command = match.group("body").replace("\\\n", "")
        shell_commands = """
            calls=0
            apt_get() {
                printf 'APT: %s\\n' "$*"
                if [ "$1" = "update" ]; then
                    calls=$((calls + 1))
                    [ "$calls" -gt "$FAILURES" ]
                elif [ "$1" = "upgrade" ]; then
                    return "$UPGRADE_STATUS"
                else
                    return 1
                fi
            }
            rm() { printf 'CLEAN: %s\\n' "$*"; }
            sleep() { printf 'SLEEP: %s\\n' "$*"; }
            xargs() {
                printf 'INSTALL: %s\\n' "$*"
                cat
                return "$INSTALL_STATUS"
            }
            alias apt-get=apt_get
        """
        manifest = REPO_ROOT / "scripts/release/runtime-dependencies-ubuntu-24.04.txt"
        for failures, upgrade_status, install_status in (
            (0, 0, 0), (2, 0, 0), (5, 0, 0), (0, 42, 0), (2, 42, 0), (0, 0, 123)
        ):
            with self.subTest(failures=failures, upgrade_status=upgrade_status,
                              install_status=install_status):
                result = subprocess.run(
                    ["/bin/sh", "-c", shell_commands + command.replace(
                        "/tmp/runtime-dependencies.txt", f'"{manifest}"'
                    )],
                    env={**os.environ, "FAILURES": str(failures),
                         "UPGRADE_STATUS": str(upgrade_status), "ENABLE_MCP": "OFF",
                         "INSTALL_STATUS": str(install_status)},
                    capture_output=True, text=True, timeout=10,
                )
                exhausted = failures >= 5
                expected_status = 100 if exhausted else upgrade_status or install_status
                self.assertEqual(result.returncode, expected_status, result.stderr)
                lines = result.stdout.splitlines()
                self.assertEqual(
                    lines.count("APT: update --error-on=any"), min(failures + 1, 5)
                )
                self.assertEqual(lines.count("SLEEP: 15"), min(failures, 4))
                upgrade_line = "APT: upgrade -y --no-install-recommends"
                self.assertEqual(lines.count(upgrade_line), int(not exhausted))
                self.assertEqual(
                    sum(line.startswith("CLEAN: ") for line in lines),
                    min(failures, 4) + int(expected_status == 0),
                )
                self.assertEqual(
                    "INSTALL: -r apt-get install -y --no-install-recommends" in lines,
                    not exhausted and upgrade_status == 0,
                )
                if exhausted:
                    self.assertIn("failed after 5 attempts", result.stderr)
                elif upgrade_status == 0:
                    self.assertLess(
                        lines.index(upgrade_line),
                        lines.index("INSTALL: -r apt-get install -y --no-install-recommends"),
                    )
                    for package in manifest.read_text(encoding="utf-8").split():
                        self.assertIn(package, result.stdout)

    def test_community_logging_dependencies_use_system_packages(self) -> None:
        deps_packages = extract_installed_packages(
            extract_stage(self._dockerfile_text(), "deps", base_image="base"), "deps"
        )
        manifest = json.loads(
            (REPO_ROOT / "docker" / "vcpkg-community.json").read_text(encoding="utf-8")
        )
        vcpkg_dependencies = {
            dependency if isinstance(dependency, str) else dependency["name"]
            for dependency in manifest["dependencies"]
        }

        # Compiled spdlog and its fmt headers must use the same ABI/provider.
        for library in ("fmt", "spdlog"):
            with self.subTest(library=library):
                self.assertIn(f"lib{library}-dev", deps_packages)
                self.assertNotIn(library, vcpkg_dependencies)

    def test_community_manifest_includes_boost_required_by_cmake(self) -> None:
        manifest = json.loads(
            (REPO_ROOT / "docker" / "vcpkg-community.json").read_text(encoding="utf-8")
        )
        vcpkg_dependencies = {
            dependency if isinstance(dependency, str) else dependency["name"]
            for dependency in manifest["dependencies"]
        }

        self.assertTrue(
            {"boost", "boost-filesystem"}.intersection(vcpkg_dependencies),
            "CMake requires Boost filesystem; provide it through the Boost "
            "meta-port or the explicit boost-filesystem port",
        )

    @unittest.skipUnless(Path("/bin/sh").is_file(), "Requires the Docker build's POSIX shell")
    def test_community_dependency_guard_rejects_mixed_logging_providers(self) -> None:
        deps_stage = extract_stage(self._dockerfile_text(), "deps", base_image="base")
        deps_packages = extract_installed_packages(deps_stage, "deps")
        manifest = json.loads(
            (REPO_ROOT / "docker" / "vcpkg-community.json").read_text(encoding="utf-8")
        )
        vcpkg_dependencies = {
            dependency if isinstance(dependency, str) else dependency["name"]
            for dependency in manifest["dependencies"]
        }
        logging_packages = {"fmt", "spdlog"}
        logging_system_packages = {f"lib{library}-dev" for library in logging_packages}
        if (
            logging_packages <= vcpkg_dependencies
            and logging_system_packages.isdisjoint(deps_packages)
        ):
            self.skipTest(
                "Historical Docker source uses vcpkg for both fmt and spdlog, "
                "so no mixed-provider guard is required"
            )

        match = re.search(
            r"^RUN set -eu; \\\n(?P<body>(?:[^\n]*\\\n)*[^\n]*)",
            deps_stage,
            re.MULTILINE,
        )
        self.assertIsNotNone(match, "Missing COMMUNITY logging provider guard")
        command = match.group("body").replace("\\\n", "")

        for triplet in ("x64-linux", "arm64-linux"):
            for edition in ("COMMUNITY", "community", "ENTERPRISE"):
                for library in (None, "fmt", "spdlog"):
                    with self.subTest(triplet=triplet, edition=edition, library=library):
                        with tempfile.TemporaryDirectory() as temporary:
                            root = Path(temporary)
                            (root / "triplet.txt").write_text(triplet, encoding="utf-8")
                            if library:
                                (root / triplet / "include" / library).mkdir(parents=True)
                            result = subprocess.run(
                                [
                                    "/bin/sh", "-eu", "-c",
                                    command.replace("/build/vcpkg_installed", temporary)
                                    .replace("/tmp/triplet.txt", str(root / "triplet.txt")),
                                ],
                                env={**os.environ, "THEMIS_EDITION": edition},
                                capture_output=True,
                                text=True,
                            )
                            rejected = edition.lower() == "community" and library is not None
                            self.assertEqual(result.returncode, int(rejected), result.stderr)
                            if rejected:
                                self.assertIn(f"found vcpkg {library} for {triplet}", result.stdout)

    def test_community_logging_guard_accepts_legacy_vcpkg_provider_layout(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "docker").mkdir()
            (root / "docker" / "Dockerfile.unified").write_text(
                "FROM ubuntu:24.04 AS base\n"
                "RUN true\n"
                "FROM base AS deps\n"
                "RUN apt-get install -y curl\n",
                encoding="utf-8",
            )
            (root / "docker" / "vcpkg-community.json").write_text(
                json.dumps({"dependencies": ["fmt", "spdlog"]}),
                encoding="utf-8",
            )
            result = subprocess.run(
                [
                    sys.executable,
                    str(Path(__file__).resolve()),
                    "DockerRuntimePackageRegressionTests."
                    "test_community_dependency_guard_rejects_mixed_logging_providers",
                ],
                env={**os.environ, "THEMIS_SOURCE_ROOT": temporary},
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("skipped", result.stderr.lower())

    def test_runtime_stage_uses_ubuntu_2404_runtime_packages(self) -> None:
        runtime_stage = extract_stage(
            self._dockerfile_text(), "runtime", base_image="ubuntu:24.04"
        )
        runtime_packages = extract_installed_packages(runtime_stage, "runtime")

        for package_name in EXPECTED_UBUNTU_2404_RUNTIME_PACKAGE_TOKENS:
            self.assertIn(package_name, runtime_packages)

    @unittest.skipUnless(Path("/bin/sh").is_file(), "Requires the Docker build's POSIX shell")
    def test_llama_libraries_come_from_server_build(self) -> None:
        text = self._dockerfile_text()
        build = extract_stage(text, "build", base_image="deps")
        match = re.search(
            r"^RUN set -eux; \\\n(?P<body>    mkdir -p /opt/themis-runtime/lib; \\\n"
            r"(?:[^\n]*\\\n)*[^\n]*)",
            build, re.MULTILINE,
        )
        self.assertIsNotNone(match, "Missing server-linked llama library staging")
        command = match.group("body").replace("\\\n", "")
        for stage_name in ("runtime", "debug"):
            stage = extract_stage(text, stage_name)
            self.assertIn("COPY --from=build /opt/themis-runtime/lib/ /usr/local/lib/", stage)
            self.assertNotIn("COPY --from=llama /opt/llama.cpp/build/lib", stage)
            self.assertIn("ldd /app/themis_server", stage)
            self.assertIn('grep -q "not found"', stage)

        for enabled, missing in (("ON", False), ("ON", True), ("OFF", True)):
            with self.subTest(enabled=enabled, missing=missing), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                source = root / "build" / "bin"
                source.mkdir(parents=True)
                for library in ("libllama", "libggml", "libggml-cpu", "libggml-base"):
                    if missing and library.startswith("libggml"):
                        continue
                    (source / f"{library}.so.0.1").write_text(library, encoding="utf-8")
                    (source / f"{library}.so.0").symlink_to(f"{library}.so.0.1")
                destination = root / "runtime" / "lib"
                result = subprocess.run(
                    ["/bin/sh", "-eu", "-c", command.replace("/src/", f"{root}/")
                     .replace("/opt/themis-runtime/lib", str(destination))],
                    env={**os.environ, "ENABLE_LLM": enabled, "THEMIS_BUILD_DIR": "build"},
                    capture_output=True, text=True,
                )
                self.assertEqual(result.returncode == 0, not (enabled == "ON" and missing), result.stderr)
                if enabled == "ON" and not missing:
                    for library in ("libllama", "libggml", "libggml-cpu", "libggml-base"):
                        link = destination / f"{library}.so.0"
                        self.assertTrue(link.is_symlink())
                        self.assertEqual(link.read_text(encoding="utf-8"), library)
                if enabled == "OFF":
                    self.assertEqual(list(destination.iterdir()), [])

    def test_runtime_checks_linker_and_rootless_loader_before_publishing(self) -> None:
        stage = extract_stage(self._dockerfile_text(), "runtime")
        for marker in ("ldd /app/themis_server", 'grep -q "not found"',
                       "RUN /app/themis_server --version",
                       'ENTRYPOINT ["/usr/local/bin/themis-entrypoint", "/app/themis_server"]',
                       "CMD []"):
            self.assertIn(marker, stage)
        self.assertLess(stage.index("USER themis"), stage.index("RUN /app/themis_server --version"))
        packages = extract_installed_packages(stage, "runtime")
        self.assertTrue({"curl", "libfmt9", "libspdlog1.12"}.issubset(packages))

    def test_community_entrypoint_defaults_only_unauthenticated_runtime(self) -> None:
        entrypoint = REPO_ROOT / "docker/monitoring/entrypoint.sh"
        entrypoint_arg = entrypoint.as_posix()
        if os.name == "nt" and len(entrypoint_arg) > 2 and entrypoint_arg[1] == ":":
            entrypoint_arg = f"/mnt/{entrypoint_arg[0].lower()}{entrypoint_arg[2:]}"
        for edition, override, expected in (
            ("COMMUNITY", None, "true"),
            ("community", None, "true"),
            ("COMMUNITY", "false", "false"),
            ("MINIMAL", None, "unset"),
            ("", None, "unset"),
        ):
            with self.subTest(edition=edition, override=override):
                env = {**os.environ, "THEMIS_EDITION": edition,
                       "THEMIS_MONITORING_ENABLED": "false"}
                override_command = (
                    "unset THEMIS_ALLOW_UNAUTHENTICATED"
                    if override is None
                    else f"export THEMIS_ALLOW_UNAUTHENTICATED={shlex.quote(override)}"
                )
                script = (
                    f"export THEMIS_EDITION={shlex.quote(edition)}; "
                    "export THEMIS_MONITORING_ENABLED=false; "
                    f"{override_command}; "
                    f"{shlex.quote(entrypoint_arg)} env"
                )
                command = ["bash", "-c", script]
                result = subprocess.run(command, env=env, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                child_env = dict(
                    line.split("=", 1) for line in result.stdout.splitlines() if "=" in line
                )
                self.assertEqual(child_env.get("THEMIS_ALLOW_UNAUTHENTICATED", "unset"), expected)

    def test_runtime_checks_accept_newer_ubuntu_base(self) -> None:
        dockerfile = re.sub(
            r"ubuntu:24\.04(?=@sha256:)",
            "ubuntu:26.04",
            self._dockerfile_text(),
        )
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            manifest_path = Path("scripts/release/runtime-dependencies-ubuntu-24.04.txt")
            (root / "docker").mkdir()
            (root / manifest_path.parent).mkdir(parents=True)
            (root / "docker/Dockerfile.unified").write_text(
                dockerfile, encoding="utf-8"
            )
            source_manifest = REPO_ROOT / manifest_path
            if source_manifest.is_file():
                (root / manifest_path).write_text(
                    source_manifest.read_text(encoding="utf-8"),
                    encoding="utf-8",
                )
            result = subprocess.run(
                [
                    sys.executable,
                    str(Path(__file__).resolve()),
                    "DockerRuntimePackageRegressionTests."
                    "test_runtime_checks_linker_and_rootless_loader_before_publishing",
                ],
                env={**os.environ, "THEMIS_SOURCE_ROOT": str(root)},
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_runtime_checks_accept_newer_base_without_runtime_manifest(self) -> None:
        digest = "a" * 64
        dockerfile = (
            f"FROM ubuntu:24.04@sha256:{digest} AS runtime\n"
            "RUN apt-get update && apt-get install -y curl libfmt9 libspdlog1.12\n"
            "RUN ldd /app/themis_server | grep -q \"not found\"\n"
            "USER themis\n"
            "RUN /app/themis_server --version\n"
            'ENTRYPOINT ["/usr/local/bin/themis-entrypoint", "/app/themis_server"]\n'
            "CMD []\n"
        )
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "docker").mkdir()
            (root / "docker/Dockerfile.unified").write_text(
                dockerfile, encoding="utf-8"
            )
            validator = root / "validator.py"
            validator.write_text(Path(__file__).read_text(encoding="utf-8"), encoding="utf-8")
            result = subprocess.run(
                [
                    sys.executable,
                    str(validator),
                    "DockerRuntimePackageRegressionTests."
                    "test_runtime_checks_accept_newer_ubuntu_base",
                    "-v",
                ],
                env={**os.environ, "THEMIS_SOURCE_ROOT": str(root)},
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_runtime_and_debug_include_modular_libraries_and_numa(self) -> None:
        dockerfile = self._dockerfile_text()
        build = extract_stage(dockerfile, "build", base_image="deps")
        directory = re.search(r"^ARG THEMIS_BUILD_DIR=(\S+)$", build, re.MULTILINE)
        self.assertIsNotNone(directory)
        copy = f"COPY --from=build /src/{directory.group(1)}/lib/libthemis_*.so* /usr/local/lib/"
        for stage_name in ("runtime", "debug"):
            with self.subTest(stage=stage_name):
                stage = extract_stage(dockerfile, stage_name)
                self.assertIn("libnuma1", extract_installed_packages(stage, stage_name))
                self.assertIn(copy, stage)
                self.assertLess(stage.index(copy), stage.index("RUN ldconfig"))
                self.assertIn("ldd /app/themis_server", stage)
                self.assertIn('grep -q "not found"', stage)

    def test_selected_source_preflight_rejects_missing_runtime_dependencies(self) -> None:
        dockerfile = self._dockerfile_text()
        build = extract_stage(dockerfile, "build", base_image="deps")
        directory = re.search(r"^ARG THEMIS_BUILD_DIR=(\S+)$", build, re.MULTILINE)
        self.assertIsNotNone(directory)
        copy = f"COPY --from=build /src/{directory.group(1)}/lib/libthemis_*.so* /usr/local/lib/\n"
        manifest_path = Path("scripts/release/runtime-dependencies-ubuntu-24.04.txt")
        manifest = (REPO_ROOT / manifest_path).read_text(encoding="utf-8")
        self.assertEqual(dockerfile.count(copy), 2)
        self.assertIn("libnuma1\n", manifest)

        for missing in (None, "runtime", "debug", "numa"):
            with self.subTest(missing=missing), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                (root / "docker").mkdir()
                (root / manifest_path.parent).mkdir(parents=True)
                selected_dockerfile = dockerfile
                if missing in ("runtime", "debug"):
                    stage = match_stage(selected_dockerfile, missing)
                    stage_start = stage.start()
                    copy_start = selected_dockerfile.index(copy, stage_start)
                    selected_dockerfile = (
                        selected_dockerfile[:copy_start]
                        + selected_dockerfile[copy_start + len(copy):]
                    )
                (root / "docker/Dockerfile.unified").write_text(selected_dockerfile, encoding="utf-8")
                (root / manifest_path).write_text(
                    manifest.replace("libnuma1\n", "") if missing == "numa" else manifest,
                    encoding="utf-8",
                )
                result = subprocess.run(
                    [sys.executable, str(Path(__file__).resolve()),
                     "DockerRuntimePackageRegressionTests.test_runtime_and_debug_include_modular_libraries_and_numa"],
                    env={**os.environ, "THEMIS_SOURCE_ROOT": str(root)},
                    capture_output=True, text=True, timeout=10,
                )
                self.assertEqual(result.returncode == 0, missing is None, result.stderr)
                if missing:
                    self.assertIn("libnuma1" if missing == "numa" else copy.strip(), result.stderr)

    def test_debug_stage_uses_ubuntu_2404_runtime_packages(self) -> None:
        debug_stage = extract_stage(
            self._dockerfile_text(), "debug", base_image="ubuntu:24.04"
        )
        debug_packages = extract_installed_packages(debug_stage, "debug")

        for package_name in EXPECTED_UBUNTU_2404_RUNTIME_PACKAGE_TOKENS:
            self.assertIn(package_name, debug_packages)

    def test_runtime_and_debug_stages_do_not_reintroduce_legacy_runtime_packages(self) -> None:
        dockerfile_text = self._dockerfile_text()
        runtime_packages = extract_installed_packages(extract_stage(dockerfile_text, "runtime"), "runtime")
        debug_packages = extract_installed_packages(extract_stage(dockerfile_text, "debug"), "debug")
        legacy_runtime_overlap = runtime_packages & LEGACY_UBUNTU_2204_RUNTIME_PACKAGE_TOKENS
        legacy_debug_overlap = debug_packages & LEGACY_UBUNTU_2204_RUNTIME_PACKAGE_TOKENS

        self.assertFalse(
            legacy_runtime_overlap,
            msg=(
                "Runtime stage must not reinstall Ubuntu 22.04 runtime package tokens: "
                f"{sorted(legacy_runtime_overlap)}"
            ),
        )
        self.assertFalse(
            legacy_debug_overlap,
            msg=(
                "Debug stage must not reinstall Ubuntu 22.04 runtime package tokens: "
                f"{sorted(legacy_debug_overlap)}"
            ),
        )

    def test_legacy_runtime_package_guard_accepts_newer_ubuntu_release(self) -> None:
        digest = "a" * 64
        dockerfile = (
            f"FROM ubuntu:26.04@sha256:{digest} AS runtime\n"
            "RUN apt-get install -y --no-install-recommends "
            "librocksdb8.9 libgrpc++1.51t64 libprotobuf32t64 libcurl4t64\n"
            f"FROM ubuntu:26.04@sha256:{digest} AS debug\n"
            "RUN apt-get install -y --no-install-recommends "
            "librocksdb8.9 libgrpc++1.51t64 libprotobuf32t64 libcurl4t64\n"
        )

        for stage_name in ("runtime", "debug"):
            with self.subTest(stage=stage_name):
                packages = extract_installed_packages(
                    extract_stage(dockerfile, stage_name), stage_name
                )
                self.assertFalse(
                    packages & LEGACY_UBUNTU_2204_RUNTIME_PACKAGE_TOKENS
                )


if __name__ == "__main__":
    if "--selected-source-preflight" in sys.argv:
        sys.argv.remove("--selected-source-preflight")
        sys.argv[1:1] = SELECTED_SOURCE_PREFLIGHT_TESTS
    unittest.main()
