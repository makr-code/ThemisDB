"""Exercise selected CTest registrations without the full dependency build."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]

def temporary_directory(prefix: str):
    root = os.environ.get("THEMIS_TEST_TMP")
    if root:
        temporary_root = Path(root)
    elif os.name == "nt" and Path("F:/").exists():
        temporary_root = Path(
            "F:/CopilotSessionBuilds/benchmark-ctest-registration-tests"
        )
    else:
        return tempfile.TemporaryDirectory(prefix=prefix)
    temporary_root.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix=prefix, dir=temporary_root)


@unittest.skipUnless(
    all(shutil.which(tool) for tool in ("cmake", "ctest", "ninja")),
    "CMake, CTest and Ninja are required",
)
class CMakeRegistrationContracts(unittest.TestCase):
    def test_optional_ggml_bridge_is_owned_and_linked_by_storage(self):
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(encoding="utf-8")
        root = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")

        self.assertIn(
            "$<$<BOOL:${THEMIS_HAS_GGML}>:../src/storage/ggml_tensor_bridge.cpp>",
            modular,
        )
        self.assertIn("list(APPEND _themis_storage_deps ggml::ggml)", modular)
        self.assertIn(
            "target_compile_definitions(themis_storage PRIVATE THEMIS_ENABLE_GGML_BRIDGE=1)",
            modular,
        )
        storage_tests = (ROOT / "tests" / "storage" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            "target_link_libraries(${_target} PRIVATE ggml::ggml)",
            storage_tests,
        )
        self.assertIn(
            "if(NOT TARGET ggml::ggml)",
            modular,
        )
        self.assertIn(
            "THEMIS_HAS_GGML=ON requested but ggml was not found",
            root,
        )

    def test_embedded_llm_uses_canonical_facade_contract(self):
        header = (ROOT / "include" / "llm" / "embedded_llm.h").read_text(
            encoding="utf-8"
        )
        implementation = (ROOT / "src" / "llm" / "embedded_llm.cpp").read_text(
            encoding="utf-8"
        )
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(
            encoding="utf-8"
        )

        self.assertIn(
            "[[nodiscard]] MultiLoRAManager* loraManager() noexcept;", header
        )
        self.assertIn(
            "[[nodiscard]] const MultiLoRAManager* loraManager() const noexcept;",
            header,
        )
        self.assertRegex(
            implementation,
            r"MultiLoRAManager\*\s+EmbeddedLLM::loraManager\(\)\s+noexcept\s*"
            r"\{\s*return wrapper_ \? wrapper_->loraManager\(\) : nullptr;\s*\}",
        )
        self.assertRegex(
            implementation,
            r"const MultiLoRAManager\*\s+EmbeddedLLM::loraManager\(\)\s+const\s+"
            r"noexcept\s*\{\s*return wrapper_ \? static_cast<const LlamaWrapper&>"
            r"\(\*wrapper_\)\.loraManager\(\) : nullptr;\s*\}",
        )
        self.assertIn("../src/llm/embedded_llm.cpp", modular)
        self.assertNotIn("../src/llm/embedded_llm_stub.cpp", modular)

    def test_windows_autofocused_tests_keep_gtest_main_in_executable(self):
        module_files = (
            ROOT / "tests" / "lib" / "CMakeLists.txt",
            ROOT / "tests" / "transaction" / "CMakeLists.txt",
        )

        for cmake_file in module_files:
            with self.subTest(module=cmake_file.parent.name):
                contents = cmake_file.read_text(encoding="utf-8")
                self.assertIn("if(WIN32)", contents)
                self.assertIn(
                    'target_sources(${_target} PRIVATE',
                    contents,
                )
                self.assertIn(
                    '"${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"',
                    contents,
                )
                self.assertIn(
                    "list(REMOVE_ITEM",
                    contents,
                )
                self.assertIn(
                    "GTest::gtest_main",
                    contents,
                )

    def test_query_lora_provider_uses_lightweight_factory_boundary(self):
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(encoding="utf-8")
        query_source = (
            ROOT / "src" / "query" / "functions" / "lora_functions.cpp"
        ).read_text(encoding="utf-8")
        query = modular[modular.index("    themis_add_module(query\n"):]
        llm = modular[modular.index("        themis_add_module(llm\n"):]
        self.assertIn("STATIC_MODULE", query[:query.index("    )")])
        self.assertIn("STATIC_MODULE", llm[:llm.index("        )")])
        self.assertIn("themis_query", llm[:llm.index("        )")])
        self.assertIn("../src/query/functions/lora_functions.cpp", modular)
        self.assertIn("../src/llm/lora_framework/lora_orchestrator.cpp", modular)
        modular_lines = {line.strip() for line in modular.splitlines()}
        self.assertIn(
            "target_link_libraries(themis_query PUBLIC themis_llm_api)",
            modular_lines,
        )
        self.assertIn(
            "target_link_libraries(themis_query PUBLIC themis_llm)", modular_lines
        )
        self.assertNotIn(
            "target_link_libraries(themis_query PUBLIC themis_llm_ext)", modular_lines
        )
        self.assertIn("return themis::llm::createLoRAOrchestrator();", query_source)
        self.assertNotIn("std::make_shared<themis::llm::lora::LoRAOrchestrator", query_source)

        with temporary_directory("themis-lora-link-") as directory:
            source = Path(directory)
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(LoraLinkOrder CXX)\n"
                "add_library(themis_query STATIC query.cpp)\n"
                "add_library(themis_llm STATIC llm.cpp)\n"
                "add_library(themis_llm_api STATIC api.cpp)\n"
                "target_link_libraries(themis_llm PUBLIC themis_query)\n"
                "target_link_libraries(themis_query PUBLIC themis_llm_api)\n"
                "if(SPLIT_LLM)\n"
                "  add_library(themis_llm_ext STATIC provider.cpp)\n"
                "  target_link_libraries(themis_llm_ext PUBLIC themis_llm themis_query)\n"
                "endif()\n"
                "add_executable(demo main.cpp)\n"
                "target_link_libraries(demo PRIVATE themis_query themis_llm_api)\n",
                encoding="utf-8",
            )
            (source / "query.cpp").write_text(
                "int lora_provider(); int query() { return lora_provider(); }\n",
                encoding="utf-8",
            )
            (source / "llm.cpp").write_text(
                "int llm_anchor() { return 0; }\n",
                encoding="utf-8",
            )
            (source / "provider.cpp").write_text(
                "int lora_provider() { return 0; }\n",
                encoding="utf-8",
            )
            (source / "api.cpp").write_text(
                "int lora_provider() { return 0; }\n",
                encoding="utf-8",
            )
            (source / "main.cpp").write_text(
                "int query(); int main() { return query(); }\n",
                encoding="utf-8",
            )
            for split in (False, True):
                with self.subTest(split=split):
                    build = source / f"build-{split}"
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                         f"-DSPLIT_LLM={'ON' if split else 'OFF'}"],
                        check=True, text=True, capture_output=True,
                    )
                    subprocess.run(
                        ["cmake", "--build", str(build)],
                        check=True, text=True, capture_output=True,
                    )
                    subprocess.run([str(build / "demo")], check=True)

    def test_modular_network_and_storage_link_contracts_are_complete_on_windows(self):
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(encoding="utf-8")
        self.assertIn(
            "../src/scraper/scraper_config.cpp",
            modular,
        )
        storage = modular[modular.index("    # MSVC cannot generate an import library"):]
        self.assertIn("if(MSVC)", storage)
        self.assertIn("STATIC_MODULE", storage[:storage.index("    if(THEMIS_ENABLE_DISKANN)")])

        network = modular[modular.index("set(THEMIS_NETWORK_SOURCES"):]
        network = network[:network.index("if(THEMIS_ENABLE_MCP)")]
        self.assertIn("../src/scraper/scraper_config.cpp", network)
        self.assertIn("../src/server/scraper_plugin_api_handler.cpp", network)
        for relative in (
            Path("include/themis/export.h"),
            Path("include/themis/base/export.h"),
        ):
            self.assertIn(
                "defined(THEMIS_STORAGE_STATIC)",
                (ROOT / relative).read_text(encoding="utf-8"),
            )
        benchmarks = (ROOT / "benchmarks" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        standalone = benchmarks[
            benchmarks.index('if(target_name STREQUAL "bench_dk_release_gates")'):
            benchmarks.index("    # Propagate module-specific deps", 1)
        ]
        self.assertNotIn("_benchmark_runtime_target", standalone.split("else()", 1)[0])
        self.assertIn("${BENCHMARK_LIBS}", standalone)

        ingress = (
            ROOT / "tests" / "server" / "test_route_authorization_ingress.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn("audit_config.enable_hash_chain = false", ingress)
        self.assertIn("config.audit_logger = audit_logger", ingress)

        audit_hardening = (
            ROOT / "tests" / "utils" / "test_utils_audit_logger_hardening.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn("makeSigner()", audit_hardening)
        self.assertNotIn(
            "std::shared_ptr<VCCPKIClient>{}",
            audit_hardening,
        )

        tinyllama = (
            ROOT / "tests" / "llm" / "test_llm_tinyllama_inference.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn("cfg.placement_request =", tinyllama)
        self.assertIn("cpuPlacementRequest", tinyllama)
        embedded = (ROOT / "src" / "llm" / "embedded_llm.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            'load_config["placement_request"] = config.placement_request',
            embedded,
        )

        cmake_root = (ROOT / "cmake" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            "add_library(yaml-cpp::yaml-cpp ALIAS yaml-cpp)",
            cmake_root,
        )

    def test_docs_assistant_aql_integration_is_owned_by_llm_core(self):
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(
            encoding="utf-8"
        )
        query_sources = modular.split("set(THEMIS_QUERY_SOURCES", 1)[1].split(
            "set(THEMIS_SECURITY_SOURCES", 1
        )[0]
        llm_ownership = modular.split(
            "# Keep the documentation assistant implementation in the core library",
            1,
        )[1].split("endif()", 1)[0]

        self.assertNotIn(
            "../src/aql/docs_assistant_functions.cpp",
            query_sources,
        )
        self.assertIn(
            "list(APPEND THEMIS_LLM_CORE_SOURCES "
            "../src/aql/docs_assistant_functions.cpp)",
            llm_ownership,
        )
        self.assertIn(
            "list(APPEND THEMIS_LLM_CORE_SOURCES ../src/llm/docs_assistant.cpp)",
            llm_ownership,
        )

    @unittest.skipUnless(
        sys.platform.startswith("linux") and shutil.which("g++") and shutil.which("ld.bfd"),
        "GNU C++ and GNU bfd linker are required",
    )
    def test_docs_assistant_query_llm_archive_cycle(self):
        modular = (ROOT / "cmake" / "ModularBuild.cmake").read_text(encoding="utf-8")
        llm = modular.split("        themis_add_module(llm\n", 1)[1]
        llm = llm.split("        target_link_libraries(themis_llm PUBLIC themis_agent_skills)", 1)[0]
        edge = "target_link_libraries(themis_query PUBLIC themis_llm)"
        self.assertIn(edge, llm)
        self.assertIn("themis_query", llm.split("        )", 1)[0])

        with temporary_directory("themis-docs-link-") as directory:
            source = Path(directory)
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(DocsLinkOrder CXX)\n"
                "add_library(themis_query STATIC query.cpp bridge.cpp)\n"
                "add_library(themis_llm STATIC anchor.cpp docs.cpp assistant.cpp)\n"
                "target_link_libraries(themis_llm PUBLIC themis_query)\n"
                "if(FIXED)\n"
                f"  {edge}\n"
                "endif()\n"
                "if(SPLIT_LLM)\n"
                "  add_library(themis_llm_ext STATIC ext.cpp)\n"
                "  target_link_libraries(themis_llm_ext PUBLIC themis_llm themis_query)\n"
                "endif()\n"
                "add_executable(demo main.cpp)\n"
                "target_link_libraries(demo PRIVATE themis_llm themis_query)\n"
                "if(SPLIT_LLM)\n"
                "  target_link_libraries(demo PRIVATE themis_llm_ext)\n"
                "endif()\n",
                encoding="utf-8",
            )
            for name, contents in {
                "main.cpp": "int anchor(); int registration(); int main() { return anchor() + registration(); }\n",
                "anchor.cpp": "int anchor() { return 0; }\n",
                "query.cpp": "int registerBridge(); int registration() { return registerBridge(); }\n",
                "bridge.cpp": "int getDocs(); int setClassifier(); int registerBridge() { return getDocs() + setClassifier(); }\n",
                "docs.cpp": "int assistant(); int getDocs() { return assistant(); } int setClassifier() { return 0; }\n",
                "assistant.cpp": "int assistant() { return 0; }\n",
                "ext.cpp": "int extension() { return 0; }\n",
            }.items():
                (source / name).write_text(contents, encoding="utf-8")
            for split in (False, True):
                for fixed in ((False, True) if not split else (True,)):
                    with self.subTest(split=split, fixed=fixed):
                        build = source / f"build-{split}-{fixed}"
                        subprocess.run(
                            ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                             f"-DSPLIT_LLM={'ON' if split else 'OFF'}",
                             f"-DFIXED={'ON' if fixed else 'OFF'}",
                             f"-DCMAKE_CXX_COMPILER={shutil.which('g++')}",
                             "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=bfd"],
                            check=True, text=True, capture_output=True,
                        )
                        result = subprocess.run(
                            ["cmake", "--build", str(build)],
                            text=True, capture_output=True,
                        )
                        if fixed:
                            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                            subprocess.run([str(build / "demo")], check=True)
                        else:
                            self.assertNotEqual(result.returncode, 0)
                            self.assertIn("undefined reference", result.stdout + result.stderr)

    def test_optional_openmp_dependency_is_quiet_when_unavailable(self):
        dependencies = (ROOT / "cmake" / "Dependencies.cmake").read_text(encoding="utf-8")

        self.assertEqual(dependencies.count("find_package(OpenMP QUIET)"), 2)
        self.assertNotIn(
            'message(WARNING "OpenMP not found',
            dependencies,
        )
        self.assertRegex(
            dependencies,
            r'if\(OpenMP_FOUND\)[\s\S]*?else\(\)[\s\S]*?'
            r'set\(GGML_OPENMP OFF CACHE BOOL '
            r'"Disable unavailable OpenMP backend in llama\.cpp" FORCE\)',
        )

    def test_optional_hnswlib_dependency_is_quiet_when_unavailable(self):
        cmake_lists = (ROOT / "cmake" / "CMakeLists.txt").read_text(encoding="utf-8")
        dependencies = (ROOT / "cmake" / "Dependencies.cmake").read_text(encoding="utf-8")

        self.assertIn("find_package(hnswlib QUIET CONFIG)", cmake_lists)
        self.assertIn("find_package(hnswlib QUIET CONFIG)", dependencies)
        self.assertNotIn("find_package(hnswlib CONFIG)", cmake_lists)

    def test_llm_raid_ctest_requires_llm_and_explicit_model_configuration(self):
        benchmark_cmake = (ROOT / "benchmarks" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        raid_source = (
            ROOT / "benchmarks" / "llm" / "bench_llm_raid_pipeline.cpp"
        ).read_text(encoding="utf-8")
        raid_start = benchmark_cmake.index("# LLM+RAID Pipeline Benchmarks")
        target_block = benchmark_cmake[
            raid_start:benchmark_cmake.index("if(TARGET bench_llm_raid_pipeline)")
        ]
        ctest_start = benchmark_cmake.index(
            "if(TARGET bench_llm_raid_pipeline)", raid_start
        )
        ctest_block = benchmark_cmake[
            ctest_start:benchmark_cmake.index(
                "if(TARGET bench_llm_response_cache)", ctest_start
            )
        ]

        self.assertIn("if(THEMIS_ENABLE_LLM AND", target_block)
        self.assertNotIn(
            "EXTRA_ARGS",
            ctest_block,
        )
        self.assertIn("EXTRA_LABELS release_critical", ctest_block)
        self.assertIn("std::getenv(\"THEMIS_LLM_MODEL_PATH\")", raid_source)
        self.assertIn("std::getenv(\"THEMIS_MODEL_DIR\")", raid_source)
        self.assertIn("if (model_configured_)", raid_source)

    def test_benchmark_targets_respect_modular_http_feature_boundaries(self):
        benchmark_cmake = (ROOT / "benchmarks" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        server_cmake = (ROOT / "benchmarks" / "server" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )

        self.assertIn(
            "if(THEMIS_ENABLE_HTTP_SERVER AND\n"
            '   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench_api_endpoints.cpp")',
            server_cmake,
        )
        self.assertIn(
            "target_link_libraries(bench_task_scheduler PRIVATE themis_network)",
            benchmark_cmake,
        )
        self.assertIn(
            "${CMAKE_SOURCE_DIR}/src/scheduler/task_scheduler.cpp",
            benchmark_cmake,
        )
        self.assertIn(
            "${CMAKE_SOURCE_DIR}/src/ai/ai_plugin_generator.cpp",
            benchmark_cmake,
        )
        self.assertIn(
            "if(_candidate MATCHES \"(^|/)llm/\")",
            benchmark_cmake,
        )
        self.assertIn(
            "if(THEMIS_ENABLE_LLM AND\n"
            '   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/llm/bench_lora_framework.cpp")',
            benchmark_cmake,
        )
        self.assertIn(
            "if(THEMIS_ENABLE_VOICE_ASSISTANT AND\n"
            '   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/voice/bench_voice_session_lifecycle.cpp")',
            benchmark_cmake,
        )
        self.assertIn(
            "if(THEMIS_ENABLE_LLM AND\n"
            '   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/rag/bench_rag_evaluation.cpp")',
            benchmark_cmake,
        )
        training_cmake = (
            ROOT / "benchmarks" / "training" / "CMakeLists.txt"
        ).read_text(encoding="utf-8")
        self.assertIn(
            'if(_stem STREQUAL "bench_lora_data_paths" AND NOT THEMIS_ENABLE_LLM)',
            training_cmake,
        )

    def test_benchmark_registration_avoids_duplicate_security_targets_and_uses_build_temp(self):
        security_cmake = (
            ROOT / "benchmarks" / "security" / "CMakeLists.txt"
        ).read_text(encoding="utf-8")
        policy = (
            ROOT / "benchmarks" / "cmake" / "BenchmarkPolicy.cmake"
        ).read_text(encoding="utf-8")

        self.assertIn("if(TARGET ${_stem} OR _stem IN_LIST", security_cmake)
        self.assertIn("bench_audit_export_gates", security_cmake)
        self.assertIn("ENVIRONMENT", policy)
        self.assertIn("TEMP=${CMAKE_BINARY_DIR}/themis_tmp", policy)
        self.assertIn("TMP=${CMAKE_BINARY_DIR}/themis_tmp", policy)

    def test_hardware_baseline_is_independent_and_vulkan_optional(self):
        benchmark_cmake = (ROOT / "benchmarks" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        hardware_source = (
            ROOT / "benchmarks" / "hardware" / "bench_hardware_baseline.cpp"
        ).read_text(encoding="utf-8")

        self.assertIn("bench_hardware_baseline", benchmark_cmake)
        self.assertIn("if(TARGET Vulkan::Vulkan)", benchmark_cmake)
        self.assertIn("vulkan_context.cpp", benchmark_cmake)
        self.assertIn("vulkan_buffer.cpp", benchmark_cmake)
        self.assertIn("THEMIS_HW_NVME_PATH", hardware_source)
        self.assertIn("THEMIS_HW_SATA_PATH", hardware_source)
        self.assertIn("BM_VulkanDeviceMemoryBandwidth", hardware_source)
        self.assertIn("BM_VulkanHostDeviceTransfer", hardware_source)

    def test_mainline_system_workflows_install_simdjson(self):
        workflows = [
            ROOT / ".github" / "workflows" / "reusable-mainline-validation-gates.yml",
            ROOT / ".github" / "workflows" / "reusable-benchmark-runner.yml",
        ]

        for workflow in workflows:
            with self.subTest(workflow=workflow.name):
                contents = workflow.read_text(encoding="utf-8")
                self.assertIn("libsimdjson-dev", contents)

        macos_gate = workflows[0].read_text(encoding="utf-8")
        self.assertRegex(macos_gate, r"brew install[^\n]*simdjson")
        
    def test_optional_faiss_dependency_is_quiet_when_unavailable(self):
        cmake_lists = (ROOT / "cmake" / "CMakeLists.txt").read_text(encoding="utf-8")

        self.assertIn("find_package(faiss QUIET CONFIG)", cmake_lists)
        self.assertNotIn("find_package(faiss CONFIG)", cmake_lists)

    def test_optional_curl_dependency_uses_quiet_module_discovery(self):
        cmake_lists = (ROOT / "cmake" / "CMakeLists.txt").read_text(encoding="utf-8")
        dependencies = (ROOT / "cmake" / "Dependencies.cmake").read_text(encoding="utf-8")

        for source in (cmake_lists, dependencies):
            self.assertIn("find_package(CURL QUIET MODULE)", source)
            self.assertNotIn("find_package(CURL QUIET CONFIG)", source)
            self.assertNotIn("find_package(CURL CONFIG)", source)

    def test_analytics_gap_closure_registers_expert_system_sources(self):
        with temporary_directory("themis-analytics-registration-") as directory:
            source = Path(directory) / "src"
            analytics = source / "analytics"
            analytics.mkdir(parents=True)
            shutil.copyfile(ROOT / "tests" / "analytics" / "CMakeLists.txt",
                            analytics / "CMakeLists.txt")
            for name in ("test_analytics_gap_closure.cpp", "test_streaming_join.cpp"):
                (analytics / name).touch()
            (source / "CMakeLists.txt").write_text(
                f"""cmake_minimum_required(VERSION 3.20)
