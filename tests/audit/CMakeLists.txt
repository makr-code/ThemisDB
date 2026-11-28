if(NOT THEMIS_BUILD_MODULAR OR NOT TARGET themis_security OR NOT TARGET themis_base)
    return()
endif()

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
    TIMEOUT 120
    LABELS audit wave-c integrity export
    ARGS "--gtest_filter=-AuditWaveCProductionTest.TamperEvidenceChainRemainsIntactUnderConcurrentWrites:AuditWaveCProductionTest.HighVolumeExportHandlesSustainedLoad"
)

themis_register_module_focused_test(
    MODULE audit
    NAME AuditWaveCIntegrityExportLoadTests
    TARGET module_audit_test_wavec_integrity_export_focused
    TIER soak
    TIMEOUT 1800
    LABELS audit wave-c integrity export soak
    ARGS "--gtest_filter=AuditWaveCProductionTest.TamperEvidenceChainRemainsIntactUnderConcurrentWrites:AuditWaveCProductionTest.HighVolumeExportHandlesSustainedLoad"
)
