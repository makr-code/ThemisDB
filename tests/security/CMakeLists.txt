# Security focused module tests (flat hierarchy under tests/security)

file(GLOB SECURITY_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS SECURITY_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_security_${_stem}_focused")
    set(_ctest "${_stem}_SecurityFocusedTests")
    set(_extra_labels)
    if(_stem STREQUAL "test_retrieval_policy")
        list(APPEND _extra_labels tenant_isolation policy_enforcement)
    endif()

    add_executable(${_target} "${_src}")
    if(_stem STREQUAL "test_hsm_security_checker")
        set(_security_test_gmock_link "")
        if(TARGET GTest::gmock)
            set(_security_test_gmock_link GTest::gmock)
        elseif(TARGET gmock::gmock)
            set(_security_test_gmock_link gmock::gmock)
        endif()
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        set(_security_test_gtest_libs GTest::gtest ${_security_test_gmock_link})
    elseif(_stem STREQUAL "test_retrieval_policy")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/retrieval_policy.cpp
            ${THEMIS_ROOT_DIR}/src/security/policy_enforcer.cpp
        )
        set(_security_test_gtest_libs GTest::gtest GTest::gtest_main)
    elseif(_stem STREQUAL "test_ai_operation_guard"
        OR _stem STREQUAL "test_security_evidence_collector"
        OR _stem STREQUAL "test_pki_key_provider")
        # These tests do not use GMock, which can carry a separate GTest registry on Windows.
        set(_security_test_gtest_libs GTest::gtest GTest::gtest_main)
    else()
        set(_security_test_gtest_libs ${TEST_LIBS})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${_security_test_gtest_libs}
    )
    if(_stem STREQUAL "test_retrieval_policy")
        target_link_libraries(${_target} PRIVATE spdlog::spdlog Threads::Threads)
    else()
        target_link_libraries(${_target} PRIVATE themis_core spdlog::spdlog Threads::Threads)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(_stem STREQUAL "test_hsm_stub_gating" AND THEMIS_ENABLE_HSM_REAL)
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_HSM_REAL=1)
    endif()

    if(_stem STREQUAL "test_aql_safety_validator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/query/aql_safety_validator.cpp
        )
    endif()
    if(_stem STREQUAL "test_audit_log_store")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/audit_log_store.cpp
        )
    endif()
    if(_stem STREQUAL "test_key_rotation_manager")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/key_rotation_manager.cpp
        )
    endif()
    if(_stem STREQUAL "test_kdf_argon2_bridge")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/user_storage_encrypted/key_derivation_service.cpp
        )
    endif()
    if(_stem STREQUAL "test_oauth_token_manager")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/ingestion/oauth_token_manager.cpp
        )
    endif()
    if(_stem STREQUAL "test_sprint7_batchc_safe_iterator_modules")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/network/wire_protocol.cpp
            ${THEMIS_ROOT_DIR}/src/query/query_executor.cpp
            ${THEMIS_ROOT_DIR}/src/analytics/aggregation.cpp
            ${THEMIS_ROOT_DIR}/src/analytics/time_series.cpp
            ${THEMIS_ROOT_DIR}/src/cache/eviction.cpp
            ${THEMIS_ROOT_DIR}/src/graph/adjacency_list.cpp
        )
    endif()
    if(_stem STREQUAL "test_stub_279_302_remediation")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/transaction/distributed_transaction_manager.cpp
            ${THEMIS_ROOT_DIR}/src/server/voice_api_handler.cpp
        )
    endif()
    if(_stem STREQUAL "test_ai_operation_guard")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/ai_operation_guard.cpp
        )
        target_link_libraries(${_target} PRIVATE fmt::fmt nlohmann_json::nlohmann_json)
        set_target_properties(${_target} PROPERTIES
            CXX_STANDARD 17
            CXX_STANDARD_REQUIRED ON
        )
    endif()
    if(_stem STREQUAL "test_ai_snapshot_cleanup")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/ai_snapshot_cleanup.cpp
        )
        target_link_libraries(${_target} PRIVATE fmt::fmt)
        set_target_properties(${_target} PROPERTIES
            CXX_STANDARD 17
            CXX_STANDARD_REQUIRED ON
        )
    endif()
    if(_stem STREQUAL "test_arrow_user_registration_plugin")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/security/arrow_user_registration_plugin.cpp
            ${THEMIS_ROOT_DIR}/src/utils/error_registry.cpp
        )
        target_link_libraries(${_target} PRIVATE OpenSSL::Crypto)
        set(_themis_arrow_user_registration_linked FALSE)
        if(DEFINED THEMIS_ARROW_TARGET AND TARGET ${THEMIS_ARROW_TARGET})
            target_link_libraries(${_target} PRIVATE ${THEMIS_ARROW_TARGET})
            set(_themis_arrow_user_registration_linked TRUE)
        elseif(TARGET Arrow::arrow_shared)
            target_link_libraries(${_target} PRIVATE Arrow::arrow_shared)
            set(_themis_arrow_user_registration_linked TRUE)
        elseif(TARGET Arrow::arrow_static)
            target_link_libraries(${_target} PRIVATE Arrow::arrow_static)
            set(_themis_arrow_user_registration_linked TRUE)
        elseif(TARGET Arrow::arrow)
            target_link_libraries(${_target} PRIVATE Arrow::arrow)
            set(_themis_arrow_user_registration_linked TRUE)
        elseif(EXISTS "${_themis_vcpkg_lib_dir}/arrow.lib")
            target_link_libraries(${_target} PRIVATE "${_themis_vcpkg_lib_dir}/arrow.lib")
            set(_themis_arrow_user_registration_linked TRUE)
        endif()
        if(_themis_arrow_user_registration_linked)
            target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_ARROW=1)
        endif()
    endif()

    if(_stem STREQUAL "test_jwt_security")
        themis_register_module_test(
            MODULE security
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS jwt release_critical
        )
    else()
        themis_register_module_focused_test(
            MODULE security
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS ${_extra_labels}
        )
    endif()
    if(_stem STREQUAL "test_ai_operation_guard")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "completed successfully but registered no test cases"
        )
    endif()
