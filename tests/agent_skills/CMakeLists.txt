if(NOT TARGET themis_agent_skills)
    return()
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
