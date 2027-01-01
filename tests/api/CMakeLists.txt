# API module tests

file(GLOB API_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS API_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_api_${_stem}_focused")
    set(_ctest "${_stem}_api_FocusedTests")
    set(_labels api)

    if(_stem STREQUAL "test_api_grpc_search_cancellation" OR
       _stem STREQUAL "test_api_grpc_batch_transaction")
        if(NOT THEMIS_ENABLE_GRPC OR
           NOT TARGET gRPC::grpc++ OR
           (NOT TARGET themis_api_proto AND NOT TARGET themis_network))
            message(STATUS "Skipping ${_stem}: gRPC/protobuf targets unavailable")
            continue()
        endif()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    set(_api_test_libs ${TEST_LIBS})
    if(_stem STREQUAL "test_api_grpc_batch_transaction" OR
       _stem STREQUAL "test_api_grpc_search_cancellation" OR
       _stem STREQUAL "test_api_grpc_server")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
            ${THEMIS_ROOT_DIR}/src/api/graphql.cpp
            ${THEMIS_ROOT_DIR}/src/api/graphql_aql_resolver.cpp
        )
        list(REMOVE_ITEM _api_test_libs GTest::gtest_main)
        if(TEST_GMOCK_LIB)
            list(REMOVE_ITEM _api_test_libs ${TEST_GMOCK_LIB})
        endif()
    elseif(WIN32 AND _stem STREQUAL "test_api_version")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        list(REMOVE_ITEM _api_test_libs GTest::gtest_main)
        if(TEST_GMOCK_LIB)
            list(REMOVE_ITEM _api_test_libs ${TEST_GMOCK_LIB})
        endif()
    endif()
    if(_stem STREQUAL "test_api_grpc_search_cancellation" OR
       _stem STREQUAL "test_api_grpc_batch_transaction")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/api/themisdb_grpc_service.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
        target_link_libraries(${_target} PRIVATE gRPC::grpc++)
        if(TARGET themis_api_proto)
            target_link_libraries(${_target} PRIVATE themis_api_proto)
            add_dependencies(${_target} themis_api_proto)
        else()
            target_link_libraries(${_target} PRIVATE themis_network)
            add_dependencies(${_target} themis_network)
        endif()
        target_include_directories(${_target} PRIVATE
            ${CMAKE_BINARY_DIR}/proto_generated
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_GRPC)
    endif()
    if(_stem STREQUAL "test_api_grpc_server")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/api/grpc_server.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
    elseif(_stem STREQUAL "test_api_degraded_mode" OR _stem STREQUAL "test_api_phase4_concurrency")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/api/api_transport_policy.cpp
        )
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_aql_windows_focus FALSE)
    if(WIN32 AND _stem STREQUAL "test_api_aql_fulltext_deadline" AND
       TARGET themis_network AND TARGET themis_query AND TARGET themis_graph AND
       TARGET themis_timeseries)
        set(_aql_windows_focus TRUE)
        # Keep one GTest registry and consume production-owned handler sources
        # through their canonical modular targets.
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        target_include_directories(${_target} PRIVATE
            ${CMAKE_BINARY_DIR}/proto_generated
            ${THEMIS_GENERATED_INCLUDE_DIR}
        )
        target_compile_definitions(${_target} PRIVATE ${THEMIS_GLOBAL_COMPILE_DEFINITIONS})
        target_link_libraries(${_target} PRIVATE
            GTest::gtest
            themis_network
            themis_query
            themis_graph
            themis_timeseries
            spdlog::spdlog
            Threads::Threads
        )
    else()
        target_link_libraries(${_target} PRIVATE
            ${_api_test_libs}
            themis_core
            spdlog::spdlog
            Threads::Threads
        )
    endif()
    if(_stem STREQUAL "test_api_key_authenticator")
        target_link_libraries(${_target} PRIVATE
            OpenSSL::SSL
            OpenSSL::Crypto
        )
    endif()
    if(_stem STREQUAL "test_api_grpc_server" AND TARGET gRPC::grpc++)
        target_link_libraries(${_target} PRIVATE gRPC::grpc++)
        if(TARGET gRPC::grpc++_reflection)
            target_link_libraries(${_target} PRIVATE gRPC::grpc++_reflection)
        else()
            message(WARNING "gRPC reflection target (gRPC::grpc++_reflection) not found; building test_api_grpc_server without reflection")
        endif()
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_GRPC)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_api_contracts" OR
       _stem STREQUAL "test_api_llm_grpc_focused" OR
       _stem STREQUAL "test_api_grpc_server")
        list(APPEND _labels wave_b wave_b_boundary_api_transport)
    endif()

    set(_test_args)
    if(_aql_windows_focus)
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    if(_stem STREQUAL "test_api_grpc_batch_transaction" OR
       _stem STREQUAL "test_api_grpc_search_cancellation" OR
       _stem STREQUAL "test_api_version" OR
       _stem STREQUAL "test_api_grpc_server")
        list(APPEND _test_args --gtest_fail_if_no_test_linked)
    endif()
    themis_register_module_focused_test(
        MODULE api
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS ${_labels}
        ARGS ${_test_args}
    )
    if(_stem STREQUAL "test_api_grpc_batch_transaction")
        themis_register_module_focused_test(
            MODULE api
            NAME TransactionReadFailureGrpc
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS api grpc transaction read-failure typed-errors
            ARGS --gtest_filter=GrpcBatchTransactionTest.TransactionalReadsDistinguishAbsenceAndPreserveTypedErrors:GrpcBatchTransactionTest.VersionReadFailuresPreserveGrpcStatusAndRollbackExternalTransactions
        )
    endif()
    if(_stem STREQUAL "test_api_grpc_server")
        add_test(NAME GrpcApiServerTests COMMAND $<TARGET_FILE:${_target}>)
        set_tests_properties(GrpcApiServerTests PROPERTIES
            LABELS "api;grpc;server;lifecycle;unit"
            TIMEOUT 60
        )
    endif()
    if(_stem STREQUAL "test_api_grpc_search_cancellation" AND
       TARGET themis_server AND Python3_Interpreter_FOUND)
        add_dependencies(${_target} themis_server)
        if(THEMIS_ENABLE_HNSW AND hnswlib_FOUND AND NOT THEMIS_ENABLE_GPU)
            set(_themis_process_ann_backend hnsw)
        else()
            set(_themis_process_ann_backend brute-force)
        endif()
        add_test(
            NAME grpc_main_server_query_process_e2e
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test_grpc_query_process_e2e.py"
                --binary "$<TARGET_FILE:themis_server>"
                --client "$<TARGET_FILE:${_target}>"
                --scratch-root "${CMAKE_BINARY_DIR}/grpc-query-process-e2e"
                --ann-backend "${_themis_process_ann_backend}"
        )
        set_tests_properties(grpc_main_server_query_process_e2e PROPERTIES
            LABELS "api;grpc;server;process;e2e"
            RUN_SERIAL TRUE
            TIMEOUT 240
        )
    endif()
    if(_aql_windows_focus)
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "registered no test cases")
    endif()
endforeach()

if(THEMIS_ENABLE_GRPC AND TARGET themis_server AND Python3_Interpreter_FOUND)
    add_test(
        NAME grpc_main_server_startup_failure_e2e
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_grpc_startup_failure_process_e2e.py"
            --binary "$<TARGET_FILE:themis_server>"
            --scratch-root "${CMAKE_BINARY_DIR}/grpc-startup-failure-process-e2e"
    )
    set_tests_properties(grpc_main_server_startup_failure_e2e PROPERTIES
        LABELS "api;grpc;server;process;e2e;startup"
        RUN_SERIAL TRUE
        TIMEOUT 240
    )
endif()