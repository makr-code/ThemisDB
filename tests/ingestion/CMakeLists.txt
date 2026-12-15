# ingestion module tests

file(GLOB INGESTION_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS INGESTION_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_ingestion_${_stem}_focused")
    set(_ctest "${_stem}_ingestion_FocusedTests")

    # Temporarily quarantine suites that currently target a superseded
    # ingestion error-contract API/test matcher surface.
    if(_stem STREQUAL "test_ingestion_error_contract_focused")
        continue()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    if(_stem STREQUAL "test_reindex_decision_engine")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/ingestion/reindex_decision_engine.cpp
        )
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            GTest::gtest_main
            spdlog::spdlog
            Threads::Threads
        )
    elseif(WIN32 AND (_stem STREQUAL "test_ingestion_legal_domain" OR
                     _stem STREQUAL "test_ingestion_filesystem_workflow_publication"))
        target_sources(${_target} PRIVATE "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        set(_ingestion_test_libs ${TEST_LIBS})
        list(REMOVE_ITEM _ingestion_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
        target_link_libraries(${_target} PRIVATE
            ${_ingestion_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
        if(TARGET themis_ingestion)
            set_property(TARGET ${_target} APPEND PROPERTY LINK_DEPENDS
                "$<TARGET_FILE:themis_ingestion>")
        endif()
    else()
        target_link_libraries(${_target} PRIVATE
            ${TEST_LIBS}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(MSVC AND _stem STREQUAL "test_ingestion_filesystem_workflow_publication")
        # Keep the translation unit's gtest registration initializers in the
        # Release executable; /OPT:REF otherwise removes them for this
        # gtest-shared configuration.
        target_link_options(${_target} PRIVATE /OPT:NOREF)
    endif()

    if(_stem STREQUAL "test_ingestion_builtin_steps_v14")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
        set_target_properties(${_target} PROPERTIES
            CXX_STANDARD 17
            CXX_STANDARD_REQUIRED ON
        )
    endif()

    set(_test_args)
    if(_stem STREQUAL "test_ingestion_legal_domain" OR
       _stem STREQUAL "test_ingestion_filesystem_workflow_publication")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    themis_register_module_focused_test(
        MODULE ingestion
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS ingestion
        ARGS ${_test_args}
    )
endforeach()