# LLM focused module tests (flat hierarchy under tests/llm)

find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(
        NAME module_llm_test_ssm_stub_removal_focused
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_LIST_DIR}/test_ssm_stub_removal.py"
    )
    set_tests_properties(module_llm_test_ssm_stub_removal_focused PROPERTIES
        LABELS "llm;ssm;removal;unit"
        TIMEOUT 30
    )
endif()

if(THEMIS_ENABLE_LLM AND THEMIS_ENABLE_HTTP_SERVER AND TARGET themis_server)
    add_test(
        NAME test_agent_skills_server_startup_LlmFocusedTests
        COMMAND "${CMAKE_COMMAND}"
            "-DSERVER_BINARY=$<TARGET_FILE:themis_server>"
            "-DSCRATCH_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/test_agent_skills_server_startup.cmake"
    )
    set_tests_properties(test_agent_skills_server_startup_LlmFocusedTests PROPERTIES
        LABELS "llm;agent_skills;integration"
        TIMEOUT 120
    )
endif()

file(GLOB LLM_MODULE_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

# Batch D architecture-capability tests are intentionally part of the normal
# focused-test graph. Keep them explicit so accidental glob exclusions fail at
# configure time instead of silently dropping the release contracts.
set(_llm_batch_d_contract_test_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/test_attention_capability_gates.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/test_moe_residency_contract.cpp"
)
foreach(_required_source IN LISTS _llm_batch_d_contract_test_sources)
    if(NOT EXISTS "${_required_source}")
        message(FATAL_ERROR "Required Batch D contract test is missing: ${_required_source}")
    endif()
endforeach()

set(_llm_wiki_private_include_dir
    "${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/include")
set(_llm_wiki_private_orchestrator_header
    "${_llm_wiki_private_include_dir}/wikipedia/wiki_workspace_orchestrator.h")
set(_llm_wiki_private_orchestrator_source
    "${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/src/wikipedia/wiki_workspace_orchestrator.cpp")
set(_llm_wiki_plugin_impl_source
    "${THEMIS_ROOT_DIR}/src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp")
set(_llm_wiki_process_policy_source
    "${THEMIS_ROOT_DIR}/src/llm_wiki/process_policy_manager.cpp")

# Keep distributed tracing implementation available for all LLM focused builds.
set(_llm_observability_link_sources
    ${THEMIS_ROOT_DIR}/src/observability/distributed_trace_span.cpp
    ${THEMIS_ROOT_DIR}/src/observability/distributed_tracing_sdk.cpp
    ${THEMIS_ROOT_DIR}/src/observability/trace_instrumentation.cpp
)

set(_llm_orchestrator_link_sources
    ${THEMIS_ROOT_DIR}/src/llm/ai_orchestrator.cpp
    ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
)

set(_llm_legacy_focused_stems
    test_active_vram_allocator
    test_ai_orchestrator
    test_extended_context
    test_gpu_lora_integration
    test_grammar_integration
    test_inference_performance
    test_inference_quality
    test_json_schema_binding
    test_kernel_fusion_cpu_fallback
    test_kernel_fusion_cuda
    test_llama_cpp_tokenizer
    test_llama_wrapper_state
    test_llm_audit_logger
    test_llm_deployment_plugin
    test_llm_gossip_adapter_publisher
    test_llm_inference_roles
    test_llm_model_path_traversal
    test_llm_validator
    test_lora_adapter_application
    test_lora_adapters
    test_lora_auto_binding
    test_lora_hot_loading
    test_mcp_orchestrator_bridge
    test_metrics_server_wiring
    test_model_loader_async
    test_model_loader_error_handling
    test_model_loading_best_practices
    test_model_loading_from_themisdb
    test_openai_compat_adapter
    test_real_embeddings
    test_streaming_handler
)

if(WIN32)
    function(themis_llm_sync_runtime_dlls target_name)
        if(NOT TARGET ${target_name})
            return()
        endif()

        if(CMAKE_BUILD_TYPE STREQUAL "Debug"
           AND DEFINED _themis_vcpkg_debug_bin_dir
           AND EXISTS "${_themis_vcpkg_debug_bin_dir}")
            set(_llm_vcpkg_runtime_bin_dir "${_themis_vcpkg_debug_bin_dir}")
        elseif(DEFINED _themis_vcpkg_bin_dir AND NOT "${_themis_vcpkg_bin_dir}" STREQUAL "")
            set(_llm_vcpkg_runtime_bin_dir "${_themis_vcpkg_bin_dir}")
        else()
            if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND EXISTS "${THEMIS_ROOT_DIR}/vcpkg_installed/x64-windows/debug/bin")
                set(_llm_vcpkg_runtime_bin_dir "${THEMIS_ROOT_DIR}/vcpkg_installed/x64-windows/debug/bin")
            else()
                set(_llm_vcpkg_runtime_bin_dir "${THEMIS_ROOT_DIR}/vcpkg_installed/x64-windows/bin")
            endif()
        endif()

        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                -DBIN_DIR=${CMAKE_BINARY_DIR}/bin
                -DVCPKG_BIN_DIR=${_llm_vcpkg_runtime_bin_dir}
                -DDST_DIR=$<TARGET_FILE_DIR:${target_name}>
                -P ${THEMIS_ROOT_DIR}/cmake/CopyRuntimeDlls.cmake
            COMMENT "Syncing runtime DLLs for ${target_name}"
        )
    endfunction()
endif()

