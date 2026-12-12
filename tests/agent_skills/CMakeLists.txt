if(NOT TARGET themis_agent_skills)
    return()
endif()

if(CMAKE_SOURCE_DIR STREQUAL "${THEMIS_ROOT_DIR}/src/agent_skills" AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME agent_skills_installed_package_consumer
        COMMAND "${CMAKE_COMMAND}"
            "-DSKILLS_BUILD_DIR=${CMAKE_BINARY_DIR}"
            "-DSKILLS_TEST_DIR=${CMAKE_BINARY_DIR}/pkg"
            "-DSKILLS_TEST_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/package_consumer"
            "-DSKILLS_REPO_ROOT=${THEMIS_ROOT_DIR}"
            "-DSKILLS_GENERATOR=${CMAKE_GENERATOR}"
            "-DSKILLS_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DSKILLS_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            "-DSKILLS_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            "-DSKILLS_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DSKILLS_CONFIG=$<CONFIG>"
            "-DSKILLS_YAML_DIR=${yaml-cpp_DIR}"
            "-DSKILLS_SPDLOG_DIR=${spdlog_DIR}"
            "-DSKILLS_FMT_DIR=${fmt_DIR}"
            "-DSKILLS_JSON_DIR=${nlohmann_json_DIR}"
            "-DSKILLS_OPENSSL_ROOT=${OPENSSL_ROOT_DIR}"
            "-DSKILLS_OPENSSL_INCLUDE=${OPENSSL_INCLUDE_DIR}"
            "-DSKILLS_LIB_EAY_DEBUG=${LIB_EAY_DEBUG}"
            "-DSKILLS_LIB_EAY_RELEASE=${LIB_EAY_RELEASE}"
            "-DSKILLS_SSL_EAY_DEBUG=${SSL_EAY_DEBUG}"
            "-DSKILLS_SSL_EAY_RELEASE=${SSL_EAY_RELEASE}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/test_installed_package.cmake")
    set_tests_properties(agent_skills_installed_package_consumer PROPERTIES
        TIMEOUT 600 LABELS agent_skills)
endif()

add_executable(module_agent_skills_registry_focused
    test_skill_registry.cpp
    ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
)
target_link_libraries(module_agent_skills_registry_focused PRIVATE
    themis_agent_skills GTest::gtest
)
if(COMMAND themis_register_module_focused_test)
    themis_register_module_focused_test(
        MODULE agent_skills
        NAME registry_AgentSkillsFocusedTests
        TARGET module_agent_skills_registry_focused
        TIER unit
        TIMEOUT 120
        LABELS agent_skills
    )
else()
    add_test(NAME registry_AgentSkillsFocusedTests
        COMMAND module_agent_skills_registry_focused)
    set_tests_properties(registry_AgentSkillsFocusedTests PROPERTIES
        TIMEOUT 120 LABELS agent_skills)
endif()

add_executable(module_agent_skills_selection_focused
    test_skill_selection_association.cpp
    ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
    ${THEMIS_ROOT_DIR}/src/llm/skill_selection_association.cpp
)
target_include_directories(module_agent_skills_selection_focused PRIVATE
    ${THEMIS_ROOT_DIR}/include
)
target_link_libraries(module_agent_skills_selection_focused PRIVATE
    themis_agent_skills GTest::gtest
)
if(COMMAND themis_register_module_focused_test)
    themis_register_module_focused_test(
        MODULE agent_skills
        NAME selection_AgentSkillsFocusedTests
        TARGET module_agent_skills_selection_focused
        TIER unit
        TIMEOUT 120
        LABELS agent_skills
    )
else()
    add_test(NAME selection_AgentSkillsFocusedTests
        COMMAND module_agent_skills_selection_focused)
    set_tests_properties(selection_AgentSkillsFocusedTests PROPERTIES
        TIMEOUT 120 LABELS agent_skills)
endif()
