# ThemisDB Root CMakeLists.txt - New Modular Architecture
# Clean, minimal orchestration of the build system

cmake_minimum_required(VERSION 3.20)

# Optional dependency bootstrap during configure (OFF by default for reproducible builds)
set(THEMIS_AUTO_BOOTSTRAP_DEPS OFF CACHE BOOL "Automatically bootstrap missing third-party dependencies (vcpkg, submodules) during CMake configure")

# CRITICAL: Set CMAKE_PROJECT_INCLUDE before any project() call
# This ensures MSVC includes are applied to ALL subprojects (including llama.cpp)
# Must be set unconditionally (before MSVC is defined by project())
set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/msvc_includes_fix.cmake")

# Initialize selected Visual Studio developer environment (optional)
# This runs VsDevCmd.bat and applies LIB/INCLUDE/LIBPATH/WindowsSdkDir/VCToolsInstallDir
# into the CMake process so compiler detection and configure steps use the selected
# MSVC toolset without external wrapper scripts. Control via -DTHEMIS_MSVC_SELECTION=vs2022
include(cmake/DetectVsDevCmd.cmake OPTIONAL)

# Windows/MSVC fresh-configure guard:
# some local shells lack complete SDK linker paths during CMake try-compile
# even though the actual project build can succeed with the repository's
# configured environment. Pre-validating the compiler avoids those fragile
# early link probes in fresh configure runs.
if(WIN32)
    set(CMAKE_C_COMPILER_WORKS ON CACHE BOOL "C compiler pre-validated" FORCE)
    set(CMAKE_CXX_COMPILER_WORKS ON CACHE BOOL "CXX compiler pre-validated" FORCE)
    set(THREADS_PREFER_PTHREAD_FLAG OFF CACHE BOOL "Prefer Win32 threads on Windows" FORCE)
    set(CMAKE_USE_PTHREADS_INIT OFF CACHE BOOL "Disable pthread detection on Windows" FORCE)
    set(CMAKE_HAVE_PTHREAD_H OFF CACHE BOOL "Disable pthread header detection on Windows" FORCE)
    set(CMAKE_HAVE_PTHREADS_CREATE OFF CACHE BOOL "Disable pthread create detection on Windows" FORCE)
    set(CMAKE_THREAD_LIBS_INIT "" CACHE STRING "No pthread library on Windows" FORCE)
endif()

# Read VERSION first (before project())
include(cmake/Versions.cmake)
if(NOT DEFINED THEMIS_VERSION_NUMERIC OR "${THEMIS_VERSION_NUMERIC}" STREQUAL "")
    message(FATAL_ERROR "Version metadata could not be resolved from ${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
endif()

# Canonical dependency contract: strict in normal dev/release builds,
# diagnostic-only fallback in bootstrap troubleshooting.
include(cmake/DependencyContract.cmake)

# vcpkg installs manifest features while project() loads its toolchain, before
# the normal feature defaults are configured below.
if(DEFINED THEMIS_ENABLE_HNSW AND THEMIS_ENABLE_HNSW)
    list(APPEND VCPKG_MANIFEST_FEATURES "hnsw")
    list(REMOVE_DUPLICATES VCPKG_MANIFEST_FEATURES)
    set(VCPKG_MANIFEST_FEATURES "${VCPKG_MANIFEST_FEATURES}" CACHE STRING
        "vcpkg manifest features" FORCE)
endif()

# Define project with numeric version (CMake requirement)
project(Themis 
    VERSION ${THEMIS_VERSION_NUMERIC}
    DESCRIPTION "ThemisDB - Enterprise Distributed Database"
    LANGUAGES CXX
)

# Treat uncomponentized install() rules as runtime payload by default.
# This prevents third-party runtime DLLs from leaking into a separate
# 'Unspecified' package component and colliding with the explicit runtime
# package during WiX/MSI generation.
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME runtime)

include(cmake/packaging/LinuxRuntimePaths.cmake)

# Windows + Ninja can hit transient file locks when multiple shared libs are
# linked in parallel (vcpkg applocal + antivirus/indexer contention). Scale the
# link pool to the host core count but cap it at a conservative upper bound so
# the link stays responsive without re-opening freshly-written DLLs too aggressively.
if(WIN32 AND CMAKE_GENERATOR MATCHES "Ninja")
    cmake_host_system_information(RESULT _themis_logical_cores QUERY NUMBER_OF_LOGICAL_CORES)
    set(_themis_link_pool 8)
    if(_themis_logical_cores GREATER 0)
        math(EXPR _themis_link_pool "${_themis_logical_cores} * 75 / 100")
        if(_themis_link_pool LESS 2)
            set(_themis_link_pool 2)
        elseif(_themis_link_pool GREATER 8)
            set(_themis_link_pool 8)
        endif()
    endif()

    set(_themis_link_pool_name "themis_windows_ninja_link_pool")
    set(_themis_link_pool_entry "${_themis_link_pool_name}=${_themis_link_pool}")
    get_property(_themis_global_job_pools GLOBAL PROPERTY JOB_POOLS)
    if(_themis_global_job_pools)
        list(FILTER _themis_global_job_pools EXCLUDE REGEX "^${_themis_link_pool_name}=")
    endif()
    list(APPEND _themis_global_job_pools "${_themis_link_pool_entry}")
    set_property(GLOBAL PROPERTY JOB_POOLS "${_themis_global_job_pools}")

    set(CMAKE_JOB_POOL_LINK ${_themis_link_pool_name})
    message(STATUS "project: using Ninja link job pool '${_themis_link_pool_name}=${_themis_link_pool}' (logical cores=${_themis_logical_cores}, 75% cap) to balance speed and DLL lock risk")
endif()

# Canonical build-profile defaults:
# - Debug and test-focused dev builds should include unit tests by default.
# - Release builds should keep tests disabled unless explicitly requested.
# This keeps the default behavior consistent across presets, VS Code tasks, and
# direct CMake invocations without requiring wrapper scripts.
if(NOT DEFINED THEMIS_BUILD_TESTS)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(THEMIS_BUILD_TESTS ON CACHE BOOL "Build unit tests")
    else()
        set(THEMIS_BUILD_TESTS OFF CACHE BOOL "Build unit tests")
    endif()
endif()

if(NOT DEFINED THEMIS_BUILD_BENCHMARKS)
    set(THEMIS_BUILD_BENCHMARKS OFF CACHE BOOL "Build benchmarks")
endif()

option(ENABLE_FUZZING "Build standalone AFL++/libFuzzer harness targets" OFF)
if(ENABLE_FUZZING)
    message(STATUS "Configuring standalone fuzz harness build")
    set(THEMIS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH "ThemisDB root directory")
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    add_subdirectory(fuzz)
    return()
endif()

function(themis_bootstrap_vcpkg_if_needed vcpkg_dir)
    set(_themis_vcpkg_exe "${vcpkg_dir}/vcpkg")
    if(WIN32)
        set(_themis_vcpkg_exe "${vcpkg_dir}/vcpkg.exe")
    endif()

    if(EXISTS "${_themis_vcpkg_exe}")
        message(STATUS "Auto-bootstrap: vcpkg executable already present at ${_themis_vcpkg_exe}")
        return()
    endif()

    if(WIN32)
        set(_themis_bootstrap_cmd cmd /c "${vcpkg_dir}/bootstrap-vcpkg.bat")
    else()
        find_program(THEMIS_SH_EXECUTABLE sh)
        if(NOT THEMIS_SH_EXECUTABLE)
            message(FATAL_ERROR
                "Auto-bootstrap requires 'sh' on non-Windows hosts to run bootstrap-vcpkg.sh.")
        endif()
        set(_themis_bootstrap_cmd ${THEMIS_SH_EXECUTABLE} "${vcpkg_dir}/bootstrap-vcpkg.sh")
    endif()

    message(STATUS "Auto-bootstrap: bootstrapping vcpkg executable")
    execute_process(
        COMMAND ${_themis_bootstrap_cmd}
        WORKING_DIRECTORY "${vcpkg_dir}"
        RESULT_VARIABLE _themis_vcpkg_bootstrap_result
        ERROR_VARIABLE _themis_vcpkg_bootstrap_error
    )

    if(NOT _themis_vcpkg_bootstrap_result EQUAL 0)
        message(FATAL_ERROR
            "Failed to bootstrap vcpkg executable in ${vcpkg_dir}.\n"
            "vcpkg bootstrap error: ${_themis_vcpkg_bootstrap_error}\n"
            "Retry with CMake-native bootstrap enabled:\n"
            "  cmake --preset <preset> -DTHEMIS_AUTO_BOOTSTRAP_DEPS=ON")
    endif()
endfunction()

