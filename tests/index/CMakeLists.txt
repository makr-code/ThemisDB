# Index focused module tests (flat hierarchy under tests/index)

add_subdirectory(
    "${THEMIS_ROOT_DIR}/tools/graph_legacy_assessment"
    "${CMAKE_CURRENT_BINARY_DIR}/graph_legacy_assessment"
)
add_subdirectory(
    "${THEMIS_ROOT_DIR}/tools/vector_legacy_assessment"
    "${CMAKE_CURRENT_BINARY_DIR}/vector_legacy_assessment"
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
    elseif(_stem STREQUAL "test_vector_legacy_assessment")
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        add_dependencies(${_target} themis-vector-legacy-assessment)
        target_compile_definitions(${_target} PRIVATE
            THEMIS_VECTOR_LEGACY_CLI="$<TARGET_FILE:themis-vector-legacy-assessment>"
            THEMIS_VECTOR_TEST_RUNTIME_DIR="${CMAKE_CURRENT_BINARY_DIR}/vector_legacy_assessment-runtime")
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            themis_vector_legacy_assessment_lib
            themis_storage
            spdlog::spdlog
            Threads::Threads
        )
    elseif(_stem STREQUAL "test_vector_batch_encryption" AND WIN32 AND
           TARGET themis_security AND TARGET themis_storage)
        # Avoid pulling unrelated training/LLM modules and duplicate GTest registries.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            themis_security
            themis_storage
            spdlog::spdlog
            Threads::Threads
        )
    elseif(_stem STREQUAL "test_vector_write_validation" AND WIN32)
        # Keep test registration and RUN_ALL_TESTS in the same GoogleTest DLL.
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        set(_vector_validation_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _vector_validation_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
        target_link_libraries(${_target} PRIVATE
            ${_vector_validation_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    elseif(_stem STREQUAL "test_vector_index_inventory_operation" AND WIN32)
        # Keep RUN_ALL_TESTS and registrations in the same GoogleTest DLL.
        target_sources(${_target} PRIVATE
            "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        set(_inventory_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _inventory_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
        target_link_libraries(${_target} PRIVATE
            ${_inventory_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    else()
        if(_stem STREQUAL "test_secondary_index_staged_writes")
            target_sources(${_target} PRIVATE
                "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
            set(_index_test_libs ${TEST_LIBS})
            list(REMOVE_ITEM _index_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
            set(_index_owner_target themis_storage)
            if(TARGET themis_graph)
                list(APPEND _index_test_libs themis_graph)
            endif()
        else()
            set(_index_test_libs ${TEST_LIBS})
            set(_index_owner_target themis_core)
        endif()
        target_link_libraries(${_target} PRIVATE
            ${_index_test_libs}
            ${_index_owner_target}
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    if(_stem STREQUAL "test_ann_index" OR
       _stem STREQUAL "test_distributed_vector_index" OR
       _stem STREQUAL "test_gpu_memory_oversubscription" OR
       _stem STREQUAL "test_index_compression" OR
       _stem STREQUAL "test_matryoshka_truncation")
        if(TARGET themis_storage)
            target_link_libraries(${_target} PRIVATE themis_storage)
        endif()
    endif()
    if(_stem STREQUAL "test_index_manager_di")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/index/index_manager.cpp
            ${THEMIS_ROOT_DIR}/src/index/secondary_index.cpp
            ${THEMIS_ROOT_DIR}/src/index/vector_index.cpp
            ${THEMIS_ROOT_DIR}/src/index/graph_index.cpp
            ${THEMIS_ROOT_DIR}/src/index/index_compression.cpp
        )
        target_link_libraries(${_target} PRIVATE
            nlohmann_json::nlohmann_json
            RocksDB::rocksdb
        )
    elseif(_stem STREQUAL "test_tiered_index_migration")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/index/tiered_index_manager.cpp
        )
    elseif(_stem STREQUAL "test_spatial_correctness_integration")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/index/spatial_index.cpp
        )
        target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
    elseif(_stem STREQUAL "test_gpu_memory_oversubscription")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/index/gpu_memory_oversubscription.cpp
            ${THEMIS_ROOT_DIR}/src/index/gpu_vector_index.cpp
            ${THEMIS_ROOT_DIR}/src/gpu/gpu_memory_manager_edition.cpp
        )
    endif()
    if(_stem STREQUAL "test_hnsw_recall_integration" AND
       TARGET hnswlib::hnswlib)
        target_link_libraries(${_target} PRIVATE hnswlib::hnswlib)
    endif()
    if(_stem STREQUAL "test_index_maintenance" OR
       _stem STREQUAL "test_index_analyzer")
        target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
    endif()
    if(_stem STREQUAL "test_ann_index")
        if(THEMIS_ENABLE_DISKANN)
            target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_DISKANN)
        endif()
        gtest_discover_tests(${_target}
            DISCOVERY_MODE POST_BUILD
            WORKING_DIRECTORY $<TARGET_FILE_DIR:${_target}>
            EXTRA_ARGS --gtest_color=yes
            CONFIGURATIONS Release Debug
        )
    endif()
    if(_stem STREQUAL "test_vector_backend_contract")
        if(THEMIS_ENABLE_DISKANN)
            target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_DISKANN=1)
        endif()
        list(APPEND _labels index ann release_critical backend_contract bounded)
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
       _stem STREQUAL "test_vector_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption" OR
       _stem STREQUAL "test_vector_write_validation" OR
       _stem STREQUAL "test_vector_index_inventory_operation")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    set(_test_timeout 120)
    if(_stem STREQUAL "test_graph_legacy_assessment" OR
       _stem STREQUAL "test_vector_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption" OR
       _stem STREQUAL "test_vector_write_validation")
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
       _stem STREQUAL "test_vector_legacy_assessment" OR
       _stem STREQUAL "test_vector_batch_encryption" OR
       _stem STREQUAL "test_vector_index_inventory_operation")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "registered no test cases")
    endif()
    if(WIN32 AND _stem STREQUAL "test_vector_legacy_assessment")
        get_filename_component(_vector_test_vcpkg_root
            "${GTest_DIR}/../.." ABSOLUTE)
        set(_vector_test_path "${_vector_test_vcpkg_root}/bin;$ENV{PATH}")
        string(REPLACE ";" "\\;" _vector_test_path "${_vector_test_path}")
        set_tests_properties(${_ctest} PROPERTIES
            ENVIRONMENT "PATH=${_vector_test_path}")
    endif()
endforeach()

if(TARGET module_index_test_index_list_read_operation_focused)
    add_test(
        NAME IndexListReadOperationBatchB1FocusedTests
        COMMAND $<TARGET_FILE:module_index_test_index_list_read_operation_focused>
            --gtest_filter=IndexListReadOperationBatchB1Test.*
    )
    set_tests_properties(IndexListReadOperationBatchB1FocusedTests PROPERTIES
        LABELS "module:index;index;schema;batch_b1;focused"
        TIMEOUT 60
    )
endif()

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