project(AnalyticsRegistrationContracts NONE)
set(THEMIS_ROOT_DIR [[{ROOT}]])
add_library(themis_core INTERFACE)
add_library(spdlog::spdlog INTERFACE IMPORTED)
add_library(Threads::Threads INTERFACE IMPORTED)
if(ENABLE_ANALYTICS)
    add_library(themis_analytics INTERFACE)
endif()
function(add_executable target)
    add_library(${{target}} INTERFACE)
    target_sources(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_include_directories target visibility)
    _target_include_directories(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_link_libraries target visibility)
    _target_link_libraries(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_compile_definitions)
endfunction()
function(themis_register_module_focused_test)
endfunction()
add_subdirectory(analytics)
get_target_property(gap_sources module_analytics_test_analytics_gap_closure_focused INTERFACE_SOURCES)
get_target_property(join_sources module_analytics_test_streaming_join_focused INTERFACE_SOURCES)
foreach(stem IN ITEMS expert_system_engine knowledge_base model_serving automl)
    set(impl "${{THEMIS_ROOT_DIR}}/src/analytics/${{stem}}.cpp")
    if(NOT impl IN_LIST gap_sources OR impl IN_LIST join_sources)
        message(FATAL_ERROR "Incorrect analytics source registration: ${{impl}}")
    endif()
