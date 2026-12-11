# tensor module tests
include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/DreamManifestSchema.cmake")

file(GLOB TENSOR_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

function(_themis_tensor_add_test_sources _target)
    foreach(_source IN LISTS ARGN)
        get_filename_component(_source_abs "${_source}" ABSOLUTE)
        set(_source_owned FALSE)
        foreach(_owner IN ITEMS themis_tensor themis_core themis_storage)
            if(NOT TARGET ${_owner})
                continue()
            endif()
            get_target_property(_owner_type ${_owner} TYPE)
            set(_owner_exports_sources FALSE)
            if(_owner_type STREQUAL "STATIC_LIBRARY" OR
               _owner_type STREQUAL "OBJECT_LIBRARY")
                set(_owner_exports_sources TRUE)
            elseif(_owner_type STREQUAL "SHARED_LIBRARY")
                if(WIN32)
                    get_target_property(
                        _auto_export ${_owner} WINDOWS_EXPORT_ALL_SYMBOLS
                    )
                    if(_auto_export)
                        set(_owner_exports_sources TRUE)
                    endif()
                else()
                    get_target_property(
                        _visibility ${_owner} CXX_VISIBILITY_PRESET
                    )
                    if(NOT "${_visibility}" STREQUAL "hidden")
                        set(_owner_exports_sources TRUE)
                    endif()
                endif()
            endif()
            if(NOT _owner_exports_sources)
                continue()
            endif()
            get_target_property(_owner_dir ${_owner} SOURCE_DIR)
            get_target_property(_owner_sources ${_owner} SOURCES)
            if(NOT _owner_sources)
                continue()
            endif()
            foreach(_owner_source IN LISTS _owner_sources)
                if(_owner_source MATCHES "\\$<")
                    continue()
                endif()
                get_filename_component(
                    _owner_source_abs "${_owner_source}" ABSOLUTE
                    BASE_DIR "${_owner_dir}"
                )
                if("${_owner_source_abs}" STREQUAL "${_source_abs}")
                    set(_source_owned TRUE)
                    break()
                endif()
            endforeach()
            if(_source_owned)
                break()
            endif()
        endforeach()

        if(NOT _source_owned)
            target_sources(${_target} PRIVATE "${_source}")
        endif()
    endforeach()
endfunction()

foreach(_src IN LISTS TENSOR_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_tensor_${_stem}_focused")
    set(_ctest "${_stem}_tensor_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(MSVC)
        target_link_options(${_target} PRIVATE /OPT:NOREF)
        target_compile_options(${_target} PRIVATE /Gy- /Zc:inline-)
    endif()
    themis_target_dream_manifest_schema(${_target})
    # Avoid linking collisions in the shared `bin/` by placing module test
    # executables into a module-scoped output directory. This prevents
    # LNK1104 when multiple targets attempt to write the same path.
    set_target_properties(${_target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/tensor_tests"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin/tensor_tests/Debug"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin/tensor_tests/Release"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin/tensor_tests/RelWithDebInfo"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/bin/tensor_tests/MinSizeRel"
    )
    if("${_stem}" STREQUAL "test_tensor_phase3")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/query/tensor_aware_query_optimizer.cpp
            ${THEMIS_ROOT_DIR}/src/rag/targ_retrieval.cpp
            ${THEMIS_ROOT_DIR}/src/rag/flare_retrieval.cpp
            ${THEMIS_ROOT_DIR}/src/rag/tensor_rag_pipeline.cpp
            ${THEMIS_ROOT_DIR}/src/storage/tensor_compaction_filter.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_butterfly_operator.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
        )
    endif()
    if("${_stem}" STREQUAL "test_tensor_mid_layer_integration")
        # Integration test for full tensor mid-layer pipeline (Phase 4)
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_error_handling.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_routing_strategy.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_redundancy_detection.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/compression_strategy.cpp
        )
    endif()
    if("${_stem}" STREQUAL "test_federated_tensor_summaries")
        # Federated and cross-shard tensor summaries tests (Issue #5427)
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_summary_types.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_error_handling.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_routing_strategy.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/compression_strategy.cpp
        )
    endif()
    set(_focused_timeout 120)
    set(_extra_labels tensor)
    if("${_stem}" STREQUAL "test_tensor_stress_suite_focused")
        # Stress testing suite for TensorFingerprintGraph concurrent patterns (Block B2)
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_error_handling.cpp
        )
        # Long-running tests: allow extended timeout
        set(_focused_timeout 300)
        list(APPEND _extra_labels stress wave_a_longrun_search_index_tensor_graph_llm)
    endif()
    if("${_stem}" STREQUAL "test_persistent_tensor_fingerprint_graph")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/persistent_tensor_fingerprint_graph.cpp
        )
    endif()
    if("${_stem}" STREQUAL "test_tensor_acceleration_observability")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_compression_routing_accelerator.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_workflow_observability.cpp
        )
    endif()
    if("${_stem}" STREQUAL "test_tensor_bridge_edge_cases_focused")
        # Stream B Block 1 - Deterministic Edge Scenario Handling
        # Comprehensive test suite for edge case handler (TEDGE-01..30)
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_edge_case_handler.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_ingestion_bridge.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_error_handling.cpp
        )
        # Extended timeout for comprehensive edge case coverage
        set(_focused_timeout 180)
    endif()
    if("${_stem}" STREQUAL "test_tensor_dream_orchestrator_lifecycle")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/dream_orchestrator.cpp
        )
        target_compile_definitions(${_target} PRIVATE
            "THEMIS_TENSOR_DREAM_GATE_REPORT_SCHEMA_PATH=\"${THEMIS_ROOT_DIR}/src/tensor/DREAM_MODE_GATE_REPORT_SCHEMA.json\""
            "THEMIS_TENSOR_DREAM_MANIFEST_SCHEMA_PATH=\"${THEMIS_ROOT_DIR}/src/tensor/DREAM_MODE_MANIFEST_SCHEMA.json\""
        )
    endif()
    if("${_stem}" STREQUAL "test_tensor_dream_candidate_store")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/dream_candidate_store.cpp
        )
    endif()
    if("${_stem}" STREQUAL "test_tensor_dream_promotion_controller")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/tensor/dream_promotion_controller.cpp
        )
    endif()
    if(WIN32)
        target_sources(${_target} PRIVATE
            "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"
        )
        set(_tensor_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _tensor_test_libs GTest::gtest_main)
        if(TARGET GTest::gmock)
            list(REMOVE_ITEM _tensor_test_libs GTest::gmock)
        endif()
        if(TARGET GTest::gtest)
            list(APPEND _tensor_test_libs GTest::gtest)
        endif()
    else()
        set(_tensor_test_libs ${TEST_LIBS})
    endif()
    if("${_stem}" STREQUAL "test_adapter_repository_snapshot" AND TEST_GMOCK_LIB)
        # GMock is unused here and can shadow GTest's shared test registry.
        list(REMOVE_ITEM _tensor_test_libs ${TEST_GMOCK_LIB})
    endif()
    if("${_stem}" STREQUAL "test_tensor_recompress")
        _themis_tensor_add_test_sources(${_target}
            ${THEMIS_ROOT_DIR}/src/storage/tensor_compaction_filter.cpp
        )
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${_tensor_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    # Link the shared/module library when available; otherwise add
    # a guarded fallback that compiles the necessary tensor implementation
    # translation units directly into the test target. This mirrors the
    # pattern used in other tests to make focused/autofocused builds work
    # even when the full module target is not part of the current build.
    if(TARGET themis_tensor)
        target_link_libraries(${_target} PRIVATE themis_tensor)
    else()
        # Add the common tensor implementation sources used by tests.
        # Only add files that actually exist to avoid configure-time errors.
        set(_tensor_impls
            ${THEMIS_ROOT_DIR}/src/storage/tensor_compaction_filter.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/adapter_repository.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/compression_strategy.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/hiss_structural_search.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/hnsw_tt_bridge.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/persistent_tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/ht_index.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/hyper_index_builder.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_compression_routing_accelerator.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_butterfly_operator.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_core_bridge.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/dream_candidate_store.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/dream_orchestrator.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_error_handling.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_fingerprint_graph.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_index.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_index_manager.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_ingestion_bridge.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_mid_layer.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_mmap_bridge.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_redundancy_detection.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_routing_strategy.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_summary_types.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tensor_workflow_observability.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/tnsr_task.cpp
            ${THEMIS_ROOT_DIR}/src/tensor/utr_converter.cpp
        )
        foreach(_impl IN LISTS _tensor_impls)
            if(EXISTS "${_impl}")
                _themis_tensor_add_test_sources(${_target} ${_impl})
            endif()
        endforeach()

    endif()

    themis_register_module_focused_test(
        MODULE tensor
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT ${_focused_timeout}
        LABELS ${_extra_labels}
    )
endforeach()
