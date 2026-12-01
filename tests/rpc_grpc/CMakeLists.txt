cmake_minimum_required(VERSION 3.20)
# Placeholder module test directory for mirrored src structure.

# Standalone circuit-breaker suite (no external gRPC service required).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_rpc_grpc_circuit_breaker_focused.cpp")
    set(_target "module_rpc_grpc_test_rpc_grpc_circuit_breaker_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_rpc_grpc_circuit_breaker_focused.cpp
            ${THEMIS_ROOT_DIR}/src/rpc_grpc/circuit_breaker.cpp
        )
        target_include_directories(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            Threads::Threads
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
        themis_register_module_focused_test(
            MODULE rpc_grpc
            NAME test_rpc_grpc_circuit_breaker_rpc_grpc_FocusedTests
            TARGET ${_target}
            TIER unit
            TIMEOUT 30
            LABELS rpc_grpc circuit_breaker
        )
    endif()
endif()

# Phase 4 contract-hardening focused tests.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_rpc_grpc_contract_hardening_focused.cpp")
    set(_target "module_rpc_grpc_test_rpc_grpc_contract_hardening_focused_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_rpc_grpc_contract_hardening_focused.cpp
            ${THEMIS_ROOT_DIR}/src/rpc_grpc/grpc_plugin.cpp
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
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:gRPC::grpc++>
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_TEST_BUILD=1
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:THEMIS_ENABLE_GRPC=1>
        )
        themis_register_module_focused_test(
            MODULE rpc_grpc
            NAME   test_rpc_grpc_contract_hardening_focused_rpc_grpc_FocusedTests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  rpc_grpc wave_b wave_b_boundary_api_transport
        )
    endif()
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_rpc_grpc_integration_focused.cpp")
    set(_target "module_rpc_grpc_test_rpc_grpc_integration_focused_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_rpc_grpc_integration_focused.cpp
            ${THEMIS_ROOT_DIR}/src/rpc_grpc/grpc_plugin.cpp
        )
        target_include_directories(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            GTest::gtest_main
            spdlog::spdlog
            Threads::Threads
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:gRPC::grpc++>
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_TEST_BUILD=1
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:THEMIS_ENABLE_GRPC=1>
        )
        themis_register_module_focused_test(
            MODULE rpc_grpc
            NAME   test_rpc_grpc_integration_focused_rpc_grpc_FocusedTests
            TARGET ${_target}
            TIER   integration
            TIMEOUT 120
            LABELS  rpc_grpc wave_b wave_b_boundary_api_transport release_critical
        )
    endif()
endif()

# Wave D high-cardinality stress test
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_rpc_grpc_highcardinality_stress.cpp")
    set(_target "module_rpc_grpc_test_rpc_grpc_highcardinality_stress_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_rpc_grpc_highcardinality_stress.cpp
            ${THEMIS_ROOT_DIR}/src/rpc_grpc/grpc_plugin.cpp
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
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:gRPC::grpc++>
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_TEST_BUILD=1
            $<$<BOOL:${THEMIS_ENABLE_GRPC}>:THEMIS_ENABLE_GRPC=1>
        )
        themis_register_module_focused_test(
            MODULE rpc_grpc
            NAME   test_rpc_grpc_highcardinality_stress_rpc_grpc_FocusedTests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  rpc_grpc wave_d stress not_release_critical
        )
    endif()
endif()
