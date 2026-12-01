cmake_minimum_required(VERSION 3.20)
# Placeholder module test directory for mirrored src structure.

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_user_storage_encrypted_integrity_focused.cpp"
   AND TARGET themis_user_storage_encrypted)
    set(_target "module_user_storage_encrypted_test_integrity_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_user_storage_encrypted_integrity_focused.cpp
        )
        target_include_directories(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            themis_user_storage_encrypted
            spdlog::spdlog
            Threads::Threads
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
        themis_register_module_focused_test(
            MODULE user_storage_encrypted
            NAME   test_user_storage_encrypted_integrity_focused
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  user_storage_encrypted integrity safety
        )
    endif()
endif()

# Phase 4 contract-hardening focused tests.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_user_storage_encrypted_contract_hardening_focused.cpp")
    set(_target "module_user_storage_encrypted_test_use_contract_hardening_focused_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_user_storage_encrypted_contract_hardening_focused.cpp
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
            MODULE user_storage_encrypted
            NAME   test_user_storage_encrypted_contract_hardening_focused_use_FocusedTests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  user_storage_encrypted
        )
    endif()
endif()

# Phase 2.1.1 I/O Timeout & Safety focused tests.
if(UNIX AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_backend_io_timeout_focused.cpp")
    set(_target "module_user_storage_encrypted_test_backend_io_timeout_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_backend_io_timeout_focused.cpp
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
            MODULE user_storage_encrypted
            NAME   test_backend_io_timeout_focused_tests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  user_storage_encrypted io_safety
        )
    endif()
endif()

# BATCH 2.1.2: Command Injection Prevention focused tests
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_backend_command_injection_focused.cpp")
    set(_target "module_user_storage_encrypted_test_backend_command_injection_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_backend_command_injection_focused.cpp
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
            MODULE user_storage_encrypted
            NAME   test_backend_command_injection_focused_tests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  user_storage_encrypted command_injection security
        )
    endif()
endif()

# Phase 2-3: Error Codes & Diagnostic Framework focused tests
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_phase2_error_codes_focused.cpp")
    set(_target "module_user_storage_encrypted_test_phase2_error_codes_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_phase2_error_codes_focused.cpp
            ${THEMIS_ROOT_DIR}/src/user_storage_encrypted/diagnostic_events.cpp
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
            MODULE user_storage_encrypted
            NAME   test_phase2_error_codes_focused_tests
            TARGET ${_target}
            TIER   unit
            TIMEOUT 120
            LABELS  user_storage_encrypted error_handling diagnostics phase2
        )
    endif()
endif()

# Phase 4: E2E Vault Integration focused tests
if(UNIX AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_user_storage_encrypted_e2e_vault_integration_focused.cpp")
    set(_target "module_user_storage_encrypted_test_e2e_vault_integration_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_user_storage_encrypted_e2e_vault_integration_focused.cpp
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
            MODULE user_storage_encrypted
            NAME   test_user_storage_encrypted_e2e_vault_integration_focused
            TARGET ${_target}
            TIER   integration
            TIMEOUT 300
            LABELS  user_storage_encrypted integration e2e vault
        )
    endif()
endif()

# Phase 4: Stress and Failure Injection focused tests
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_user_storage_encrypted_stress_focused.cpp")
    set(_target "module_user_storage_encrypted_test_stress_focused")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_user_storage_encrypted_stress_focused.cpp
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
            MODULE user_storage_encrypted
            NAME   test_user_storage_encrypted_stress_focused
            TARGET ${_target}
            TIER   stress
            TIMEOUT 300
            LABELS  user_storage_encrypted stress concurrency error_injection
        )
    endif()
endif()

# Wave D: High-cardinality stress tests (HighCardinalityEncryptedWrite, ConcurrentKeyRotationStress, EncDecUnderLoadStress)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_user_storage_encrypted_highcardinality_stress.cpp")
    set(_target "module_user_storage_encrypted_test_highcardinality_stress")
    if(NOT TARGET ${_target})
        add_executable(${_target}
            test_user_storage_encrypted_highcardinality_stress.cpp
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
            MODULE user_storage_encrypted
            NAME   test_user_storage_encrypted_highcardinality_stress
            TARGET ${_target}
            TIER   stress
            TIMEOUT 300
            LABELS  user_storage_encrypted wave_d stress not_release_critical
        )
    endif()
endif()