endforeach()
""",
                encoding="utf-8",
            )
            for enabled in (False, True):
                with self.subTest(analytics_enabled=enabled):
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(Path(directory) / f"build-{enabled}"),
                         "-G", "Ninja", f"-DENABLE_ANALYTICS={'ON' if enabled else 'OFF'}"],
                        text=True, capture_output=True, check=True,
                    )

    def test_retired_adapter_sync_source_is_absent_and_checker_is_registered(self):
        implementation = "../src/llm/lora_framework/adapter_sync_manager.cpp"
        modular_lines = {
            line.strip()
            for line in (ROOT / "cmake" / "ModularBuild.cmake")
            .read_text(encoding="utf-8")
            .splitlines()
        }
        monolithic_lines = {
            line.strip()
            for line in (ROOT / "cmake" / "CMakeLists.txt")
            .read_text(encoding="utf-8")
            .splitlines()
        }
        self.assertNotIn(implementation, modular_lines)
        self.assertNotIn(implementation, monolithic_lines)

        test_cmake = (ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn(
            'if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_adapter_sync.cpp")',
            test_cmake,
        )
        selection = test_cmake[
            test_cmake.index("file(GLOB_RECURSE ALL_TEST_SOURCES"):
            test_cmake.index("# Focused-only tests currently requiring")
        ].replace("${CMAKE_CURRENT_SOURCE_DIR}", (ROOT / "tests").as_posix())
        with tempfile.TemporaryDirectory(prefix="themis-adapter-registration-") as directory:
            source = Path(directory) / "src"
            source.mkdir()
            (source / "CMakeLists.txt").write_text(
                f"""cmake_minimum_required(VERSION 3.20)
