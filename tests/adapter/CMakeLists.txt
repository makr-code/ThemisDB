add_executable(module_adapter_sync_transport_focused
    test_sync_transport.cpp
    ${THEMIS_ROOT_DIR}/src/llm/lora_framework/adapter_sync_manager.cpp
    ${THEMIS_ROOT_DIR}/src/llm/lora_framework/adapter_consistency_checker.cpp
    ${THEMIS_ROOT_DIR}/src/llm/lora_framework/lora_storage_service.cpp
    ${THEMIS_ROOT_DIR}/src/sharding/shard_topology.cpp
)
set(_adapter_test_libs ${TEST_LIBS})
if(WIN32)
    target_sources(module_adapter_sync_transport_focused PRIVATE
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp)
    list(REMOVE_ITEM _adapter_test_libs GTest::gtest_main)
endif()
target_include_directories(module_adapter_sync_transport_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
target_link_libraries(module_adapter_sync_transport_focused PRIVATE
    ${_adapter_test_libs}
    themis_core
    OpenSSL::Crypto
    spdlog::spdlog
    Threads::Threads
)
target_compile_definitions(module_adapter_sync_transport_focused PRIVATE THEMIS_TEST_BUILD=1)

themis_register_module_focused_test(
    MODULE adapter
    NAME adapter_sync_transport_FocusedTests
    TARGET module_adapter_sync_transport_focused
    TIER unit
    TIMEOUT 120
    LABELS adapter
)
