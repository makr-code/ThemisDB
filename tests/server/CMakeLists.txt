# Server module tests

add_test(
    NAME mcp_feature_default_off
    COMMAND ${CMAKE_COMMAND} -DEXPECT_MCP=OFF
        -P "${THEMIS_ROOT_DIR}/tests/cmake/test_mcp_feature_default.cmake"
)
add_test(
    NAME mcp_feature_explicit_on
    COMMAND ${CMAKE_COMMAND} -DTHEMIS_ENABLE_MCP=ON -DEXPECT_MCP=ON
        -P "${THEMIS_ROOT_DIR}/tests/cmake/test_mcp_feature_default.cmake"
)
add_test(
    NAME mcp_feature_explicit_off
    COMMAND ${CMAKE_COMMAND} -DTHEMIS_ENABLE_MCP=OFF -DEXPECT_MCP=OFF
        -P "${THEMIS_ROOT_DIR}/tests/cmake/test_mcp_feature_default.cmake"
)
set_tests_properties(
    mcp_feature_default_off mcp_feature_explicit_on mcp_feature_explicit_off
    PROPERTIES LABELS "module:server;server;mcp"
)

find_package(benchmark QUIET CONFIG)

set(_server_benchmark_target "")
if(TARGET benchmark::benchmark)
    set(_server_benchmark_target benchmark::benchmark)
elseif(TARGET benchmark)
    set(_server_benchmark_target benchmark)
endif()

