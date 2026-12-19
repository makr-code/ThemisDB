if(NOT TARGET themis_storage)
    message(FATAL_ERROR "vector legacy assessment requires themis_storage")
endif()

add_library(themis_vector_legacy_assessment_lib STATIC vector_legacy_tool.cpp)
target_compile_features(themis_vector_legacy_assessment_lib PUBLIC cxx_std_20)
target_include_directories(themis_vector_legacy_assessment_lib
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${THEMIS_ROOT_DIR}/include"
        "${THEMIS_ROOT_DIR}/src"
)
target_link_libraries(themis_vector_legacy_assessment_lib
    PUBLIC themis_core themis_storage nlohmann_json::nlohmann_json OpenSSL::Crypto
)

add_executable(themis-vector-legacy-assessment main.cpp)
target_compile_features(themis-vector-legacy-assessment PRIVATE cxx_std_20)
target_link_libraries(themis-vector-legacy-assessment
    PRIVATE themis_vector_legacy_assessment_lib
)
install(TARGETS themis-vector-legacy-assessment
    RUNTIME DESTINATION bin
    COMPONENT tools
)