# Preflight for externally provided toolchain file
# Common failure: CMAKE_TOOLCHAIN_FILE points to missing repo-local vcpkg path.
# Guard: skip when CMAKE_TOOLCHAIN_FILE is empty (community/system-package builds set it to "").
if(DEFINED CMAKE_TOOLCHAIN_FILE AND NOT "${CMAKE_TOOLCHAIN_FILE}" STREQUAL "" AND NOT EXISTS "${CMAKE_TOOLCHAIN_FILE}")
    if(THEMIS_AUTO_BOOTSTRAP_DEPS)
        find_program(THEMIS_GIT_EXECUTABLE git)
        if(NOT THEMIS_GIT_EXECUTABLE)
            message(FATAL_ERROR
                "CMAKE_TOOLCHAIN_FILE is missing: ${CMAKE_TOOLCHAIN_FILE}\n"
                "Auto-bootstrap is enabled but 'git' was not found in PATH.")
        endif()

        set(_themis_vcpkg_dir "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg")
        set(_themis_vcpkg_toolchain "${_themis_vcpkg_dir}/scripts/buildsystems/vcpkg.cmake")

        if(NOT EXISTS "${_themis_vcpkg_toolchain}")
            message(STATUS "Auto-bootstrap: cloning vcpkg into ${_themis_vcpkg_dir}")
            execute_process(
                COMMAND ${THEMIS_GIT_EXECUTABLE} clone https://github.com/microsoft/vcpkg.git "${_themis_vcpkg_dir}"
                RESULT_VARIABLE _themis_vcpkg_clone_result
                OUTPUT_QUIET
                ERROR_VARIABLE _themis_vcpkg_clone_error
            )
            if(NOT _themis_vcpkg_clone_result EQUAL 0)
                message(FATAL_ERROR
                    "Failed to auto-bootstrap vcpkg.\n"
                    "git clone error: ${_themis_vcpkg_clone_error}\n"
                    "Retry with CMake-native bootstrap enabled:\n"
                    "  cmake --preset <preset> -DTHEMIS_AUTO_BOOTSTRAP_DEPS=ON")
            endif()
        endif()

        themis_bootstrap_vcpkg_if_needed("${_themis_vcpkg_dir}")

        set(CMAKE_TOOLCHAIN_FILE "${_themis_vcpkg_toolchain}" CACHE STRING "vcpkg toolchain file" FORCE)
        message(STATUS "Auto-bootstrap: using toolchain ${CMAKE_TOOLCHAIN_FILE}")
    else()
        message(FATAL_ERROR
            "CMAKE_TOOLCHAIN_FILE points to a missing file:\n"
            "  ${CMAKE_TOOLCHAIN_FILE}\n\n"
            "Fix options:\n"
            "  1) Reconfigure with CMake-native bootstrap: -DTHEMIS_AUTO_BOOTSTRAP_DEPS=ON\n"
            "  2) Set CMAKE_TOOLCHAIN_FILE to a valid vcpkg toolchain path")
    endif()
endif()

# Default parallelism used by build wrappers and as a hint for developers.
# This cache entry can be inspected by tools and users; wrappers default to this
# value when no explicit `-j` is provided.

# Optional submodule initialization during configure
if(THEMIS_AUTO_BOOTSTRAP_DEPS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    find_program(THEMIS_GIT_EXECUTABLE git)
    if(THEMIS_GIT_EXECUTABLE)
        set(_themis_missing_submodules "")
        foreach(_themis_submodule IN ITEMS "vcpkg" "ffmpeg" "llama.cpp" "whisper.cpp" "stable-diffusion.cpp")
            execute_process(
                COMMAND ${THEMIS_GIT_EXECUTABLE} -C "${CMAKE_CURRENT_SOURCE_DIR}" ls-files -s -- "${_themis_submodule}"
                RESULT_VARIABLE _themis_submodule_tracked_result
                OUTPUT_VARIABLE _themis_submodule_tracked_output
                ERROR_QUIET
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            if(NOT _themis_submodule_tracked_result EQUAL 0 OR
               NOT _themis_submodule_tracked_output MATCHES "^160000 ")
                continue()
            endif()

            if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_themis_submodule}/.git" AND
               NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_themis_submodule}/CMakeLists.txt")
                list(APPEND _themis_missing_submodules "${_themis_submodule}")
            endif()
        endforeach()

        if(_themis_missing_submodules)
            message(STATUS "Auto-bootstrap: initializing submodules: ${_themis_missing_submodules}")
            execute_process(
                COMMAND ${THEMIS_GIT_EXECUTABLE} -C "${CMAKE_CURRENT_SOURCE_DIR}" submodule update --init --recursive ${_themis_missing_submodules}
                RESULT_VARIABLE _themis_submodule_result
                ERROR_VARIABLE _themis_submodule_error
            )
            if(NOT _themis_submodule_result EQUAL 0)
                message(WARNING
                    "Failed to initialize submodules (${_themis_missing_submodules}): ${_themis_submodule_error}\n"
                    "You can run manually: git submodule update --init --recursive ${_themis_missing_submodules}")
            endif()
        endif()
    endif()
endif()

# Note: wrapper-based build logging was removed; rely on CMake presets and
# the build system's own `--parallel` / `jobs` settings instead.

# ============================================================================
# MODULAR CMAKE INCLUDES - REFACTORED BUILD SYSTEM
# ============================================================================
# Build order (critical):
# 1. Version info
# 2. Compiler settings
# 3. Platform detection (arch/OS)
# 4. Architecture optimizations
# 5. Preload targets
# 6. Edition selection (BEFORE vcpkg to set feature flags!)
# 7. Feature configuration (BEFORE vcpkg to enable correct features!)
# 8. vcpkg Configuration (AFTER features are set!)
# 9. Dependencies
# 10. Validation (platform, edition, features)

# 1. Version management (version info only)
include(cmake/Versions.cmake)

# 2. Compiler setup
include(cmake/CompilerOptions.cmake)

# 2.5. Compiler cache launcher (sccache/ccache)
include(cmake/CompilerCache.cmake)

# 2.6. Coverage instrumentation configuration (optional)
include(cmake/CoverageConfiguration.cmake OPTIONAL)

# Core helpers (sets global C++ standard, test helper)
include(cmake/helpers.cmake OPTIONAL)

# Emit deprecation/warning checks (e.g. add_definitions() usage)
include(cmake/deprecated_checks.cmake OPTIONAL)

# 3. Platform detection (OS, CPU, triplet)
include(cmake/platforms/PlatformDetection.cmake)
include(cmake/validation/CrossCompileValidation.cmake)

# 4. Architecture optimizations (AVX2, NEON, etc.)
include(cmake/platforms/ArchitectureOptimizations.cmake)

# 5. Preload targets for system packages
include(cmake/PreloadTargets.cmake)

# 6. Edition selection (MINIMAL, COMMUNITY, ENTERPRISE, MILITARY, HYPERSCALER)
include(cmake/editions/EditionDefaults.cmake)

# 7. Feature configuration (LLM, GPU, Network, Security, Tools, Optimizations)
include(cmake/features/FeatureDefaults.cmake)

# 7.5. Edition-Feature Matrix Validation (ensures features are compatible with edition)
include(cmake/EditionMatrix.cmake)

# 8. vcpkg Configuration (binary cache, feature dependencies)
include(cmake/VcpkgConfiguration.cmake)

if(DEFINED VCPKG_INSTALLED_DIR AND NOT "${VCPKG_INSTALLED_DIR}" STREQUAL "")
    set(_THEMIS_VCPKG_INSTALLED_DIR "${VCPKG_INSTALLED_DIR}")
else()
    set(_THEMIS_VCPKG_INSTALLED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg_installed")
endif()

option(THEMIS_REQUIRE_SHARD_GRPC
    "Fail configuration unless the real shard gRPC transport can be built"
    OFF)

# Fallback include directory for environments where imported targets do not
# propagate umbrella include paths reliably. This path is consumed by target-
# scoped include declarations in module/core targets.
set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "" CACHE INTERNAL "vcpkg fallback include directory")
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET AND
   EXISTS "${_THEMIS_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include")
    set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "${_THEMIS_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include")
