# backup module tests

file(GLOB BACKUP_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS BACKUP_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_backup_${_stem}_focused")
    set(_ctest "${_stem}_backup_FocusedTests")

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
        MODULE backup
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS backup
    )
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../storage/test_backup_option_failure.cpp"
   AND NOT TARGET module_backup_test_backup_option_failure_focused)
    add_executable(module_backup_test_backup_option_failure_focused
        "${CMAKE_CURRENT_SOURCE_DIR}/../storage/test_backup_option_failure.cpp"
        "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp"
    )
    target_include_directories(module_backup_test_backup_option_failure_focused PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_backup_test_libs ${TEST_LIBS})
    list(REMOVE_ITEM _backup_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    target_link_libraries(module_backup_test_backup_option_failure_focused PRIVATE
        ${_backup_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(module_backup_test_backup_option_failure_focused PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE backup
        NAME test_backup_option_failure_backup_FocusedTests
        TARGET module_backup_test_backup_option_failure_focused
        TIER unit
        TIMEOUT 120
        LABELS backup
    )
endif()