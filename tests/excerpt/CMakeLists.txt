add_executable(module_excerpt_knowledge_entity_focused
    test_knowledge_entity.cpp
    test_excerpt_draft.cpp
    test_source_binding.cpp
    test_source_provider.cpp
    test_synthesis_draft.cpp
    ${THEMIS_ROOT_DIR}/src/importers/wikipedia_excerpt_adapter.cpp
    ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
)
target_link_libraries(module_excerpt_knowledge_entity_focused PRIVATE
    themis_excerpt GTest::gtest nlohmann_json::nlohmann_json OpenSSL::Crypto
)
if(COMMAND themis_register_module_focused_test)
    themis_register_module_focused_test(
        MODULE excerpt
        NAME knowledge_entity_excerpt_FocusedTests
        TARGET module_excerpt_knowledge_entity_focused
        TIER unit
        TIMEOUT 120
        LABELS excerpt
    )
else()
    add_test(NAME knowledge_entity_excerpt_FocusedTests
        COMMAND module_excerpt_knowledge_entity_focused)
    set_tests_properties(knowledge_entity_excerpt_FocusedTests PROPERTIES
        TIMEOUT 120 LABELS excerpt)
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(NAME excerpt_installed_package_consumer
            COMMAND "${CMAKE_COMMAND}"
                "-DEXCERPT_BUILD_DIR=${CMAKE_BINARY_DIR}"
                "-DEXCERPT_TEST_DIR=${CMAKE_BINARY_DIR}/pkg"
                "-DEXCERPT_TEST_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/package_consumer"
                "-DEXCERPT_GENERATOR=${CMAKE_GENERATOR}"
                "-DEXCERPT_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                "-DEXCERPT_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                "-DEXCERPT_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DEXCERPT_CONFIG=$<CONFIG>"
                "-DEXCERPT_JSON_DIR=${nlohmann_json_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/test_installed_package.cmake")
        set_tests_properties(excerpt_installed_package_consumer PROPERTIES
            TIMEOUT 120 LABELS excerpt)
    endif()
endif()

if(TARGET themis_agent_skills)
    add_executable(module_excerpt_skill_contract_focused
        test_skill_contract.cpp
        ${THEMIS_ROOT_DIR}/tests/test_gtest_main.cpp
    )
    target_compile_definitions(module_excerpt_skill_contract_focused PRIVATE
        THEMIS_EXCERPT_SKILLS_DIR="${THEMIS_ROOT_DIR}/config/agent_skills"
    )
    target_link_libraries(module_excerpt_skill_contract_focused PRIVATE
        themis_excerpt themis_agent_skills GTest::gtest
    )
    if(COMMAND themis_register_module_focused_test)
        themis_register_module_focused_test(
            MODULE excerpt
            NAME skill_contract_excerpt_FocusedTests
            TARGET module_excerpt_skill_contract_focused
            TIER unit
            TIMEOUT 120
            LABELS excerpt agent_skills
        )
    else()
        add_test(NAME skill_contract_excerpt_FocusedTests
            COMMAND module_excerpt_skill_contract_focused)
        set_tests_properties(skill_contract_excerpt_FocusedTests PROPERTIES
            TIMEOUT 120 LABELS "excerpt;agent_skills")
    endif()
endif()