elseif(NOT DEFINED VCPKG_INSTALLED_DIR AND NOT CMAKE_SYSTEM_NAME STREQUAL "Windows" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/${VCPKG_TARGET_TRIPLET}/include")
    set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/${VCPKG_TARGET_TRIPLET}/include")
elseif(NOT DEFINED VCPKG_INSTALLED_DIR AND CMAKE_SYSTEM_NAME STREQUAL "Windows" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/${VCPKG_TARGET_TRIPLET}/include")
    set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/${VCPKG_TARGET_TRIPLET}/include")
elseif(NOT DEFINED VCPKG_INSTALLED_DIR AND CMAKE_SYSTEM_NAME STREQUAL "Windows" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/x64-windows/include")
    set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg/installed/x64-windows/include")
elseif(NOT DEFINED VCPKG_INSTALLED_DIR AND CMAKE_SYSTEM_NAME STREQUAL "Windows" AND EXISTS "${_THEMIS_VCPKG_INSTALLED_DIR}/x64-windows/include")
    set(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR "${_THEMIS_VCPKG_INSTALLED_DIR}/x64-windows/include")
endif()
if(THEMIS_VCPKG_INCLUDE_FALLBACK_DIR)
    message(STATUS "Using target-scoped vcpkg fallback include directory: ${THEMIS_VCPKG_INCLUDE_FALLBACK_DIR}")
endif()

# 9. Dependencies
include(cmake/Dependencies.cmake)

if(THEMIS_REQUIRE_SHARD_GRPC AND
   (NOT THEMIS_ENABLE_GRPC OR NOT Protobuf_FOUND OR
    NOT gRPC_FOUND OR NOT TARGET gRPC::grpc++))
    message(FATAL_ERROR
        "THEMIS_REQUIRE_SHARD_GRPC=ON requires THEMIS_ENABLE_GRPC, Protobuf, "
        "and the gRPC C++ target; refusing to configure a multi-node artifact "
        "without real shard RPC transport.")
endif()
if(THEMIS_REQUIRE_SHARD_GRPC)
    add_compile_definitions(THEMIS_REQUIRE_SHARD_GRPC=1)
endif()

# 10. Validation layer
include(cmake/validation/PlatformValidation.cmake)
include(cmake/validation/EditionValidation.cmake)
include(cmake/validation/FeatureValidation.cmake)

# Build-speed controls for script-adjacent generated artifacts.
# Default policy:
# - Debug or test-focused builds: do not eagerly build shaders and do not require
#   shader artifacts for core target builds.
# - Non-debug builds without tests: keep eager/required behavior enabled.
set(_themis_shader_build_default ON)
if((DEFINED CMAKE_BUILD_TYPE AND CMAKE_BUILD_TYPE STREQUAL "Debug") OR
   (DEFINED THEMIS_BUILD_TESTS AND THEMIS_BUILD_TESTS))
    set(_themis_shader_build_default OFF)
endif()

option(THEMIS_EAGER_SHADER_BUILD
    "Build GPU shader artifacts as part of the default ALL target"
    ${_themis_shader_build_default})

option(THEMIS_REQUIRE_SHADER_ARTIFACTS
    "Require shader artifact targets as dependencies of GPU libraries/executables"
    ${_themis_shader_build_default})

message(STATUS "Shader build policy: eager=${THEMIS_EAGER_SHADER_BUILD}, required=${THEMIS_REQUIRE_SHADER_ARTIFACTS}")

# Redirect runtime/library/archive outputs to separate folders on Windows to
# avoid parallel linker/file-lock collisions in shared `bin/` during large
# parallel builds. Tests and runtime loaders should prefer the `bin/` path
# added below; PATH modifications in tests are updated accordingly.
if(WIN32)
    set(_themis_bin_dir "${CMAKE_BINARY_DIR}/bin")
    set(_themis_lib_out "${CMAKE_BINARY_DIR}/lib")
    file(MAKE_DIRECTORY "${_themis_bin_dir}")
    file(MAKE_DIRECTORY "${_themis_lib_out}")

    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${_themis_bin_dir})
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${_themis_bin_dir})
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${_themis_lib_out})

    foreach(_cfg IN ITEMS Debug Release RelWithDebInfo MinSizeRel)
        string(TOUPPER "${_cfg}" _ucfg)
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_ucfg} ${_themis_bin_dir})
        set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_ucfg} ${_themis_bin_dir})
        set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_ucfg} ${_themis_lib_out})
    endforeach()
endif()

# Testing - handled in cmake/CMakeLists.txt via add_subdirectory(tests)
# (Moved to cmake/CMakeLists.txt to be closer to target definitions)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_custom_target(license-compliance
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/license-compliance"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_vcpkg_licenses.py"
                --manifest "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json"
                --policy "${CMAKE_CURRENT_SOURCE_DIR}/.license-policy.json"
                --output-dir "${CMAKE_BINARY_DIR}/license-compliance"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Checking vcpkg dependency licenses against .license-policy.json"
    )
else()
    message(STATUS "Python3 interpreter not found; license-compliance target is unavailable")
endif()

# ============================================================================
# PERFORMANCE MEASUREMENT FEATURE FLAGS
# ============================================================================

set(_themis_release_configuration_available FALSE)
if(CMAKE_CONFIGURATION_TYPES)
    foreach(_themis_config IN LISTS CMAKE_CONFIGURATION_TYPES)
        if(_themis_config MATCHES "^(Release|RelWithDebInfo)$")
            set(_themis_release_configuration_available TRUE)
            break()
        endif()
    endforeach()
elseif(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$")
    set(_themis_release_configuration_available TRUE)
endif()

if(_themis_release_configuration_available)
    # Release binaries always compile the in-process telemetry recording adapter.
    # Collection remains local to the process and does not enable outbound tracing.
    # High-overhead detailed, GPU, and PMU instrumentation remain explicit opt-in.
    if(NOT DEFINED THEMIS_ENABLE_CYCLE_METRICS)
        set(_themis_cycle_metrics_release_default TRUE)
        set(THEMIS_ENABLE_CYCLE_METRICS ON CACHE BOOL
            "Release telemetry: enable low-overhead CPU cycle measurement")
    endif()
    if(NOT DEFINED THEMIS_ENABLE_METRICS_EXPORT)
        set(_themis_metrics_export_release_default TRUE)
        set(THEMIS_ENABLE_METRICS_EXPORT ON CACHE BOOL
            "Release telemetry: enable in-process metrics recording/export adapter")
    endif()
endif()

option(THEMIS_ENABLE_CYCLE_METRICS 
       "Enable CPU cycle measurement (low overhead: ~0.05%)" 
       OFF)

option(THEMIS_ENABLE_DETAILED_METRICS 
       "Enable detailed per-function metrics (overhead: ~5-10%)" 
       OFF)

option(THEMIS_ENABLE_GPU_CYCLE_METRICS 
       "Enable GPU cycle measurement via CUDA events (overhead: ~10-20%)" 
       OFF)

option(THEMIS_ENABLE_PMU_COUNTERS 
       "Enable hardware performance counters via perf (overhead: ~10-50%)" 
       OFF)

option(THEMIS_ENABLE_IO_URING
       "Enable io_uring zero-copy I/O path for network performance (Linux ≥ 5.1 only)"
       OFF)

option(THEMIS_ENABLE_METRICS_EXPORT 
       "Enable Prometheus/CHIMERA export (adds async overhead)" 
       OFF)

option(THEMIS_BENCHMARK_MODE 
       "Enable all performance measurement features (FOR BENCHMARKING ONLY!)" 
       OFF)

# Compile definitions are accumulated here and applied in a target-scoped way
# from cmake/CMakeLists.txt and cmake/ModularBuild.cmake.
set(THEMIS_GLOBAL_COMPILE_DEFINITIONS "")

# ============================================================================
# CLOUD SDK INTEGRATION
# ============================================================================

option(THEMIS_WITH_S3_SDK 
       "Enable AWS S3 cloud backup provider (requires aws-sdk-cpp)" 
       OFF)

option(THEMIS_WITH_AZURE_SDK 
       "Enable Azure Blob Storage cloud backup provider (requires azure-storage-blobs-cpp)" 
       OFF)

option(THEMIS_WITH_GCS_SDK 
       "Enable Google Cloud Storage cloud backup provider (requires google-cloud-cpp)" 
       OFF)

# ============================================================================
# THREAD SANITIZER SUPPORT
# ============================================================================

option(THEMIS_ENABLE_TSAN 
       "Enable ThreadSanitizer for detecting data races (overhead: ~5-15x)" 
       OFF)

if(THEMIS_ENABLE_TSAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        message(FATAL_ERROR "ThreadSanitizer requires Clang or GCC compiler")
    endif()
    
    set(TSAN_FLAGS "-fsanitize=thread -g -O1 -fno-omit-frame-pointer")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${TSAN_FLAGS}")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${TSAN_FLAGS}")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} ${TSAN_FLAGS}")
    
    # Set TSan suppressions file if it exists
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tsan_suppressions.txt")
        set(ENV{TSAN_OPTIONS} "suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tsan_suppressions.txt")
        message(STATUS "ThreadSanitizer suppressions: ${CMAKE_CURRENT_SOURCE_DIR}/tsan_suppressions.txt")
    endif()
    
    message(WARNING "==========================================")
    message(WARNING "ThreadSanitizer (TSan) is ENABLED")
    message(WARNING "Expected slowdown: 5-15x")
    message(WARNING "Memory overhead: 5-10x")
    message(WARNING "FOR TESTING ONLY - NOT FOR PRODUCTION")
    message(WARNING "==========================================")
endif()

# When THEMIS_BENCHMARK_MODE is ON, enable all measurement features
if(THEMIS_BENCHMARK_MODE)
    foreach(_themis_bench_flag IN ITEMS
        THEMIS_ENABLE_CYCLE_METRICS
        THEMIS_ENABLE_DETAILED_METRICS
        THEMIS_ENABLE_GPU_CYCLE_METRICS
        THEMIS_ENABLE_PMU_COUNTERS
        THEMIS_ENABLE_METRICS_EXPORT)
        if(NOT DEFINED CACHE{${_themis_bench_flag}})
            set(${_themis_bench_flag} ON CACHE BOOL "Enabled by THEMIS_BENCHMARK_MODE")
        elseif(NOT ${_themis_bench_flag})
            message(STATUS "THEMIS_BENCHMARK_MODE requested, but ${_themis_bench_flag}=OFF is kept (user override)")
        endif()
    endforeach()
    
    message(WARNING "==========================================")
    message(WARNING "THEMIS_BENCHMARK_MODE is ENABLED")
    message(WARNING "All performance measurement features are ON")
    message(WARNING "Expected overhead: 5-50%")
    message(WARNING "FOR BENCHMARKING ONLY - NOT FOR PRODUCTION")
    message(WARNING "==========================================")
