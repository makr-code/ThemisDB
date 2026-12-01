# themis module tests

add_library(themis_test_module_security_fixture SHARED
    themis_module_security_fixture.cpp
)
set_target_properties(themis_test_module_security_fixture PROPERTIES
    OUTPUT_NAME themis_test_module_security_fixture
    PREFIX "lib"
)

file(GLOB THEMIS_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS THEMIS_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_themis_${_stem}_focused")
    set(_ctest "${_stem}_themis_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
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
        MODULE themis
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS themis
    )
endforeach()

if(TARGET module_themis_test_themis_integration_focused)
    add_dependencies(module_themis_test_themis_integration_focused
        themis_test_module_security_fixture
    )
    target_compile_definitions(module_themis_test_themis_integration_focused PRIVATE
        THEMIS_TEST_MODULE_FIXTURE_PATH="$<TARGET_FILE:themis_test_module_security_fixture>"
    )
endif()