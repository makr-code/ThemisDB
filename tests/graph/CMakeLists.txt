# Graph focused module tests (flat hierarchy under tests/graph)

file(GLOB GRAPH_MODULE_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS GRAPH_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_graph_${_stem}_focused")
    set(_ctest "${_stem}_GraphFocusedTests")
    set(_extra_sources)

    if(_stem STREQUAL "test_graph_watermarking")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/graph_watermark.cpp
        )
    endif()

    if(_stem STREQUAL "test_tensor_fingerprint_graph")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/graph/tensor_deduplication_manager.cpp
        )
    endif()

    if(_stem STREQUAL "test_graph_phase_gate_orchestration")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/graph_phase_gate_orchestrator.cpp
        )
    endif()

    add_executable(${_target} "${_src}" ${_extra_sources})
    if(_stem STREQUAL "test_graph_writer_fence")
        set(_lock_probe_target "module_graph_rocksdb_lock_probe")
        add_executable(${_lock_probe_target}
            "${CMAKE_CURRENT_SOURCE_DIR}/rocksdb_lock_probe.cpp")
        target_include_directories(${_lock_probe_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        target_link_libraries(${_lock_probe_target} PRIVATE
            themis_storage
            spdlog::spdlog
            Threads::Threads
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_ROCKSDB_LOCK_PROBE="$<TARGET_FILE:${_lock_probe_target}>")
        add_dependencies(${_target} ${_lock_probe_target})
        # Some Windows GTest packages export independent registries from
        # gtest_main/gmock DLLs. Use our main and the single gtest DLL instead.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        set(_fence_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _fence_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_graph_writer_fence")
        target_link_libraries(${_target} PRIVATE
            ${_fence_test_libs}
            spdlog::spdlog
            Threads::Threads
        )
        if(NOT TARGET themis_security)
            target_link_libraries(${_target} PRIVATE themis_core)
        endif()
    elseif(TARGET themis_security AND
       (_stem STREQUAL "test_graph_legacy_collision_guard" OR
        _stem STREQUAL "test_property_graph_batch_key_guard"))
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            spdlog::spdlog
            Threads::Threads
        )
    else()
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    set(_test_args)
    if(_stem STREQUAL "test_graph_writer_fence")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    themis_register_module_focused_test(
        MODULE graph
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        ARGS ${_test_args}
    )
    if(_stem STREQUAL "test_graph_writer_fence")
        # Also reject an empty selection (for example via GTEST_FILTER).
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "registered no test cases")
    endif()

    if(_stem STREQUAL "test_gpu_traversal")
        gtest_discover_tests(${_target}
            DISCOVERY_MODE POST_BUILD
            WORKING_DIRECTORY $<TARGET_FILE_DIR:${_target}>
            EXTRA_ARGS --gtest_color=yes
        )
    endif()
endforeach()

# AUTOGEN PREFIX BLOCK: graph
file(GLOB GRAPH_AUTOGEN_PREFIX_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/test_graph_*.cpp"
)

foreach(_src IN LISTS GRAPH_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_manual_target "module_graph_${_stem}_focused")
    set(_target "module_graph_${_stem}_autofocused")
    set(_ctest "${_stem}_graph_AutoFocusedTests")
    set(_extra_sources)

    if(_stem STREQUAL "test_graph_watermarking")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/graph_watermark.cpp
        )
    endif()

    if(_stem STREQUAL "test_tensor_fingerprint_graph")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/graph/tensor_deduplication_manager.cpp
        )
    endif()

    if(_stem STREQUAL "test_graph_phase_gate_orchestration")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/graph/graph_phase_gate_orchestrator.cpp
        )
    endif()

    if(TARGET ${_manual_target} OR TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}" ${_extra_sources})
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
        MODULE graph
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS graph autogen
    )
endforeach()