endif()

# Set compile definitions based on options
if(THEMIS_ENABLE_CYCLE_METRICS)
    if(CMAKE_CONFIGURATION_TYPES AND _themis_cycle_metrics_release_default)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS
            "$<$<CONFIG:Release,RelWithDebInfo>:THEMIS_ENABLE_CYCLE_METRICS>")
    else()
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_CYCLE_METRICS)
    endif()
    message(STATUS "Cycle metrics: ENABLED")
endif()

if(THEMIS_ENABLE_DETAILED_METRICS)
    list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_DETAILED_METRICS)
    message(STATUS "Detailed metrics: ENABLED")
endif()

if(THEMIS_ENABLE_GPU_CYCLE_METRICS)
    list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_GPU_CYCLE_METRICS)
    message(STATUS "GPU cycle metrics: ENABLED")
endif()

if(THEMIS_ENABLE_PMU_COUNTERS)
    list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_PMU_COUNTERS)
    message(STATUS "PMU counters: ENABLED")
endif()

if(THEMIS_ENABLE_IO_URING)
    list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_IO_URING)
    message(STATUS "io_uring zero-copy I/O: ENABLED")
endif()

# ── Wave 3 optional dependencies (Kategorie C Prio 2, Q1 2027) ───────────────

# THEMIS_HAS_GGML — real ggml_new_tensor_1d + ggml_type_register
option(THEMIS_HAS_GGML
       "Enable real ggml tensor allocation via ggml_new_tensor_1d() (requires ggml)"
       OFF)
if(THEMIS_HAS_GGML)
    find_package(ggml QUIET)
    if(ggml_FOUND)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_HAS_GGML)
        message(STATUS "THEMIS_HAS_GGML: ON (ggml found via find_package)")
    else()
        message(FATAL_ERROR
            "THEMIS_HAS_GGML=ON requested but ggml was not found; "
            "the tensor bridge does not provide a simulated allocator fallback")
    endif()
endif()

# THEMIS_HAS_IO_URING — async readahead via liburing in ggml_tensor_bridge
option(THEMIS_HAS_IO_URING
       "Enable io_uring async readahead in GgmlTensorBridge::prefetch() (requires liburing)"
       OFF)
if(THEMIS_HAS_IO_URING)
    find_library(LIBURING_LIB uring)
    find_path(LIBURING_INCLUDE liburing.h)
    if(LIBURING_LIB AND LIBURING_INCLUDE)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_HAS_IO_URING)
        set(THEMIS_IO_URING_LIB "${LIBURING_LIB}" CACHE INTERNAL "liburing path for target-scoped linking")
        set(THEMIS_IO_URING_INCLUDE "${LIBURING_INCLUDE}" CACHE INTERNAL "liburing include dir for target-scoped includes")
        message(STATUS "THEMIS_HAS_IO_URING: ON (liburing found at ${LIBURING_LIB})")
    else()
        message(FATAL_ERROR
            "THEMIS_HAS_IO_URING=ON requested but liburing was not found; "
            "prefetch cannot be silently disabled")
    endif()
endif()

# THEMIS_HAS_YAML_CPP — full YAML spec compliance in KnowledgeBase::loadRulesFromYaml()
option(THEMIS_HAS_YAML_CPP
       "Enable yaml-cpp for full YAML spec compliance in KnowledgeBase (requires yaml-cpp)"
       OFF)
if(THEMIS_HAS_YAML_CPP)
    find_package(yaml-cpp QUIET)
    if(yaml-cpp_FOUND AND TARGET yaml-cpp::yaml-cpp)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_HAS_YAML_CPP)
        link_libraries(yaml-cpp::yaml-cpp)
        message(STATUS "THEMIS_HAS_YAML_CPP: ON (yaml-cpp::yaml-cpp found)")
    else()
        message(WARNING "THEMIS_HAS_YAML_CPP requested but yaml-cpp::yaml-cpp not found; inline parser is used")
    endif()
endif()

# THEMIS_HAS_NLI — real ONNX Runtime inference in NLIFaithfulnessVerifier
option(THEMIS_HAS_NLI
       "Enable real ONNX Runtime NLI inference in NLIFaithfulnessVerifier (requires onnxruntime)"
       OFF)
if(THEMIS_HAS_NLI)
    find_package(onnxruntime QUIET)
    if(onnxruntime_FOUND OR TARGET onnxruntime)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_HAS_NLI)
        message(STATUS "THEMIS_HAS_NLI: ON (onnxruntime found)")
    else()
        message(WARNING "THEMIS_HAS_NLI requested but onnxruntime not found; heuristic fallback is used")
    endif()
endif()

# ── End Wave 3 optional dependencies ─────────────────────────────────────────

if(THEMIS_ENABLE_METRICS_EXPORT)
    if(CMAKE_CONFIGURATION_TYPES AND _themis_metrics_export_release_default)
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS
            "$<$<CONFIG:Release,RelWithDebInfo>:THEMIS_ENABLE_METRICS_EXPORT>")
    else()
        list(APPEND THEMIS_GLOBAL_COMPILE_DEFINITIONS THEMIS_ENABLE_METRICS_EXPORT)
    endif()
    message(STATUS "Metrics export: ENABLED")
endif()

# Set root directory for use in subdirectories (MUST be before add_subdirectory(cmake))
set(THEMIS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH "ThemisDB root directory")


# CHIMERA Suite (optional, vendor-neutral)
option(THEMIS_BUILD_CHIMERA "Enable CHIMERA sources for focused tests only (never product targets)" OFF)
option(BUILD_CHIMERA_ADAPTERS "Deprecated alias for THEMIS_BUILD_CHIMERA" OFF)
if(BUILD_CHIMERA_ADAPTERS)
    message(DEPRECATION "BUILD_CHIMERA_ADAPTERS is deprecated; use THEMIS_BUILD_CHIMERA instead.")
    if(NOT THEMIS_BUILD_CHIMERA)
        set(THEMIS_BUILD_CHIMERA ON CACHE BOOL "Enable CHIMERA sources for focused tests only (never product targets)" FORCE)
    endif()
endif()

# Module Externalization Options (Wave-2+ targets)
option(THEMIS_EXTERNALIZE_GEO_PLUGIN
       "Build geospatial module as external plugin (default: OFF = integrated mode)" OFF)
if(THEMIS_EXTERNALIZE_GEO_PLUGIN)
    message(STATUS "Geo module: externalized plugin mode (THEMIS_EXTERNALIZE_GEO_PLUGIN=ON)")
else()
    message(STATUS "Geo module: integrated mode (default, THEMIS_EXTERNALIZE_GEO_PLUGIN=OFF)")
endif()

# Canonical externalized plugin wiring is handled later in cmake/CMakeLists.txt
# after the core targets exist. Keeping the root-level add_subdirectory here would
# attempt to inject the submodule before `themis_core`/`themis_geo` are created.

# Enable root-level CTest discovery and generate the dashboard configuration
# required by CMake Tools when reporting test results.
include(CTest)
enable_testing()

# Main build logic
add_subdirectory(cmake)

# Build the offline graph assessment CLI even when focused tests are disabled.
# Test-enabled builds already add this target from tests/index/CMakeLists.txt.
if(NOT TARGET themis_graph_legacy_assessment_lib)
    add_subdirectory(tools/graph_legacy_assessment)
endif()

# Build the offline vector inventory and staging-only CLI independently of
# focused tests. It never supplies runtime cutover.
if(NOT TARGET themis_vector_legacy_assessment_lib)
    add_subdirectory(tools/vector_legacy_assessment)
endif()

# Include CPack configuration if present (provides CPack packaging config and generators)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CPackConfig.cmake")
    include(cmake/CPackConfig.cmake)
    message(STATUS "CPack configuration included from cmake/CPackConfig.cmake")
else()
    message(STATUS "No cmake/CPackConfig.cmake found — packaging disabled until added")
endif()

# ============================================================================
# DOCUMENTATION DATABASE GENERATION
# ============================================================================

# Control docs.db handling for local and CI/CD builds.
# Modes:
#   AUTO     - local: prefer cache, otherwise build; CI: prefer prebuilt from source
#   BUILD    - always build docs.db from sources
#   PREBUILT - use prebuilt docs.db from THEMIS_DOCS_DB_PREBUILT_PATH
#   OFF      - disable docs.db packaging entirely
set(THEMIS_DOCS_DB_MODE "AUTO" CACHE STRING "docs.db mode: AUTO, BUILD, PREBUILT, OFF")
set_property(CACHE THEMIS_DOCS_DB_MODE PROPERTY STRINGS AUTO BUILD PREBUILT OFF)
set(THEMIS_DOCS_DB_PREBUILT_PATH "${CMAKE_SOURCE_DIR}/data/docs.db" CACHE PATH "Prebuilt docs.db directory path")
set(THEMIS_DOCS_DB_CACHE_PATH "${CMAKE_BINARY_DIR}/cache/docs.db" CACHE PATH "Local docs.db cache directory path")

