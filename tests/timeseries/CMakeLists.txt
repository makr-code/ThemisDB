# Timeseries focused module tests (flat hierarchy under tests/timeseries)

file(GLOB TIMESERIES_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS TIMESERIES_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_timeseries_${_stem}_focused")
    set(_ctest "${_stem}_TimeseriesFocusedTests")

    add_executable(${_target} "${_src}")
    if(_stem STREQUAL "test_continuous_agg_materialization")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/timeseries/continuous_agg.cpp
            ${THEMIS_ROOT_DIR}/src/timeseries/tsstore.cpp
        )
    endif()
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
        MODULE timeseries
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
    )
endforeach()