function(themis_llm_rescan_sharding_dependencies target_name)
    if(NOT THEMIS_BUILD_MODULAR
       OR NOT TARGET themis_llm
       OR NOT TARGET themis_sharding)
        return()
    endif()

    get_target_property(_llm_type themis_llm TYPE)
    get_target_property(_sharding_type themis_sharding TYPE)
    if(NOT _llm_type STREQUAL "STATIC_LIBRARY"
       OR NOT _sharding_type STREQUAL "STATIC_LIBRARY")
        return()
    endif()

    if(CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED)
        target_link_libraries(${target_name} PRIVATE
            "$<LINK_GROUP:RESCAN,themis_llm,themis_sharding>"
        )
    elseif(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_link_libraries(${target_name} PRIVATE
            "-Wl,--start-group" themis_llm themis_sharding "-Wl,--end-group"
        )
    else()
        target_link_libraries(${target_name} PRIVATE themis_llm themis_sharding)
    endif()
endfunction()

foreach(_src IN LISTS LLM_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_llm_${_stem}_focused")
    set(_ctest "${_stem}_LlmFocusedTests")

    # These suites exercise LLM-only types and behavior. Do not create test
    # cases that can only report GTEST_SKIP when the feature is disabled.
    if(NOT THEMIS_ENABLE_LLM
       AND (_stem STREQUAL "test_gpu_lora_integration"
            OR _stem STREQUAL "test_lora_adapters"
            OR _stem STREQUAL "test_adapter_manifest_command"
            OR _stem STREQUAL "test_adapter_signed_portable_preparation"
            OR _stem STREQUAL "test_training_portable_binding"
            OR _stem STREQUAL "test_adapter_blob_store"
            OR _stem STREQUAL "test_llm_inference_admission"
            OR _stem STREQUAL "test_lookup_table_persistence"
            OR _stem STREQUAL "test_agent_skills_host_bootstrap"
            OR _stem STREQUAL "test_multi_token_strategy"
            OR _stem STREQUAL "test_inference_engine_multi_token_integration"))
        message(STATUS "Not registering ${_stem}: THEMIS_ENABLE_LLM is OFF")
        continue()
    endif()
    if(_stem STREQUAL "test_training_portable_binding"
       AND THEMIS_BUILD_MODULAR AND NOT TARGET themis_llm)
        message(STATUS "Not registering ${_stem}: themis_llm is unavailable")
        continue()
    endif()
    if(NOT THEMIS_ENABLE_VISION
       AND (_stem STREQUAL "test_llm_vision_encoder"
            OR _stem STREQUAL "test_llm_vision_integration"))
        message(STATUS "Not registering ${_stem}: THEMIS_ENABLE_VISION is OFF")
        continue()
    endif()

    # Temporarily quarantine phase3 wiki focused suites with known API/syntax drift.
     if(_stem STREQUAL "test_llm_wiki_phase3_edge_cases_focused"
         OR _stem STREQUAL "test_llm_wiki_phase3_features_focused"
         OR _stem STREQUAL "test_llm_wiki_plugin_phase3_phase4_focused")
        continue()
    endif()

    # LLM Inferencing CI suites (TinyLlama + doku.db RAG + AdaLoRA) are
    # registered separately below with model_required labels and longer
    # timeouts.  Exclude them from the generic autogen loop.
    if(_stem STREQUAL "test_llm_tinyllama_inference"
        OR _stem STREQUAL "test_llm_doku_rag"
        OR _stem STREQUAL "test_llm_adalora_doku_training")
        continue()
    endif()

    if(_stem STREQUAL "test_llm_wiki_provenance_focused"
        AND NOT TARGET themisdb_llm_wiki_cpp
        AND (NOT EXISTS "${_llm_wiki_private_orchestrator_header}"
             OR NOT EXISTS "${_llm_wiki_private_orchestrator_source}"))
        message(STATUS
            "Skipping ${_stem}: private LLM Wiki plugin sources are unavailable at "
            "${_llm_wiki_private_orchestrator_source}")
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(THEMIS_BUILD_MODULAR AND THEMIS_ENABLE_LLM
       AND _stem STREQUAL "test_inference_engine_multi_token_integration")
        if(NOT TARGET themis_llm)
            message(FATAL_ERROR "Multi-token engine tests require themis_llm")
        endif()
        target_link_libraries(${_target} PRIVATE themis_llm)
        themis_llm_rescan_sharding_dependencies(${_target})
    endif()
    if(THEMIS_BUILD_MODULAR AND THEMIS_ENABLE_LLM
       AND (_stem STREQUAL "test_runtime_slot_manager"
            OR _stem STREQUAL "test_runtime_slot_contract"
            OR _stem STREQUAL "test_subagent_orchestration_focused"))
        if(NOT TARGET themis_llm)
            message(FATAL_ERROR "Runtime-slot focused tests require themis_llm")
        endif()
        target_link_libraries(${_target} PRIVATE themis_llm)
        themis_llm_rescan_sharding_dependencies(${_target})
    endif()
    target_sources(${_target} PRIVATE
        ${_llm_observability_link_sources}
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    # When building modularly the llama_cpp plugin may not be linked into
    # `themis_core`. Ensure focused LLM tests have the plugin implementation
    # available by compiling the plugin sources directly into the test target.
    if((THEMIS_BUILD_MODULAR AND
        NOT _stem STREQUAL "test_llm_timeout_cancellation"
        AND NOT _stem STREQUAL "test_runtime_slot_manager"
        AND NOT _stem STREQUAL "test_runtime_slot_contract"
        AND NOT _stem STREQUAL "test_subagent_orchestration_focused")
       OR _stem STREQUAL "test_inference_performance")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin.cpp
            ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_registrar.cpp
            # RAG assembler provides context assembly used by LlamaCppPlugin::generateRAG()
            ${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp
        )
    endif()
    if(THEMIS_BUILD_MODULAR AND THEMIS_ENABLE_LLM
       AND (_stem STREQUAL "test_embedded_llm_batch_contract"
            OR _stem STREQUAL "test_llm_exception_safety"
            OR _stem STREQUAL "test_llm_memory_lifecycle"))
        if(NOT TARGET themis_llm)
            message(FATAL_ERROR "EmbeddedLLM tests require the themis_llm target")
        endif()
        # Modular core links the stub facade; these tests also need the real one.
        target_sources(${_target} PRIVATE ${THEMIS_ROOT_DIR}/src/llm/embedded_llm.cpp)
        target_link_libraries(${_target} PRIVATE themis_llm)
        themis_llm_rescan_sharding_dependencies(${_target})
    endif()
    if(_stem STREQUAL "test_ai_orchestrator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/ai_orchestrator.cpp
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
        )
    endif()
    if(_stem STREQUAL "test_skill_registry")
        if(TARGET themis_timeseries AND NOT THEMIS_EXTERNALIZE_TIMESERIES_PLUGIN)
            target_link_libraries(${_target} PRIVATE themis_timeseries)
            target_compile_definitions(${_target} PRIVATE THEMIS_TEST_NATIVE_TIMESERIES_SKILL)
        elseif(NOT THEMIS_BUILD_MODULAR AND NOT THEMIS_EXTERNALIZE_TIMESERIES_PLUGIN)
            target_compile_definitions(${_target} PRIVATE THEMIS_TEST_NATIVE_TIMESERIES_SKILL)
        endif()
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
            ${THEMIS_ROOT_DIR}/src/llm/skill_tool_adapter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/skill_mode_policy.cpp
            ${THEMIS_ROOT_DIR}/src/llm/selected_skill_tool_adapter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/skill_selection_association.cpp
            ${THEMIS_ROOT_DIR}/src/llm/ai_orchestrator.cpp
        )
        target_link_libraries(${_target} PRIVATE themis_agent_skills)
        if(TARGET yaml-cpp::yaml-cpp)
            target_link_libraries(${_target} PRIVATE yaml-cpp::yaml-cpp)
        endif()
    endif()
    if(_stem STREQUAL "test_agent_skills_host_bootstrap")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/agent_skills_host_bootstrap.cpp
            ${THEMIS_ROOT_DIR}/src/llm/skill_selection_association.cpp
            ${THEMIS_ROOT_DIR}/src/llm/skill_mode_policy.cpp
        )
        target_link_libraries(${_target} PRIVATE themis_agent_skills)
    endif()
    if(_stem STREQUAL "test_mode_spec_bootstrap")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_bootstrap.cpp
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_TEST_REPO_ROOT="${THEMIS_ROOT_DIR}"
        )
    endif()
    if(_stem STREQUAL "test_adalora_strategy_config")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/lora_framework/adalora_strategy_config.cpp
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_TEST_REPO_ROOT="${THEMIS_ROOT_DIR}"
        )
    endif()
    if(_stem STREQUAL "test_peft_subprocess_backend")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/lora_framework/peft_subprocess_backend.cpp
        )
    endif()
    if(_stem STREQUAL "test_kernel_fusion_cpu_fallback" OR _stem STREQUAL "test_kernel_fusion_cuda")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/kernel_fusion.cpp
        )
    endif()
    if(_stem STREQUAL "test_infini_attention")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/llm/infini_attention_cuda_fallback.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_caching")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/model_metadata_cache.cpp
            ${THEMIS_ROOT_DIR}/src/llm/lora_metadata_cache.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_memory_safety")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/model_metadata_cache.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_deployment_plugin")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/llm_deployment_plugin.cpp
        )
    endif()
    if(_stem STREQUAL "test_wave_next_llm_threadsafety")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/ml_model_manager.cpp
            ${THEMIS_ROOT_DIR}/src/llm/llm_plugin_manager.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_workflow_orchestration_focused")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/task_decomposer.cpp
        )
    endif()
    if((_stem STREQUAL "test_llm_vision_encoder" OR _stem STREQUAL "test_llm_vision_integration") AND NOT TARGET themis_llm)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/vision_config.cpp
        )
    endif()
    if(_stem STREQUAL "test_mcp_orchestrator_bridge")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
        )
    endif()
    if(_stem STREQUAL "test_real_embeddings")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/lora_framework/embedding_provider.cpp
        )
    endif()
    if(_stem STREQUAL "test_llama_cpp_real_inference" AND NOT THEMIS_BUILD_MODULAR)
        # In non-modular builds the llama_cpp plugin sources are NOT compiled
        # into themis_core.  Provide them directly so the test target links.
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin.cpp
            ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_registrar.cpp
            ${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp
        )
    endif()
    if(_stem STREQUAL "test_llama_cpp_real_inference")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/utils/checksum_utils.cpp
        )
        if(TARGET OpenSSL::Crypto)
            target_link_libraries(${_target} PRIVATE OpenSSL::Crypto)
        endif()
    endif()
    if(_stem STREQUAL "test_llm_federated_failure_envelopes")
        # Keep focused fan-out envelope tests link-stable in modular builds by
        # wiring direct providers for symbols referenced by InferenceEngineEnhanced.
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/rag/targ_retrieval.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_query_rewriter")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_query_rewriter.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_query_rewriter")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_query_rewriter.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_query_rewriter_validator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_query_rewriter.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_reranker")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_reranker.cpp
            ${THEMIS_ROOT_DIR}/src/search/learning_to_rank.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_query_rewriter_validator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_query_rewriter.cpp
        )
    endif()
    if(_stem STREQUAL "test_ssm_rocksdb_store" AND NOT TARGET themis_llm)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/ssm_state_rocksdb_store.cpp
        )
        if(TARGET RocksDB::rocksdb)
            target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
        elseif(TARGET rocksdb)
            target_link_libraries(${_target} PRIVATE rocksdb)
        elseif(DEFINED THEMIS_ROCKSDB_TARGET AND THEMIS_ROCKSDB_TARGET)
            target_link_libraries(${_target} PRIVATE ${THEMIS_ROCKSDB_TARGET})
        else()
            target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
        endif()
    endif()
    # Wave-Next LW1/LW2: RocksDbWikiStore persistence tests.
    # Compile rocksdb_wiki_store.cpp directly into the test target so the test
    # runs even when themis_llm_wiki is not yet configured.
    # When RocksDB is available, define THEMIS_USE_ROCKSDB and link rocksdb.
    if(_stem STREQUAL "test_wave_next_llm_wiki_rocksdb")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm_wiki/rocksdb_wiki_store.cpp
        )
        target_include_directories(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm_wiki
        )
        if(TARGET RocksDB::rocksdb)
            target_compile_definitions(${_target} PRIVATE THEMIS_USE_ROCKSDB=1)
            target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
        elseif(TARGET rocksdb)
            target_compile_definitions(${_target} PRIVATE THEMIS_USE_ROCKSDB=1)
            target_link_libraries(${_target} PRIVATE rocksdb)
        elseif(RocksDB_FOUND OR rocksdb_FOUND)
            target_compile_definitions(${_target} PRIVATE THEMIS_USE_ROCKSDB=1)
            target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
            target_include_directories(${_target} PRIVATE ${RocksDB_INCLUDE_DIRS})
        endif()
        if(TARGET Snappy::snappy)
            target_link_libraries(${_target} PRIVATE Snappy::snappy)
        endif()
        set(_wave_b_labels "wave_b llm_wiki release_critical rocksdb_persistence")
    endif()
    # Wiki secondary index tests: compile the three wiki implementation units
    # directly into the test target.  JsonWikiIndexReader and WikiChunkSplitter
    # have no RocksDB dependency, so these tests are always runnable.
    if(_stem STREQUAL "test_wiki_index_store" OR _stem STREQUAL "test_wiki_rag_quality")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
        )
    endif()
    if(_stem STREQUAL "test_wiki_crossdep_focused")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
            ${THEMIS_ROOT_DIR}/src/llm_wiki/workspace_state_manager.cpp
        )
        if(NOT TARGET themis_llm)
            if(TARGET RocksDB::rocksdb)
                target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
            elseif(TARGET rocksdb)
                target_link_libraries(${_target} PRIVATE rocksdb)
            elseif(DEFINED THEMIS_ROCKSDB_TARGET AND THEMIS_ROCKSDB_TARGET)
                target_link_libraries(${_target} PRIVATE ${THEMIS_ROCKSDB_TARGET})
            else()
                target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
            endif()
        endif()
    endif()
    if(_stem STREQUAL "test_llm_doku_rag")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
        )
    endif()
    # Phase B wiki integration tests: full RocksDB + BM25 + HNSW + RRF path.
    if(_stem STREQUAL "test_wiki_index_store_phase_b")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
        )
        # Link RocksDB explicitly when not pulled in through themis_llm.
        if(NOT TARGET themis_llm)
            if(TARGET RocksDB::rocksdb)
                target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
            elseif(TARGET rocksdb)
                target_link_libraries(${_target} PRIVATE rocksdb)
            elseif(DEFINED THEMIS_ROCKSDB_TARGET AND THEMIS_ROCKSDB_TARGET)
                target_link_libraries(${_target} PRIVATE ${THEMIS_ROCKSDB_TARGET})
            else()
                target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
            endif()
        endif()
    endif()
    # Wave B eval metric tests (EVAL-01..10): Recall@k / MRR / p95 — same
    # build setup as Phase B wiki integration tests.
    if(_stem STREQUAL "test_wiki_eval_metrics")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
        )
        if(NOT TARGET themis_llm)
            if(TARGET RocksDB::rocksdb)
                target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
            elseif(TARGET rocksdb)
                target_link_libraries(${_target} PRIVATE rocksdb)
            elseif(DEFINED THEMIS_ROCKSDB_TARGET AND THEMIS_ROCKSDB_TARGET)
                target_link_libraries(${_target} PRIVATE ${THEMIS_ROCKSDB_TARGET})
            else()
                target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
            endif()
        endif()
    endif()
     if(_stem STREQUAL "test_llm_wiki_phase3_edge_cases" OR
         _stem STREQUAL "test_llm_wiki_process_policy_manager")
        # Workspace state manager and edition gate are in themis_llm_wiki.
        # If the library target exists (added via src/llm_wiki), link it;
        # otherwise compile the sources directly for standalone focused builds.
        if(TARGET themis_llm_wiki)
            target_link_libraries(${_target} PRIVATE themis_llm_wiki)
        else()
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki/workspace_state_manager.cpp
                ${THEMIS_ROOT_DIR}/src/llm_wiki/edition_gate.cpp
                ${THEMIS_ROOT_DIR}/src/llm_wiki/process_policy_manager.cpp
            )
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki
            )
        endif()
    endif()
    # LLM Wiki Phase 4 gap closure tests (Wave B)
    if(_stem STREQUAL "test_llm_wiki_phase4_roundtrip" OR 
       _stem STREQUAL "test_llm_wiki_edition_gates" OR
       _stem STREQUAL "test_llm_wiki_performance" OR
       _stem STREQUAL "test_llm_wiki_provenance_focused" OR
       _stem STREQUAL "test_llm_wiki_block4_backend_gate")
        # These tests require workspace state manager, edition gate, and plugin implementation.
        if(TARGET themis_llm_wiki)
            target_link_libraries(${_target} PRIVATE themis_llm_wiki)
        else()
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki/workspace_state_manager.cpp
                ${THEMIS_ROOT_DIR}/src/llm_wiki/edition_gate.cpp
                ${_llm_wiki_plugin_impl_source}                ${_llm_wiki_process_policy_source}            )
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki
            )
        endif()
        if(_stem STREQUAL "test_llm_wiki_provenance_focused" AND TARGET themisdb_llm_wiki_cpp)
            target_link_libraries(${_target} PRIVATE themisdb_llm_wiki_cpp)
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/include
            )
        elseif(EXISTS "${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/src/wikipedia/wiki_workspace_orchestrator.cpp")
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/src/wikipedia/wiki_workspace_orchestrator.cpp
            )
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/include
            )
        endif()
        # Add Wave B labels for tracking
        set(_wave_b_labels "wave_b llm_wiki phase4")
    elseif(_stem STREQUAL "test_llm_wiki_phase_b_integration")
        # Wave B Phase B integration tests (LWP-INT-01..05) — self-contained,
        # no RocksDB or external deps required
        set(_wave_b_labels "wave_b llm_wiki release_critical phase_b_integration")
    elseif(_stem STREQUAL "test_wiki_eval_metrics")
        # Wave B eval metric gate tests (EVAL-01..10): Recall@k / MRR / p95.
        # Gate criterion: Recall@5 >= 0.8 on synthetic corpus.
        set(_wave_b_labels "wave_b llm_wiki release_critical eval_metrics")
    else()
        set(_wave_b_labels "")
    endif()
    # Module-wide policy: do not link gmock into LLM focused tests.
    # This keeps test registration and test main on a single gtest runtime
    # and avoids no-linked-test false negatives in DLL builds.
    set(_gmock_link "")

    set(_llm_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _llm_test_libs GTest::gmock)
    if(_stem STREQUAL "test_skill_registry")
        list(REMOVE_ITEM _llm_test_libs GTest::gtest_main)
    elseif(_stem STREQUAL "test_gpu_lora_integration")
        set(_llm_test_libs GTest::gtest_main)
    endif()

    target_link_libraries(${_target} PRIVATE
        ${_llm_test_libs}
        ${_gmock_link}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    if((_stem STREQUAL "test_llm_inference_admission"
        OR _stem STREQUAL "test_lookup_table_persistence")
       AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
    endif()
    if(_stem STREQUAL "test_model_selection_policy" AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
    endif()
    if((_stem STREQUAL "test_llama_placement_integration"
        OR _stem STREQUAL "test_scheduler_placement_admission")
       AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
    endif()
    if(_stem STREQUAL "test_llm_wave3_gap_fixes" AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
        themis_llm_rescan_sharding_dependencies(${_target})
    endif()
    if(_stem IN_LIST _llm_legacy_focused_stems)
        target_compile_definitions(${_target} PRIVATE THEMIS_LLM_EXPORTS)
        if(TARGET themis_llm)
            target_link_libraries(${_target} PRIVATE themis_llm)
        endif()
        target_link_libraries(${_target} PRIVATE
            nlohmann_json::nlohmann_json
            OpenSSL::SSL
            OpenSSL::Crypto
        )
        if(TARGET llama_cpp_plugin)
            target_link_libraries(${_target} PRIVATE llama_cpp_plugin)
        endif()
        if(Boost_FOUND)
            target_link_libraries(${_target} PRIVATE Boost::system)
        endif()
        if((_stem STREQUAL "test_ai_orchestrator"
            OR _stem STREQUAL "test_mcp_orchestrator_bridge")
           AND TARGET yaml-cpp::yaml-cpp)
            target_link_libraries(${_target} PRIVATE yaml-cpp::yaml-cpp)
        endif()
    endif()
    if((_stem STREQUAL "test_lora_adapters"
        OR _stem STREQUAL "test_lora_factory_initialization"
        OR _stem STREQUAL "test_real_embeddings"
        OR _stem STREQUAL "test_training_data_iterator"
        OR _stem STREQUAL "test_lora_training_snapshot_provenance"
        OR _stem STREQUAL "test_adapter_manifest_command"
        OR _stem STREQUAL "test_adapter_signed_portable_preparation"
        OR _stem STREQUAL "test_training_portable_binding"
        OR _stem STREQUAL "test_adapter_blob_store"
        OR _stem STREQUAL "test_gpu_lora_integration")
       AND NOT _stem IN_LIST _llm_legacy_focused_stems
       AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
    endif()
    if(_stem STREQUAL "test_training_portable_binding")
        target_link_libraries(${_target} PRIVATE OpenSSL::Crypto)
        if(TARGET themis_llm_ext)
            target_link_libraries(${_target} PRIVATE themis_llm_ext)
        endif()
    endif()
    if(_stem STREQUAL "test_llm_federated_failure_envelopes")
        if(TARGET themis_llm_api)
            target_link_libraries(${_target} PRIVATE themis_llm_api)
        endif()
        if(TARGET themis_sharding)
            target_link_libraries(${_target} PRIVATE themis_sharding)
        endif()
        if(TARGET themis_geo)
            target_link_libraries(${_target} PRIVATE themis_geo)
        endif()
        if(TARGET CURL::libcurl)
            target_link_libraries(${_target} PRIVATE CURL::libcurl)
        endif()
        if(TARGET pugixml::pugixml)
            target_link_libraries(${_target} PRIVATE pugixml::pugixml)
        elseif(TARGET pugixml::static)
            target_link_libraries(${_target} PRIVATE pugixml::static)
        elseif(TARGET pugixml)
            target_link_libraries(${_target} PRIVATE pugixml)
        endif()
    endif()
    if(_stem STREQUAL "test_llm_w1s06_exception_boundaries")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/observability/distributed_trace_span.cpp
            ${THEMIS_ROOT_DIR}/src/observability/trace_instrumentation.cpp
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_LLM=1)
    endif()
    if(_stem STREQUAL "test_llm_timeout_cancellation")
        if(TARGET themis_llm)
            target_link_libraries(${_target} PRIVATE
                themis_llm
                $<$<TARGET_EXISTS:themis_content>:themis_content>
            )
        endif()
        if(TARGET themis_llm_ext)
            target_link_libraries(${_target} PRIVATE themis_llm_ext)
        endif()
        target_link_libraries(${_target} PRIVATE
            nlohmann_json::nlohmann_json
            OpenSSL::SSL
            OpenSSL::Crypto
        )
    endif()
    if(_stem STREQUAL "test_llm_raid_routing")
        target_link_libraries(${_target} PRIVATE
            $<$<TARGET_EXISTS:themis_sharding>:themis_sharding>
            OpenSSL::SSL
            OpenSSL::Crypto
            $<$<TARGET_EXISTS:TBB::tbb>:TBB::tbb>
            nlohmann_json::nlohmann_json
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_LLM=1)
    endif()
    if(_stem STREQUAL "test_llm_raid_integration")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/sharding/adaptive_shard_router.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/shard_router.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/consistent_hash.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/shard_topology.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/urn_resolver.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/sharding_manager_edition.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/circuit_breaker.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/mtls_connection_pool.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/signed_request.cpp
            ${THEMIS_ROOT_DIR}/src/sharding/operational_metrics.cpp
            ${THEMIS_ROOT_DIR}/src/llm/speculative_decoder.cpp
            ${THEMIS_ROOT_DIR}/src/content/stt_processor.cpp
            ${THEMIS_ROOT_DIR}/src/content/tts_processor.cpp
            ${THEMIS_ROOT_DIR}/src/utils/tracing.cpp
        )
        target_link_libraries(${_target} PRIVATE
            $<$<TARGET_EXISTS:themis_sharding>:themis_sharding>
            $<$<TARGET_EXISTS:themis_llm>:themis_llm>
            $<$<TARGET_EXISTS:themis_query>:themis_query>
            OpenSSL::SSL
            OpenSSL::Crypto
            $<$<TARGET_EXISTS:TBB::tbb>:TBB::tbb>
            nlohmann_json::nlohmann_json
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_LLM=1)
    endif()
    if(_stem STREQUAL "test_wiki_index_store_phase_b")
        themis_llm_rescan_sharding_dependencies(${_target})
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(WIN32)
        themis_llm_sync_runtime_dlls(${_target})
    endif()

    # Phase-specific label overrides
    if(_stem STREQUAL "test_llm_phase5_hardening")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS llm hardening phase5
        )
    elseif(_stem STREQUAL "test_llm_phase1_hardening")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical wave_a_flow_server_llm llm phase1
        )
    elseif(_stem STREQUAL "test_llm_memory_safety_hardening")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical wave_a_flow_server_llm llm batch1 memory_safety
        )
    elseif(_stem STREQUAL "test_llm_multi_model_integration")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 180
            LABELS wave_a_flow_server_llm llm integration multi_model
        )
    elseif(_stem STREQUAL "test_llm_plugin")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 300
        )
    elseif(_stem STREQUAL "test_llm_plugin")
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 300
        )
    elseif(_wave_b_labels)
        # Wave B LLM Wiki Phase 4 gap closure tests (LWP-RT-01, LWP-GATE-01, LWP-PERF-01)
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 180
            LABELS ${_wave_b_labels}
        )
    else()
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
        )
    endif()
    if(_stem STREQUAL "test_lora_gradient_lifecycle")
        set_tests_properties(${_ctest} PROPERTIES
            FIXTURES_SETUP lora_gradient_validation)
    endif()
    if(_stem STREQUAL "test_peft_subprocess_backend" AND Python3_Interpreter_FOUND)
        set_property(TEST ${_ctest} APPEND PROPERTY
            ENVIRONMENT "THEMIS_TEST_PYTHON=${Python3_EXECUTABLE}")
    endif()
