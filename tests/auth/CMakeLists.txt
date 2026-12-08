# auth module tests

file(GLOB AUTH_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS AUTH_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_auth_${_stem}_focused")
    set(_ctest "${_stem}_auth_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    set(_auth_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_auth_audit_logger" OR _stem STREQUAL "test_auth_middleware")
        list(REMOVE_ITEM _auth_test_libs GTest::gtest_main)
        target_sources(${_target} PRIVATE ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp)
    endif()
    if(_stem STREQUAL "test_auth_rate_limiter_distributed")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/auth/rate_limiter_backend.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_auth_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_auth_middleware" AND TEST_GMOCK_LIB)
        # This target does not use GMock; avoid a second GoogleTest registry.
        list(REMOVE_ITEM _auth_test_libs ${TEST_GMOCK_LIB})
    endif()
    target_link_libraries(${_target} PRIVATE
        ${_auth_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_auth_anomaly_detection")
        target_link_libraries(${_target} PRIVATE
            OpenSSL::SSL
            OpenSSL::Crypto
        )
    elseif(_stem STREQUAL "test_auth_audit_logger")
        target_link_libraries(${_target} PRIVATE
            OpenSSL::SSL
            OpenSSL::Crypto
            $<$<TARGET_EXISTS:CURL::libcurl>:CURL::libcurl>
            nlohmann_json::nlohmann_json
        )
    elseif(_stem STREQUAL "test_auth_error")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    elseif(_stem STREQUAL "test_auth_input_validation")
        target_link_libraries(${_target} PRIVATE
            OpenSSL::SSL
            OpenSSL::Crypto
            $<$<TARGET_EXISTS:CURL::libcurl>:CURL::libcurl>
        )
    elseif(_stem STREQUAL "test_auth_middleware")
        target_link_libraries(${_target} PRIVATE
            OpenSSL::SSL
            OpenSSL::Crypto
            $<$<TARGET_EXISTS:CURL::libcurl>:CURL::libcurl>
            nlohmann_json::nlohmann_json
        )
    endif()
    if(_stem STREQUAL "test_auth_rate_limiter_distributed" AND THEMIS_ENABLE_REDIS AND hiredis_FOUND)
        if(TARGET hiredis::hiredis)
            target_link_libraries(${_target} PRIVATE hiredis::hiredis)
        elseif(TARGET hiredis)
            target_link_libraries(${_target} PRIVATE hiredis)
        endif()
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_REDIS=1)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_c5_key_lifecycle_audit_evidence")
        themis_register_module_test(
            MODULE auth
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            KIND unit
            TIMEOUT 60
            LABELS auth key-lifecycle audit-evidence release_critical
            ENVIRONMENT
                "THEMIS_C5_KEY_LIFECYCLE_AUDIT_PATH=${CMAKE_BINARY_DIR}/c5-key-lifecycle-audit/key-rotated.jsonl"
        )
    elseif(_stem STREQUAL "test_jwt_validator_focused")
        themis_register_module_test(
            MODULE auth
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            KIND unit
            TIMEOUT 120
            LABELS auth llm security release_critical
        )
    elseif(_stem STREQUAL "test_auth_middleware")
        themis_register_module_focused_test(
            MODULE auth
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS auth
            ARGS --gtest_fail_if_no_test_linked
        )
    else()
        themis_register_module_focused_test(
            MODULE auth
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS auth
        )
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Wave 4-B hardening suite (explicit registration for wave_b / release_critical)
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_wave4b_auth_hardening2_focused)
    add_executable(module_auth_test_wave4b_auth_hardening2_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_wave4b_auth_hardening2.cpp"
    )
    target_include_directories(module_auth_test_wave4b_auth_hardening2_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_wave4b_auth_hardening2_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_wave4b_auth_hardening2_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_wave4b_auth_hardening2_auth_FocusedTests
        TARGET module_auth_test_wave4b_auth_hardening2_focused
        TIER unit
        TIMEOUT 120
        LABELS auth wave_b release_critical wave_b_boundary_policy_control
    )
endif()

# ---------------------------------------------------------------------------
# Wave 7 — LDAP Connection Pool + Federated Cross-Provider State Sync
# (explicit registration for wave_b / release_critical)
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_wave7_auth_ldap_federated_focused)
    add_executable(module_auth_test_wave7_auth_ldap_federated_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_wave7_auth_ldap_federated.cpp"
    )
    target_include_directories(module_auth_test_wave7_auth_ldap_federated_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_wave7_auth_ldap_federated_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_wave7_auth_ldap_federated_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_wave7_auth_ldap_federated_auth_FocusedTests
        TARGET module_auth_test_wave7_auth_ldap_federated_focused
        TIER unit
        TIMEOUT 120
        LABELS auth wave_b release_critical wave_b_boundary_policy_control
    )
