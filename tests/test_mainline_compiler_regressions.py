#!/usr/bin/env python3

import itertools
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent
COMPILER_OPTIONS = REPO_ROOT / "cmake" / "CompilerOptions.cmake"
MODULAR_BUILD = REPO_ROOT / "cmake" / "ModularBuild.cmake"
MONOLITHIC_BUILD = REPO_ROOT / "cmake" / "CMakeLists.txt"
WORKFLOW = REPO_ROOT / ".github" / "workflows" / "release-build-matrix.yml"
X64_PROCESSORS = ("x86_64", "amd64", "AMD64", "x64")
ARM_PROCESSORS = ("aarch64", "ARM64")
HANDLERS = ("monitoring_api_handler", "monitoring_api_routes", "index_api_handler", "prompt_api_handler")


@unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "requires CMake and Ninja")
class MainlineCompilerConfigurationTests(unittest.TestCase):
    def test_modular_security_links_detected_ldap(self) -> None:
        cmake = MODULAR_BUILD.read_text(encoding="utf-8")
        policy = re.search(
            r"(?m)^    if\(THEMIS_LDAP_FOUND AND THEMIS_LDAP_LIBRARIES\)\n"
            r".*?^    endif\(\)\n",
            cmake, re.DOTALL | re.MULTILINE,
        )
        self.assertIsNotNone(policy, "modular security must link detected LDAP")
        for found, has_libraries in ((False, True), (True, False), (True, True)):
            enabled = found and has_libraries
            with self.subTest(found=found, has_libraries=has_libraries), tempfile.TemporaryDirectory(
                prefix="security-ldap-link-"
            ) as tmp:
                root = Path(tmp)
                (root / "include").mkdir()
                (root / "include" / "ldap.h").write_text("int ldap_test(void);\nint ber_test(void);\n")
                (root / "ldap.c").write_text("int ldap_test(void) { return 1; }\n")
                (root / "lber.c").write_text("int ber_test(void) { return 2; }\n")
                (root / "security.c").write_text(
                    '#include <ldap.h>\nint security_test(void) { return ldap_test() + ber_test(); }\n'
                    if enabled else "int security_test(void) { return 3; }\n"
                )
                (root / "main.c").write_text(
                    "int security_test(void); int main(void) { return security_test() != 3; }\n"
                )
                (root / "CMakeLists.txt").write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    "project(SecurityLDAP C)\n"
                    "set(CMAKE_POSITION_INDEPENDENT_CODE ON)\n"
                    "add_library(ldap_test STATIC ldap.c)\n"
                    "add_library(lber_test STATIC lber.c)\n"
                    "add_library(themis_security SHARED security.c)\n"
                    "set_target_properties(themis_security PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)\n"
                    f"set(THEMIS_LDAP_FOUND {'ON' if found else 'OFF'})\n"
                    f"set(THEMIS_LDAP_LIBRARIES {'ldap_test lber_test' if has_libraries else ''})\n"
                    'set(THEMIS_LDAP_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/include")\n'
                    + policy.group(0) +
                    "get_target_property(deps themis_security LINK_LIBRARIES)\n"
                    "if((NOT THEMIS_LDAP_FOUND OR NOT THEMIS_LDAP_LIBRARIES) AND deps)\n"
                    '  message(FATAL_ERROR "LDAP-disabled security must not link LDAP")\n'
                    "endif()\n"
                    "add_executable(link_test main.c)\n"
                    "target_link_libraries(link_test PRIVATE themis_security)\n",
                    encoding="utf-8",
                )
                for command in (
                    ["cmake", "-G", "Ninja", "-S", str(root), "-B", str(root / "build")],
                    ["cmake", "--build", str(root / "build")],
                    [str(root / "build" / ("link_test.exe" if os.name == "nt" else "link_test"))],
                ):
                    result = subprocess.run(command, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)

    def test_llm_sharding_static_link_cycle(self) -> None:
        policy = re.search(
            r"(?m)^        # LLM and sharding reference each other;.*?"
            r"^        endif\(\)\n",
            MODULAR_BUILD.read_text(encoding="utf-8"),
            re.DOTALL | re.MULTILINE,
        )
        self.assertIsNotNone(policy)
        for split in (False, True):
            with self.subTest(split=split), tempfile.TemporaryDirectory(prefix="llm-sharding-link-") as tmp:
                root = Path(tmp)
                (root / "main.c").write_text("int shard_entry(void); int main(void) { return shard_entry(); }\n")
                (root / "shard.c").write_text("int llm_entry(void); int shard_entry(void) { return llm_entry(); }\n")
                (root / "helper.c").write_text("int shard_helper(void) { return 0; }\n")
                (root / "llm.c").write_text(
                    "int ext_entry(void); int llm_entry(void) { return ext_entry(); }\n" if split else
                    "int shard_helper(void); int llm_entry(void) { return shard_helper(); }\n"
                )
                (root / "ext.c").write_text("int shard_helper(void); int ext_entry(void) { return shard_helper(); }\n")
                (root / "CMakeLists.txt").write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    "project(LinkCycle C)\n"
                    "add_library(themis_sharding STATIC shard.c helper.c)\n"
                    "add_library(themis_llm STATIC llm.c)\n"
                    "target_link_libraries(themis_sharding PRIVATE themis_llm)\n"
                    + ("add_library(themis_llm_ext STATIC ext.c)\n"
                       "target_link_libraries(themis_llm_ext PRIVATE themis_llm)\n"
                       "target_link_libraries(themis_sharding PRIVATE themis_llm_ext)\n" if split else "")
                    + policy.group(0)
                    + ("get_target_property(ext_deps themis_llm_ext LINK_LIBRARIES)\n"
                       "if(NOT \"themis_sharding\" IN_LIST ext_deps)\n"
                       "  message(FATAL_ERROR \"LLM extension must depend on sharding\")\n"
                       "endif()\n" if split else "") +
                    "add_executable(link_test main.c)\n"
                    "target_link_libraries(link_test PRIVATE themis_sharding)\n",
                    encoding="utf-8",
                )
                for command in (
                    ["cmake", "-G", "Ninja", "-S", str(root), "-B", str(root / "build")],
                    ["cmake", "--build", str(root / "build")],
                ):
                    result = subprocess.run(command, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)

    def configure(self, body: str, build_type: str, **variables: str) -> dict[str, list[str]]:
        # Configure real CMake policies without loading a compiler or building ThemisDB.
        # MSVC branch selection below checks CMake semantics, not native cl.exe behavior.
        with tempfile.TemporaryDirectory(prefix="compiler-regression-") as tmp:
            root = Path(tmp)
            source = root / "source"
            source.mkdir()
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(MainlineCompilerRegression NONE)\n" + body,
                encoding="utf-8",
            )
            build = root / "build"
            result = subprocess.run(
                [
                    shutil.which("cmake"), "-G", "Ninja",
                    "-S", str(source), "-B", str(build),
                    f"-DCMAKE_BUILD_TYPE={build_type}",
                    *(f"-D{key}={value}" for key, value in variables.items()),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)
            return {
                path.stem: path.read_text(encoding="utf-8").split(";")
                for path in build.glob("*.report")
            }

    def compiler_options(self, processor: str, build_type: str, avx2: str,
                         msvc: str, qnap: str = "OFF") -> dict[str, list[str]]:
        return self.configure(
            # project() initializes native system variables even with NONE;
            # override the target afterwards to exercise cross-target policies.
            f'set(CMAKE_SYSTEM_PROCESSOR "{processor}")\n'
            # Deliberately disagree with the target: host/platform-derived state
            # must not decide whether x86-only flags are emitted.
            f'set(CMAKE_HOST_SYSTEM_PROCESSOR {"aarch64" if processor in X64_PROCESSORS else "AMD64"})\n'
            f'set(THEMIS_ARCH {"aarch64" if processor in X64_PROCESSORS else "x86_64"})\n'
            f'include("{COMPILER_OPTIONS.as_posix()}")\n'
            'get_directory_property(options COMPILE_OPTIONS)\n'
            'get_directory_property(definitions COMPILE_DEFINITIONS)\n'
            'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/options.report" CONTENT "${options}")\n'
            'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/definitions.report" CONTENT "${definitions}")\n',
            build_type,
            THEMIS_ENABLE_AVX2=avx2,
            MSVC=msvc,
            THEMIS_QNAP_BUILD=qnap,
            # Hardening probes require an enabled native compiler and are
            # independent of the target-architecture flag selection under test.
            THEMIS_DISABLE_SECURITY_HARDENING="ON",
        )

    def assert_simd(self, report: dict[str, list[str]], enabled: bool, msvc: str) -> None:
        options = report["options"]
        self.assertEqual("THEMIS_HAS_AVX2=1" in report["definitions"], enabled)
        for flag in ("/arch:AVX2", "-mavx2", "-mfma"):
            expected = enabled and ((flag == "/arch:AVX2") == (msvc == "ON"))
            self.assertEqual(flag in options, expected, msg=f"{flag}: {options}")

    def test_x64_avx2_requires_release_and_opt_in(self) -> None:
        for processor, build_type, avx2, msvc in itertools.product(
            X64_PROCESSORS, ("Release", "Debug"), ("ON", "OFF"), ("ON", "OFF")
        ):
            with self.subTest(processor=processor, build_type=build_type, avx2=avx2, msvc=msvc):
                self.assert_simd(
                    self.compiler_options(processor, build_type, avx2, msvc),
                    build_type == "Release" and avx2 == "ON", msvc,
                )

    def test_arm64_never_gets_x86_simd(self) -> None:
        for processor, build_type, avx2, msvc in itertools.product(
            ARM_PROCESSORS, ("Release", "Debug"), ("ON", "OFF"), ("ON", "OFF")
        ):
            with self.subTest(processor=processor, build_type=build_type, avx2=avx2, msvc=msvc):
                report = self.compiler_options(processor, build_type, avx2, msvc)
                self.assert_simd(report, False, msvc)
                self.assertNotIn("-march=x86-64", report["options"])
                self.assertNotIn("THEMIS_BASELINE_X64=1", report["definitions"])

    def test_qnap_baseline_is_x64_only_and_does_not_override_avx2(self) -> None:
        for processor, build_type, avx2 in itertools.product(
            X64_PROCESSORS + ARM_PROCESSORS, ("Release", "Debug"), ("ON", "OFF")
        ):
            with self.subTest(processor=processor, build_type=build_type, avx2=avx2):
                report = self.compiler_options(processor, build_type, avx2, "OFF", qnap="ON")
                simd = processor in X64_PROCESSORS and build_type == "Release" and avx2 == "ON"
                baseline = processor in X64_PROCESSORS and not simd
                self.assert_simd(report, simd, "OFF")
                self.assertEqual("-march=x86-64" in report["options"], baseline)
                self.assertEqual("THEMIS_BASELINE_X64=1" in report["definitions"], baseline)

    def handler_options(self, build_type: str, low_memory: str | None = None) -> dict[str, list[str]]:
        # Execute the existing policy verbatim; avoid the dependency-heavy
        # themis_build_modular function and do not duplicate its generator expression.
        policy = re.search(
            r"(?m)^        option\(THEMIS_MSVC_HEAVY_HANDLER_LOW_MEMORY\b"
            r".*?^        set_source_files_properties\(\s*"
            r"\$\{CMAKE_SOURCE_DIR\}/src/observability/distributed_flame_graph\.cpp",
            MODULAR_BUILD.read_text(encoding="utf-8"),
            re.DOTALL | re.MULTILINE,
        )
        self.assertIsNotNone(policy, "heavy-handler policy must remain discoverable")
        body = "add_custom_target(themis_network)\n"
        body += policy.group(0).rsplit("        set_source_files_properties(", 1)[0]
        for handler in HANDLERS:
            body += (
                f'get_source_file_property(options "${{CMAKE_SOURCE_DIR}}/src/server/{handler}.cpp" COMPILE_OPTIONS)\n'
                f'get_source_file_property(unity "${{CMAKE_SOURCE_DIR}}/src/server/{handler}.cpp" SKIP_UNITY_BUILD_INCLUSION)\n'
                f'file(GENERATE OUTPUT "${{CMAKE_BINARY_DIR}}/{handler}.report" '
                'CONTENT "$<GENEX_EVAL:${options}>;${unity}")\n'
            )
        variables = {} if low_memory is None else {"THEMIS_MSVC_HEAVY_HANDLER_LOW_MEMORY": low_memory}
        return self.configure(body, build_type, **variables)

    def test_handlers_and_routes_default_to_low_memory_outside_debug(self) -> None:
        for build_type in ("Release", "Debug", "RelWithDebInfo", "MinSizeRel"):
            with self.subTest(build_type=build_type):
                report = self.handler_options(build_type)
                for handler in HANDLERS:
                    self.assertIn("/bigobj", report[handler], msg=handler)
                    self.assertIn("ON", report[handler], msg=f"{handler}: unity exclusion")
                    self.assertEqual("/Od" in report[handler], build_type != "Debug", msg=handler)
                    self.assertEqual("/Ob0" in report[handler], "/Od" in report[handler], msg=handler)

    def test_handler_low_memory_opt_out_retains_bigobj_and_unity_exclusion(self) -> None:
        for build_type in ("Release", "Debug", "RelWithDebInfo", "MinSizeRel"):
            with self.subTest(build_type=build_type):
                report = self.handler_options(build_type, low_memory="OFF")
                for handler in HANDLERS:
                    self.assertIn("/bigobj", report[handler], msg=handler)
                    self.assertIn("ON", report[handler], msg=handler)
                    self.assertNotIn("/Od", report[handler], msg=handler)
                    self.assertNotIn("/Ob0", report[handler], msg=handler)

    def test_monolithic_routes_retain_handler_compile_properties(self) -> None:
        policy = MONOLITHIC_BUILD.read_text(encoding="utf-8").split(
            "# Per-file compile options for heavy AQL parser translation units (MSVC-only)\n", 1
        )[1].split("\nendif()", 1)[0]
        body = "set(MSVC ON)\n" + policy + "\nendif()\n"
        for source in ("monitoring_api_handler", "monitoring_api_routes"):
            body += (
                f'get_source_file_property(options "../src/server/{source}.cpp" COMPILE_OPTIONS)\n'
                f'get_source_file_property(unity "../src/server/{source}.cpp" SKIP_UNITY_BUILD_INCLUSION)\n'
                f'file(GENERATE OUTPUT "${{CMAKE_BINARY_DIR}}/{source}.report" '
                'CONTENT "$<GENEX_EVAL:${options}>;${unity}")\n'
            )
        report = self.configure(body, "Release")
        self.assertEqual(report["monitoring_api_routes"], ["/bigobj", "ON"])
        self.assertEqual(report["monitoring_api_routes"], report["monitoring_api_handler"])


class ShardingWalTranslationUnitTests(unittest.TestCase):
    def test_shared_wal_helpers_are_defined_at_namespace_scope(self) -> None:
        source = (
            REPO_ROOT / "src" / "sharding" / "wal_manager.cpp"
        ).read_text(encoding="utf-8")
        definitions = [
            "[[nodiscard]] uint64_t fnv1a64(",
            "void appendLittleEndian64(",
            "[[nodiscard]] uint64_t decodeLittleEndian64(",
            "[[nodiscard]] std::string encodeSharedManifest(",
            "[[nodiscard]] bool decodeSharedManifest(",
            "[[nodiscard]] std::string encodeSharedEnvelope(",
        ]
        for definition in definitions:
            with self.subTest(definition=definition):
                self.assertEqual(
                    source.count(definition),
                    1,
                    "shared WAL helper definitions must be unique",
                )
        positions = [source.index(definition) for definition in definitions]
        self.assertEqual(
            positions,
            sorted(positions),
            "shared WAL manifest helpers must precede the envelope function at namespace scope",
        )
        self.assertLess(
            positions[-1],
            source.index("} // namespace\n", positions[-1]),
            "shared WAL helpers must remain in the file-local namespace",
        )


class MonitoringRouteTranslationUnitTests(unittest.TestCase):
    def test_license_response_bounds_single_expression_initializer_complexity(self) -> None:
        source = (REPO_ROOT / "src/server/monitoring_api_routes.cpp").read_text(encoding="utf-8")
        helper = re.search(
            r"^void registerLicenseRoutes\(RouteRegistry& reg\) \{\n(.*?)^\}",
            source, re.MULTILINE | re.DOTALL,
        )
        self.assertIsNotNone(helper)
        body = helper.group(1)
        self.assertNotRegex(body, r"\b(?:json|nlohmann::json)::parse\s*\(")
        # Ignore comments and string contents, including braces in descriptions.
        expressions = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"', "", body, flags=re.DOTALL)
        for expression in expressions.split(";"):
            with self.subTest(expression=expression.strip()):
                depth = 0
                for token in expression:
                    if token == "{":
                        depth += 1
                        self.assertLessEqual(depth, 4, "nested license response can exhaust MSVC's heap")
                    elif token == "}":
                        depth -= 1
                self.assertEqual(depth, 0)
                self.assertLessEqual(
                    expression.count("{"), 12,
                    "build license properties separately, not in one large initializer",
                )

    def test_registration_batches_bound_per_function_initializer_count(self) -> None:
        source = (REPO_ROOT / "src/server/monitoring_api_routes.cpp").read_text(encoding="utf-8")
        helpers = re.findall(
            r"^void (register\w+Routes)\(RouteRegistry& reg\) \{\n(.*?)^\}",
            source, re.MULTILINE | re.DOTALL,
        )
        self.assertTrue(helpers, "route initializers must be split into file-local functions")
        counts = []
        for name, body in helpers:
            with self.subTest(helper=name):
                count = body.count("reg.registerRoute(")
                self.assertGreater(count, 0)
                self.assertLessEqual(count, 10, "large initializer batches exhaust MSVC's heap")
                counts.append(count)
        self.assertEqual(sum(counts), 47)
        dispatcher = source.split("void MonitoringApiHandler::registerRoutes() {", 1)[1]
        self.assertNotIn("reg.registerRoute(", dispatcher)
        self.assertEqual(
            re.findall(r"\b(register\w+Routes)\(reg\);", dispatcher),
            [name for name, _ in helpers],
            "each batch must run exactly once, in the original registration order",
        )
        self.assertIn("namespace {\n", source)
        self.assertLess(source.index("} // namespace\n"), source.index("void MonitoringApiHandler::"))

    def test_routes_registered_next_to_handler_in_both_source_lists(self) -> None:
        for cmake_file, list_name in (
            (MODULAR_BUILD, "THEMIS_NETWORK_SOURCES"),
            (MONOLITHIC_BUILD, "THEMIS_CORE_SOURCES"),
        ):
            with self.subTest(cmake_file=cmake_file):
                source_list = re.search(
                    rf"\bset\({list_name}\s+(.*?)\n\s*\)",
                    cmake_file.read_text(encoding="utf-8"), re.DOTALL,
                )
                self.assertIsNotNone(source_list)
                self.assertEqual(source_list.group(1).count("../src/server/monitoring_api_routes.cpp"), 1)
                self.assertRegex(
                    source_list.group(1),
                    r"\.\./src/server/monitoring_api_handler\.cpp\s+"
                    r"\.\./src/server/monitoring_api_routes\.cpp\b",
                )

    def test_register_routes_defined_only_in_routes_tu_with_all_47_routes(self) -> None:
        server = REPO_ROOT / "src" / "server"
        definition = re.compile(r"\bvoid\s+MonitoringApiHandler::registerRoutes\s*\(\s*\)\s*\{")
        definitions = []
        for source in server.glob("*.cpp"):
            definitions.extend([source.name] * len(definition.findall(source.read_text(encoding="utf-8"))))
        self.assertEqual(definitions, ["monitoring_api_routes.cpp"])
        routes_source = (server / "monitoring_api_routes.cpp").read_text(encoding="utf-8")
        routes = re.findall(r'reg\.registerRoute\(\{\s*"([^"]+)",\s*"([^"]+)"', routes_source)
        expected = {
            ("/health", "get"),
            ("/health/live", "get"),
            ("/health/ready", "get"),
            ("/version", "get"),
            ("/stats", "get"),
            ("/api/capabilities", "get"),
            ("/metrics", "get"),
            ("/metrics/html", "get"),
            ("/api/v1/observability/alerts", "get"),
            ("/api/v1/observability/alerts/{id}/silence", "post"),
            ("/api/v1/observability/health", "get"),
            ("/api/v1/observability/provenance", "get"),
            ("/api/v1/license/status", "get"),
            ("/api/openapi.json", "get"),
            ("/entities", "get"),
            ("/entities", "post"),
            ("/entities/{key}", "get"),
            ("/entities/{key}", "put"),
            ("/entities/{key}", "delete"),
            ("/query", "post"),
            ("/query/aql", "post"),
            ("/api/v1/query/udfs", "post"),
            ("/api/v1/query/udfs", "get"),
            ("/api/v1/query/udfs/{name}", "get"),
            ("/api/v1/query/udfs/{name}", "delete"),
            ("/changefeed/compact", "post"),
            ("/graph/query/incremental", "post"),
            ("/graph/query/incremental/{handle}", "delete"),
            ("/graph/changes", "post"),
            ("/v2/query/stream", "get"),
            ("/api/v1/functions", "post"),
            ("/api/v1/functions", "get"),
            ("/api/v1/functions/{id}", "get"),
            ("/api/v1/functions/{id}", "put"),
            ("/api/v1/functions/{id}", "delete"),
            ("/api/v1/functions/{id}/invoke", "post"),
            ("/api/v1/functions/{id}/versions", "get"),
            ("/api/tasks", "post"),
            ("/api/tasks", "get"),
            ("/api/tasks/stats", "get"),
            ("/api/tasks/{id}", "get"),
            ("/api/tasks/{id}", "put"),
            ("/api/tasks/{id}", "delete"),
            ("/api/tasks/{id}/enable", "post"),
            ("/api/tasks/{id}/disable", "post"),
            ("/api/tasks/{id}/execute", "post"),
            ("/ui/tasks", "get"),
        }
        self.assertEqual(len(routes), 47)
        self.assertEqual(set(routes), expected)
        self.assertEqual(
            re.findall(r'^#include\s+"([^"]+)"', routes_source, re.MULTILINE),
            ["server/monitoring_api_handler.h", "server/openapi_route_registry.h"],
        )
        handler_source = (server / "monitoring_api_handler.cpp").read_text(encoding="utf-8")
        self.assertIn('#include "server/openapi_route_registry.h"', handler_source)
        self.assertIn("RouteRegistry::instance().buildOpenApiSpec", handler_source)


class MonolithicRuntimeSourceTests(unittest.TestCase):
    def test_transaction_wal_targets_link_owning_library(self) -> None:
        cmake = (REPO_ROOT / "tests" / "transaction" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        self.assertRegex(
            cmake,
            r"(?m)^if\(TARGET themis_sharding\)\n"
            r"    set\(_transaction_wal_library themis_sharding\)\n"
            r"else\(\)\n"
            r"    set\(_transaction_wal_library themis_core\)\n"
            r"endif\(\)",
        )
        self.assertNotIn("${THEMIS_ROOT_DIR}/src/sharding/wal_manager.cpp", cmake)
        for target in (
            "test_transaction_distributed_2pc_focused",
            "test_cross_coordinator_wal_recovery_focused",
            "test_grpc_rpc_adapter",
        ):
            with self.subTest(target=target):
                links = re.findall(
                    rf"target_link_libraries\({target} PRIVATE(.*?)\)",
                    cmake,
                    re.DOTALL,
                )
                self.assertTrue(links)
                self.assertTrue(
                    any("${_transaction_wal_library}" in link for link in links)
                )

    def test_transaction_process_target_links_base_only_when_available(self) -> None:
        cmake = (REPO_ROOT / "tests" / "transaction" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        self.assertRegex(
            cmake,
            r"(?ms)target_link_libraries\(test_transaction_process_crash_recovery PRIVATE"
            r"(?:(?!\)).)*\)\n"
            r"    if\(TARGET themis_base\)\n"
            r"        target_link_libraries\(test_transaction_process_crash_recovery PRIVATE themis_base\)\n"
            r"    endif\(\)",
        )
        primary_link = re.search(
            r"target_link_libraries\(test_transaction_process_crash_recovery PRIVATE(.*?)\)",
            cmake,
            re.DOTALL,
        )
        self.assertIsNotNone(primary_link)
        self.assertNotIn("themis_base", primary_link.group(1))
        self.assertRegex(
            cmake,
            r"(?m)^    if\(TARGET themis_sharding\)\n"
            r"        target_link_libraries\(test_transaction_process_crash_recovery PRIVATE themis_sharding\)\n"
            r"    else\(\)\n"
            r"        target_link_libraries\(test_transaction_process_crash_recovery PRIVATE themis_core\)\n"
            r"    endif\(\)",
        )

    def test_dis10_transport_target_links_monolithic_core(self) -> None:
        cmake = (REPO_ROOT / "tests" / "sharding" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        self.assertRegex(
            cmake,
            r"(?m)^    if\(THEMIS_BUILD_MODULAR AND TARGET themis_sharding\)\n"
            r"        target_link_libraries\(test_dis10_real_transport_process_recovery PRIVATE themis_sharding\)\n"
            r"    else\(\)\n"
            r"        target_link_libraries\(test_dis10_real_transport_process_recovery PRIVATE themis_core\)\n"
            r"    endif\(\)",
        )

    def test_participant_epoch_fencing_is_in_monolithic_core(self) -> None:
        cmake = MONOLITHIC_BUILD.read_text(encoding="utf-8")
        self.assertRegex(
            cmake,
            r"(?m)^if\(NOT THEMIS_BUILD_MODULAR\)\n"
            r"(?:(?!endif\(\)).*\n)*"
            r"    list\(APPEND THEMIS_CORE_SOURCES \.\./src/sharding/epoch_fencing\.cpp\)\n"
            r"(?:(?!endif\(\)).*\n)*endif\(\)",
        )
        self.assertIn("../src/sharding/epoch_fencing.cpp", MODULAR_BUILD.read_text(encoding="utf-8"))

    def test_shard_rpc_circuit_breaker_is_in_monolithic_core(self) -> None:
        cmake = MONOLITHIC_BUILD.read_text(encoding="utf-8")
        self.assertRegex(
            cmake,
            r"(?m)^if\(NOT THEMIS_BUILD_MODULAR\)\n"
            r"    list\(APPEND THEMIS_CORE_SOURCES \.\./src/sharding/circuit_breaker\.cpp\)\n"
            r"(?:(?!endif\(\)).*\n)*"
            r"endif\(\)",
        )
        self.assertIn("../src/sharding/circuit_breaker.cpp", MODULAR_BUILD.read_text(encoding="utf-8"))

    def test_runtime_dependencies_are_registered_with_their_consumers(self) -> None:
        cmake = MONOLITHIC_BUILD.read_text(encoding="utf-8")
        core = re.search(r"\bset\(THEMIS_CORE_SOURCES\s+(.*?)\n\s*\)", cmake, re.DOTALL)
        llm = re.search(
            r"(?m)^if\(THEMIS_ENABLE_LLM\)\n"
            r"    # Add LLM plugin source files\n"
            r"    target_sources\(themis_core PRIVATE\n(.*?)^    \)",
            cmake, re.DOTALL | re.MULTILINE,
        )
        self.assertIsNotNone(core)
        self.assertIsNotNone(llm)
        for block, sources in (
            (core.group(1), ("api/graphql_aql_resolver.cpp", "gpu/gpu_memory_manager_edition.cpp")),
            (llm.group(1), ("llm/prompt_policy.cpp", "llm/ssm_state_rocksdb_store.cpp",
                            "llm/token_quota_manager.cpp")),
        ):
            for source in sources:
                with self.subTest(source=source):
                    self.assertRegex(block, rf"(?m)^\s+\.\./src/{re.escape(source)}(?:\s*(?:#.*)?)?$")
                    self.assertEqual(len(re.findall(rf"(?m)^\s+\.\./src/{re.escape(source)}(?:\s|$)", block)), 1)

    def test_modular_base_and_storage_publish_zlib_dependencies(self) -> None:
        cmake = MODULAR_BUILD.read_text(encoding="utf-8")
        for module in ("base", "storage"):
            with self.subTest(module=module):
                start = cmake.index(f"    set(_themis_{module}_deps")
                end = cmake.index(f"    themis_add_module({module}", start)
                dependencies = cmake[start:end]
                self.assertIn(f"list(APPEND _themis_{module}_deps ZLIB::ZLIB)", dependencies)
                self.assertIn(f"list(APPEND _themis_{module}_deps ${{ZLIB_LIBRARY}})", dependencies)


@unittest.skipUnless(shutil.which("cmake"), "requires CMake")
class FocusedTestBaseLinkTests(unittest.TestCase):
    def test_base_link_requires_target_and_avoids_duplicates(self) -> None:
        cmake = (REPO_ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        start = cmake.index("    get_target_property(_existing_libs ${_tgt} LINK_LIBRARIES)",
                            cmake.index("# Ensure every focused executable has the baseline runtime libs"))
        end = cmake.index("    if(TARGET spdlog::spdlog)", start)
        block = cmake[start:end]
        for has_base, already_linked in ((False, False), (True, False), (True, True)):
            with self.subTest(has_base=has_base, already_linked=already_linked), tempfile.TemporaryDirectory(
                prefix="focused-test-base-"
            ) as tmp:
                root = Path(tmp)
                (root / "dummy.c").write_text("int main(void) { return 0; }\n")
                (root / "CMakeLists.txt").write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    "project(FocusedBase C)\n"
                    + ("add_library(themis_base INTERFACE)\n" if has_base else "")
                    + "add_executable(probe dummy.c)\n"
                    + ("target_link_libraries(probe PRIVATE themis_base)\n" if already_linked else "")
                    + "set(_tgt probe)\n" + block
                    + "get_target_property(result probe LINK_LIBRARIES)\n"
                    + 'file(WRITE "${CMAKE_BINARY_DIR}/links.txt" "${result}")\n'
                )
                subprocess.run(
                    ["cmake", "-S", str(root), "-B", str(root / "build")],
                    check=True, capture_output=True, text=True,
                )
                links = (root / "build" / "links.txt").read_text()
                self.assertEqual(links.count("themis_base"), 1 if has_base else 0)


@unittest.skipUnless(shutil.which("cmake"), "requires CMake")
class WindowsRuntimeDependencyFilterTests(unittest.TestCase):
    def test_core_modules_are_in_the_exported_runtime_dependency_set(self) -> None:
        cmake = MODULAR_BUILD.read_text(encoding="utf-8")
        start = cmake.index("    set(THEMIS_ALL_MODULES\n")
        end = cmake.index("\nendfunction()", start)
        module_list = cmake[start:end]
        for enabled in ("OFF", "ON"):
            with self.subTest(optional_modules=enabled), tempfile.TemporaryDirectory(
                prefix="runtime-modules-"
            ) as tmp:
                script = Path(tmp) / "modules.cmake"
                script.write_text(
                    "cmake_minimum_required(VERSION 3.20)\n"
                    + "".join(
                        f"set({name} {enabled})\n"
                        for name in (
                            "THEMIS_MODULE_LLM", "THEMIS_MODULE_LLM_SPLIT",
                            "THEMIS_MODULE_SHARDING", "THEMIS_MODULE_TIMESERIES",
                            "THEMIS_MODULE_GEO", "THEMIS_MODULE_GRAPH", "THEMIS_MODULE_CONTENT",
                        )
                    )
                    + "function(build_modules)\n" + module_list + "\nendfunction()\n"
                    + "build_modules()\n"
                    + "foreach(module IN ITEMS themis_base themis_storage themis_query "
                      "themis_security themis_transaction themis_network)\n"
                      "  if(NOT module IN_LIST THEMIS_ALL_MODULES)\n"
                      "    message(FATAL_ERROR \"Missing core module: ${module}\")\n"
                      "  endif()\n"
                      "endforeach()\n"
                      "if(NOT themis_ingestion IN_LIST THEMIS_ALL_MODULES)\n"
                      "  message(FATAL_ERROR \"Missing ingestion module\")\n"
                      "endif()\n"
                      f"if({enabled} AND NOT themis_llm IN_LIST THEMIS_ALL_MODULES)\n"
                      "  message(FATAL_ERROR \"Missing enabled optional module\")\n"
                      "endif()\n",
                    encoding="utf-8",
                )
                result = subprocess.run(
                    [shutil.which("cmake"), "-P", str(script)], capture_output=True, text=True
                )
                self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)

        install = MONOLITHIC_BUILD.read_text(encoding="utf-8")
        self.assertRegex(
            install,
            re.compile(
                r"foreach\(_themis_mod_target IN LISTS THEMIS_ALL_MODULES\).*?"
                r"install\(TARGETS \$\{_themis_modular_install_targets\}\s+"
                r"\$\{_themis_runtime_dep_install_arg\}",
                re.DOTALL,
            ),
        )

    def test_system32_filter_handles_windows_path_separators(self) -> None:
        cmake = MONOLITHIC_BUILD.read_text(encoding="utf-8")
        install = re.search(
            r"install\(RUNTIME_DEPENDENCY_SET themis_runtime_deps\b(.*?)\n\s*\)",
            cmake, re.DOTALL,
        )
        self.assertIsNotNone(install)
        self.assertIn("${THEMIS_WINDOWS_SYSTEM_PATH_REGEXES}", install.group(1))
        policy = REPO_ROOT / "cmake" / "packaging" / "WindowsRuntimePolicy.cmake"
        self.assertIn('include("${THEMIS_ROOT_DIR}/cmake/packaging/WindowsRuntimePolicy.cmake")', cmake)
        body = f"""set(ENV{{SystemRoot}} "C:/Windows")
include("{policy.as_posix()}")
foreach(path IN ITEMS
    [[C:\\Windows\\system32/kernel32.dll]]
    [[C:/Windows/System32/KERNEL32.DLL]]
    [[C:\\Windows\\system32\\kernel32.dll]])
    set(matched FALSE)
    foreach(filter IN LISTS THEMIS_WINDOWS_SYSTEM_PATH_REGEXES)
        if(path MATCHES "${{filter}}")
            set(matched TRUE)
        endif()
    endforeach()
    if(NOT matched)
        message(FATAL_ERROR "System path was not excluded: ${{path}}")
    endif()
endforeach()
foreach(path IN ITEMS
    [[D:/project/bin/thirdparty.dll]]
    [[C:/Windows/system32extra/kernel32.dll]])
    foreach(filter IN LISTS THEMIS_WINDOWS_SYSTEM_PATH_REGEXES)
        if(path MATCHES "${{filter}}")
            message(FATAL_ERROR "Non-system path was excluded: ${{path}}")
        endif()
    endforeach()
endforeach()
"""
        with tempfile.TemporaryDirectory(prefix="runtime-filter-") as tmp:
            script = Path(tmp) / "filter.cmake"
            script.write_text(body, encoding="utf-8")
            result = subprocess.run(
                [shutil.which("cmake"), "-P", str(script)], capture_output=True, text=True
            )
        self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)


class MainlineWindowsMatrixTests(unittest.TestCase):
    def test_windows_release_build_is_serial_with_independent_configure_concurrency(self) -> None:
        workflow = WORKFLOW.read_text(encoding="utf-8")
        script = workflow.split("python3 - <<'PY' >> \"$GITHUB_OUTPUT\"\n", 1)[1]
        script = textwrap.dedent(script.split("\n          PY", 1)[0])
        env = os.environ.copy()
        env.pop("WINDOWS_DEPENDENCY_CONCURRENCY", None)
        env.update(
            BUILD_MATRIX="windows-amd64-only", OS_SELECTOR="windows", ARCH_SELECTOR="amd64",
            EDITION="community", BUILD_TYPE="Release", PACKAGING="auto",
            DISTRIBUTION="github", RUN_NUMBER="1", SOURCE_SHA="a" * 40,
        )
        result = subprocess.run([sys.executable, "-c", script], env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, msg=result.stdout + result.stderr)
        matrix_line = next(line for line in result.stdout.splitlines() if line.startswith("matrix="))
        entries = json.loads(matrix_line.split("=", 1)[1])["include"]
        self.assertEqual([entry["id"] for entry in entries], ["windows-amd64"])
        entry = entries[0]
        self.assertEqual(entry["release_manifest"]["source_sha"], "a" * 40)
        for key, concurrency in (("configure_command", "4"), ("build_command", "1")):
            with self.subTest(command=key):
                command = entry[key]
                self.assertEqual(re.findall(r"export VCPKG_MAX_CONCURRENCY=(\d+)", command), [concurrency])
                self.assertEqual(re.findall(r"export CMAKE_BUILD_PARALLEL_LEVEL=(\d+)", command), [concurrency])
        self.assertRegex(entry["configure_command"], r"cmake --preset windows-release\b")
        self.assertRegex(entry["build_command"], r"cmake --build --preset windows-release --parallel 1\b")
        self.assertNotRegex(entry["build_command"], r"--parallel\s+[2-9]\d*")


if __name__ == "__main__":
    unittest.main()