endforeach()

# AUTOGEN PREFIX BLOCK: security
file(GLOB SECURITY_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_security_*.cpp"
)

foreach(_src IN LISTS SECURITY_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_src_real "${_src}" REALPATH)
    set(_registered_targets "")
    get_property(_security_dir_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_security_tgt IN LISTS _security_dir_targets)
        if(_security_tgt STREQUAL "themis_tests")
            continue()
        endif()
        get_target_property(_security_tgt_type ${_security_tgt} TYPE)
        if(NOT _security_tgt_type STREQUAL "EXECUTABLE")
            continue()
        endif()
        get_target_property(_security_tgt_sources ${_security_tgt} SOURCES)
        foreach(_security_tgt_source IN LISTS _security_tgt_sources)
            if(_security_tgt_source MATCHES "\\$<")
                continue()
            endif()
            if(NOT IS_ABSOLUTE "${_security_tgt_source}")
                get_filename_component(
                    _security_tgt_source
                    "${_security_tgt_source}"
                    ABSOLUTE
                    BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
                )
            endif()
            get_filename_component(_security_tgt_source_real "${_security_tgt_source}" REALPATH)
            if(_security_tgt_source_real STREQUAL _src_real)
                list(APPEND _registered_targets "${_security_tgt}")
                break()
            endif()
        endforeach()

    endforeach()

    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_security_${_stem}_autofocused")
    set(_ctest "${_stem}_security_AutoFocusedTests")

    list(LENGTH _registered_targets _registered_target_count)
    if(_registered_target_count GREATER 1)
        message(FATAL_ERROR
            "Security test source ${_src} is already compiled by multiple executable targets: "
            "${_registered_targets}"
        )
    elseif(_registered_target_count EQUAL 1)
        list(GET _registered_targets 0 _registered_target)
        themis_register_module_focused_test(
            MODULE security
            NAME ${_ctest}
            TARGET ${_registered_target}
            TIER unit
            TIMEOUT 120
            LABELS security autogen
        )
        continue()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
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
        MODULE security
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS security autogen
    )
endforeach()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(
        NAME AuthSecurityRandomnessLintTests
        COMMAND "${Python3_EXECUTABLE}"
                "${THEMIS_ROOT_DIR}/tests/security/test_auth_security_randomness_lint.py"
    )
    set_tests_properties(AuthSecurityRandomnessLintTests PROPERTIES
        TIMEOUT 30
        LABELS "auth;security;lint"
    )
endif()