file(GLOB SERVER_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

# Isolated core-gRPC service regression target. The generated contract and the
# actual service TU are intentionally test-local: no production target receives
# themis_core.grpc.pb.h merely because this focused test is configured.
if(THEMIS_ENABLE_GRPC)
    if(NOT TARGET protobuf::protoc OR NOT TARGET gRPC::grpc_cpp_plugin)
        message(FATAL_ERROR
            "GrpcCoreServiceTests requires protobuf::protoc and "
            "gRPC::grpc_cpp_plugin when THEMIS_ENABLE_GRPC=ON")
    endif()

    set(_grpc_core_test_proto
        "${THEMIS_ROOT_DIR}/proto/themis_core.proto")
    set(_grpc_core_test_gen_dir
        "${CMAKE_CURRENT_BINARY_DIR}/grpc_core_proto")
    file(MAKE_DIRECTORY "${_grpc_core_test_gen_dir}")

    set(_grpc_core_test_proto_sources
        "${_grpc_core_test_gen_dir}/themis_core.pb.cc"
        "${_grpc_core_test_gen_dir}/themis_core.grpc.pb.cc"
    )
    set(_grpc_core_test_proto_headers
        "${_grpc_core_test_gen_dir}/themis_core.pb.h"
        "${_grpc_core_test_gen_dir}/themis_core.grpc.pb.h"
    )
    add_custom_command(
        OUTPUT ${_grpc_core_test_proto_sources} ${_grpc_core_test_proto_headers}
        COMMAND $<TARGET_FILE:protobuf::protoc>
        ARGS
            --cpp_out "${_grpc_core_test_gen_dir}"
            --grpc_out "${_grpc_core_test_gen_dir}"
            --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
            -I "${THEMIS_ROOT_DIR}/proto"
            "${_grpc_core_test_proto}"
        DEPENDS
            "${_grpc_core_test_proto}"
            protobuf::protoc
            gRPC::grpc_cpp_plugin
        COMMENT "Generating isolated themis_core gRPC sources for GrpcCoreServiceTests"
        VERBATIM
    )

    add_library(grpc_core_service_test_proto STATIC
        ${_grpc_core_test_proto_sources}
        ${_grpc_core_test_proto_headers}
    )
    target_include_directories(grpc_core_service_test_proto PUBLIC
        "${_grpc_core_test_gen_dir}")
    target_link_libraries(grpc_core_service_test_proto PUBLIC
        gRPC::grpc++ protobuf::libprotobuf)
    if(MSVC)
        target_compile_options(grpc_core_service_test_proto PRIVATE
            /wd4996 /wd4018 /wd4244 /wd4267)
    else()
        target_compile_options(grpc_core_service_test_proto PRIVATE
            -Wno-unused-parameter
            -Wno-deprecated-declarations
            -Wno-conversion)
    endif()

    add_executable(module_server_test_grpc_core_service_focused
        test_grpc_core_service.cpp
        "${THEMIS_ROOT_DIR}/src/server/themis_core_grpc_service.cpp"
    )
    set_target_properties(module_server_test_grpc_core_service_focused
        PROPERTIES UNITY_BUILD OFF)
    target_include_directories(module_server_test_grpc_core_service_focused PRIVATE
        "${THEMIS_ROOT_DIR}/include"
        "${THEMIS_ROOT_DIR}/src"
    )
    target_link_libraries(module_server_test_grpc_core_service_focused PRIVATE
        ${TEST_LIBS}
        grpc_core_service_test_proto
        themis_core
        Threads::Threads
    )
    target_compile_definitions(module_server_test_grpc_core_service_focused PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_CORE_GRPC_SERVICE_TEST=1
    )
    themis_register_module_focused_test(
        MODULE server
        NAME GrpcCoreServiceTests
        TARGET module_server_test_grpc_core_service_focused
        TIER integration
        TIMEOUT 120
        LABELS grpc wave9 transaction release_critical
    )
    message(STATUS
        "Adding isolated gRPC core service tests (GCS-01..GCS-33)")
else()
    message(STATUS
        "Skipping GrpcCoreServiceTests: THEMIS_ENABLE_GRPC=OFF")
endif()

find_package(benchmark QUIET CONFIG)
set(_server_benchmark_target "")
if(TARGET benchmark::benchmark)
    set(_server_benchmark_target benchmark::benchmark)
elseif(TARGET benchmark)
    set(_server_benchmark_target benchmark)
endif()

foreach(_src IN LISTS SERVER_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    if(_stem STREQUAL "test_grpc_core_service")
        continue()
    endif()
    set(_target "module_server_${_stem}_focused")
    set(_ctest "${_stem}_server_FocusedTests")
    if((_stem STREQUAL "test_rope_search_request_context" OR
        _stem STREQUAL "test_model_artifact_api_handler" OR
        _stem STREQUAL "test_aql_automl_inference" OR
        _stem STREQUAL "test_route_authorization_ingress" OR
        _stem STREQUAL "test_timeseries_request_context") AND
       NOT THEMIS_ENABLE_HTTP_SERVER)
        continue()
    endif()
    if(_stem STREQUAL "test_tensor_index_http_e2e" AND NOT THEMIS_ENABLE_HTTP_SERVER)
        continue()
    endif()
    file(READ "${_src}" _src_contents)
    string(FIND "${_src_contents}" "BENCHMARK(" _has_benchmark_macro)

    if(_has_benchmark_macro GREATER -1 AND NOT _server_benchmark_target)
        message(STATUS "Skipping ${_target}: no valid benchmark target is available")
        continue()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    if((_stem STREQUAL "test_mcp_graph_query" OR
        _stem STREQUAL "test_mcp_entity_read_endpoint" OR
        _stem STREQUAL "test_mcp_schema_diff_endpoint" OR
        _stem STREQUAL "test_mcp_schema_validation_endpoint" OR
        _stem STREQUAL "test_mcp_query_read_endpoint" OR
        _stem STREQUAL "test_mcp_vector_index_list_endpoint" OR
        _stem STREQUAL "test_mcp_kg_tools" OR
        _stem STREQUAL "test_mcp_http_approval" OR _stem STREQUAL "test_mcp_network")
       AND (NOT THEMIS_ENABLE_MCP OR NOT TARGET themis_network))
        message(STATUS "Skipping ${_target}: THEMIS_ENABLE_MCP or themis_network is unavailable")
        continue()
    endif()
    if((_stem STREQUAL "test_mcp_http_approval" OR _stem STREQUAL "test_mcp_network")
       AND NOT THEMIS_ENABLE_HTTP_SERVER)
        message(STATUS "Skipping ${_target}: THEMIS_ENABLE_HTTP_SERVER is unavailable")
        continue()
    endif()
    if(_stem STREQUAL "test_saga_audit_http" AND
       (NOT THEMIS_ENABLE_HTTP_SERVER OR NOT TARGET themis_network))
        message(STATUS "Skipping ${_target}: HTTP server support is unavailable")
        continue()
    endif()
    if(_stem STREQUAL "test_mcp_network" AND NOT THEMIS_ENABLE_WEBSOCKET)
        message(STATUS "Skipping ${_target}: THEMIS_ENABLE_WEBSOCKET is unavailable")
        continue()
    endif()
    if(_stem STREQUAL "test_cdc_websocket_network" AND
       (NOT THEMIS_ENABLE_WEBSOCKET OR NOT THEMIS_ENABLE_HTTP_SERVER))
        message(STATUS "Skipping ${_target}: HTTP WebSocket support is unavailable")
        continue()
    endif()
    if(_stem STREQUAL "test_excerpt_entity_repository" AND
       NOT TARGET themis_network AND NOT TARGET themis_server AND
       (THEMIS_BUILD_MODULAR OR NOT TARGET themis_core))
        message(STATUS "Skipping ${_target}: no trusted server target is available")
        continue()
    endif()
    if(_stem STREQUAL "test_excerpt_entity_repository" AND
       (NOT DEFINED THEMIS_ROCKSDB_TARGET OR
        "${THEMIS_ROCKSDB_TARGET}" STREQUAL ""))
        message(STATUS "Skipping ${_target}: no RocksDB backend is available")
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(_stem STREQUAL "test_api_gateway_enhancements")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/server/request_coalescing.cpp
            ${THEMIS_ROOT_DIR}/src/server/smart_routing.cpp
        )
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    set(_server_test_libs ${TEST_LIBS})
    if(WIN32 AND _stem STREQUAL "test_scoped_vector_writer_registry")
        target_sources(${_target} PRIVATE
            "${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp")
        list(REMOVE_ITEM _server_test_libs GTest::gtest_main)
        if(TARGET GTest::gtest)
            list(APPEND _server_test_libs GTest::gtest)
        endif()
    endif()
    # These tests do not use GMock; its Windows DLL can carry a separate GTest registry.
    if((_stem STREQUAL "test_api_integration"
        OR _stem STREQUAL "test_rag_collection_policy"
        OR _stem STREQUAL "test_saga_audit_http"
        OR _stem STREQUAL "test_content_fulltext_authorization"
        OR _stem STREQUAL "test_cdc_websocket_network"
        OR _stem STREQUAL "test_cdc_http_authorization_network"
        OR _stem STREQUAL "test_server_startup_unwind"
        OR _stem STREQUAL "test_excerpt_entity_repository"
        OR _stem STREQUAL "test_group_protected_read_authorization"
        OR _stem STREQUAL "test_lora_api_handler_focused"
        OR _stem STREQUAL "test_model_artifact_api_handler"
        OR _stem STREQUAL "test_server_listen_settings"
        OR _stem STREQUAL "test_excerpt_entity_repository"
        OR _stem MATCHES "^test_route_authorization_"
        OR _stem MATCHES "^test_mcp_")
       AND TEST_GMOCK_LIB)
        list(REMOVE_ITEM _server_test_libs ${TEST_GMOCK_LIB})
    endif()
    if(_stem STREQUAL "test_host_readiness")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp)
        list(REMOVE_ITEM _server_test_libs GTest::gtest_main ${TEST_GMOCK_LIB})
    endif()
    if(_stem STREQUAL "test_tensor_index_http_e2e" AND TEST_GMOCK_LIB)
        list(REMOVE_ITEM _server_test_libs ${TEST_GMOCK_LIB})
    endif()
    set(_server_production_test_lib themis_core)
    if(_stem STREQUAL "test_audit_startup_fail_closed" AND TARGET themis_network)
        set(_server_production_test_lib themis_network)
    elseif(_stem STREQUAL "test_saga_audit_http" AND TARGET themis_network)
        set(_server_production_test_lib themis_network)
    elseif(_stem STREQUAL "test_route_authorization_matrix" AND TARGET themis_security)
        # This matrix exercises real authentication, not the storage/query/server
        # composition. Keep its focused build independent of unrelated modules.
        set(_server_production_test_lib themis_security)
    elseif(_stem STREQUAL "test_excerpt_entity_repository" AND TARGET themis_network)
        set(_server_production_test_lib themis_network)
    elseif(_stem STREQUAL "test_excerpt_entity_repository" AND TARGET themis_server)
        set(_server_production_test_lib themis_server)
    elseif(_stem STREQUAL "test_cdc_kafka_host" AND TARGET themis_network)
        set(_server_production_test_lib themis_network)
    elseif(_stem STREQUAL "test_cdc_kafka_host" AND TARGET themis_server)
        set(_server_production_test_lib themis_server)
    elseif(_stem STREQUAL "test_server_startup_unwind" AND TARGET themis_network)
        set(_server_production_test_lib themis_network)
    elseif(_stem STREQUAL "test_server_startup_unwind" AND TARGET themis_server)
        set(_server_production_test_lib themis_server)
    elseif(_stem STREQUAL "test_excerpt_entity_repository" AND
           NOT THEMIS_BUILD_MODULAR AND TARGET themis_core)
        set(_server_production_test_lib themis_core)
    endif()
    target_link_libraries(${_target} PRIVATE
        ${_server_test_libs}
        ${_server_benchmark_target}
        ${_server_production_test_lib}
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_excerpt_entity_repository")
        target_link_libraries(${_target} PRIVATE themis_excerpt)
    endif()
    if(_stem STREQUAL "test_aql_automl_inference")
        if(TARGET themis_query)
            target_link_libraries(${_target} PRIVATE themis_query)
        endif()
        if(TARGET themis_analytics)
            target_link_libraries(${_target} PRIVATE themis_analytics)
        endif()
    endif()
    if((_stem STREQUAL "test_api_integration" OR
        _stem STREQUAL "test_model_artifact_api_handler") AND TARGET themis_analytics)
        target_link_libraries(${_target} PRIVATE themis_analytics)
    endif()
    if(_stem STREQUAL "test_api_integration" AND TARGET themis_tensor)
        target_link_libraries(${_target} PRIVATE themis_tensor)
    endif()
    if(_stem STREQUAL "test_tensor_index_http_e2e" AND TARGET themis_tensor)
        target_link_libraries(${_target} PRIVATE themis_tensor)
    endif()
    if(_stem STREQUAL "test_mcp_graph_query" OR
       _stem STREQUAL "test_mcp_entity_read_endpoint" OR
       _stem STREQUAL "test_mcp_schema_diff_endpoint" OR
       _stem STREQUAL "test_mcp_schema_validation_endpoint" OR
       _stem STREQUAL "test_mcp_query_read_endpoint" OR
       _stem STREQUAL "test_mcp_vector_index_list_endpoint" OR
       _stem STREQUAL "test_mcp_kg_tools" OR
       _stem STREQUAL "test_mcp_http_approval" OR _stem STREQUAL "test_mcp_network")
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_MCP=1)
        target_link_libraries(${_target} PRIVATE themis_network)
    endif()
    if(_stem STREQUAL "test_cdc_websocket_network")
        target_link_libraries(${_target} PRIVATE themis_network)
    endif()
    if(_stem STREQUAL "test_saga_audit_http")
        target_link_libraries(${_target} PRIVATE themis_network)
    endif()
    if(_stem STREQUAL "test_cdc_http_authorization_network")
        target_link_libraries(${_target} PRIVATE themis_network)
    endif()
    if(_stem STREQUAL "test_changefeed_callback_lifetime")
        target_link_libraries(${_target} PRIVATE themis_network)
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_WEBSOCKET=1)
    endif()
    if(_stem STREQUAL "test_api_gateway_enhancements")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    endif()
    if(_stem STREQUAL "test_api_gateway" AND TARGET themis_network)
        target_link_libraries(${_target} PRIVATE themis_network)
        target_sources(${_target} PRIVATE
            api_gateway_sharding_stub.cpp
            "${THEMIS_ROOT_DIR}/src/sharding/urn.cpp")
    endif()
    if(_stem STREQUAL "test_server_phase2_focused")
        if(_server_benchmark_target)
            target_link_libraries(${_target} PRIVATE ${_server_benchmark_target})
            target_compile_definitions(${_target} PRIVATE THEMIS_HAS_BENCHMARK=1)
        else()
            target_compile_definitions(${_target} PRIVATE THEMIS_HAS_BENCHMARK=0)
        endif()
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if(_stem STREQUAL "test_api_gateway_enhancements")
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_HTTP_SERVER=1)
    endif()

    if(_stem MATCHES "^test_route_authorization_(matrix|ingress)$")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 300
            LABELS release_critical server auth route_authorization
        )
    elseif(_stem STREQUAL "test_api_integration")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 180
            ARGS --gtest_filter=ApiIntegrationTest.IndexRebuild_*:IsolatedTransactionApiIntegrationTest.*:AuthenticatedApiIntegrationTest.ModelArtifactTrainingRunListingUsesAuthenticatedHttpIngress:AuthenticatedApiIntegrationTest.ModelArtifactPurgeUsesAuthenticatedHttpIngress:AuthenticatedTensorProjectionIntegrationTest.HttpTensorMutationSurvivesConcurrentProjectionRefresh:TensorIndexApiIntegrationTest.*:AuthenticatedTensorIndexApiIntegrationTest.*:ExcerptApiIntegrationTest.*:PlainExcerptApiIntegrationTest.*
            LABELS release_critical server transaction http_ingress rollback
        )
        themis_register_module_focused_test(
            MODULE server
            NAME test_api_integration_entity_write_concern_server_FocusedTests
            TARGET ${_target}
            TIER unit
            TIMEOUT 180
            ARGS --gtest_filter=ApiIntegrationTest.EntityWriteConcernOneSucceedsOverHttp:ApiIntegrationTest.EntityInvalidWriteConcernFailsOverHttpBeforeMutation:ApiIntegrationTest.EntityUnavailableReplicationConcernFailsOverHttpBeforeMutation:ApiIntegrationTest.EntityAllConcernWithDisabledCoordinatorFailsOverHttpBeforeMutation:ApiIntegrationTest.EntityAllConcernWaitsForEveryConfiguredAckOverHttp
            LABELS release_critical server http_ingress write_concern
        )
        themis_register_module_focused_test(
            MODULE server
            NAME test_api_integration_automl_lifecycle_server_FocusedTests
            TARGET ${_target}
            TIER unit
            TIMEOUT 240
            ARGS --gtest_filter=AuthenticatedApiIntegrationTest.ModelArtifactTrainingRunListingUsesAuthenticatedHttpIngress:AuthenticatedApiIntegrationTest.ModelArtifactPurgeUsesAuthenticatedHttpIngress
            LABELS automl_lifecycle server http_ingress model_artifact
        )
        themis_register_module_focused_test(
            MODULE server
            NAME test_api_integration_collection_query_semantics_server_FocusedTests
            TARGET ${_target}
            TIER integration
            TIMEOUT 180
            ARGS --gtest_filter=ApiIntegrationTest.QueryEndpoint_EqualityAndRangePreservedForAllReturns:ApiIntegrationTest.QueryEndpoint_RangeOnlyPreservedForAllReturns:ApiIntegrationTest.QueryEndpoint_OrderDirectionAndLimitForAllReturns
            LABELS server query optimizer range order http_ingress
        )
        themis_register_module_focused_test(
            MODULE server
            NAME test_api_integration_index_ddl_server_FocusedTests
            TARGET ${_target}
            TIER integration
            TIMEOUT 180
            ARGS --gtest_filter=ApiIntegrationTest.IndexCreate_ValidRequest_Returns200:ApiIntegrationTest.IndexCreateAndDrop_DispatchesExactSupportedTypes:ApiIntegrationTest.IndexCreateAndDropRejectUnknownTypesBeforeMutation:ApiIntegrationTest.IndexCreateRejectsLegacyFieldAliasAndTypeOptionsMismatch:ApiIntegrationTest.IndexCreateManagerFailureReturns503WithoutPublication:ApiIntegrationTest.IndexDropClosedStorageReturns503Not400
            LABELS server index ddl http_ingress
        )
    elseif(_stem STREQUAL "test_wave4a_server_hardening2")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS wave_a release_critical server hardening
        )
    elseif(_stem STREQUAL "test_wave7_server_llm_hardening")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS wave_a release_critical wave_a_flow_server_llm server llm hardening
        )
    elseif(_stem STREQUAL "test_server_phase5_hardening")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS server hardening phase5
        )
    elseif(_stem STREQUAL "test_server_phase1_hardening")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical server phase1
        )
    elseif(_stem STREQUAL "test_server_http3_stress_focused")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical server phase2 http3
        )
    elseif(_stem STREQUAL "test_server_gateway_resilience_focused")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical wave_a_flow_server_llm wave_a_flow_server_query_storage_transaction server phase2 gateway
        )
    elseif(_stem STREQUAL "test_server_openapi_drift_focused")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical server phase3 schema
        )
    elseif(_stem STREQUAL "test_server_compat_contract_focused")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical server phase3 compat
        )
    elseif(_stem STREQUAL "test_excerpt_entity_repository")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 180
            LABELS server excerpt transaction storage rocksdb
        )
    elseif(_stem STREQUAL "test_server_phase2_focused")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS release_critical server phase2 performance
        )
    elseif(_stem STREQUAL "test_server_startup_unwind")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 240
            LABELS server api startup lifecycle
        )
    elseif(_stem STREQUAL "test_mcp_network")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 600
            LABELS server api mcp
        )
    elseif(_stem STREQUAL "test_mcp_entity_read_endpoint")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 120
            LABELS wave_b release_critical server mcp entity
        )
    elseif(_stem STREQUAL "test_mcp_schema_diff_endpoint" OR
           _stem STREQUAL "test_mcp_schema_validation_endpoint")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 120
            LABELS wave_b release_critical server mcp metadata schema
        )
    elseif(_stem STREQUAL "test_mcp_query_read_endpoint")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 120
            LABELS wave_b release_critical server mcp query
        )
    elseif(_stem STREQUAL "test_mcp_vector_index_list_endpoint")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 120
            LABELS wave_b release_critical server mcp index vector
        )
    elseif(_stem STREQUAL "test_cdc_websocket_network")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 360
            LABELS release_critical server cdc websocket authorization network
        )
    elseif(_stem STREQUAL "test_mcp_kg_tools")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS wave_b release_critical server mcp kg
        )
    elseif(_stem STREQUAL "test_mcp_search_tools")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS wave_b release_critical server mcp search
        )
    elseif(_stem STREQUAL "test_model_artifact_api_handler")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 240
            LABELS automl_lifecycle server api
        )
    elseif(_stem STREQUAL "test_audit_startup_fail_closed")
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER integration
            TIMEOUT 180
            LABELS release_critical security audit startup readiness retention
        )
    else()
        themis_register_module_focused_test(
            MODULE server
            NAME ${_ctest}
            TARGET ${_target}
            TIER unit
            TIMEOUT 120
            LABELS server api
        )
    endif()
    if(_stem MATCHES "^test_mcp_")
        set_tests_properties(${_ctest} PROPERTIES
            FAIL_REGULAR_EXPRESSION "completed successfully but registered no test cases"
        )
    endif()
    if(_stem STREQUAL "test_api_gateway_enhancements")
        add_test(NAME APIGatewayEnhancementsFocusedTests
            COMMAND $<TARGET_FILE:${_target}>
        )
        set_tests_properties(APIGatewayEnhancementsFocusedTests PROPERTIES
            LABELS "server;gateway;coalescing;smart-routing;focused;unit"
            TIMEOUT 120
        )
    endif()
    if(_stem STREQUAL "test_mcp_network")
        add_test(
            NAME SchemaReadBatchAE2EFocusedTests
            COMMAND $<TARGET_FILE:${_target}>
                "--gtest_filter=\
McpNetworkTest.StreamableHttpSseDiscoversServerAndRejectsMismatchedMetadata:\
McpNetworkTest.SchemaAndQueryAuthorizationFailBeforeProvidersExecute:\
MissingSchemaProviderNetworkTest.HttpAndMcpSchemaReadsRejectMissingProvider:\
McpNetworkTest.HttpSchemaRevocationIs401BeforeMetadataProvider:\
McpNetworkTest.HttpAndMcpSchemaIngressDenialsPrecedeMetadataProvider:\
McpNetworkTest.McpSchemaAndQueryRejectRemovedAndReplacedRevision:\
McpNetworkTest.ProductionWiringAllowsExactSchemaAndQueryGrants"
        )
        set_tests_properties(SchemaReadBatchAE2EFocusedTests PROPERTIES
            LABELS "module:server;server;mcp;http;schema;batch_a;focused;network"
            TIMEOUT 180
        )
        add_test(
            NAME McpBatchB1E2EFocusedTests
            COMMAND $<TARGET_FILE:${_target}>
                "--gtest_filter=\
McpNetworkTest.BatchB1CapabilitiesUseHostManagersAndPreserveMcpContracts:\
MissingBatchB1OperationsNetworkTest.BatchB1NullOperationsFailExplicitlyWithoutFallback:\
CountingBatchB1NetworkTest.BatchB1DeniedAndStaleRequestsDoNotInvokeSources:\
McpNetworkTest.BatchB1AttachDatabaseDoesNotConstructIndexManager"
        )
        set_tests_properties(McpBatchB1E2EFocusedTests PROPERTIES
            LABELS "module:server;server;mcp;http;metadata;index;batch_b1;focused;network"
            TIMEOUT 180
        )
        add_test(
            NAME McpBatchB6E2EFocusedTests
            COMMAND $<TARGET_FILE:${_target}>
                "--gtest_filter=\
McpNetworkTest.CanonicalQuerySucceedsOverHttpAndWebSocketAndDeniesExactCollection:\
MissingQueryProviderNetworkTest.NetworkQueryFailsExplicitlyWithoutHostProvider"
        )
        set_tests_properties(McpBatchB6E2EFocusedTests PROPERTIES
            LABELS "module:server;server;mcp;http;query;batch_b6;focused;network"
            TIMEOUT 180
        )
    endif()