endforeach()

if(TARGET module_llm_test_llama_cpp_real_inference_focused)
    set_tests_properties(test_llama_cpp_real_inference_LlmFocusedTests PROPERTIES
        LABELS "llm;autogen;llama_cpp;real_model;release_critical"
    )
endif()

# AUTOGEN PREFIX BLOCK: llm
file(GLOB LLM_AUTOGEN_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_llm_*.cpp"
)

foreach(_src IN LISTS LLM_AUTOGEN_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_llm_${_stem}_autofocused")
    set(_ctest "${_stem}_llm_AutoFocusedTests")

    if(NOT THEMIS_ENABLE_VISION
       AND (_stem STREQUAL "test_llm_vision_encoder"
            OR _stem STREQUAL "test_llm_vision_integration"))
        message(STATUS "Not registering ${_stem} autofocused target: THEMIS_ENABLE_VISION is OFF")
        continue()
    endif()

     if(_stem STREQUAL "test_llm_wiki_phase3_edge_cases_focused"
         OR _stem STREQUAL "test_llm_wiki_phase3_features_focused"
         OR _stem STREQUAL "test_llm_wiki_plugin_phase3_phase4_focused"
         OR _stem STREQUAL "test_llm_multi_model_integration"
         OR _stem STREQUAL "test_llm_plugin")
        continue()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    set(_focused_target "module_llm_${_stem}_focused")
    if(TARGET ${_focused_target})
        if(_stem STREQUAL "test_llm_wiki_phase_b_integration"
           OR _stem STREQUAL "test_llm_wiki_process_policy_manager"
           OR _stem STREQUAL "test_llm_federated_failure_envelopes")
           add_custom_target(${_target})
           add_dependencies(${_target} ${_focused_target})
        endif()
        # In modular builds the focused target includes the LlamaCpp providers;
        # reuse that canonical binary for the legacy AutoFocused CTest name.
        themis_register_module_focused_test(
            MODULE llm
            NAME ${_ctest}
            TARGET ${_focused_target}
            TIER unit
            TIMEOUT 120
            LABELS llm autogen
        )
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_sources(${_target} PRIVATE
        ${_llm_observability_link_sources}
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    if(_stem STREQUAL "test_llm_ai_orchestrator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/ai_orchestrator.cpp
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_wave3_gap_fixes")
        target_sources(${_target} PRIVATE
            ${_llm_orchestrator_link_sources}
        )
    endif()
    if(_stem STREQUAL "test_llm_kernel_fusion_cpu_fallback" OR _stem STREQUAL "test_llm_kernel_fusion_cuda")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/kernel_fusion.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_caching")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/model_metadata_cache.cpp
            ${THEMIS_ROOT_DIR}/src/llm/lora_metadata_cache.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_memory_safety")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/model_metadata_cache.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_deployment_plugin")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/llm_deployment_plugin.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_query_rewriter" OR _stem STREQUAL "test_llm_query_rewriter_validator")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_query_rewriter.cpp
        )
    endif()
     if(_stem STREQUAL "test_llm_wiki_edition_gates" OR
       _stem STREQUAL "test_llm_wiki_performance" OR
       _stem STREQUAL "test_llm_wiki_phase4_roundtrip" OR
       _stem STREQUAL "test_llm_wiki_phase_b_integration" OR
       _stem STREQUAL "test_llm_wiki_block4_backend_gate" OR
       _stem STREQUAL "test_llm_wiki_provenance_focused" OR
       _stem STREQUAL "test_llm_wiki_process_policy_manager")
        if(TARGET themis_llm_wiki)
            target_link_libraries(${_target} PRIVATE themis_llm_wiki)
        else()
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki/workspace_state_manager.cpp
                ${THEMIS_ROOT_DIR}/src/llm_wiki/edition_gate.cpp
                ${_llm_wiki_plugin_impl_source}
                ${_llm_wiki_process_policy_source}
            )
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm_wiki
            )
        endif()
        if(_stem STREQUAL "test_llm_wiki_provenance_focused" AND TARGET themisdb_llm_wiki_cpp)
            target_link_libraries(${_target} PRIVATE themisdb_llm_wiki_cpp)
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/include
            )
        elseif(EXISTS "${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/src/wikipedia/wiki_workspace_orchestrator.cpp")
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/src/wikipedia/wiki_workspace_orchestrator.cpp
            )
            target_include_directories(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/plugins/themisdb_llm_wiki/include
            )
        endif()
    endif()
    if((_stem STREQUAL "test_llm_vision_encoder" OR _stem STREQUAL "test_llm_vision_integration") AND NOT TARGET themis_llm)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/vision_config.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_mcp_orchestrator_bridge")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/mode_spec_loader.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_real_embeddings")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/lora_framework/embedding_provider.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_ssm_rocksdb_store" AND NOT TARGET themis_llm)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/ssm_state_rocksdb_store.cpp
        )
        if(TARGET RocksDB::rocksdb)
            target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
        elseif(TARGET rocksdb)
            target_link_libraries(${_target} PRIVATE rocksdb)
        elseif(DEFINED THEMIS_ROCKSDB_TARGET AND THEMIS_ROCKSDB_TARGET)
            target_link_libraries(${_target} PRIVATE ${THEMIS_ROCKSDB_TARGET})
        else()
            target_link_libraries(${_target} PRIVATE ${RocksDB_LIBRARIES})
        endif()
    endif()
    if(_stem STREQUAL "test_llm_workflow_orchestration_focused")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/task_decomposer.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_tinyllama_inference")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/lora_framework/llama_tokenizer.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_doku_rag")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
            ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
        )
    endif()
    if(_stem STREQUAL "test_llm_reranker")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/search/llm_reranker.cpp
            ${THEMIS_ROOT_DIR}/src/search/learning_to_rank.cpp
        )
    endif()
    # Module-wide policy: do not link gmock into LLM autofocused tests.
    # Keep runtime consistent with focused targets.
    set(_gmock_link "")
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        ${_gmock_link}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(WIN32)
        themis_llm_sync_runtime_dlls(${_target})
    endif()

    themis_register_module_focused_test(
        MODULE llm
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS llm autogen
    )
