# base module tests

add_executable(module_base_benchmark_directory_cleanup_focused
    "${CMAKE_CURRENT_SOURCE_DIR}/benchmark_directory_cleanup_test.cpp")
target_link_libraries(module_base_benchmark_directory_cleanup_focused PRIVATE
    GTest::gtest GTest::gtest_main)
themis_register_module_focused_test(
    MODULE base
    NAME benchmark_directory_cleanup_base_FocusedTests
    TARGET module_base_benchmark_directory_cleanup_focused
    TIER unit
    TIMEOUT 120
    LABELS base
)

# Wave D: Soak test — registered separately with extended timeout and soak label
# so it is excluded from the standard test run but accessible via `ctest -L soak`.
set(_soak_src    "${CMAKE_CURRENT_SOURCE_DIR}/test_base_soak.cpp")
set(_soak_target "module_base_test_base_soak_focused")
set(_soak_ctest  "test_base_soak_base_FocusedTests")

add_executable(${_soak_target} "${_soak_src}")
target_include_directories(${_soak_target} PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
target_link_libraries(${_soak_target} PRIVATE
    ${TEST_LIBS}
    themis_core
    spdlog::spdlog
    Threads::Threads
)
target_compile_definitions(${_soak_target} PRIVATE THEMIS_TEST_BUILD=1)

themis_register_module_focused_test(
    MODULE base
    NAME ${_soak_ctest}
    TARGET ${_soak_target}
    TIER soak
    TIMEOUT 7200
    LABELS "base;soak"
)

file(GLOB BASE_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS BASE_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_base_${_stem}_focused")
    set(_ctest "${_stem}_base_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(WIN32)
        target_sources(${_target} PRIVATE
            "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"
        )
        set(_base_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _base_test_libs GTest::gtest_main)
        if(TARGET GTest::gmock)
            list(REMOVE_ITEM _base_test_libs GTest::gmock)
        endif()
        if(TARGET GTest::gtest)
            list(APPEND _base_test_libs GTest::gtest)
        endif()
    else()
        set(_base_test_libs ${TEST_LIBS})
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${_base_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE base
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS base
    )
endforeach()