endif()

# ---------------------------------------------------------------------------
# Auth Protocol Matrix Regression suite (release_critical)
# Deterministic cross-protocol regression tests: OIDC+mTLS, SAML+MFA,
# Kerberos+Revocation, LDAP+Federation, API-Key+Rate-Limiting, WebAuthn+Session,
# OAuth+Blacklist, multi-realm trust isolation.
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_auth_protocol_matrix_regression_focused)
    add_executable(module_auth_test_auth_protocol_matrix_regression_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_auth_protocol_matrix_regression.cpp"
    )
    target_include_directories(module_auth_test_auth_protocol_matrix_regression_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_auth_protocol_matrix_regression_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_auth_protocol_matrix_regression_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_auth_protocol_matrix_regression_auth_FocusedTests
        TARGET module_auth_test_auth_protocol_matrix_regression_focused
        TIER unit
        TIMEOUT 120
        LABELS auth release_critical protocol_matrix
    )
endif()

# ---------------------------------------------------------------------------
# Wave 8 hardening suite — explicit release_critical registration
# Covers W8-15 (LDAP pagination retry), W8-16 (token cache LRU/SHA-256),
# W8-17 (pool exhaustion audit trail).
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_wave8_auth_hardening_focused)
    add_executable(module_auth_test_wave8_auth_hardening_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_wave8_auth_hardening.cpp"
    )
    target_include_directories(module_auth_test_wave8_auth_hardening_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_wave8_auth_hardening_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_wave8_auth_hardening_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_wave8_auth_hardening_auth_FocusedTests
        TARGET module_auth_test_wave8_auth_hardening_focused
        TIER unit
        TIMEOUT 120
        LABELS auth wave_8 release_critical
    )
endif()

# ---------------------------------------------------------------------------
# High-cardinality stress suite (Wave D)
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_auth_highcardinality_stress_focused)
    add_executable(module_auth_test_auth_highcardinality_stress_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_auth_highcardinality_stress.cpp"
    )
    target_include_directories(module_auth_test_auth_highcardinality_stress_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_auth_highcardinality_stress_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_auth_highcardinality_stress_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_auth_highcardinality_stress_auth_FocusedTests
        TARGET module_auth_test_auth_highcardinality_stress_focused
        TIER unit
        TIMEOUT 300
        LABELS auth stress high_cardinality wave_d
    )
endif()

# ---------------------------------------------------------------------------
# Long-duration soak test suite (Wave D)
# ---------------------------------------------------------------------------

if(NOT TARGET module_auth_test_auth_soak_focused)
    add_executable(module_auth_test_auth_soak_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/test_auth_soak.cpp"
    )
    target_include_directories(module_auth_test_auth_soak_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_auth_test_auth_soak_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_auth_test_auth_soak_focused
        PRIVATE THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE auth
        NAME test_auth_soak_auth_FocusedTests
        TARGET module_auth_test_auth_soak_focused
        TIER unit
        TIMEOUT 600
        LABELS auth soak wave_d
    )
endif()