# Storage focused module tests (flat hierarchy under tests/storage)

file(GLOB STORAGE_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

if(UNIX)
    add_executable(storage_wal_crash_worker
        "${CMAKE_CURRENT_SOURCE_DIR}/wal_crash_worker.cpp"
    )
    target_include_directories(storage_wal_crash_worker PRIVATE
        ${THEMIS_ROOT_DIR}/include
    )
    target_link_libraries(storage_wal_crash_worker PRIVATE
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
endif()

foreach(_src IN LISTS STORAGE_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_storage_${_stem}_focused")
    set(_ctest "${_stem}_StorageFocusedTests")
    set(_labels)

    set(_extra_sources)

    if(_stem STREQUAL "test_tensor_storage_observer")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/tensor_fingerprint_graph.cpp
        )
    elseif(_stem STREQUAL "test_storage_phase3_error_handling_focused")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/storage/storage_error_diagnostics.cpp
            ${THEMIS_ROOT_DIR}/src/storage/storage_recovery_fault_handler.cpp
            ${THEMIS_ROOT_DIR}/src/storage/storage_pressure_manager.cpp
        )
    endif()

    add_executable(${_target}
        "${_src}"
        ${_extra_sources}
    )
    if(_stem STREQUAL "test_rocksdb_read_only_rejection")
        # Use one GTest registry even with Windows packages exporting separate DLLs.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        set(_read_only_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _read_only_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    else()
        set(_read_only_test_libs ${TEST_LIBS})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_rocksdb_read_only_rejection" AND TARGET themis_security)
        target_link_libraries(${_target} PRIVATE
            ${_read_only_test_libs}
            themis_storage
            spdlog::spdlog
            Threads::Threads
        )
    else()
        target_link_libraries(${_target} PRIVATE
            ${_read_only_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_wal_process_crash" AND UNIX)
        add_dependencies(${_target} storage_wal_crash_worker)
        target_compile_definitions(${_target} PRIVATE
            THEMIS_STO07_WAL_CRASH_WORKER="$<TARGET_FILE:storage_wal_crash_worker>"
        )
        list(APPEND _labels storage crash_recovery process_kill)
    elseif(_stem STREQUAL "test_storage_contract_hardening_focused")
        list(APPEND _labels storage contract hardening wave_a release_critical wave_a_flow_server_query_storage_transaction)
    elseif(_stem STREQUAL "test_storage_phase3_error_handling_focused")
        list(APPEND _labels storage error_handling phase3 wave_a release_critical wave_a_flow_server_query_storage_transaction)
    elseif(_stem STREQUAL "test_mvcc_chain_pruner")
        list(APPEND _labels storage mvcc pruning wave_a release_critical wave_a_flow_server_query_storage_transaction)
    endif()

    set(_test_args)
    if(_stem STREQUAL "test_rocksdb_read_only_rejection")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    themis_register_module_focused_test(
        MODULE storage
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS ${_labels}
        ARGS ${_test_args}
    )
    if(_stem STREQUAL "test_rocksdb_read_only_rejection")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "registered no test cases")
    endif()
endforeach()

# AUTOGEN PREFIX BLOCK: storage
file(GLOB STORAGE_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_storage_*.cpp"
)

foreach(_src IN LISTS STORAGE_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_storage_${_stem}_focused")
    set(_ctest "${_stem}_storage_AutoFocusedTests")
    set(_labels storage autogen)

    if(_stem STREQUAL "test_storage_phase3_error_handling_focused")
        list(APPEND _labels error_handling phase3 wave_a release_critical wave_a_flow_server_query_storage_transaction)
    endif()

    if(TARGET ${_target})
        themis_register_module_focused_test(
            MODULE storage
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS ${_labels}
        )
    else()
        message(FATAL_ERROR
            "AutoFocused storage test '${_src}' has no canonical target '${_target}'"
        )
    endif()
endforeach()