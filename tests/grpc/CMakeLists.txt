# grpc module tests

file(GLOB GRPC_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS GRPC_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_grpc_${_stem}_focused")
    set(_ctest "${_stem}_grpc_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_grpc_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_grpc_server_config_qw42")
        list(REMOVE_ITEM _grpc_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    endif()
    target_link_libraries(${_target} PRIVATE
        ${_grpc_test_libs}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_grpc_server_config_qw42" AND
       TARGET gRPC::grpc++)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/api/grpc_server.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
        target_link_libraries(${_target} PRIVATE gRPC::grpc++)
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_GRPC)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    themis_register_module_focused_test(
        MODULE grpc
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS grpc
        ARGS --gtest_fail_if_no_test_linked
    )
endforeach()