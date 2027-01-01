if(NOT THEMIS_BUILD_MODULAR OR NOT TARGET themis_security OR NOT TARGET themis_base)
    return()
endif()

add_executable(module_audit_test_audit_security_findings_focused
    test_audit_security_findings.cpp
    ${THEMIS_ROOT_DIR}/src/server/audit_api_handler.cpp
)
target_include_directories(module_audit_test_audit_security_findings_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
target_link_libraries(module_audit_test_audit_security_findings_focused PRIVATE
    GTest::gtest
    themis_security
    themis_base
    OpenSSL::Crypto
    Threads::Threads
)
gtest_discover_tests(module_audit_test_audit_security_findings_focused
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 30
    WORKING_DIRECTORY $<TARGET_FILE_DIR:module_audit_test_audit_security_findings_focused>
)
themis_register_module_focused_test(
    MODULE audit
    NAME AuditSecurityFindingsTests
    TARGET module_audit_test_audit_security_findings_focused
    TIER unit
    TIMEOUT 60
    LABELS audit security
)

add_executable(module_audit_test_wavec_integrity_export_focused
    test_audit_wavec_integrity_export_focused.cpp
    ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
)
target_include_directories(module_audit_test_wavec_integrity_export_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
target_link_libraries(module_audit_test_wavec_integrity_export_focused PRIVATE
    themis_security
    themis_base
    GTest::gtest
    OpenSSL::Crypto
    Threads::Threads
)

themis_register_module_focused_test(
    MODULE audit
    NAME AuditWaveCIntegrityExportFocusedTests
    TARGET module_audit_test_wavec_integrity_export_focused
    TIER unit
    TIMEOUT 240
    LABELS audit wave-c integrity export
    ARGS "--gtest_filter=-AuditWaveCProductionTest.TamperEvidenceChainRemainsIntactUnderConcurrentWrites:AuditWaveCProductionTest.HighVolumeExportHandlesSustainedLoad"
)

themis_register_module_focused_test(
    MODULE audit
    NAME AuditWaveCIntegrityExportLoadTests
    TARGET module_audit_test_wavec_integrity_export_focused
    TIER soak
    TIMEOUT 3600
    LABELS audit wave-c integrity export soak
    ARGS "--gtest_filter=AuditWaveCProductionTest.TamperEvidenceChainRemainsIntactUnderConcurrentWrites:AuditWaveCProductionTest.HighVolumeExportHandlesSustainedLoad"
)
