# config module tests

file(GLOB CONFIG_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS CONFIG_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_config_${_stem}_focused")
    set(_ctest "${_stem}_config_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_config_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_config_coverage" OR _stem STREQUAL "test_config_path_resolver")
        # These tests do not use Google Mock. Its Windows DLL also exports
        # Google Test symbols, creating a separate test registry from gtest_main.
        list(REMOVE_ITEM _config_test_libs GTest::gmock)
    endif()
    target_link_libraries(${_target} PRIVATE
        ${_config_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE config
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS config
    )
endforeach()