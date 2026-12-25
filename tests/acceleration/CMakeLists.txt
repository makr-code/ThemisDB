# Acceleration module test registration (pilot extraction from root tests/CMakeLists.txt)

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../test_backend_registry_startup.cpp")
    message(STATUS "Adding BackendRegistry startup focused tests (acceleration, Issue #37, v1.7.0)")

    add_executable(test_backend_registry_startup_focused
        ../test_backend_registry_startup.cpp
    )

    target_include_directories(test_backend_registry_startup_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    set(_acceleration_startup_core_target themis_core)
    if(THEMIS_BUILD_MODULAR AND TARGET themis_base)
        set(_acceleration_startup_core_target themis_base)
    endif()
    target_link_libraries(test_backend_registry_startup_focused PRIVATE
        ${TEST_LIBS}
        ${_acceleration_startup_core_target}
        Threads::Threads
    )

    target_compile_definitions(test_backend_registry_startup_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_focused_test(
        MODULE acceleration
        NAME BackendRegistryStartupFocusedTests
        TARGET test_backend_registry_startup_focused
        TIER unit
        TIMEOUT 60
        LABELS backend-registry capability-negotiation v1.7.0 thread-safety
    )

    message(STATUS "  BackendRegistry: initializeRuntime, default requirements, capability-driven selection, re-initialization, consistency with selectXBackendFor, thread-safety")
else()
    message(STATUS "BackendRegistry startup focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/../test_backend_registry_startup.cpp")
endif()

if(NOT TARGET test_backend_capability_matrix_focused)
    add_executable(test_backend_capability_matrix_focused test_backend_capability_matrix.cpp)
    target_include_directories(test_backend_capability_matrix_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_acceleration_matrix_core_target themis_core)
    if(THEMIS_BUILD_MODULAR AND TARGET themis_base)
        set(_acceleration_matrix_core_target themis_base)
    endif()
    target_link_libraries(test_backend_capability_matrix_focused PRIVATE
        ${TEST_LIBS}
        ${_acceleration_matrix_core_target}
        Threads::Threads
    )
    target_compile_definitions(test_backend_capability_matrix_focused PRIVATE THEMIS_TEST_BUILD=1)
    themis_register_module_focused_test(
        MODULE acceleration
        NAME BackendCapabilityMatrixFocusedTests
        TARGET test_backend_capability_matrix_focused
        TIER unit
        TIMEOUT 60
        LABELS backend-registry capability-negotiation
    )
endif()

if(EXISTS "${THEMIS_ROOT_DIR}/tests/test_multi_gpu_backend.cpp" AND
   NOT TARGET module_acceleration_test_multi_gpu_backend_focused)
    set(_acceleration_multi_gpu_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _acceleration_multi_gpu_test_libs GTest::gmock gmock::gmock)

    add_executable(module_acceleration_test_multi_gpu_backend_focused
        ${THEMIS_ROOT_DIR}/tests/test_multi_gpu_backend.cpp
    )
    target_include_directories(module_acceleration_test_multi_gpu_backend_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_acceleration_multi_gpu_core_target themis_core)
    if(THEMIS_BUILD_MODULAR AND TARGET themis_base)
        set(_acceleration_multi_gpu_core_target themis_base)
    endif()
    target_link_libraries(module_acceleration_test_multi_gpu_backend_focused PRIVATE
        ${_acceleration_multi_gpu_test_libs}
        ${_acceleration_multi_gpu_core_target}
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_acceleration_test_multi_gpu_backend_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE acceleration
        NAME MultiGPUBackendFocusedTests
        TARGET module_acceleration_test_multi_gpu_backend_focused
        TIER unit
        TIMEOUT 120
        LABELS acceleration multi-gpu cuda hip vulkan cpu-fallback
    )
endif()

# AUTOGEN PREFIX BLOCK: acceleration
file(GLOB ACCELERATION_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_acceleration_*.cpp"
)
list(APPEND ACCELERATION_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_ai_hardware_dispatcher.cpp"
)

foreach(_src IN LISTS ACCELERATION_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_acceleration_${_stem}_autofocused")
    set(_ctest "${_stem}_acceleration_AutoFocusedTests")
    set(_extra_sources)

    if(TARGET ${_target})
        continue()
    endif()

    if(_stem STREQUAL "test_acceleration_dispatch")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/acceleration/cpu_backend.cpp
            ${THEMIS_ROOT_DIR}/src/acceleration/cuda_backend.cpp
        )
    elseif(_stem STREQUAL "test_ai_hardware_dispatcher")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/acceleration/ai_hardware_dispatcher.cpp
        )
    endif()

    add_executable(${_target}
        "${_src}"
        ${_extra_sources}
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE acceleration
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS acceleration autogen
    )
endforeach()
# ---------------------------------------------------------------------------
# ZludaKernelFn bridge tests (P4 -- ZLUDA-Backend Bridge API)
# Compiled with THEMIS_ENABLE_ZLUDA=1 so the bridge code is reachable without
# requiring real ZLUDA/AMD GPU hardware.
# ---------------------------------------------------------------------------
if(NOT TARGET test_zluda_backend_bridge)
    add_executable(test_zluda_backend_bridge
        ${CMAKE_CURRENT_SOURCE_DIR}/test_zluda_backend.cpp
        ${THEMIS_ROOT_DIR}/src/acceleration/zluda_backend.cpp
    )

    target_include_directories(test_zluda_backend_bridge PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_zluda_backend_bridge PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )

    target_compile_definitions(test_zluda_backend_bridge PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_ENABLE_ZLUDA=1
    )

    themis_register_module_focused_test(
        MODULE acceleration
        NAME ZludaBackendBridgeTests
        TARGET test_zluda_backend_bridge
        TIER unit
        TIMEOUT 60
        LABELS acceleration zluda bridge-injection thread-safety
    )

    message(STATUS "ZLUDA backend bridge tests registered (THEMIS_ENABLE_ZLUDA=1, no GPU required)")
endif()

# Signed end-to-end plugin admission regressions. Keep the fixture libraries
# test-only; they exercise the production loader and unchanged factory ABI.
if(TARGET OpenSSL::Crypto)
    foreach(_plugin_fixture IN ITEMS idempotent concurrent conflict valid reentrant factory_throw create_throw bootstrap)
        if(_plugin_fixture STREQUAL "conflict")
            set(_plugin_fixture_name "AdmissionIdempotentFixture")
            set(_plugin_fixture_version "2")
        elseif(_plugin_fixture STREQUAL "idempotent")
            set(_plugin_fixture_name "AdmissionIdempotentFixture")
            set(_plugin_fixture_version "1")
        elseif(_plugin_fixture STREQUAL "factory_throw")
            set(_plugin_fixture_name "AdmissionFactoryThrowFixture")
            set(_plugin_fixture_version "1")
        elseif(_plugin_fixture STREQUAL "create_throw")
            set(_plugin_fixture_name "AdmissionCreateThrowFixture")
            set(_plugin_fixture_version "1")
        elseif(_plugin_fixture STREQUAL "valid")
            set(_plugin_fixture_name "AdmissionValidFollowupFixture")
            set(_plugin_fixture_version "1")
        elseif(_plugin_fixture STREQUAL "reentrant")
            set(_plugin_fixture_name "AdmissionReentrantFixture")
            set(_plugin_fixture_version "1")
        elseif(_plugin_fixture STREQUAL "bootstrap")
            set(_plugin_fixture_name "AdmissionBootstrapFixture")
            set(_plugin_fixture_version "1")
        else()
            set(_plugin_fixture_name "AdmissionConcurrentFixture")
            set(_plugin_fixture_version "1")
        endif()

        add_library(themis_accel_admission_${_plugin_fixture} SHARED
            plugin_admission_fixture.cpp
        )
        set_target_properties(themis_accel_admission_${_plugin_fixture} PROPERTIES
            PREFIX ""
            OUTPUT_NAME "themis_accel_admission_${_plugin_fixture}"
        )
        target_include_directories(themis_accel_admission_${_plugin_fixture} PRIVATE
            ${THEMIS_ROOT_DIR}/include
        )
        set(_acceleration_fixture_core_target themis_core)
        if(THEMIS_BUILD_MODULAR AND TARGET themis_base)
            set(_acceleration_fixture_core_target themis_base)
        endif()
        target_link_libraries(themis_accel_admission_${_plugin_fixture} PRIVATE
            ${_acceleration_fixture_core_target}
        )
        target_compile_definitions(themis_accel_admission_${_plugin_fixture} PRIVATE
            THEMIS_TEST_PLUGIN_NAME="${_plugin_fixture_name}"
            THEMIS_TEST_PLUGIN_VERSION="${_plugin_fixture_version}"
        )
        if(_plugin_fixture STREQUAL "bootstrap")
            target_compile_definitions(themis_accel_admission_${_plugin_fixture} PRIVATE
                THEMIS_TEST_FACTORY_REGISTRY_LOOKUP=1
            )
        endif()
        if(_plugin_fixture STREQUAL "factory_throw")
            target_compile_definitions(themis_accel_admission_${_plugin_fixture} PRIVATE
                THEMIS_TEST_FACTORY_THROWS=1
            )
        elseif(_plugin_fixture STREQUAL "create_throw")
            target_compile_definitions(themis_accel_admission_${_plugin_fixture} PRIVATE
                THEMIS_TEST_CREATE_THROWS=1
            )
        endif()
    endforeach()

    add_executable(test_acceleration_plugin_admission_focused
        test_plugin_admission.cpp
    )
    target_include_directories(test_acceleration_plugin_admission_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_acceleration_admission_core_target themis_core)
    if(THEMIS_BUILD_MODULAR AND TARGET themis_base)
        set(_acceleration_admission_core_target themis_base)
    endif()
    set(_acceleration_admission_test_libs ${TEST_LIBS})
    if(WIN32)
        target_sources(test_acceleration_plugin_admission_focused PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        list(REMOVE_ITEM _acceleration_admission_test_libs
            GTest::gtest_main ${TEST_GMOCK_LIB})
        if(TARGET GTest::gtest)
            list(APPEND _acceleration_admission_test_libs GTest::gtest)
        endif()
    endif()
    target_link_libraries(test_acceleration_plugin_admission_focused PRIVATE
        ${_acceleration_admission_test_libs}
        ${_acceleration_admission_core_target}
        OpenSSL::Crypto
        Threads::Threads
        ${CMAKE_DL_LIBS}
    )
    target_compile_definitions(test_acceleration_plugin_admission_focused PRIVATE
        THEMIS_ADMISSION_FIXTURE_IDEMPOTENT="$<TARGET_FILE:themis_accel_admission_idempotent>"
        THEMIS_ADMISSION_FIXTURE_CONCURRENT="$<TARGET_FILE:themis_accel_admission_concurrent>"
        THEMIS_ADMISSION_FIXTURE_CONFLICT="$<TARGET_FILE:themis_accel_admission_conflict>"
        THEMIS_ADMISSION_FIXTURE_VALID="$<TARGET_FILE:themis_accel_admission_valid>"
        THEMIS_ADMISSION_FIXTURE_REENTRANT="$<TARGET_FILE:themis_accel_admission_reentrant>"
        THEMIS_ADMISSION_FIXTURE_FACTORY_THROW="$<TARGET_FILE:themis_accel_admission_factory_throw>"
        THEMIS_ADMISSION_FIXTURE_CREATE_THROW="$<TARGET_FILE:themis_accel_admission_create_throw>"
        THEMIS_ADMISSION_FIXTURE_BOOTSTRAP="$<TARGET_FILE:themis_accel_admission_bootstrap>"
        THEMIS_TEST_BUILD=1
    )
    if(MSVC)
        target_compile_options(test_acceleration_plugin_admission_focused PRIVATE /Gy-)
        target_link_options(test_acceleration_plugin_admission_focused PRIVATE /OPT:NOREF)
    endif()
    add_dependencies(test_acceleration_plugin_admission_focused
        themis_accel_admission_idempotent
        themis_accel_admission_concurrent
        themis_accel_admission_conflict
        themis_accel_admission_valid
        themis_accel_admission_reentrant
        themis_accel_admission_factory_throw
        themis_accel_admission_create_throw
        themis_accel_admission_bootstrap
    )
    themis_register_module_focused_test(
        MODULE acceleration
        NAME AccelerationPluginAdmissionFocusedTests
        TARGET test_acceleration_plugin_admission_focused
        TIER unit
        TIMEOUT 120
        LABELS plugin admission signed-loader thread-safety
        ARGS --gtest_fail_if_no_test_linked
    )
    themis_register_module_focused_test(
        MODULE acceleration
        NAME AccelerationPluginLoaderBootstrapFocusedTests
        TARGET test_acceleration_plugin_admission_focused
        TIER unit
        TIMEOUT 60
        LABELS plugin admission signed-loader
        ARGS --gtest_filter=AccelerationPluginAdmission.StandaloneLoaderFactoryPreservesCpuBackends
    )
endif()