# Backward-compatible flag support
option(THEMIS_BUILD_DOCS_DB "Legacy docs.db switch (ON=BUILD, OFF=PREBUILT)" ON)
if(NOT DEFINED CACHE{THEMIS_DOCS_DB_MODE})
    if(THEMIS_BUILD_DOCS_DB)
        set(THEMIS_DOCS_DB_MODE "BUILD" CACHE STRING "docs.db mode" FORCE)
    else()
        set(THEMIS_DOCS_DB_MODE "PREBUILT" CACHE STRING "docs.db mode" FORCE)
    endif()
endif()

set(_themis_docs_db_mode "${THEMIS_DOCS_DB_MODE}")
function(themis_link_zlib_if_available _target_name)
    set(_themis_zlib_linked FALSE)
    if(TARGET ZLIB::ZLIB)
        foreach(_themis_zlib_imported_property
                IMPORTED_LOCATION
                IMPORTED_LOCATION_RELEASE
                IMPORTED_LOCATION_RELWITHDEBINFO
                IMPORTED_LOCATION_MINSIZEREL
                IMPORTED_LOCATION_DEBUG)
            get_target_property(_themis_zlib_imported_location ZLIB::ZLIB ${_themis_zlib_imported_property})
            if(_themis_zlib_imported_location AND NOT _themis_zlib_imported_location MATCHES "NOTFOUND")
                set(_themis_zlib_linked TRUE)
                break()
            endif()
        endforeach()
        get_target_property(_themis_zlib_interface_libs ZLIB::ZLIB INTERFACE_LINK_LIBRARIES)
        if(NOT _themis_zlib_linked
           AND _themis_zlib_interface_libs
           AND NOT _themis_zlib_interface_libs MATCHES "NOTFOUND")
            set(_themis_zlib_linked TRUE)
        endif()
        if(_themis_zlib_linked)
            target_link_libraries(${_target_name} PRIVATE ZLIB::ZLIB)
        endif()
    endif()
    if(NOT _themis_zlib_linked AND ZLIB_LIBRARY)
        target_link_libraries(${_target_name} PRIVATE ${ZLIB_LIBRARY})
        set(_themis_zlib_linked TRUE)
    endif()
    if(UNIX AND NOT APPLE)
        # Keep libz at the end of link lines so transitive RocksDB/zlib symbols
        # still resolve when toolchains enable --as-needed.
        target_link_libraries(${_target_name} PRIVATE "-Wl,--no-as-needed" z "-Wl,--as-needed")
    endif()
endfunction()

if(_themis_docs_db_mode STREQUAL "AUTO")
    if(EXISTS "${THEMIS_DOCS_DB_CACHE_PATH}")
        set(_themis_docs_db_mode "PREBUILT")
        set(_themis_docs_db_selected_prebuilt "${THEMIS_DOCS_DB_CACHE_PATH}")
        message(STATUS "docs.db mode AUTO -> PREBUILT (using local cache: ${THEMIS_DOCS_DB_CACHE_PATH})")
    elseif((DEFINED ENV{CI} OR DEFINED ENV{GITHUB_ACTIONS}) AND EXISTS "${THEMIS_DOCS_DB_PREBUILT_PATH}")
        set(_themis_docs_db_mode "PREBUILT")
        set(_themis_docs_db_selected_prebuilt "${THEMIS_DOCS_DB_PREBUILT_PATH}")
        message(STATUS "docs.db mode AUTO -> PREBUILT (CI with source prebuilt docs.db)")
    else()
        set(_themis_docs_db_mode "BUILD")
        message(STATUS "docs.db mode AUTO -> BUILD")
    endif()
endif()

if(_themis_docs_db_mode STREQUAL "BUILD")
    # Find Python3 for documentation database generation
    find_package(Python3 COMPONENTS Interpreter)
    
    if(Python3_FOUND)
        # Documentation database generation target
        set(DOCS_DB_OUTPUT "${CMAKE_BINARY_DIR}/data/docs.db")
        set(DOCS_JSON_OUTPUT "${CMAKE_BINARY_DIR}/data/docs_database.json")
        set(DOCS_IMPORTER_CPP "${CMAKE_BINARY_DIR}/data/import_docs_rocksdb.cpp")
        
        # Generate JSON documentation database
        add_custom_command(
            OUTPUT ${DOCS_JSON_OUTPUT}
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/data"
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/scripts/generate_docs_database.py
                    --output ${DOCS_JSON_OUTPUT}
            DEPENDS
                ${CMAKE_SOURCE_DIR}/scripts/generate_docs_database.py
                ${CMAKE_SOURCE_DIR}/tools/ingest.py
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Generating documentation JSON database (1151 documents)..."
            VERBATIM
        )
        
        # Generate C++ RocksDB importer
        add_custom_command(
            OUTPUT ${DOCS_IMPORTER_CPP}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/scripts/generate_docs_rocksdb.py
                    --method cpp
                    --output ${DOCS_DB_OUTPUT}
            DEPENDS
                ${DOCS_JSON_OUTPUT}
                ${CMAKE_SOURCE_DIR}/scripts/generate_docs_rocksdb.py
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Generating RocksDB importer C++ code..."
            VERBATIM
        )
        
        # Build RocksDB importer executable (if RocksDB is available)
        find_package(RocksDB QUIET)
        if(RocksDB_FOUND)
            add_executable(import_docs_rocksdb ${DOCS_IMPORTER_CPP})
            target_link_libraries(import_docs_rocksdb
                PRIVATE
                    RocksDB::rocksdb
                    nlohmann_json::nlohmann_json
            )
            themis_link_zlib_if_available(import_docs_rocksdb)
            target_compile_features(import_docs_rocksdb PRIVATE cxx_std_17)
            
            # Import documentation into RocksDB
            add_custom_command(
                OUTPUT ${DOCS_DB_OUTPUT}
                COMMAND import_docs_rocksdb ${DOCS_JSON_OUTPUT} ${DOCS_DB_OUTPUT}
                COMMAND ${CMAKE_COMMAND} -E remove_directory "${THEMIS_DOCS_DB_CACHE_PATH}"
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${DOCS_DB_OUTPUT} "${THEMIS_DOCS_DB_CACHE_PATH}"
                DEPENDS
                    import_docs_rocksdb
                    ${DOCS_JSON_OUTPUT}
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Importing documentation into RocksDB (relational, graph, vector, metadata, :document)..."
                VERBATIM
            )
            
            # Create top-level target
            add_custom_target(docs_database
                DEPENDS ${DOCS_DB_OUTPUT}
            )
            
            # Install documentation database
            install(
                DIRECTORY ${DOCS_DB_OUTPUT}
                DESTINATION data
                COMPONENT documentation
            )
            
            message(STATUS "Documentation database generation enabled")
            message(STATUS "  Output: ${DOCS_DB_OUTPUT}")
            message(STATUS "  Size: ~2-3 MB (1151 documents)")
            message(STATUS "  Cache: ${THEMIS_DOCS_DB_CACHE_PATH}")
        else()
            message(WARNING "RocksDB not found. Documentation database will be generated as JSON only.")
            message(STATUS "JSON documentation database will be available at: ${DOCS_JSON_OUTPUT}")
        endif()
    else()
        message(WARNING "Python3 not found. Documentation database generation disabled.")
        message(STATUS "Install Python 3 to enable automatic documentation database generation.")
    endif()
elseif(_themis_docs_db_mode STREQUAL "PREBUILT")
    if(NOT DEFINED _themis_docs_db_selected_prebuilt)
        set(_themis_docs_db_selected_prebuilt "${THEMIS_DOCS_DB_PREBUILT_PATH}")
    endif()

    if(EXISTS "${_themis_docs_db_selected_prebuilt}")
        install(DIRECTORY "${_themis_docs_db_selected_prebuilt}"
            DESTINATION data
            COMPONENT documentation
            OPTIONAL
        )
        message(STATUS "Using prebuilt documentation database at ${_themis_docs_db_selected_prebuilt}")
    else()
        message(WARNING "docs.db mode PREBUILT selected, but path not found: ${_themis_docs_db_selected_prebuilt}")
    endif()
elseif(_themis_docs_db_mode STREQUAL "OFF")
    message(STATUS "Documentation database packaging disabled (THEMIS_DOCS_DB_MODE=OFF)")
else()
    message(FATAL_ERROR "Invalid THEMIS_DOCS_DB_MODE='${THEMIS_DOCS_DB_MODE}'. Allowed: AUTO, BUILD, PREBUILT, OFF")
endif()

