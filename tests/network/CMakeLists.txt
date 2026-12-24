# Network/transport focused module tests

file(GLOB NETWORK_MODULE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)

foreach(_src IN LISTS NETWORK_MODULE_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_network_${_stem}_focused")
    set(_ctest "${_stem}_network_FocusedTests")
    set(_labels network transport)

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(_stem STREQUAL "test_websocket_cdc" AND THEMIS_ENABLE_WEBSOCKET)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/cdc/ws_transport.cpp
            ${THEMIS_ROOT_DIR}/src/utils/logger.cpp
        )
        target_link_libraries(${_target} PRIVATE
            nlohmann_json::nlohmann_json
            RocksDB::rocksdb
        )
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_WEBSOCKET=1)
    endif()
    if(_stem STREQUAL "test_transport_security_checker")
        set(_network_test_gmock_link "")
        if(TARGET GTest::gmock)
            set(_network_test_gmock_link GTest::gmock)
        elseif(TARGET gmock::gmock)
            set(_network_test_gmock_link gmock::gmock)
        endif()
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        set(_network_test_gtest_libs GTest::gtest ${_network_test_gmock_link})
    elseif(WIN32)
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
        )
        set(_network_test_gtest_libs ${TEST_LIBS})
        list(REMOVE_ITEM _network_test_gtest_libs GTest::gtest_main)
        if(TARGET GTest::gmock)
            list(REMOVE_ITEM _network_test_gtest_libs GTest::gmock)
        endif()
        if(TARGET gmock::gmock)
            list(REMOVE_ITEM _network_test_gtest_libs gmock::gmock)
        endif()
        if(TARGET GTest::gtest)
            list(APPEND _network_test_gtest_libs GTest::gtest)
        endif()
    else()
        set(_network_test_gtest_libs ${TEST_LIBS})
    endif()
    if(_stem STREQUAL "test_udp_server")
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/network/udp_server.cpp
        )
        target_link_libraries(${_target} PRIVATE fmt::fmt)
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${_network_test_gtest_libs}
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_postgres_wire_listener" AND TARGET themis_network)
        target_link_libraries(${_target} PRIVATE themis_network)
    else()
        target_link_libraries(${_target} PRIVATE themis_core)
    endif()
    if(_stem STREQUAL "test_buffer_vector_handler")
        if(TARGET themis_network)
            target_link_libraries(${_target} PRIVATE themis_network)
        else()
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/server/buffer_api_handler.cpp)
        endif()
    endif()
    if(_stem STREQUAL "test_wire_protocol_websocket" AND THEMIS_ENABLE_WEBSOCKET)
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_WEBSOCKET=1)
        if(TARGET themis_network)
            target_link_libraries(${_target} PRIVATE themis_network)
        endif()
    endif()
    if(_stem STREQUAL "test_postgres_wire_listener")
        if(THEMIS_ENABLE_POSTGRES_WIRE)
            target_compile_definitions(
                ${_target} PRIVATE THEMIS_ENABLE_POSTGRES_WIRE=1)
        endif()
    endif()
    if(_stem STREQUAL "test_resp3_server" AND THEMIS_ENABLE_RESP3)
        target_compile_definitions(
            ${_target} PRIVATE THEMIS_ENABLE_RESP3=1)
        if(TARGET themis_network)
            target_link_libraries(${_target} PRIVATE themis_network)
        endif()
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_network_contract_hardening_focused" OR
       _stem STREQUAL "test_network_transport_resilience_focused" OR
       _stem STREQUAL "test_wire_protocol_integration")
        list(APPEND _labels wave_b wave_b_boundary_api_transport)
    endif()

    set(_network_test_timeout 120)
    if(_stem STREQUAL "test_http_vector" OR
       _stem STREQUAL "test_http_vector_largescale")
        set(_network_test_timeout 300)
    endif()

    themis_register_module_focused_test(
        MODULE network
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT ${_network_test_timeout}
        LABELS ${_labels}
    )

    if(_stem STREQUAL "test_websocket_cdc" AND THEMIS_ENABLE_WEBSOCKET)
        add_test(NAME WebSocketCdcFocusedTests
            COMMAND $<TARGET_FILE:${_target}>
        )
        set_tests_properties(WebSocketCdcFocusedTests PROPERTIES
            LABELS "cdc;websocket;streaming;transport;wstransport;metrics;unit"
            TIMEOUT 120
        )
    endif()
endforeach()

if(THEMIS_ENABLE_POSTGRES_WIRE AND TARGET themis_network)
    add_executable(module_network_postgres_jdbc_listener_fixture
        postgres_jdbc_listener_fixture.cpp
    )
    target_include_directories(
        module_network_postgres_jdbc_listener_fixture PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(
        module_network_postgres_jdbc_listener_fixture PRIVATE
        themis_network
        Threads::Threads
    )
    target_compile_definitions(
        module_network_postgres_jdbc_listener_fixture PRIVATE
        THEMIS_ENABLE_POSTGRES_WIRE=1
        THEMIS_TEST_BUILD=1
    )

    set(THEMIS_POSTGRES_JDBC_DRIVER_JAR "" CACHE FILEPATH
        "Externally supplied pinned PostgreSQL JDBC driver JAR for focused smoke")
    set(THEMIS_POSTGRES_JDBC_DRIVER_SHA256 "" CACHE STRING
        "SHA-256 of the externally supplied PostgreSQL JDBC driver JAR")
    set(THEMIS_POSTGRES_JDBC_DRIVER_REVISION "" CACHE STRING
        "Upstream revision/package identity of the PostgreSQL JDBC driver JAR")
    if(THEMIS_POSTGRES_JDBC_DRIVER_JAR)
        if(NOT EXISTS "${THEMIS_POSTGRES_JDBC_DRIVER_JAR}")
            message(FATAL_ERROR
                "THEMIS_POSTGRES_JDBC_DRIVER_JAR does not exist: "
                "${THEMIS_POSTGRES_JDBC_DRIVER_JAR}")
        endif()
        if(NOT THEMIS_POSTGRES_JDBC_DRIVER_SHA256 OR
           NOT THEMIS_POSTGRES_JDBC_DRIVER_REVISION)
            message(FATAL_ERROR
                "PostgreSQL JDBC smoke requires both driver SHA-256 and revision")
        endif()
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        find_package(Java REQUIRED COMPONENTS Development Runtime)
        add_test(
            NAME test_postgres_jdbc_network_FocusedTests
            COMMAND "${Python3_EXECUTABLE}"
                "${THEMIS_ROOT_DIR}/tests/jdbc/run_postgres_jdbc_smoke.py"
                --listener-fixture
                    $<TARGET_FILE:module_network_postgres_jdbc_listener_fixture>
                --driver-jar "${THEMIS_POSTGRES_JDBC_DRIVER_JAR}"
                --expected-driver-sha256
                    "${THEMIS_POSTGRES_JDBC_DRIVER_SHA256}"
                --driver-revision
                    "${THEMIS_POSTGRES_JDBC_DRIVER_REVISION}"
                --java "${Java_JAVA_EXECUTABLE}"
                --javac "${Java_JAVAC_EXECUTABLE}"
                --output-dir
                    "${CMAKE_BINARY_DIR}/postgres-jdbc-smoke"
                --overwrite
        )
        set_tests_properties(
            test_postgres_jdbc_network_FocusedTests PROPERTIES
            LABELS "network;transport;postgres;jdbc;focus;kind:focused"
            TIMEOUT 120
            DEPENDS test_postgres_wire_listener_network_FocusedTests
        )
    endif()
endif()