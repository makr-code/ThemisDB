# ai module tests

file(GLOB AI_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS AI_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_ai_${_stem}_focused")
    set(_ctest "${_stem}_ai_FocusedTests")
    set(_extra_sources)

    if(TARGET ${_target})
        continue()
    endif()

    if(_stem STREQUAL "test_cai_evaluation_soak")
        if(THEMIS_BUILD_MODULAR AND NOT TARGET themis_llm)
            continue()
        elseif(NOT THEMIS_BUILD_MODULAR AND NOT THEMIS_ENABLE_LLM)
            continue()
        endif()
    endif()

    if(_stem STREQUAL "test_ai_plugin_generator")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/ai/ai_plugin_generator.cpp
            ${THEMIS_ROOT_DIR}/src/observability/distributed_tracing_sdk.cpp
            ${THEMIS_ROOT_DIR}/src/observability/distributed_trace_span.cpp
            ${THEMIS_ROOT_DIR}/src/observability/trace_instrumentation.cpp
        )
    endif()

    if(_stem STREQUAL "test_ai_federated_round_stability_soak")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/importers/federated_learning.cpp
        )
    endif()

    add_executable(${_target}
        "${_src}"
        ${_extra_sources}
    )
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
    if(_stem STREQUAL "test_ai_plugin_generator" OR
       _stem STREQUAL "test_ai_federated_round_stability_soak")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_ai_federated_round_stability_soak")
        themis_register_module_focused_test(
            MODULE ai
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS ai
            ARGS --gtest_filter=FederatedRoundStabilityContract.*
        )
        themis_register_module_test(
            MODULE ai
            NAME test_federated_round_stability_30min
            TARGET ${_target}
            TIER soak
            TIMEOUT 1860
            LABELS ai wave_d soak not_release_critical
            ARGS --gtest_filter=FederatedRoundStabilitySoak.*
        )
    elseif(_stem STREQUAL "test_cai_evaluation_soak")
        themis_register_module_focused_test(
            MODULE ai
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS ai
            ARGS --gtest_filter=CAISoakContract.*
        )
        themis_register_module_test(
            MODULE ai
            NAME test_cai_evaluation_soak_10min
            TARGET ${_target}
            TIER soak
            TIMEOUT 660
            LABELS ai wave_d soak not_release_critical
            ARGS --gtest_filter=CAISustainedEvaluation.*
        )
    else()
        themis_register_module_focused_test(
            MODULE ai
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS ai
        )
    endif()
endforeach()