# Auto-generated module tests for prefix 'whisper'

file(GLOB WHISPER_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_whisper_*.cpp"
)

foreach(_src IN LISTS WHISPER_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_whisper_${_stem}_focused")
    set(_ctest "${_stem}_whisper_FocusedTests")
    set(_extra_sources)

    if(TARGET ${_target})
        continue()
    endif()

    if(_stem STREQUAL "test_whisper_stub_transcribe_bridge")
        list(APPEND _extra_sources
            ${THEMIS_ROOT_DIR}/src/whisper/whisper_plugin.cpp
            ${THEMIS_ROOT_DIR}/src/whisper/whisper_config.cpp
            ${THEMIS_ROOT_DIR}/src/whisper/audio_chunk_reader.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
    endif()

    add_executable(${_target}
        "${_src}"
        ${_extra_sources}
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_whisper_stub_transcribe_bridge")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE whisper
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS whisper
    )
    if(_stem STREQUAL "test_whisper_stub_transcribe_bridge")
        add_test(NAME WhisperStubTranscribeBridgeTests
            COMMAND $<TARGET_FILE:${_target}>
        )
        set_tests_properties(WhisperStubTranscribeBridgeTests PROPERTIES
            LABELS "whisper;stub-bridge;WST"
            TIMEOUT 30
        )
    endif()
endforeach()

set(_whisper_focused_sources
    ${THEMIS_ROOT_DIR}/src/whisper/whisper_config.cpp
    ${THEMIS_ROOT_DIR}/src/whisper/audio_chunk_reader.cpp
    ${THEMIS_ROOT_DIR}/src/whisper/whisper_transcriber.cpp
    ${THEMIS_ROOT_DIR}/src/whisper/whisper_plugin.cpp
)

foreach(_test_name IN ITEMS test_whisper_plugin test_whisper_plugin_registrar)
    set(_target "module_whisper_${_test_name}_focused")
    set(_ctest "${_test_name}_whisper_FocusedTests")
    if(TARGET ${_target})
        continue()
    endif()

    set(_registrar_sources)
    if(_test_name STREQUAL "test_whisper_plugin_registrar")
        list(APPEND _registrar_sources
            ${THEMIS_ROOT_DIR}/src/whisper/whisper_plugin_registrar.cpp)
    endif()

    add_executable(${_target}
        "${THEMIS_ROOT_DIR}/src/whisper/tests/${_test_name}.cpp"
        ${_whisper_focused_sources}
        ${_registrar_sources}
    )
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${THEMIS_ROOT_DIR}/tests
    )
    target_link_libraries(${_target} PRIVATE
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json
        Threads::Threads
    )
    if(_test_name STREQUAL "test_whisper_plugin_registrar")
        target_link_libraries(${_target} PRIVATE themis_base spdlog::spdlog)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    themis_whisper_test_stub_mode(${_target})

    themis_register_module_focused_test(
        MODULE whisper
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS "whisper;release_critical"
    )
endforeach()