endforeach()

set(THEMIS_MCP_SDK_PYTHON "" CACHE FILEPATH
    "Python interpreter with the pinned MCP SDK for the optional interoperability test")
if(TARGET module_server_test_mcp_network_focused AND
   (THEMIS_MCP_SDK_PYTHON OR Python3_Interpreter_FOUND))
    if(THEMIS_MCP_SDK_PYTHON)
        set(_mcp_sdk_python "${THEMIS_MCP_SDK_PYTHON}")
    else()
        set(_mcp_sdk_python "${Python3_EXECUTABLE}")
    endif()
    add_test(
        NAME mcp_sdk_interop
        COMMAND "${_mcp_sdk_python}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_sdk_interop.py"
            --binary "$<TARGET_FILE:module_server_test_mcp_network_focused>"
    )
    set_tests_properties(mcp_sdk_interop PROPERTIES
        LABELS "module:server;server;mcp;interop"
        WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
        SKIP_RETURN_CODE 77
        TIMEOUT 120
    )
    add_test(
        NAME mcp_sdk_tls_interop
        COMMAND "${_mcp_sdk_python}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_sdk_interop.py"
            --binary "$<TARGET_FILE:module_server_test_mcp_network_focused>"
            --tls
    )
    set_tests_properties(mcp_sdk_tls_interop PROPERTIES
        LABELS "module:server;server;mcp;interop;tls"
        WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
        SKIP_RETURN_CODE 77
        TIMEOUT 180
    )
    if(TARGET themis_server)
        add_test(
            NAME mcp_sdk_server_startup
            COMMAND "${_mcp_sdk_python}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                --binary "$<TARGET_FILE:themis_server>"
        )
        set_tests_properties(mcp_sdk_server_startup PROPERTIES
            LABELS "module:server;server;mcp;interop;integration"
            WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
            SKIP_RETURN_CODE 77
            TIMEOUT 240
        )
        add_test(
            NAME mcp_sdk_server_startup_tls
            COMMAND "${_mcp_sdk_python}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                --binary "$<TARGET_FILE:themis_server>"
                --tls
        )
        set_tests_properties(mcp_sdk_server_startup_tls PROPERTIES
            LABELS "module:server;server;mcp;interop;integration;tls"
            WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
            SKIP_RETURN_CODE 77
            TIMEOUT 240
        )
        foreach(_transport IN ITEMS http tls)
            set(_disabled_options --mcp-disabled)
            if(_transport STREQUAL "tls")
                list(APPEND _disabled_options --tls)
            endif()
            add_test(
                NAME mcp_server_disabled_${_transport}
                COMMAND "${_mcp_sdk_python}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                    --binary "$<TARGET_FILE:themis_server>"
                    ${_disabled_options}
            )
            set_tests_properties(mcp_server_disabled_${_transport} PROPERTIES
                LABELS "module:server;server;mcp;integration"
                WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
                TIMEOUT 240
            )
            set(_transport_options --transport-only)
            if(_transport STREQUAL "tls")
                list(APPEND _transport_options --tls)
            endif()
            add_test(
                NAME mcp_server_transport_${_transport}
                COMMAND "${_mcp_sdk_python}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                    --binary "$<TARGET_FILE:themis_server>"
                    ${_transport_options}
            )
            set_tests_properties(mcp_server_transport_${_transport} PROPERTIES
                LABELS "module:server;server;mcp;interop;integration"
                WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
                SKIP_RETURN_CODE 77
                TIMEOUT 240
            )
            set(_tenant_options --tenant-gates-only)
            if(_transport STREQUAL "tls")
                list(APPEND _tenant_options --tls)
            endif()
            add_test(
                NAME mcp_server_tenant_gates_${_transport}
                COMMAND "${_mcp_sdk_python}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                    --binary "$<TARGET_FILE:themis_server>"
                    ${_tenant_options}
            )
            set_tests_properties(mcp_server_tenant_gates_${_transport} PROPERTIES
                LABELS "module:server;server;authorization;integration"
                WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
                TIMEOUT 240
            )
            set(_combined_options --combined-e2e)
            if(_transport STREQUAL "tls")
                list(APPEND _combined_options --tls)
            endif()
            add_test(
                NAME mcp_server_combined_e2e_${_transport}
                COMMAND "${_mcp_sdk_python}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_startup.py"
                    --binary "$<TARGET_FILE:themis_server>"
                    ${_combined_options}
            )
            set_tests_properties(mcp_server_combined_e2e_${_transport} PROPERTIES
                LABELS "module:server;server;mcp;interop;authorization;integration"
                WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
                SKIP_RETURN_CODE 77
                TIMEOUT 240
            )
        endforeach()
        unset(_disabled_options)
        unset(_transport_options)
        unset(_tenant_options)
        unset(_combined_options)
    endif()
    unset(_mcp_sdk_python)
