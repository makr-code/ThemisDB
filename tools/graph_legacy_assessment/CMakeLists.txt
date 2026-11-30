if(NOT TARGET themis_core)
    message(FATAL_ERROR "graph legacy assessment requires the built themis_core target")
endif()

add_library(themis_graph_legacy_assessment_lib STATIC legacy_graph_tool.cpp)
target_compile_features(themis_graph_legacy_assessment_lib PUBLIC cxx_std_20)
target_include_directories(themis_graph_legacy_assessment_lib
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${THEMIS_ROOT_DIR}/include"
        "${THEMIS_ROOT_DIR}/src"
)
target_link_libraries(themis_graph_legacy_assessment_lib
    PUBLIC themis_storage nlohmann_json::nlohmann_json OpenSSL::Crypto
)

add_executable(themis-graph-legacy main.cpp)
target_compile_features(themis-graph-legacy PRIVATE cxx_std_20)
target_link_libraries(themis-graph-legacy PRIVATE themis_graph_legacy_assessment_lib)
install(TARGETS themis-graph-legacy
    RUNTIME DESTINATION bin
    COMPONENT tools
)
