# cdc module tests

file(GLOB CDC_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS CDC_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_cdc_${_stem}_focused")
    set(_ctest "${_stem}_cdc_FocusedTests")

    if(TARGET ${_target})
        continue()
    endif()

    set(_cdc_case_target "")
    if(MSVC AND (_stem STREQUAL "test_cdc_consumer_group" OR
                 _stem STREQUAL "test_cdc_ws_handler" OR
                 _stem STREQUAL "test_cdc_materialized_view" OR
                 _stem STREQUAL "test_cdc_kafka_producer"))
        set(_cdc_case_target "${_target}_cases")
        add_library(${_cdc_case_target} STATIC "${_src}")
        target_include_directories(${_cdc_case_target} PRIVATE
            ${THEMIS_ROOT_DIR}/include
            ${THEMIS_ROOT_DIR}/src
        )
        target_link_libraries(${_cdc_case_target} PRIVATE
            GTest::gtest
            nlohmann_json::nlohmann_json
            RocksDB::rocksdb
        )
        target_compile_definitions(${_cdc_case_target} PRIVATE THEMIS_TEST_BUILD=1)
        target_compile_options(${_cdc_case_target} PRIVATE /Gy-)

        add_executable(${_target} ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp)
        target_link_libraries(${_target} PRIVATE ${_cdc_case_target})
    else()
        add_executable(${_target} "${_src}")
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_cdc_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_cdc_outbox")
        list(REMOVE_ITEM _cdc_test_libs ${TEST_GMOCK_LIB})
    elseif(_stem STREQUAL "test_cdc_dead_letter_queue")
        list(REMOVE_ITEM _cdc_test_libs GTest::gtest_main)
    elseif(_stem STREQUAL "test_cdc_changefeed_replay_gates" OR
           _stem STREQUAL "test_cdc_cross_collection_stream")
        set(_cdc_test_libs GTest::gtest GTest::gtest_main)
    endif()
    if(_cdc_case_target)
        list(REMOVE_ITEM _cdc_test_libs GTest::gtest_main)
    endif()
    target_link_libraries(${_target} PRIVATE
        ${_cdc_test_libs}
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_cdc_changefeed_replay_gates")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/changefeed.cpp
        )
        target_link_libraries(${_target} PRIVATE
            nlohmann_json::nlohmann_json
            RocksDB::rocksdb
        )
        if(MSVC)
            # Keep the private test TU's GoogleTest static registrations alive
            # while this target compiles Changefeed itself for fault injection.
            target_compile_options(${_target} PRIVATE /Gy-)
            target_link_options(${_target} PRIVATE /OPT:NOREF)
        endif()
    elseif(_stem STREQUAL "test_cdc_outbox" OR
           _stem STREQUAL "test_cdc_consumer_group" OR
           _stem STREQUAL "test_cdc_kafka_producer")
        target_link_libraries(${_target} PRIVATE themis_storage)
    elseif(_stem STREQUAL "test_cdc_transport_degradation")
        target_link_libraries(${_target} PRIVATE themis_storage)
    elseif(_stem STREQUAL "test_cdc_changefeed_buffer" OR
           _stem STREQUAL "test_cdc_dead_letter_queue")
        target_link_libraries(${_target} PRIVATE themis_storage)
    else()
        target_link_libraries(${_target} PRIVATE themis_core)
    endif()
    if(MSVC AND (_stem STREQUAL "test_cdc_cross_collection_stream" OR
                 _stem STREQUAL "test_cdc_materialized_view"))
        target_compile_options(${_target} PRIVATE /Gy-)
        target_link_options(${_target} PRIVATE /OPT:NOREF)
    endif()
    if(_cdc_case_target)
        target_link_options(${_target} PRIVATE
            /OPT:NOREF
            "/WHOLEARCHIVE:$<TARGET_FILE:${_cdc_case_target}>")
    elseif(MSVC AND _stem STREQUAL "test_cdc_dead_letter_queue")
        target_compile_options(${_target} PRIVATE /Gy-)
        target_link_options(${_target} PRIVATE /OPT:NOREF)
    endif()
    if(_stem STREQUAL "test_cdc_changefeed_core" OR
       _stem STREQUAL "test_cdc_admin" OR
       _stem STREQUAL "test_cdc_retention" OR
       _stem STREQUAL "test_cdc_changefeed_sequence_counter" OR
       _stem STREQUAL "test_cdc_consumer_group" OR
       _stem STREQUAL "test_cdc_kafka_producer" OR
       _stem STREQUAL "test_cdc_ws_handler" OR
       _stem STREQUAL "test_cdc_pause_control" OR
       _stem STREQUAL "test_cdc_backpressure_signal" OR
       _stem STREQUAL "test_cdc_fan_in" OR
       _stem STREQUAL "test_cdc_event_schema" OR
       _stem STREQUAL "test_cdc_delivery_guarantee_config")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    endif()
    if(_stem STREQUAL "test_cdc_changefeed_core" OR
       _stem STREQUAL "test_cdc_admin" OR
       _stem STREQUAL "test_cdc_retention" OR
       _stem STREQUAL "test_cdc_changefeed_sequence_counter" OR
       _stem STREQUAL "test_cdc_consumer_group" OR
       _stem STREQUAL "test_cdc_kafka_producer" OR
       _stem STREQUAL "test_cdc_ws_handler" OR
       _stem STREQUAL "test_cdc_pause_control" OR
       _stem STREQUAL "test_cdc_fan_in")
        target_link_libraries(${_target} PRIVATE RocksDB::rocksdb)
    endif()

    if((_stem STREQUAL "test_cdc_admin" OR
        _stem STREQUAL "test_cdc_retention") AND
       NOT THEMIS_ENABLE_HTTP_SERVER)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/cdc_admin.cpp
        )
    elseif(_stem STREQUAL "test_cdc_consumer_group" AND
           NOT THEMIS_ENABLE_HTTP_SERVER)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/consumer_group.cpp
        )
    elseif(_stem STREQUAL "test_cdc_ws_handler" AND
           NOT THEMIS_ENABLE_HTTP_SERVER)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/cdc_ws_handler.cpp
            ${THEMIS_ROOT_DIR}/src/cdc/ws_transport.cpp
            ${THEMIS_ROOT_DIR}/src/cdc/consumer_group.cpp
        )
    endif()

    if(_stem STREQUAL "test_cdc_kafka_producer" AND THEMIS_ENABLE_KAFKA)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/kafka_cdc_producer.cpp
        )
        if(TARGET RdKafka::rdkafka++)
            target_link_libraries(${_target} PRIVATE
                RdKafka::rdkafka
                RdKafka::rdkafka++
            )
            target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_KAFKA=1)
        endif()
    endif()
    if(_stem STREQUAL "test_cdc_transport_degradation" AND
       THEMIS_ENABLE_WEBSOCKET)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/ws_transport.cpp
        )
        target_compile_definitions(${_target} PRIVATE
            THEMIS_ENABLE_WEBSOCKET=1)
    endif()

    if(_stem STREQUAL "test_cdc_changefeed_sequence_counter" AND WIN32)
        themis_sync_runtime_dlls_for_target(${_target})
    endif()

    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    set(_cdc_test_timeout 120)
    if(_stem STREQUAL "test_cdc_consumer_group")
        set(_cdc_test_timeout 240)
    elseif(_stem STREQUAL "test_cdc_outbox")
        set(_cdc_test_timeout 240)
    endif()
    themis_register_module_focused_test(
        MODULE cdc
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT ${_cdc_test_timeout}
        LABELS cdc
    )
    if(_stem STREQUAL "test_cdc_outbox" OR
       _stem STREQUAL "test_cdc_materialized_view")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "completed successfully but registered no test cases"
        )
    elseif(_stem STREQUAL "test_cdc_kafka_producer")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "completed successfully but registered no test cases|0 tests from 0 test suites ran|does NOT link in any test case"
        )
    endif()
endforeach()

set(_tenant_buffer_test
    "${THEMIS_ROOT_DIR}/tests/tenant/test_tenant_buffer_manager.cpp")
if(EXISTS "${_tenant_buffer_test}")
    set(_tenant_buffer_target module_cdc_test_tenant_buffer_manager_focused)
    add_executable(${_tenant_buffer_target} "${_tenant_buffer_test}")
    target_include_directories(${_tenant_buffer_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_tenant_buffer_target} PRIVATE
        GTest::gtest
        themis_storage
        nlohmann_json::nlohmann_json
        RocksDB::rocksdb
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_tenant_buffer_target} PRIVATE
        THEMIS_TEST_BUILD=1
    )
    themis_register_module_focused_test(
        MODULE cdc
        NAME test_tenant_buffer_manager_cdc_FocusedTests
        TARGET ${_tenant_buffer_target}
        TIER unit
        TIMEOUT 120
        LABELS cdc tenant buffer multi-tenant isolation
    )
endif()