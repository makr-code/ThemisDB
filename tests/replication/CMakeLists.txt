# Replication module test registration (pilot extraction from root tests/CMakeLists.txt)

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../test_replication_ha.cpp")
    message(STATUS "Adding Replication HA focused tests")

    add_executable(test_replication_ha_focused
        ../test_replication_ha.cpp
    )

    target_include_directories(test_replication_ha_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )

    target_link_libraries(test_replication_ha_focused PRIVATE
        ${TEST_LIBS}
        themis_core
        Threads::Threads
    )

    target_compile_definitions(test_replication_ha_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )

    themis_register_module_focused_test(
        MODULE replication
        NAME ReplicationHAFocusedTests
        TARGET test_replication_ha_focused
        TIER unit
        TIMEOUT 120
        LABELS ha witness-node conflict-resolution
    )

    set_tests_properties(ReplicationHAFocusedTests PROPERTIES
        RUN_SERIAL TRUE
    )

    message(STATUS "  ReplicationHA: config validation, WAL checksum, LWW/CRDT, quorum leader election, witness nodes")
else()
    message(STATUS "Replication HA focused tests not found at ${CMAKE_CURRENT_LIST_DIR}/../test_replication_ha.cpp")
endif()

if(UNIX)
    add_executable(replication_wal_crash_worker
        "${CMAKE_CURRENT_LIST_DIR}/replication_wal_crash_worker.cpp"
    )
    target_include_directories(replication_wal_crash_worker PRIVATE
        ${THEMIS_ROOT_DIR}/include
    )
    target_link_libraries(replication_wal_crash_worker PRIVATE
        themis_core
        Threads::Threads
    )

    add_executable(module_replication_test_replication_wal_process_crash_autofocused
        "${CMAKE_CURRENT_LIST_DIR}/test_replication_wal_process_crash.cpp"
    )
    add_dependencies(module_replication_test_replication_wal_process_crash_autofocused
        replication_wal_crash_worker
    )
    target_include_directories(module_replication_test_replication_wal_process_crash_autofocused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(module_replication_test_replication_wal_process_crash_autofocused PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_replication_test_replication_wal_process_crash_autofocused PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_REPLICATION_WAL_CRASH_WORKER="$<TARGET_FILE:replication_wal_crash_worker>"
    )
    themis_register_module_focused_test(
        MODULE replication
        NAME ReplicationWalProcessCrashFocusedTests
        TARGET module_replication_test_replication_wal_process_crash_autofocused
        TIER unit
        TIMEOUT 120
        LABELS replication storage crash_recovery process_kill
    )
endif()

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_replication_chaos.cpp")
    message(STATUS "Adding Replication: Wave A Batch A-9 chaos tests")
    add_executable(module_replication_test_replication_chaos_focused
        test_replication_chaos.cpp
        ${THEMIS_ROOT_DIR}/tests/utils/fault_injector.cpp)
    target_include_directories(module_replication_test_replication_chaos_focused PRIVATE
        ${THEMIS_ROOT_DIR}
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests)
    target_link_libraries(module_replication_test_replication_chaos_focused PRIVATE
        GTest::gtest GTest::gtest_main Threads::Threads)
    target_compile_definitions(module_replication_test_replication_chaos_focused PRIVATE THEMIS_TEST_BUILD=1)
    themis_register_module_focused_test(
        MODULE replication
        NAME ReplicationChaosBatchA9FocusedTests
        TARGET module_replication_test_replication_chaos_focused
        TIER unit
        TIMEOUT 120
        LABELS replication chaos batch-a9)
endif()

# AUTOGEN PREFIX BLOCK: replication
file(GLOB REPLICATION_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_replication_*.cpp"
)

foreach(_src IN LISTS REPLICATION_AUTOGEN_PREFIX_TEST_SOURCES)
    if(_src MATCHES ".*/test_replication_chaos\\.cpp$" OR
       _src MATCHES ".*/test_replication_fail_closed_behavior\\.cpp$")
        continue()
    endif()

    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_replication_${_stem}_autofocused")
    set(_ctest "${_stem}_replication_AutoFocusedTests")
    set(_extra_sources)

    if(_stem STREQUAL "test_replication_geo_placement_wal_shipping_focused")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/replication/async_wal_shipper.cpp
        )
    elseif(_stem STREQUAL "test_replication_topology_api_handler")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/server/replication_topology_api_handler.cpp
        )
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}" ${_extra_sources})
    set(_replication_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_replication_coordinator_focused")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp)
        list(REMOVE_ITEM _replication_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_replication_geo_placement_wal_shipping_focused" OR
       _stem STREQUAL "test_replication_ha")
        # This suite does not use GMock. Avoid the separate Windows GMock
        # registry, which can make gtest_main register zero tests.
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            GTest::gtest_main
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    else()
        target_link_libraries(${_target} PRIVATE
            ${_replication_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(_stem STREQUAL "test_replication_ha")
        target_link_libraries(${_target} PRIVATE zstd::zstd)
    elseif(_stem STREQUAL "test_replication_topology_api_handler")
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_HTTP_SERVER=1)
    endif()

    # Promote geo-placement, WAL shipping, and chaos/fault tests to release_critical.
    set(_extra_labels "replication;autogen")
    if(_stem MATCHES "geo_placement_wal_shipping|chaos_failover")
        set(_extra_labels "replication;autogen;release_critical")
    endif()

    themis_register_module_focused_test(
        MODULE replication
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS "${_extra_labels}"
    )
endforeach()
# Wave A-8: Fail-closed behavior tests (release_critical)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/test_replication_fail_closed_behavior.cpp")
    message(STATUS "Adding Replication Fail-Closed Behavior Wave A-8 tests")
    
    add_executable(module_replication_test_replication_fail_closed_behavior_autofocused
        test_replication_fail_closed_behavior.cpp
    )
    
    target_include_directories(module_replication_test_replication_fail_closed_behavior_autofocused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    
    target_link_libraries(module_replication_test_replication_fail_closed_behavior_autofocused PRIVATE
        ${TEST_LIBS}
        themis_core
        Threads::Threads
    )
    
    target_compile_definitions(module_replication_test_replication_fail_closed_behavior_autofocused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    
    themis_register_module_focused_test(
        MODULE replication
        NAME test_replication_fail_closed_behavior_autofocused
        TARGET module_replication_test_replication_fail_closed_behavior_autofocused
        TIER unit
        TIMEOUT 120
        LABELS replication fail-closed wave-a8 release_critical fail-closed-semantics
    )
    
    message(STATUS "  Fail-Closed Behavior: WAL failures (FCB-01..04), Lag spikes (FCB-05..08), Health degradation (FCB-09..12), Promotion failures (FCB-13..16)")
else()
    message(STATUS "Replication Fail-Closed Behavior tests not found")
endif()

# ============================================================================
# Replication p95/p99 baseline benchmarks (Wave A gate evidence)
# ============================================================================

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench_replication_geo_wal_baselines.cpp")
    message(STATUS "Adding Replication: geo-placement + WAL shipping p95/p99 benchmarks")
    add_executable(bench_replication_geo_wal_baselines
        bench_replication_geo_wal_baselines.cpp
    )
    target_include_directories(bench_replication_geo_wal_baselines PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(bench_replication_geo_wal_baselines PRIVATE
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(bench_replication_geo_wal_baselines PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE replication
        NAME ReplicationGeoWalBaselineBenchmarks
        TARGET bench_replication_geo_wal_baselines
        TIER benchmark
        TIMEOUT 300
        LABELS "replication;benchmark;geo;wal;p95_p99_baseline"
    )
    message(STATUS "  BENCH-GEO-01..04: selectLeaderCandidate / selectFailoverCandidate p95/p99 latency")
    message(STATUS "  BENCH-WAL-01..04: enqueueSegment throughput and lag p95/p99 under load")
endif()
