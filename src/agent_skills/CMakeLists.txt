if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.20)
    project(themis_agent_skills LANGUAGES CXX)
    get_filename_component(THEMIS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    find_package(yaml-cpp CONFIG REQUIRED)
    if(NOT TARGET yaml-cpp::yaml-cpp AND TARGET yaml-cpp)
        add_library(yaml-cpp::yaml-cpp ALIAS yaml-cpp)
    endif()
    find_package(spdlog CONFIG REQUIRED)
    find_package(nlohmann_json CONFIG REQUIRED)
    find_package(OpenSSL REQUIRED)
    include(CTest)
    if(BUILD_TESTING)
        find_package(GTest CONFIG REQUIRED)
    endif()
endif()

add_library(themis_agent_skills STATIC skill_registry.cpp)
set_target_properties(themis_agent_skills PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(themis_agent_skills PUBLIC
    $<BUILD_INTERFACE:${THEMIS_ROOT_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(themis_agent_skills PUBLIC cxx_std_20)
target_link_libraries(themis_agent_skills PUBLIC
    yaml-cpp::yaml-cpp spdlog::spdlog nlohmann_json::nlohmann_json OpenSSL::Crypto
)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CMakePackageConfigHelpers)
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/ThemisAgentSkillsConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/ThemisAgentSkillsConfig.cmake"
        INSTALL_DESTINATION lib/cmake/ThemisAgentSkills
    )
    install(TARGETS themis_agent_skills EXPORT ThemisAgentSkillsTargets
        ARCHIVE DESTINATION lib COMPONENT development)
    install(EXPORT ThemisAgentSkillsTargets NAMESPACE ThemisAgentSkills::
        DESTINATION lib/cmake/ThemisAgentSkills COMPONENT development)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ThemisAgentSkillsConfig.cmake"
        DESTINATION lib/cmake/ThemisAgentSkills COMPONENT development)
else()
    install(TARGETS themis_agent_skills ARCHIVE DESTINATION lib COMPONENT development)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND BUILD_TESTING)
    add_subdirectory("${THEMIS_ROOT_DIR}/tests/agent_skills" tests)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    install(FILES "${THEMIS_ROOT_DIR}/include/agent_skills/skill_registry.h"
        DESTINATION include/agent_skills COMPONENT development)
    install(FILES "${THEMIS_ROOT_DIR}/include/utils/expected.h"
                  "${THEMIS_ROOT_DIR}/include/utils/error_registry.h"
        DESTINATION include/utils COMPONENT development)
endif()