# ─── AdaLoRA Rebuild-Gate (CMake target: adalora_cache_check) ────────────────
#
# Runs scripts/compute_model_fingerprint.py to determine whether the AdaLoRA
# adapter checkpoint needs to be rebuilt.
#
# Decision logic (in priority order):
#   1. THEMIS_ADALORA_FORCE_REBUILD=ON  → always rebuild (exits 2)
#   2. THEMIS_LLM_MODEL_PATH not set    → skip gate silently (no-op stamp)
#   3. Fingerprint matches cache        → up-to-date (exit 0)
#   4. Fingerprint changed / no cache   → rebuild required (exit 2)
#
# The target writes one of two stamp files into THEMIS_ADALORA_CACHE_DIR:
#   adalora_rebuild_required.stamp  — adapter must be retrained
#   adalora_up_to_date.stamp        — cached adapter may be loaded directly
#
# Downstream targets that depend on the adapter can check for these stamps.

option(THEMIS_ADALORA_FORCE_REBUILD
    "Force AdaLoRA adapter rebuild regardless of cached fingerprint"
    OFF)

set(THEMIS_ADALORA_CACHE_DIR
    "${CMAKE_BINARY_DIR}/cache/adalora"
    CACHE PATH "Directory for AdaLoRA checkpoint and model fingerprint cache")

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    set(_adalora_fp_script "${CMAKE_SOURCE_DIR}/scripts/compute_model_fingerprint.py")
    if(EXISTS "${_adalora_fp_script}")
        # Build the environment overrides for the subprocess
        set(_adalora_env_args "")
        if(THEMIS_ADALORA_FORCE_REBUILD)
            list(APPEND _adalora_env_args
                "${CMAKE_COMMAND}" -E env "THEMIS_ADALORA_FORCE_REBUILD=1")
        endif()

        add_custom_target(adalora_cache_check
            COMMAND
                ${CMAKE_COMMAND} -E env
                "THEMIS_ADALORA_CACHE_DIR=${THEMIS_ADALORA_CACHE_DIR}"
                $<$<BOOL:${THEMIS_ADALORA_FORCE_REBUILD}>:THEMIS_ADALORA_FORCE_REBUILD=1>
                "${Python3_EXECUTABLE}" "${_adalora_fp_script}"
            COMMENT "AdaLoRA rebuild gate: checking model fingerprint…"
            VERBATIM
        )
        message(STATUS "AdaLoRA cache-gate target 'adalora_cache_check' registered")
        message(STATUS "  Cache dir: ${THEMIS_ADALORA_CACHE_DIR}")
        message(STATUS "  Force rebuild: ${THEMIS_ADALORA_FORCE_REBUILD}")
    else()
        message(STATUS "AdaLoRA cache-gate: script not found at ${_adalora_fp_script} — target skipped")
    endif()
else()
    message(STATUS "AdaLoRA cache-gate: Python3 not found — adalora_cache_check target skipped")
endif()

if(DEFINED THEMIS_RELEASE_ROOT_DOC_FILES)
    foreach(_themis_doc_file IN LISTS THEMIS_RELEASE_ROOT_DOC_FILES)
        if(EXISTS "${CMAKE_SOURCE_DIR}/${_themis_doc_file}")
            install(FILES "${CMAKE_SOURCE_DIR}/${_themis_doc_file}"
                DESTINATION .
                COMPONENT documentation
                OPTIONAL
            )
        endif()
    endforeach()
endif()

if(DEFINED THEMIS_RELEASE_LAYOUT_DOC)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${THEMIS_RELEASE_LAYOUT_DOC}")
        install(FILES "${CMAKE_SOURCE_DIR}/${THEMIS_RELEASE_LAYOUT_DOC}"
            DESTINATION docs
            COMPONENT documentation
            OPTIONAL
        )
    endif()
endif()

if(DEFINED THEMIS_RELEASE_SETUP_SCRIPT)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${THEMIS_RELEASE_SETUP_SCRIPT}")
        install(FILES "${CMAKE_SOURCE_DIR}/${THEMIS_RELEASE_SETUP_SCRIPT}"
            DESTINATION bin
            COMPONENT tools
            OPTIONAL
        )
    endif()
endif()

# ============================================================================
# OPTIONAL LLM MODEL PACKAGE CONTENT
# ============================================================================

# Models for release packages:
# - Gemma stays local for develop workflows
# - tinyllama is the deploy baseline via Ollama/local model directory
set(THEMIS_MODELS_MODE "SKIP" CACHE STRING "models packaging mode: AUTO, PACKAGE, SKIP")
set_property(CACHE THEMIS_MODELS_MODE PROPERTY STRINGS AUTO PACKAGE SKIP)
set(THEMIS_MODELS_SOURCE_DIR "${CMAKE_SOURCE_DIR}/models" CACHE PATH "Directory containing packaged LLM model files")
option(THEMIS_PACKAGE_INCLUDE_TINYLLAMA "Include tinyllama artifacts in packaged models component" ON)
option(THEMIS_PACKAGE_INCLUDE_GEMMA "Include Gemma artifacts in packaged models component" OFF)

set(_themis_models_mode "${THEMIS_MODELS_MODE}")
if(_themis_models_mode STREQUAL "AUTO")
    if(EXISTS "${THEMIS_MODELS_SOURCE_DIR}")
        set(_themis_models_mode "PACKAGE")
        message(STATUS "models mode AUTO -> PACKAGE (models dir found)")
    else()
        set(_themis_models_mode "SKIP")
        message(STATUS "models mode AUTO -> SKIP (models dir not found: ${THEMIS_MODELS_SOURCE_DIR})")
    endif()
endif()

if(_themis_models_mode STREQUAL "PACKAGE")
    if(EXISTS "${THEMIS_MODELS_SOURCE_DIR}")
        file(GLOB _themis_tinyllama_candidates
            "${THEMIS_MODELS_SOURCE_DIR}/*tinyllama*.gguf"
            "${THEMIS_MODELS_SOURCE_DIR}/*TinyLlama*.gguf"
            "${THEMIS_MODELS_SOURCE_DIR}/default.gguf"
        )

        if(THEMIS_PACKAGE_INCLUDE_TINYLLAMA AND NOT _themis_tinyllama_candidates)
            message(FATAL_ERROR
                "models mode PACKAGE requires TinyLlama GGUF artifacts, but none were found in '${THEMIS_MODELS_SOURCE_DIR}'. "
                "Provide TinyLlama files or set THEMIS_PACKAGE_INCLUDE_TINYLLAMA=OFF explicitly."
            )
        endif()

        if(THEMIS_PACKAGE_INCLUDE_TINYLLAMA)
            install(DIRECTORY "${THEMIS_MODELS_SOURCE_DIR}/"
                DESTINATION models
                COMPONENT models
                OPTIONAL
                FILES_MATCHING
                PATTERN "*tinyllama*.gguf"
                PATTERN "*TinyLlama*.gguf"
                PATTERN "default.gguf"
                PATTERN "*gemma*" EXCLUDE
                PATTERN "*Gemma*" EXCLUDE
            )
        endif()

        if(THEMIS_PACKAGE_INCLUDE_GEMMA)
            install(DIRECTORY "${THEMIS_MODELS_SOURCE_DIR}/"
                DESTINATION models
                COMPONENT models
                OPTIONAL
                FILES_MATCHING
                PATTERN "*gemma*"
                PATTERN "*Gemma*"
            )
        endif()

        message(STATUS "Including packaged runtime models from: ${THEMIS_MODELS_SOURCE_DIR}")
        message(STATUS "  - tinyllama in package: ${THEMIS_PACKAGE_INCLUDE_TINYLLAMA}")
        message(STATUS "  - gemma in package: ${THEMIS_PACKAGE_INCLUDE_GEMMA}")
    else()
        message(FATAL_ERROR "models mode PACKAGE selected, but directory not found: ${THEMIS_MODELS_SOURCE_DIR}")
    endif()
elseif(_themis_models_mode STREQUAL "SKIP")
    message(STATUS "Runtime model packaging disabled (THEMIS_MODELS_MODE=${_themis_models_mode})")
else()
    message(FATAL_ERROR "Invalid THEMIS_MODELS_MODE='${THEMIS_MODELS_MODE}'. Allowed: AUTO, PACKAGE, SKIP")
endif()

# Local develop deployment helper: pull tinyllama via Ollama and export/copy into models/.
if(WIN32)
    add_custom_target(deploy-ollama-tinyllama
        COMMAND "${CMAKE_COMMAND}" -E echo "Deploying tinyllama:1.1b via Ollama to ${THEMIS_MODELS_SOURCE_DIR}"
        COMMAND pwsh -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_SOURCE_DIR}/scripts/download-ollama-models-fixed.ps1"
            -ModelNames tinyllama:1.1b
            -OutputDir "${THEMIS_MODELS_SOURCE_DIR}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Download and deploy tinyllama model for local develop workflow"
        VERBATIM
    )
endif()

# ============================================================================
# LEGAL TRAINING DATA INGESTION (HuggingFace legal-bert-de)
# ============================================================================

# Control whether legal training data is ingested during build. Defaults OFF.
# This is an optional feature that downloads and imports HuggingFace legal-bert-de dataset.
option(THEMIS_BUILD_LEGAL_TRAINING_DATA "Generate legal training data database during build" OFF)

