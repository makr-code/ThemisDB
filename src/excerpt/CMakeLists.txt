if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.20)
    project(themis_excerpt LANGUAGES CXX)
    get_filename_component(THEMIS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    find_package(nlohmann_json CONFIG QUIET)
    if(NOT TARGET nlohmann_json::nlohmann_json)
        if(EXISTS "${THEMIS_ROOT_DIR}/include/nlohmann/json.hpp")
            add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
            set_target_properties(nlohmann_json::nlohmann_json PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${THEMIS_ROOT_DIR}/include")
        else()
            message(FATAL_ERROR "nlohmann_json headers are required")
        endif()
    endif()
    include(CTest)
    if(BUILD_TESTING)
        find_package(GTest CONFIG REQUIRED)
    endif()
endif()

add_library(themis_excerpt STATIC
    knowledge_entity.cpp
    source_binding.cpp
    source_provider.cpp
    synthesis_draft.cpp
    disclosure_lease.cpp
)
include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/ThemisExcerptConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ThemisExcerptConfig.cmake"
    INSTALL_DESTINATION lib/cmake/ThemisExcerpt
)

set_target_properties(themis_excerpt PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(themis_excerpt PUBLIC
    $<BUILD_INTERFACE:${THEMIS_ROOT_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(themis_excerpt PUBLIC cxx_std_20)
target_link_libraries(themis_excerpt PRIVATE nlohmann_json::nlohmann_json)
install(TARGETS themis_excerpt EXPORT ThemisExcerptTargets
    ARCHIVE DESTINATION lib COMPONENT development)
install(EXPORT ThemisExcerptTargets NAMESPACE ThemisExcerpt::
    DESTINATION lib/cmake/ThemisExcerpt COMPONENT development)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ThemisExcerptConfig.cmake"
    DESTINATION lib/cmake/ThemisExcerpt COMPONENT development)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND BUILD_TESTING)
    add_subdirectory("${THEMIS_ROOT_DIR}/tests/excerpt" tests)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    install(FILES "${THEMIS_ROOT_DIR}/include/excerpt/knowledge_entity.h"
                  "${THEMIS_ROOT_DIR}/include/excerpt/excerpt_draft.h"
                  "${THEMIS_ROOT_DIR}/include/excerpt/source_binding.h"
                  "${THEMIS_ROOT_DIR}/include/excerpt/source_provider.h"
                  "${THEMIS_ROOT_DIR}/include/excerpt/synthesis_draft.h"
                  "${THEMIS_ROOT_DIR}/include/excerpt/disclosure_lease.h"
        DESTINATION include/excerpt COMPONENT development)
endif()