project(AdapterRegistration NONE)
file(TO_CMAKE_PATH [[{ROOT}]] THEMIS_ROOT_DIR)
{selection}
if(EXISTS "${{THEMIS_ROOT_DIR}}/tests/test_adapter_sync.cpp")
    message(FATAL_ERROR "Retired adapter sender test source still exists")
endif()
function(add_executable target)
    add_library(${{target}} INTERFACE)
    target_sources(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_include_directories)
endfunction()
function(target_link_libraries)
endfunction()
function(target_compile_definitions)
endfunction()
function(themis_register_module_focused_test)
    cmake_parse_arguments(TEST "" "NAME;TARGET" "" ${{ARGN}})
    set_property(GLOBAL PROPERTY registered_adapter_test "${{TEST_NAME}};${{TEST_TARGET}}")
endfunction()
add_subdirectory("${{THEMIS_ROOT_DIR}}/tests/adapter" adapter)
get_target_property(checker_sources module_adapter_consistency_checker_focused INTERFACE_SOURCES)
get_property(registered GLOBAL PROPERTY registered_adapter_test)
if(NOT "${{THEMIS_ROOT_DIR}}/tests/adapter/test_adapter_consistency_checker.cpp" IN_LIST checker_sources
   OR NOT "${{THEMIS_ROOT_DIR}}/src/llm/lora_framework/adapter_consistency_checker.cpp" IN_LIST checker_sources
   OR NOT registered STREQUAL "adapter_consistency_checker_FocusedTests;module_adapter_consistency_checker_focused")
    message(FATAL_ERROR
        "Adapter consistency checker coverage is missing: "
        "sources=${{checker_sources}} registered=${{registered}}")