if(THEMIS_BUILD_LEGAL_TRAINING_DATA)
    # Find Python3 for legal training data ingestion
    find_package(Python3 COMPONENTS Interpreter)
    
    if(Python3_FOUND)
        # Legal training data paths
        set(LEGAL_JSON_OUTPUT "${CMAKE_BINARY_DIR}/data/legal_training_data.json")
        set(LEGAL_DB_OUTPUT "${CMAKE_BINARY_DIR}/data/legal_training.db")
        set(LEGAL_DB_STAMP "${CMAKE_BINARY_DIR}/data/legal_training.db.stamp")
        set(LEGAL_IMPORTER_CPP "${CMAKE_BINARY_DIR}/data/import_legal_rocksdb.cpp")
        
        # Step 1: Download and ingest HuggingFace dataset to JSON
        add_custom_command(
            OUTPUT ${LEGAL_JSON_OUTPUT}
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/data"
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/scripts/ingest_legal_training_data.py
                    --output ${LEGAL_JSON_OUTPUT}
                    --max-samples 10000
            DEPENDS
                ${CMAKE_SOURCE_DIR}/scripts/ingest_legal_training_data.py
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Ingesting HuggingFace legal-bert-de dataset (10000 samples)..."
            VERBATIM
        )
        
        # Step 2: Generate C++ RocksDB importer
        add_custom_command(
            OUTPUT ${LEGAL_IMPORTER_CPP}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/scripts/generate_legal_rocksdb.py
                    --method cpp
                    --output ${LEGAL_DB_OUTPUT}
            DEPENDS
                ${LEGAL_JSON_OUTPUT}
                ${CMAKE_SOURCE_DIR}/scripts/generate_legal_rocksdb.py
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Generating RocksDB importer for legal training data..."
            VERBATIM
        )
        
        # Step 3: Build and run RocksDB importer (if RocksDB is available)
        find_package(RocksDB QUIET)
        if(RocksDB_FOUND)
            # Build importer executable
            add_executable(import_legal_rocksdb ${LEGAL_IMPORTER_CPP})
            target_link_libraries(import_legal_rocksdb
                PRIVATE
                    RocksDB::rocksdb
                    nlohmann_json::nlohmann_json
            )
            themis_link_zlib_if_available(import_legal_rocksdb)
            target_compile_features(import_legal_rocksdb PRIVATE cxx_std_17)
            
            # Step 4: Import legal training data into RocksDB
            # Use a stamp file because RocksDB creates a directory, which CMake cannot track properly
            add_custom_command(
                OUTPUT ${LEGAL_DB_STAMP}
                COMMAND import_legal_rocksdb ${LEGAL_JSON_OUTPUT} ${LEGAL_DB_OUTPUT}
                COMMAND ${CMAKE_COMMAND} -E touch ${LEGAL_DB_STAMP}
                DEPENDS
                    import_legal_rocksdb
                    ${LEGAL_JSON_OUTPUT}
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Importing legal training data into RocksDB..."
                VERBATIM
            )
            
            # Step 5: Create top-level target
            add_custom_target(legal_training_data
                DEPENDS ${LEGAL_DB_STAMP}
            )
            
            # Step 6: Installation (optional component)
            install(
                DIRECTORY ${LEGAL_DB_OUTPUT}
                DESTINATION data
                COMPONENT legal_training
                OPTIONAL
            )
            
            message(STATUS "Legal training data ingestion enabled")
            message(STATUS "  Output: ${LEGAL_DB_OUTPUT}")
            message(STATUS "  Source: HuggingFace joelito/legal_mc_de")
            message(STATUS "  Max samples: 10000")
        else()
            message(WARNING "RocksDB not found. Legal training data will be JSON only.")
            message(STATUS "JSON legal training data will be available at: ${LEGAL_JSON_OUTPUT}")
            
            # Create a target for JSON-only output
            add_custom_target(legal_training_data
                DEPENDS ${LEGAL_JSON_OUTPUT}
            )
        endif()
    else()
        message(WARNING "Python3 not found. Legal training data ingestion disabled.")
        message(STATUS "Install Python 3 to enable automatic legal training data ingestion.")
    endif()
else()
    message(STATUS "Legal training data ingestion skipped (THEMIS_BUILD_LEGAL_TRAINING_DATA=OFF)")
    message(STATUS "To enable: cmake -DTHEMIS_BUILD_LEGAL_TRAINING_DATA=ON")
endif()

# ============================================================================
# MULTI-PLATFORM PACKAGE SYSTEM (CMake-Only)
# ============================================================================

# Enable multi-platform vcpkg package building targets
option(THEMIS_ENABLE_PACKAGE_SYSTEM "Enable multi-platform package building targets" ON)
if(THEMIS_ENABLE_PACKAGE_SYSTEM AND EXISTS "${CMAKE_SOURCE_DIR}/cmake/VcpkgPackageSystem.cmake")
    include(cmake/VcpkgPackageSystem.cmake)
    message(STATUS "Multi-platform package system: ENABLED")
else()
    message(STATUS "Multi-platform package system: DISABLED")
endif()

# ============================================================================
# DOCKER BUILD SYSTEM (CMake-Only)
# ============================================================================

# Enable Docker build targets
option(THEMIS_ENABLE_DOCKER_SYSTEM "Enable Docker build targets" ON)
if(THEMIS_ENABLE_DOCKER_SYSTEM AND EXISTS "${CMAKE_SOURCE_DIR}/cmake/DockerBuildSystem.cmake")
    include(cmake/DockerBuildSystem.cmake)
    message(STATUS "Docker build system: ENABLED")
else()
    message(STATUS "Docker build system: DISABLED")
endif()

# ============================================================================
# CPACK DISTRIBUTION
# All CPACK_* variables must be set BEFORE include(CPack) so that
# the generated CPackConfig.cmake / CPackSourceConfig.cmake picks them up.
#
# Deployment folder structure (defined in cmake/CMakeLists.txt install() rules):
#   bin/         — all runtime binaries (themis_server, themisctl, themis-export, themis-model, …)
#   lib/         — shared/static libraries (themis_core, *.so / *.dll / *.a)
#   include/     — public SDK headers
#   data/        — optional: docs.db, legal training data
#   models/      — optional: LLM runtime models
#   bin/benchmarks/ — optional: benchmark binaries (THEMIS_BUILD_BENCHMARKS)
#
# Build-time binaries land in <build-dir>/bin/ via RUNTIME_OUTPUT_DIRECTORY
# (search for "themis_server RUNTIME_OUTPUT_DIRECTORY" in cmake/CMakeLists.txt).
# GNUInstallDirs is included below so cmake/CMakeLists.txt install() rules and
# this CPack block use the same standard variables (CMAKE_INSTALL_BINDIR = bin).
# ============================================================================

set(_themis_runtime_layout_file "${CMAKE_SOURCE_DIR}/cmake/packaging/RuntimeLayout.cmake")
if(EXISTS "${_themis_runtime_layout_file}")
    include("${_themis_runtime_layout_file}")
endif()

include(GNUInstallDirs)

# Linux DEB/RPM packages follow the /usr prefix convention so installed files
# land in /usr/bin, /usr/lib, /usr/include — not /usr/local/*.
# ZIP/TGZ archives use the default (no prefix, relative paths).
if(NOT WIN32 AND NOT APPLE)
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
endif()

# --- Common metadata ---
set(_themis_package_channel_suffix "")
if(NOT "${THEMIS_VERSION_TYPE}" STREQUAL "stable")
    set(_themis_package_channel_suffix "-${THEMIS_VERSION_TYPE}")
endif()

set(CPACK_PACKAGE_NAME        "themisdb")
set(CPACK_PACKAGE_VENDOR      "ThemisDB Group GmbH")
set(CPACK_PACKAGE_VERSION     "${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ThemisDB - Enterprise Distributed Database")
set(CPACK_PACKAGE_DESCRIPTION
    "ThemisDB is an enterprise-grade distributed database with built-in AI/ML support, graph traversal, time-series analytics, and a hybrid relational/document/vector storage engine.")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/makr-code/ThemisDB")
set(CPACK_PACKAGE_CONTACT      "ThemisDB Maintainers <themisdb@vcc.example.com>")

# CPack WIX requires a license file extension like .txt/.rtf.
set(_themis_cpack_license_txt "${CMAKE_BINARY_DIR}/CPACK-LICENSE.txt")
configure_file("${CMAKE_SOURCE_DIR}/LICENSE" "${_themis_cpack_license_txt}" COPYONLY)
set(CPACK_RESOURCE_FILE_LICENSE "${_themis_cpack_license_txt}")

# Source archive (works on all platforms)
set(CPACK_SOURCE_GENERATOR "TGZ;ZIP")
set(CPACK_SOURCE_IGNORE_FILES
    "\\.git/"
    "\\.github/"
    "build/"
    "vcpkg/"
    "\\.vs/"
    "node_modules/"
    "\.gitmodules"
)
foreach(_themis_excluded_plugin IN LISTS THEMIS_RELEASE_EXCLUDED_PLUGIN_DIRS)
    list(APPEND CPACK_SOURCE_IGNORE_FILES "plugins/${_themis_excluded_plugin}/")
endforeach()