endforeach()

# Ensure autofocused LLM targets keep required implementation units even when
# they are created by a different autogen pass before this file section.
if(TARGET module_llm_test_llm_doku_rag_autofocused)
    target_sources(module_llm_test_llm_doku_rag_autofocused PRIVATE
        ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
        ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
        ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
    )
endif()

if(TARGET module_llm_test_llm_tinyllama_inference_autofocused)
    target_sources(module_llm_test_llm_tinyllama_inference_autofocused PRIVATE
        ${THEMIS_ROOT_DIR}/src/llm/lora_framework/llama_tokenizer.cpp
    )
endif()

# =============================================================================
# LLM Inferencing CI Targets — TinyLlama + doku.db RAG + AdaLoRA
#
# These targets are guarded by THEMIS_LLM_INFERENCE_TESTS (default OFF) so
# they are not built in standard unit-test builds.  The CI workflow
# ci-llm-inference.yml enables this option explicitly:
#   cmake -DTHEMIS_LLM_INFERENCE_TESTS=ON ...
#
# Labels:
#   llm_inference    — engine tests (INFER-01..10); requires TinyLlama GGUF
#   llm_rag_doku     — RAG tests    (RAG-01..07);  requires doku.db.json
#   adalora_training — training     (LORA-01..07); pure C++ adapter tests
#   model_required   — marker for tests that may be skipped without a model
# =============================================================================