endif()
""",
                encoding="utf-8",
            )
            for enabled in (False, True):
                with self.subTest(llm_enabled=enabled):
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(Path(directory) / f"build-{enabled}"),
                         "-G", "Ninja", f"-DTHEMIS_ENABLE_LLM={'ON' if enabled else 'OFF'}"],
                        text=True, capture_output=True, check=True,
                    )

    def test_unified_rag_sources_do_not_duplicate_suites(self):
        test_cmake = (ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        selection = test_cmake[
            test_cmake.index("file(GLOB_RECURSE ALL_TEST_SOURCES"):
            test_cmake.index("# Additional GoogleTest sources")
        ]
        prompt = test_cmake[
            test_cmake.index("set(_themis_reincluded_prompt_tests\n"):
            test_cmake.index("# Re-include additional prompt_engineering tests")
        ]
        llm = test_cmake[
            test_cmake.index("if(THEMIS_ENABLE_LLM)\n    target_sources(themis_tests PRIVATE\n        ${CMAKE_CURRENT_SOURCE_DIR}/test_prompt_evaluator.cpp"):
            test_cmake.index("# Re-include the ROCm/HIP backend test")
        ]
        phase11 = (ROOT / "tests" / "test_phase11_lifecycle.cpp").read_text(encoding="utf-8")
        self.assertNotRegex(phase11, r"\bint\s+main\s*\(")
        self.assertIn("TEST(RAGPhase11LifecycleTest, CompleteLifecycle)", phase11)

        with temporary_directory("themis-unified-rag-") as directory:
            source = Path(directory) / "src"
            source.mkdir()
            cmake_source = selection + """
add_library(themis_tests INTERFACE)
function(target_sources target visibility)
    _target_sources(${target} INTERFACE ${ARGN})