if(WIN32)
    # ---- Windows: ZIP + WiX/MSI (+ NSIS as optional fallback installer) ----
    list(APPEND CPACK_PRE_BUILD_SCRIPTS
        "${CMAKE_SOURCE_DIR}/cmake/packaging/ValidateWindowsPackage.cmake")
    list(APPEND CPACK_POST_BUILD_SCRIPTS
        "${CMAKE_SOURCE_DIR}/cmake/packaging/ValidateWindowsCpackArtifacts.cmake")
    # WIX requires WiX Toolset v3 (candle.exe/light.exe) on PATH.
    # NSIS requires NSIS installed (makensis on PATH) — add it only when available.
    find_program(_NSIS_MAKE makensis)
    if(_NSIS_MAKE)
        set(CPACK_GENERATOR "ZIP;WIX;NSIS")
    else()
        set(CPACK_GENERATOR "ZIP;WIX")
    endif()
    # Keep deployable Windows packages bounded to the runtime payload. Including
    # development/evaluation components pulls several multi-hundred-MB static
    # libraries into WiX's cabinet, which exceeds the MSI 2 GiB limit.
    set(CPACK_COMPONENTS_ALL runtime tools models documentation)
    set(CPACK_PACKAGE_FILE_NAME "ThemisDB-${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}-Windows-x64")
    # WiX Product/@Version must be numeric (x.y.z.w); prerelease labels are invalid here.
    set(CPACK_PACKAGE_VERSION "${THEMIS_VERSION}")

    # WiX / MSI specific
    # A stable upgrade GUID ensures "upgrade in place" behaviour across versions.
    # Do NOT change this GUID once the product has been released.
    set(CPACK_WIX_UPGRADE_GUID     "E2A3B4C5-D6E7-4F80-91A2-B3C4D5E6F7A8")
    set(CPACK_WIX_PRODUCT_GUID     "*")   # auto-generated per build is fine for ProductCode
    set(CPACK_WIX_PRODUCT_NAME     "ThemisDB ${THEMIS_VERSION_STRING}")
    set(CPACK_WIX_PROGRAM_MENU_FOLDER "ThemisDB")
    set(CPACK_WIX_PROPERTY_ARPURLINFOABOUT  "https://github.com/makr-code/ThemisDB")
    set(CPACK_WIX_PROPERTY_ARPHELPLINK      "https://github.com/makr-code/ThemisDB/issues")
    set(CPACK_WIX_PROPERTY_ARPCONTACT       "ThemisDB Maintainers")

elseif(APPLE)
    # ---- macOS: TGZ + ZIP ----
    set(CPACK_GENERATOR "TGZ;ZIP")
    set(CPACK_PACKAGE_FILE_NAME "themisdb-${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}-macOS-${CMAKE_SYSTEM_PROCESSOR}")

else()
    # ---- Linux: TGZ + DEB + RPM ----
    set(CPACK_GENERATOR "TGZ;DEB;RPM")
    set(CPACK_PACKAGE_FILE_NAME
        "themisdb-${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")

    # DEB metadata
    set(CPACK_DEBIAN_PACKAGE_NAME        "themisdb")
    set(CPACK_DEBIAN_PACKAGE_VERSION     "${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER  "ThemisDB Maintainers <themisdb@vcc.example.com>")
    set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
        "ThemisDB Enterprise Distributed Database\n Enterprise-grade distributed database with AI/ML support, graph traversal, time-series analytics, and a hybrid relational/document/vector storage engine.")
    set(CPACK_DEBIAN_PACKAGE_SECTION     "database")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY    "optional")
    set(CPACK_DEBIAN_PACKAGE_HOMEPAGE    "https://github.com/makr-code/ThemisDB")
    # Let CPack derive the file name following Debian conventions (name_version_arch.deb)
    set(CPACK_DEBIAN_FILE_NAME           "DEB-DEFAULT")
    # Runtime library dependencies (not -dev packages — those are for compilation only).
    # dpkg-shlibdeps (SHLIBDEPS ON below) will auto-resolve most shared-library deps;
    # these explicit entries act as a conservative fallback for static/mixed builds.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS
        "libatomic1, libgfortran5, librocksdb8.9 | librocksdb-dev, libgrpc++1.51 | libgrpc++-dev, libssl3, libboost-dev | libboost-system-dev | libboost-filesystem-dev")
    # SHLIBDEPS resolves shared-library deps automatically when dpkg-shlibdeps is available.
    # Falls back gracefully when the tool is absent (local builds without full dpkg stack).
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS   ON)
    if(EXISTS "${CMAKE_SOURCE_DIR}/debian/themisdb.postinst" AND EXISTS "${CMAKE_SOURCE_DIR}/debian/themisdb.postrm")
        set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
            "${CMAKE_SOURCE_DIR}/debian/themisdb.postinst;${CMAKE_SOURCE_DIR}/debian/themisdb.postrm")
    endif()

    # RPM metadata
    set(CPACK_RPM_PACKAGE_NAME       "themisdb")
    set(CPACK_RPM_PACKAGE_VERSION    "${THEMIS_VERSION_STRING}${_themis_package_channel_suffix}")
    set(CPACK_RPM_PACKAGE_LICENSE    "Proprietary")
    set(CPACK_RPM_PACKAGE_GROUP      "Applications/Databases")
    set(CPACK_RPM_PACKAGE_URL        "https://github.com/makr-code/ThemisDB")
    set(CPACK_RPM_PACKAGE_REQUIRES
        "libatomic, libgfortran, rocksdb, grpc, openssl-libs, boost-filesystem")
endif()

# Persist a per-build diagnostic log in the repo root logs/ directory. The
# filename is the deterministic build UUID so each configure/build cycle is easy
# to trace and correlate to its artifacts.
set(THEMIS_BUILD_LOG_DIR "${CMAKE_SOURCE_DIR}/logs")
file(MAKE_DIRECTORY "${THEMIS_BUILD_LOG_DIR}")

if(DEFINED THEMIS_BUILD_UUID AND NOT "${THEMIS_BUILD_UUID}" STREQUAL "")
    set(THEMIS_BUILD_LOG_PATH "${THEMIS_BUILD_LOG_DIR}/${THEMIS_BUILD_UUID}.log")
    set(_THEMIS_BUILD_LOG_SCRIPT "${CMAKE_BINARY_DIR}/cmake/write_build_log.cmake")
    configure_file("${CMAKE_SOURCE_DIR}/cmake/WriteBuildLog.cmake" "${_THEMIS_BUILD_LOG_SCRIPT}" COPYONLY)

    add_custom_target(themis_build_log ALL
        COMMAND ${CMAKE_COMMAND}
            -DLOG_DIR=${THEMIS_BUILD_LOG_DIR}
            -DLOG_PATH=${THEMIS_BUILD_LOG_PATH}
            -DGENERATOR=${CMAKE_GENERATOR}
            -DBINARY_DIR=${CMAKE_BINARY_DIR}
            -DPROJECT_NAME=${PROJECT_NAME}
            -DVERSION=${THEMIS_VERSION}
            -DBUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DTHEMIS_BUILD_UUID=${THEMIS_BUILD_UUID}
            -DTHEMIS_BUILD_ID=${THEMIS_BUILD_ID}
            -DTHEMIS_BUILD_TIMESTAMP=${THEMIS_BUILD_TIMESTAMP}
            -DTHEMIS_BUILD_CHANNEL=${THEMIS_BUILD_CHANNEL}
            -DTHEMIS_BUILD_VERSION_STRING=${THEMIS_BUILD_VERSION_STRING}
            -DTHEMIS_EDITION=${THEMIS_EDITION}
            -P "${_THEMIS_BUILD_LOG_SCRIPT}"
        COMMENT "Writing build log ${THEMIS_BUILD_LOG_PATH}"
        VERBATIM
    )

    file(WRITE "${THEMIS_BUILD_LOG_PATH}" "ThemisDB build log\n")
endif()

# include(CPack) must come AFTER all CPACK_* variables are set.
include(CPack)

message(STATUS "==========================================")
message(STATUS "ThemisDB ${THEMIS_VERSION}")
if(DEFINED THEMIS_BUILD_UUID AND NOT "${THEMIS_BUILD_UUID}" STREQUAL "")
    message(STATUS "Build UUID: ${THEMIS_BUILD_UUID}")
endif()
if(DEFINED THEMIS_BUILD_ID AND NOT "${THEMIS_BUILD_ID}" STREQUAL "")
    message(STATUS "Build ID: ${THEMIS_BUILD_ID}")
endif()
if(DEFINED THEMIS_BUILD_TIMESTAMP AND NOT "${THEMIS_BUILD_TIMESTAMP}" STREQUAL "")
    message(STATUS "Build timestamp: ${THEMIS_BUILD_TIMESTAMP}")
endif()
if(DEFINED THEMIS_BUILD_CHANNEL AND NOT "${THEMIS_BUILD_CHANNEL}" STREQUAL "")
    message(STATUS "Build channel: ${THEMIS_BUILD_CHANNEL}")
endif()
message(STATUS "Edition: ${THEMIS_EDITION}")
message(STATUS "==========================================")
