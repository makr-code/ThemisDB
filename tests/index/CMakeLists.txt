# Index focused module tests (flat hierarchy under tests/index)

add_subdirectory(
    "${THEMIS_ROOT_DIR}/tools/graph_legacy_assessment"
    "${CMAKE_CURRENT_BINARY_DIR}/graph_legacy_assessment"
)

file(GLOB INDEX_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS INDEX_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_index_${_stem}_focused")
    set(_ctest "${_stem}_IndexFocusedTests")
    set(_labels)

    # Temporarily quarantine focused suites that still target a superseded
    # AnnFrontdoor test contract.
     if(_stem STREQUAL "test_ann_frontdoor_validation_focused"
         OR _stem STREQUAL "test_index_destructor_safety"
         OR _stem STREQUAL "test_index_gpu_memory_safety"
         OR _stem STREQUAL "test_index_iterator_validity")
        continue()
    endif()
    if(_stem STREQUAL "test_scann_publication_fault")
        get_target_property(_core_type themis_core TYPE)
        if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
           NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR
           NOT _core_type STREQUAL "STATIC_LIBRARY")
            continue()
        endif()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_graph_legacy_assessment")
        # Avoid duplicate GTest registries exported by Windows main/mock DLLs.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        add_dependencies(${_target} themis-graph-legacy)
        target_compile_definitions(${_target} PRIVATE
            THEMIS_GRAPH_LEGACY_CLI="$<TARGET_FILE:themis-graph-legacy>")
        set(_assessment_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _assessment_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
        target_link_libraries(${_target} PRIVATE
            ${_assessment_test_libs}
            themis_storage
            spdlog::spdlog
            Threads::Threads
            themis_graph_legacy_assessment_lib
        )
    elseif(_stem STREQUAL "test_vector_batch_encryption" AND WIN32 AND
           TARGET themis_security AND TARGET themis_storage)
        # The modular core interface also pulls in unrelated training/LLM.
        # Use the modules containing the vector and storage implementations,
        # and a single GTest registry as in the graph focused tests.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            themis_security
            themis_storage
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

    if(_stem STREQUAL "test_ann_frontdoor")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_BASE_EXPORTS)
    endif()

    if(_stem STREQUAL "test_scann_publication_fault")
        target_link_options(${_target} PRIVATE
            "-Wl,--wrap=_ZN6themis14RocksDBWrapper17WriteBatchWrapper6commitEv"
            "-Wl,--wrap=_ZN6themis14RocksDBWrapper3putESt17basic_string_viewIcSt11char_traitsIcEERKSt6vectorIhSaIhEE"
        )
    endif()

    if(_stem STREQUAL "test_index_phase2_a2_iterator_safety")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/index/partition_manager.cpp
            ${THEMIS_ROOT_DIR}/src/index/vector_index_manager_safety.cpp
        )
    endif()

    if(_stem STREQUAL "test_distributed_vector_index")
        list(APPEND _labels index distributed vector wave_a release_critical)
    elseif(_stem STREQUAL "test_wave5_index_hardening")
        list(APPEND _labels index hardening wave_a release_critical)
    endif()

    set(_test_args)
    if(_stem STREQUAL "test_graph_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    set(_test_timeout 120)
    if(_stem STREQUAL "test_graph_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption")
        # This single CTest runs the entire storage/encryption GTest suite.
        set(_test_timeout 600)
    endif()
    themis_register_module_focused_test(
        MODULE index
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT ${_test_timeout}
        LABELS ${_labels}
        ARGS ${_test_args}
    )
    if(_stem STREQUAL "test_graph_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "registered no test cases")
    endif()
endforeach()

# AUTOGEN PREFIX BLOCK: index
file(GLOB INDEX_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_index_*.cpp"
)

foreach(_src IN LISTS INDEX_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_index_${_stem}_focused")
    set(_ctest "${_stem}_index_AutoFocusedTests")

     if(_stem STREQUAL "test_index_gpu_memory_safety"
         OR _stem STREQUAL "test_index_iterator_validity"
         OR _stem STREQUAL "test_index_destructor_safety")
        continue()
    endif()

    if(TARGET ${_target})
        # Preserve strict compilation on the canonical executable without a duplicate target.
        themis_apply_strict_build_flags(${_target})
        themis_register_module_focused_test(
            MODULE index
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS index autogen
        )
    else()
        message(FATAL_ERROR
            "AutoFocused index test '${_src}' has no canonical target '${_target}'"
        )
    endif()
endforeach()

# Phase 5: Explicit GPU memory safety test with CUDA support
if(THEMIS_CUDA_ENABLED AND TARGET module_index_test_index_gpu_memory_safety_focused)
    target_compile_definitions(module_index_test_index_gpu_memory_safety_focused
        PRIVATE THEMIS_CUDA_ENABLED=1
    )
endif()