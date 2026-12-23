# wal module tests

add_executable(module_wal_test_wal_replica_apply_focused
    test_wal_replica_apply.cpp
)
target_include_directories(module_wal_test_wal_replica_apply_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
# Keep GMock out of this target: the Windows DLL can register tests in a
# different GoogleTest registry than gtest_main.
target_link_libraries(module_wal_test_wal_replica_apply_focused PRIVATE
    GTest::gtest
    GTest::gtest_main
    themis_core
    spdlog::spdlog
    Threads::Threads
)
target_compile_definitions(module_wal_test_wal_replica_apply_focused PRIVATE
    THEMIS_TEST_BUILD=1
)
themis_register_module_focused_test(
    MODULE wal
    NAME test_wal_replica_apply_wal_FocusedTests
    TARGET module_wal_test_wal_replica_apply_focused
    TIER unit
    TIMEOUT 360
    LABELS wal rocksdb atomic
)

add_executable(module_wal_test_entity_wal_outbox_process_crash_focused
    test_entity_wal_outbox_process_crash.cpp
)
target_include_directories(
    module_wal_test_entity_wal_outbox_process_crash_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
# This target owns main() so the child can execute the production path before
# GoogleTest starts. Keep GMock/gtest_main out of its registry.
target_link_libraries(
    module_wal_test_entity_wal_outbox_process_crash_focused PRIVATE
    GTest::gtest
    themis_core
    spdlog::spdlog
    Threads::Threads
)
target_compile_definitions(
    module_wal_test_entity_wal_outbox_process_crash_focused PRIVATE
    THEMIS_TEST_BUILD=1
)
themis_register_module_focused_test(
    MODULE wal
    NAME test_entity_wal_outbox_process_crash_wal_FocusedTests
    TARGET module_wal_test_entity_wal_outbox_process_crash_focused
    TIER integration
    TIMEOUT 600
    LABELS wal rocksdb process-crash recovery entity-outbox
)

file(GLOB WAL_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS WAL_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    if(_stem STREQUAL "test_entity_wal_outbox_process_crash")
        continue()
    endif()
    set(_target "module_wal_${_stem}_focused")
    set(_ctest "${_stem}_wal_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_wal_manager"
       OR _stem STREQUAL "test_wal_http_transport"
       OR _stem STREQUAL "test_wal_grpc_apply"
       OR _stem STREQUAL "test_wal_grpc_service_bridge"
       OR _stem STREQUAL "test_entity_wal_outbox"
       OR _stem STREQUAL "test_wal_replication"
       OR _stem STREQUAL "test_wal_replication_integration")
        # This suite does not use GMock. Avoid the separate Windows GMock
        # registry, which can make the executable register zero tests.
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            GTest::gtest_main
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
        if(_stem STREQUAL "test_wal_http_transport")
            target_link_libraries(${_target} PRIVATE
                themis_network
                OpenSSL::SSL
                OpenSSL::Crypto
            )
        elseif(_stem STREQUAL "test_wal_grpc_apply")
            target_link_libraries(${_target} PRIVATE
                themis_network
                themis_shard_proto
            )
        endif()
    else()
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE wal
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 600
        LABELS wal
        ARGS --gtest_fail_if_no_test_linked
    )
endforeach()