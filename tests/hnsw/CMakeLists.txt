# hnsw module tests

file(GLOB HNSW_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS HNSW_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_hnsw_${_stem}_focused")
    set(_ctest "${_stem}_hnsw_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(MSVC)
        target_link_options(${_target} PRIVATE /OPT:NOREF)
        target_compile_options(${_target} PRIVATE /Gy- /Zc:inline-)
    endif()
    if(WIN32)
        target_sources(${_target} PRIVATE
            "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"
        )
        set(_hnsw_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _hnsw_test_libs GTest::gtest_main)
        if(TARGET GTest::gmock)
            list(REMOVE_ITEM _hnsw_test_libs GTest::gmock)
        endif()
        if(TARGET GTest::gtest)
            list(APPEND _hnsw_test_libs GTest::gtest)
        endif()
    else()
        set(_hnsw_test_libs ${TEST_LIBS})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${_hnsw_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE hnsw
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS hnsw
    )
endforeach()