endif()

if(TARGET themis_server AND THEMIS_ENABLE_LLM AND Python3_Interpreter_FOUND)
    add_test(
        NAME agent_skills_server_process_e2e
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_agent_skills_server_process.py"
            --binary "$<TARGET_FILE:themis_server>"
    )
    set_tests_properties(agent_skills_server_process_e2e PROPERTIES
        LABELS "module:server;server;agent-skills;authorization;integration"
        WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
        TIMEOUT 180
    )
endif()

# These cases require a real HTTP listener to distinguish successful startup
# from early rejection; no-HTTP server builds must not run this process test.
if(TARGET themis_server AND NOT THEMIS_ENABLE_LLM AND
   THEMIS_ENABLE_HTTP_SERVER AND Python3_Interpreter_FOUND)
    add_test(
        NAME agent_skills_server_process_no_llm
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_agent_skills_server_process.py"
            --binary "$<TARGET_FILE:themis_server>"
            --llm-disabled-only
    )
    set_tests_properties(agent_skills_server_process_no_llm PROPERTIES
        LABELS "module:server;server;agent-skills;integration"
        WORKING_DIRECTORY "${THEMIS_ROOT_DIR}"
        TIMEOUT 1200
    )
endif()

if(WIN32 AND TARGET module_server_test_mcp_graph_query_focused)
    if(Python3_Interpreter_FOUND)
        foreach(_case normal partial concurrent overflow)
            add_test(
                NAME "mcp_stdio_frame_${_case}"
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_stdio_failed_frame.py"
                    --binary "$<TARGET_FILE:module_server_test_mcp_graph_query_focused>"
                    --case "${_case}"
            )
            set_tests_properties("mcp_stdio_frame_${_case}" PROPERTIES
                LABELS "module:server;server;mcp;stdio"
                TIMEOUT 120
            )
        endforeach()
        add_test(
            NAME mcp_stdio_backpressure
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_stdio_backpressure.py"
                --binary "$<TARGET_FILE:module_server_test_mcp_graph_query_focused>"
        )
        set_tests_properties(mcp_stdio_backpressure PROPERTIES
            LABELS "module:server;server;mcp;stdio"
            TIMEOUT 60
        )
    else()
        message(WARNING "MCP Windows stdio frame tests require a Python 3 interpreter and will not be registered")
    endif()
endif()