endfunction()
""" + prompt + llm + """
get_target_property(reincluded themis_tests INTERFACE_SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/sources.txt" "${ALL_TEST_SOURCES};${reincluded}")
"""
            cmake_source = cmake_source.replace(
                "${CMAKE_CURRENT_SOURCE_DIR}", (ROOT / "tests").as_posix()
            )
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(UnifiedRagSources NONE)\n" + cmake_source,
                encoding="utf-8",
            )
            for enabled in (False, True):
                with self.subTest(llm_enabled=enabled):
                    build = Path(directory) / f"build-{enabled}"
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                         f"-DTHEMIS_ENABLE_LLM={'ON' if enabled else 'OFF'}"],
                        text=True, capture_output=True, check=True,
                    )
                    sources = (build / "sources.txt").read_text(encoding="utf-8").split(";")
                    for stem, expected in (("builder", 1), ("injection", int(enabled))):
                        root_copy = (ROOT / "tests" / f"test_rag_prompt_{stem}.cpp").as_posix()
                        module_copy = (
                            ROOT / "tests" / "rag" / f"test_rag_prompt_{stem}.cpp"
                        ).as_posix()
                        self.assertNotIn(root_copy, sources)
                        self.assertEqual(sources.count(module_copy), expected)

    def test_shader_integrity_source_is_module_target_only(self):
        self.assertFalse(
            (ROOT / "tests" / "test_shader_integrity.cpp").exists(),
            "shader integrity tests must have one active source",
        )
        test_cmake = (ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertNotIn(
            "${CMAKE_CURRENT_SOURCE_DIR}/shader/test_shader_integrity.cpp",
            test_cmake,
            "shader integrity must be owned only by its module target",
        )
        selection = test_cmake[
            test_cmake.index("file(GLOB_RECURSE ALL_TEST_SOURCES"):
            test_cmake.index("# These implementation-bridge suites")
        ]
        shader = (ROOT / "tests" / "shader" / "CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        with tempfile.TemporaryDirectory(prefix="themis-unified-shader-") as directory:
            source = Path(directory) / "src"
            source.mkdir()
            cmake_source = """
function(add_executable target)
    add_library(${target} INTERFACE)
    _target_sources(${target} INTERFACE ${ARGN})
endfunction()
function(target_link_libraries)
endfunction()
function(target_include_directories)
endfunction()
function(target_compile_definitions)
endfunction()
function(themis_register_module_focused_test)
endfunction()
""" + selection.replace(
                "${CMAKE_CURRENT_SOURCE_DIR}", (ROOT / "tests").as_posix()
            ) + shader.replace(
                "${CMAKE_CURRENT_SOURCE_DIR}", (ROOT / "tests" / "shader").as_posix()
            ) + """
get_target_property(unified themis_tests INTERFACE_SOURCES)
get_target_property(module module_shader_test_shader_integrity_focused INTERFACE_SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/unified.txt" "${unified}")
file(WRITE "${CMAKE_BINARY_DIR}/module.txt" "${module}")
"""
            cmake_source = """
cmake_minimum_required(VERSION 3.20)
project(UnifiedShaderSources NONE)
add_library(themis_tests INTERFACE)
function(target_sources target visibility)
    _target_sources(${target} INTERFACE ${ARGN})
endfunction()
""" + cmake_source
            (source / "CMakeLists.txt").write_text(
                cmake_source,
                encoding="utf-8",
            )
            build = Path(directory) / "build"
            subprocess.run(
                ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja"],
                text=True, capture_output=True, check=True,
            )
            unified_sources = (
                build / "unified.txt"
            ).read_text(encoding="utf-8").split(";")
            module_sources = (
                build / "module.txt"
            ).read_text(encoding="utf-8").split(";")
            self.assertFalse(
                [
                    path
                    for path in unified_sources
                    if path.endswith("/test_shader_integrity.cpp")
                ],
                "module-local shader tests must not be linked into themis_tests",
            )
            self.assertEqual(
                [
                    path
                    for path in module_sources
                    if path.endswith("/test_shader_integrity.cpp")
                ],
                [(ROOT / "tests" / "shader" / "test_shader_integrity.cpp").as_posix()],
            )

    def test_module_dependencies_and_scraper_includes(self):
        test_sources = {
            "chaos": ("test_chaos_network.cpp",),
            "content": ("test_content_metrics.cpp",),
            "ethics": ("test_ethics_ai_pipeline.cpp",),
            "scraper": ("test_scraper_plugin.cpp", "test_scraper_v12_features_focused.cpp"),
        }
        with temporary_directory("themis-module-registration-") as directory:
            source = Path(directory) / "src"
            source.mkdir()
            for module, names in test_sources.items():
                module_dir = source / module
                module_dir.mkdir()
                shutil.copyfile(ROOT / "tests" / module / "CMakeLists.txt",
                                module_dir / "CMakeLists.txt")
                for name in names:
                    (module_dir / name).touch()
            (source / "CMakeLists.txt").write_text(
                f"""cmake_minimum_required(VERSION 3.20)
project(ModuleRegistrationContracts NONE)
set(THEMIS_ROOT_DIR [[{ROOT}]])
add_library(themis_core INTERFACE)
add_library(scraper_plugin INTERFACE)
add_library(spdlog::spdlog INTERFACE IMPORTED)
add_library(Threads::Threads INTERFACE IMPORTED)
add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
foreach(module IN ITEMS network content query storage)
    if(ENABLE_${{module}})
        add_library(themis_${{module}} INTERFACE)
    endif()
endforeach()
function(add_executable target)
    add_library(${{target}} INTERFACE)
endfunction()
function(target_include_directories target visibility)
    _target_include_directories(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_link_libraries target visibility)
    _target_link_libraries(${{target}} INTERFACE ${{ARGN}})
endfunction()
function(target_sources)
endfunction()
function(target_compile_definitions)
endfunction()
function(target_compile_features)
endfunction()
function(themis_register_module_focused_test)
endfunction()
function(add_test)
endfunction()
function(set_tests_properties)
endfunction()
foreach(module IN ITEMS chaos content ethics scraper)
    add_subdirectory(${{module}})
endforeach()
function(check_link target dependency enabled)
    get_target_property(links ${{target}} INTERFACE_LINK_LIBRARIES)
    if(NOT "themis_core" IN_LIST links)
        message(FATAL_ERROR "${{target}} is missing themis_core")
    endif()
    if(enabled AND NOT "${{dependency}}" IN_LIST links)
        message(FATAL_ERROR "${{target}} is missing ${{dependency}}")
    elseif(NOT enabled AND "${{dependency}}" IN_LIST links)
        message(FATAL_ERROR "${{target}} links missing ${{dependency}}")
    endif()
endfunction()
check_link(module_chaos_test_chaos_network_focused themis_network "${{ENABLE_network}}")
check_link(module_content_test_content_metrics_focused themis_content "${{ENABLE_content}}")
check_link(module_ethics_test_ethics_ai_pipeline_focused themis_query "${{ENABLE_query}}")
check_link(module_ethics_test_ethics_ai_pipeline_focused themis_storage "${{ENABLE_storage}}")
get_target_property(plugin_includes module_scraper_test_scraper_plugin_focused INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(other_includes module_scraper_test_scraper_v12_features_focused_focused INTERFACE_INCLUDE_DIRECTORIES)
set(legacy_plugin_dir "${{THEMIS_ROOT_DIR}}/plugins/scraper/include")
if(legacy_plugin_dir IN_LIST plugin_includes OR legacy_plugin_dir IN_LIST other_includes)
    message(FATAL_ERROR "Legacy scraper plugin include leaked into canonical scraper tests")
endif()
""",
                encoding="utf-8",
            )
            for enabled in ((), ("network", "content", "query", "storage"),
                            ("query",), ("storage",)):
                with self.subTest(enabled=enabled):
                    build = Path(directory) / ("build-" + ("-".join(enabled) or "none"))
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                         *(f"-DENABLE_{module}=ON" for module in enabled)],
                        text=True, capture_output=True, check=True,
                    )

    def test_registration_with_and_without_python(self):
        test_cmake = (ROOT / "tests" / "CMakeLists.txt").read_text(encoding="utf-8")
        storage_cmake = (ROOT / "tests" / "storage" / "CMakeLists.txt").read_text(encoding="utf-8")
        postgres = test_cmake[
            test_cmake.index("add_test(\n    NAME PostgresImporterFocusedTests"):
            test_cmake.index("# PostgreSQL Importer v2.1+ Focused Tests")
        ]
        auth_start = test_cmake.index("# Auth Rate Limiter Distributed Tests")
        auth = test_cmake[auth_start:test_cmake.index("\n\nadd_auth_focused_alias(", auth_start)]
        storage = storage_cmake[
            storage_cmake.index("find_package(Python3"):
            storage_cmake.index("\nfile(GLOB STORAGE_MODULE_TEST_SOURCES")
        ]
        children = "\n".join(
            f"add_test(NAME test_postgres_importer_{name}_postgres_FocusedTests "
            f'COMMAND "${{CMAKE_COMMAND}}" -E echo {name})'
            for name in ("fk", "security_audit", "streaming")
        )

        with temporary_directory("themis-registration-") as directory:
            source = Path(directory) / "src"
            (source / "auth").mkdir(parents=True)
            (source / "auth" / "test_auth_rate_limiter_distributed.cpp").touch()
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(RegistrationContracts NONE)\n"
                "enable_testing()\n"
                "add_executable(module_auth_test_auth_rate_limiter_distributed_focused IMPORTED)\n"
                "set_target_properties(module_auth_test_auth_rate_limiter_distributed_focused "
                'PROPERTIES IMPORTED_LOCATION "${CMAKE_COMMAND}")\n'
                "add_executable(test_wal_process_crash_worker IMPORTED)\n"
                "set_target_properties(test_wal_process_crash_worker "
                'PROPERTIES IMPORTED_LOCATION "${CMAKE_COMMAND}")\n'
                + children + "\n" + postgres + "\n" + auth + "\n" + storage,
                encoding="utf-8",
            )
            for generator in ("Ninja Multi-Config", "Ninja"):
                for use_python in (True, False):
                    with self.subTest(generator=generator, use_python=use_python):
                        has_python = use_python and sys.version_info >= (3, 10)
                        build = Path(directory) / f"{generator.replace(' ', '-')}-{use_python}"
                        args = ["cmake", "-S", str(source), "-B", str(build), "-G", generator]
                        args.append(
                            f"-DPython3_EXECUTABLE={sys.executable}"
                            if use_python else "-DCMAKE_DISABLE_FIND_PACKAGE_Python3=TRUE"
                        )
                        configured = subprocess.run(args, text=True, capture_output=True, check=True)
                        listing = subprocess.run(
                            ["ctest", "--test-dir", str(build), "-C", "Debug", "--show-only=json-v1"],
                            text=True, capture_output=True, check=True,
                        )
                        tests = {test["name"]: test for test in json.loads(listing.stdout)["tests"]}
                        properties = {
                            prop["name"]: prop["value"]
                            for prop in tests["AuthRateLimiterDistributedTests"]["properties"]
                        }
                        self.assertEqual(
                            set(properties["LABELS"]),
                            {"auth", "rate-limiter", "distributed", "backend", "integration"},
                        )
                        self.assertEqual(properties["TIMEOUT"], 60.0)
                        for name in ("WALProcessCrashRecoveryTests", "WALProcessUnobservedAppendTests"):
                            self.assertEqual(name in tests, has_python)
                        if not has_python:
                            self.assertIn(
                                "WAL process-crash tests are not registered",
                                " ".join(configured.stderr.split()),
                            )
                        completed = subprocess.run(
                            ["ctest", "--test-dir", str(build), "-C", "Debug", "-V",
                             "-R", "^PostgresImporterFocusedTests$"],
                            text=True, capture_output=True, check=True,
                        )
                        for name in ("fk", "security_audit", "streaming"):
                            self.assertIn(
                                f"test_postgres_importer_{name}_postgres_FocusedTests",
                                completed.stdout,
                            )
                        self.assertIn("100% tests passed", completed.stdout)

    def test_llm_model_path_environment(self):
        source_text = (ROOT / "tests/llm/CMakeLists.txt").read_text(encoding="utf-8")
        start = source_text.index("option(THEMIS_LLM_INFERENCE_TESTS")
        end = source_text.index("endif() # THEMIS_LLM_INFERENCE_TESTS", start)
        registration = source_text[start:end + len("endif() # THEMIS_LLM_INFERENCE_TESTS")]
        test_names = (
            "test_llm_tinyllama_inference_LlmInferenceCITests",
            "test_llm_doku_rag_LlmInferenceCITests",
            "test_llm_adalora_doku_training_LlmInferenceCITests",
        )

        with temporary_directory("themis-model-path-") as directory:
            root = Path(directory)
            source = root / "source"
            source.mkdir()
            (source / "data").mkdir()
            (source / "data/themisdb_rag_golden_dataset.yaml").touch()
            (source / "probe.py").write_text(
                "import os, sys\n"
                "from pathlib import Path\n"
                "actual = os.environ.get('THEMIS_TEST_MODEL_PATH')\n"
                "print('model path:', actual)\n"
                "valid = actual == sys.argv[1]\n"
                "if sys.argv[2] == 'configured':\n"
                "    valid = valid and Path(actual).is_file()\n"
                "sys.exit(0 if valid else 1)\n",
                encoding="utf-8",
            )
            # Keep the actual registration intact; replace only dependencies and
            # executables with a probe so CTest itself exercises ENVIRONMENT.
            (source / "CMakeLists.txt").write_text(
                f"""cmake_minimum_required(VERSION 3.20)
project(ModelPathContract NONE)
enable_testing()
set(THEMIS_ROOT_DIR [[{ROOT.as_posix()}]])
set(THEMIS_ENABLE_LLM ON)
set(THEMIS_BUILD_MODULAR OFF)
function(add_executable target)
    _add_executable(${{target}} IMPORTED GLOBAL)
    set_target_properties(${{target}} PROPERTIES IMPORTED_LOCATION [[{Path(sys.executable).as_posix()}]])
endfunction()
function(target_include_directories)
endfunction()
function(target_link_libraries)
endfunction()
function(target_sources)
endfunction()
function(target_compile_definitions)
endfunction()
function(add_custom_command)
endfunction()
function(themis_llm_sync_runtime_dlls)
endfunction()
function(themis_llm_rescan_sharding_dependencies)
endfunction()
function(themis_register_module_focused_test)
    cmake_parse_arguments(REG "" "NAME" "" ${{ARGN}})
    add_test(NAME "${{REG_NAME}}"
        COMMAND [[{Path(sys.executable).as_posix()}]] "${{CMAKE_CURRENT_SOURCE_DIR}}/probe.py" "${{CONTRACT_EXPECTED_PATH}}" "${{CONTRACT_MODE}}")
endfunction()
""" + registration + "\n",
                encoding="utf-8",
            )
            inherited = "inherited-model-path"
            environment = dict(os.environ, THEMIS_TEST_MODEL_PATH=inherited)
            build = root / "build"
            for model_dir in (None, root / "model files", root / "replacement model"):
                with self.subTest(model_dir=model_dir):
                    expected = (
                        f"{model_dir.as_posix()}/tinyllama.gguf"
                        if model_dir is not None else inherited
                    )
                    if model_dir is not None:
                        model_dir.mkdir()
                        (model_dir / "tinyllama.gguf").touch()
                    subprocess.run(
                        ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                         "-DTHEMIS_LLM_INFERENCE_TESTS=ON",
                         f"-DTHEMIS_TEST_MODEL_DIR={model_dir.as_posix() if model_dir else ''}",
                         f"-DCONTRACT_EXPECTED_PATH={expected}",
                         f"-DCONTRACT_MODE={'configured' if model_dir else 'inherited'}"],
                        env=environment, text=True, capture_output=True, check=True,
                    )
                    listing = subprocess.run(
                        ["ctest", "--test-dir", str(build), "--show-only=json-v1"],
                        env=environment, text=True, capture_output=True, check=True,
                    )
                    completed = subprocess.run(
                        ["ctest", "--test-dir", str(build), "--output-on-failure"],
                        env=environment, text=True, capture_output=True,
                    )
                    self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
                    tests = {test["name"]: test for test in json.loads(listing.stdout)["tests"]}
                    for name in test_names:
                        properties = {p["name"]: p["value"] for p in tests[name]["properties"]}
                        variables = properties.get("ENVIRONMENT", [])
                        model_variables = [
                            item for item in variables if item.startswith("THEMIS_TEST_MODEL_PATH=")
                        ]
                        self.assertEqual(
                            model_variables,
                            [f"THEMIS_TEST_MODEL_PATH={expected}"] if model_dir else [],
                            name,
                        )
                        if name == "test_llm_doku_rag_LlmInferenceCITests":
                            self.assertTrue(any(
                                item.startswith("THEMIS_RAG_GOLDEN_DATASET_PATH=")
                                for item in variables
                            ))

    def test_linux_pr_gate_publishes_test_registration_inventory(self):
        workflow = (
            ROOT / ".github" / "workflows" / "reusable-pr-build-components-gate.yml"
        ).read_text(encoding="utf-8")
        initialize = workflow.index(
            "- name: Initialize Linux C++ test registration inventory"
        )
        dependencies = workflow.index("- name: Setup C++ build dependencies")
        configure = workflow.index("- name: Configure (community-release)")
        inventory = workflow.index("- name: Generate Linux C++ test registration inventory")
        upload_inventory = workflow.index("- name: Upload Linux test registration inventory")
        build = workflow.index("- name: Build release-critical targets")
        upload = workflow.index("- name: Upload release-critical triage bundle")

        self.assertLess(initialize, dependencies)
        self.assertLess(dependencies, configure)
        self.assertLess(configure, inventory)
        self.assertLess(inventory, upload_inventory)
        self.assertLess(upload_inventory, build)
        self.assertLess(inventory, build)
        self.assertLess(build, upload)
        self.assertRegex(
            workflow,
            r"python3 tools/ci/check_test_registration\.py \\\s+"
            r"--repository-root \. \\\s+--inventory-report \"\$inventory\"",
        )
        self.assertIn(
            "--compile-commands build-community-release/compile_commands.json",
            workflow,
        )
        self.assertIn(
            "--inventory-report \"$inventory\"",
            workflow,
        )
        self.assertIn(
            "build-community-release/test-registration-evidence/"
            "test-source-inventory-linux.json",
            workflow,
        )
        self.assertIn("if-no-files-found: error", workflow)
        self.assertIn("if: always()", workflow[upload_inventory:])
        self.assertIn("does not approve an exclusion", workflow)


if __name__ == "__main__":
    unittest.main()