option(THEMIS_LLM_INFERENCE_TESTS
    "Build LLM inferencing CI test suite (TinyLlama + doku.db RAG + AdaLoRA)"
    OFF)

# A configured model directory takes precedence over the inherited environment
# for these CTest registrations; otherwise CTest inherits the environment.
set(THEMIS_TEST_MODEL_DIR "" CACHE PATH
    "Directory containing tinyllama.gguf (set by CI or developer)")

if(THEMIS_LLM_INFERENCE_TESTS)

    # ── Helper macro for the three inference CI targets ───────────────────
    macro(_add_llm_inference_ci_target _stem _labels _timeout_s)
        set(_tgt  "module_llm_${_stem}_focused")
        set(_cname "${_stem}_LlmInferenceCITests")
        set(_src  "${CMAKE_CURRENT_SOURCE_DIR}/${_stem}.cpp")

        add_executable(${_tgt} "${_src}")
        target_include_directories(${_tgt} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
            ${THEMIS_ROOT_DIR}/tests
        )
        target_link_libraries(${_tgt} PRIVATE
            ${TEST_LIBS}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
        if(NOT THEMIS_ENABLE_LLM)
            message(FATAL_ERROR "LLM inference CI tests require THEMIS_ENABLE_LLM=ON")
        endif()
        if(THEMIS_BUILD_MODULAR)
            if(NOT TARGET themis_llm)
                message(FATAL_ERROR "Modular LLM inference CI tests require the themis_llm target")
            endif()
            # Modular builds keep EmbeddedLLM's fail-closed stub in llm_api;
            # compile the real facade here and link its LlamaWrapper backend.
            target_sources(${_tgt} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llm/embedded_llm.cpp
            )
            target_link_libraries(${_tgt} PRIVATE themis_llm)
        endif()
        # These focused executables link the core archive directly, so include
        # providers used by the inference path that are not part of this target.
        target_sources(${_tgt} PRIVATE
            ${THEMIS_ROOT_DIR}/src/api/graphql_aql_resolver.cpp
            ${THEMIS_ROOT_DIR}/src/llm/prompt_policy.cpp
            ${THEMIS_ROOT_DIR}/src/llm/token_quota_manager.cpp
            ${THEMIS_ROOT_DIR}/src/llm/ssm_state_rocksdb_store.cpp
            ${THEMIS_ROOT_DIR}/src/gpu/gpu_memory_manager_edition.cpp
        )
        # Modular core archives may not include the llama.cpp plugin registration.
        if(THEMIS_BUILD_MODULAR)
            target_sources(${_tgt} PRIVATE
                ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin.cpp
                ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_registrar.cpp
                ${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp
            )
        endif()
        if(TARGET themis_sharding)
            target_link_libraries(${_tgt} PRIVATE themis_sharding)
        endif()
        themis_llm_rescan_sharding_dependencies(${_tgt})
        target_compile_definitions(${_tgt} PRIVATE THEMIS_TEST_BUILD=1)
        if(WIN32)
            themis_llm_sync_runtime_dlls(${_tgt})
        endif()

        themis_register_module_focused_test(
            MODULE  llm
            NAME    ${_cname}
            TARGET  ${_tgt}
            TIER    integration
            TIMEOUT ${_timeout_s}
            LABELS  "${_labels}"
        )

        # Expose the configured model path to the CTest process.
        if(THEMIS_TEST_MODEL_DIR)
            set_tests_properties(${_cname} PROPERTIES
                ENVIRONMENT
                "THEMIS_TEST_MODEL_PATH=${THEMIS_TEST_MODEL_DIR}/tinyllama.gguf")
        endif()
    endmacro()

    # ── INFER-01..10: TinyLlama inferencing tests ─────────────────────────
    _add_llm_inference_ci_target(
        test_llm_tinyllama_inference
        "llm;llm_inference;model_required"
        600
    )
    # INFER-04 uses LlamaTokenizer which lives outside themis_core
    target_sources(module_llm_test_llm_tinyllama_inference_focused PRIVATE
        ${THEMIS_ROOT_DIR}/src/llm/lora_framework/llama_tokenizer.cpp
    )
    if(TARGET llama)
        target_link_libraries(module_llm_test_llm_tinyllama_inference_focused PRIVATE llama)
    endif()
    if(DEFINED LLAMA_SRC_DIR AND EXISTS "${LLAMA_SRC_DIR}/include/llama.h")
        target_include_directories(module_llm_test_llm_tinyllama_inference_focused PRIVATE
            "${LLAMA_SRC_DIR}/include"
        )
    endif()

    # ── RAG-01..12: doku.db RAG tests ────────────────────────────────────
    _add_llm_inference_ci_target(
        test_llm_doku_rag
        "llm;llm_rag_doku;model_required"
        600
    )
    target_sources(module_llm_test_llm_doku_rag_focused PRIVATE
        ${THEMIS_ROOT_DIR}/src/llm/wiki_index_store.cpp
        ${THEMIS_ROOT_DIR}/src/llm/wiki_chunk_splitter.cpp
        ${THEMIS_ROOT_DIR}/src/llm/wiki_rag_source.cpp
    )

    # Copy the golden dataset YAML next to the test binary so RAG-08..12
    # can find it without hard-coding source-tree paths at runtime.
    set(_golden_yaml "${CMAKE_CURRENT_SOURCE_DIR}/data/themisdb_rag_golden_dataset.yaml")
    if(EXISTS "${_golden_yaml}")
        add_custom_command(
            TARGET module_llm_test_llm_doku_rag_focused POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_golden_yaml}"
                    "$<TARGET_FILE_DIR:module_llm_test_llm_doku_rag_focused>/themisdb_rag_golden_dataset.yaml"
            COMMENT "Copying RAG golden dataset YAML to test binary directory"
        )
        set_property(TEST test_llm_doku_rag_LlmInferenceCITests APPEND PROPERTY
            ENVIRONMENT
            "THEMIS_RAG_GOLDEN_DATASET_PATH=$<TARGET_FILE_DIR:module_llm_test_llm_doku_rag_focused>/themisdb_rag_golden_dataset.yaml"
        )
        message(STATUS "RAG golden dataset registered: ${_golden_yaml}")
    else()
        message(WARNING "RAG golden dataset not found: ${_golden_yaml} — RAG-08..12 will use fallback path search")
    endif()

    # ── LORA-01..08: AdaLoRA training + cache-gate tests ─────────────────
    _add_llm_inference_ci_target(
        test_llm_adalora_doku_training
        "llm;adalora_training"
        300
    )

    message(STATUS "THEMIS_LLM_INFERENCE_TESTS=ON: registered 3 LLM inference CI targets")

endif() # THEMIS_LLM_INFERENCE_TESTS
