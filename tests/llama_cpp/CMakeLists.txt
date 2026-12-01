# Auto-generated module tests for llama_cpp plugin

file(GLOB LLAMA_CPP_PREFIX_TEST_SOURCES
    "${THEMIS_ROOT_DIR}/src/llama_cpp/tests/test_llama_cpp_*.cpp"
)

foreach(_src IN LISTS LLAMA_CPP_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_llama_cpp_${_stem}_focused")
    set(_ctest "${_stem}_llamacpp_FocusedTests")
    set(_extra_sources)

    if(TARGET ${_target})
        continue()
    endif()

    # Include llama_cpp_plugin implementation and registrar
    list(APPEND _extra_sources
        ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin.cpp
        ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_registrar.cpp
        ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin_validation_gates.cpp
    )

    # RAG assembler provides context assembly used by LlamaCppPlugin::generateRAG()
    if(EXISTS "${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp
        )
    endif()

    add_executable(${_target}
        "${_src}"
        ${_extra_sources}
        ${CMAKE_CURRENT_LIST_DIR}/llama_cpp_focused_test_main.cpp
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )

    # Link GTest and core dependencies
    set(_gmock_link "")
    if(TARGET GTest::gmock)
        set(_gmock_link GTest::gmock)
    elseif(TARGET gmock::gmock)
        set(_gmock_link gmock::gmock)
    endif()

    target_compile_definitions(${_target} PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_LLAMA_CPP_STUB_MODE
    )
    target_link_libraries(${_target} PRIVATE
        GTest::gtest
        ${_gmock_link}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )

    themis_register_module_focused_test(
        MODULE llama_cpp
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS llama_cpp
    )
endforeach()

# Wave D: stress tests in tests/llama_cpp/ (separate from src/llama_cpp/tests/).
# These are self-contained (no plugin sources needed) — they use in-process stubs.
file(GLOB LLAMA_CPP_TESTS_DIR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS LLAMA_CPP_TESTS_DIR_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_llama_cpp_tests_${_stem}_focused")
    set(_ctest "${_stem}_llamacpp_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    set(_extra_sources)
    if(_stem STREQUAL "test_runtime_contract")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_plugin.cpp
            ${THEMIS_ROOT_DIR}/src/llm/rag_helpers.cpp
            ${THEMIS_ROOT_DIR}/src/rag/rag_context_assembler.cpp
        )
        if(TARGET themis_llm)
            list(APPEND _extra_sources
                ${THEMIS_ROOT_DIR}/src/llama_cpp/llama_cpp_registrar.cpp
            )
        endif()
    endif()

    add_executable(${_target} "${_src}" ${_extra_sources})
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        spdlog::spdlog
        Threads::Threads
    )
    if(NOT _stem STREQUAL "test_runtime_contract")
        target_link_libraries(${_target} PRIVATE themis_core)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(_stem STREQUAL "test_runtime_contract" AND TARGET themis_llm)
        target_link_libraries(${_target} PRIVATE themis_llm)
    endif()

    set(_tier stress)
    set(_labels "llama_cpp;wave_d;stress;not_release_critical")
    if(_stem STREQUAL "test_runtime_contract")
        set(_tier unit)
        set(_labels "llama_cpp;release_critical;backend_contract")
    endif()

    themis_register_module_focused_test(
        MODULE llama_cpp
        NAME   ${_ctest}
        TARGET ${_target}
        TIER   ${_tier}
        TIMEOUT 120
        LABELS  ${_labels}
    )
endforeach()
