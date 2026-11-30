# This module is discovered by tests/CMakeLists.txt.
if(NOT (msgpack_FOUND OR msgpack-cxx_FOUND))
    message(STATUS "Binary vector protocol test skipped: MessagePack not found")
    return()
endif()

if(TARGET msgpack-cxx)
    set(_binary_vector_msgpack_target msgpack-cxx)
elseif(TARGET msgpack::msgpack)
    set(_binary_vector_msgpack_target msgpack::msgpack)
else()
    message(STATUS "Binary vector protocol test skipped: MessagePack target unavailable")
    return()
endif()

# themis_core is an interface over modules in modular builds, but owns the
# sources itself in monolithic builds. Inspect actual sources, not only the
# existence of themis_network: its MessagePack gate may exclude the handler.
function(_binary_vector_source_available output source_suffix)
    set(_found FALSE)
    foreach(_owner IN ITEMS themis_core themis_network themis_graph themis_security themis_timeseries)
        if(TARGET ${_owner})
            get_target_property(_sources ${_owner} SOURCES)
            foreach(_source IN LISTS _sources)
                if(_source MATCHES "(^|[/\\\\])${source_suffix}(>|$)")
                    set(_found TRUE)
                endif()
            endforeach()
        endif()
    endforeach()
    set(${output} ${_found} PARENT_SCOPE)
endfunction()

add_executable(module_binary_vector_protocol_focused test_binary_vector_protocol.cpp)
target_include_directories(module_binary_vector_protocol_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
    ${THEMIS_ROOT_DIR}/src
)
target_link_libraries(module_binary_vector_protocol_focused PRIVATE
    ${TEST_LIBS}
    themis_core
    ${_binary_vector_msgpack_target}
    spdlog::spdlog
    Threads::Threads
)
target_compile_definitions(module_binary_vector_protocol_focused PRIVATE THEMIS_TEST_BUILD=1)

_binary_vector_source_available(_handler_available "src[/\\\\]server[/\\\\]buffer_binary_protocol\\.cpp")
if(NOT _handler_available)
    target_sources(module_binary_vector_protocol_focused PRIVATE
        ${THEMIS_ROOT_DIR}/src/server/buffer_binary_protocol.cpp)
endif()

_binary_vector_source_available(_graph_buffer_available "src[/\\\\]index[/\\\\]graph_auto_buffer\\.cpp")
if(NOT _graph_buffer_available)
    target_sources(module_binary_vector_protocol_focused PRIVATE
        ${THEMIS_ROOT_DIR}/src/index/graph_auto_buffer.cpp)
endif()

themis_register_module_focused_test(
    MODULE network
    NAME BinaryVectorProtocolIntegrityFocusedTests
    TARGET module_binary_vector_protocol_focused
    TIER integration
    TIMEOUT 120
    LABELS vector transport
)
