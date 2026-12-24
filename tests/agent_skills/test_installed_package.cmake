string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
set(run_dir "${SKILLS_TEST_DIR}/${run_id}")
set(prefix "${run_dir}/p")
set(relocated "${run_dir}/r")
set(consumer_build "${run_dir}/b")

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${SKILLS_BUILD_DIR}"
        --prefix "${prefix}" --component development --config "${SKILLS_CONFIG}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Agent Skills installation failed: ${result}")
endif()

file(RENAME "${prefix}" "${relocated}")

set(generator_args -G "${SKILLS_GENERATOR}")
if(SKILLS_GENERATOR_PLATFORM)
    list(APPEND generator_args -A "${SKILLS_GENERATOR_PLATFORM}")
endif()
if(SKILLS_GENERATOR_TOOLSET)
    list(APPEND generator_args -T "${SKILLS_GENERATOR_TOOLSET}")
endif()
set(consumer_args
    ${generator_args}
    "-DCMAKE_MAKE_PROGRAM=${SKILLS_MAKE_PROGRAM}"
    "-DCMAKE_CXX_COMPILER=${SKILLS_COMPILER}"
    "-DCMAKE_BUILD_TYPE=${SKILLS_CONFIG}"
    "-DCMAKE_PREFIX_PATH=${relocated}"
    "-DSKILLS_REPO_ROOT=${SKILLS_REPO_ROOT}"
    "-Dyaml-cpp_DIR=${SKILLS_YAML_DIR}"
    "-Dspdlog_DIR=${SKILLS_SPDLOG_DIR}"
    "-Dfmt_DIR=${SKILLS_FMT_DIR}"
    "-Dnlohmann_json_DIR=${SKILLS_JSON_DIR}"
    "-DOPENSSL_ROOT_DIR=${SKILLS_OPENSSL_ROOT}"
    "-DOPENSSL_INCLUDE_DIR=${SKILLS_OPENSSL_INCLUDE}"
    "-DLIB_EAY_DEBUG=${SKILLS_LIB_EAY_DEBUG}"
    "-DLIB_EAY_RELEASE=${SKILLS_LIB_EAY_RELEASE}"
    "-DSSL_EAY_DEBUG=${SKILLS_SSL_EAY_DEBUG}"
    "-DSSL_EAY_RELEASE=${SKILLS_SSL_EAY_RELEASE}")

execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SKILLS_TEST_SOURCE}" -B "${consumer_build}"
        ${consumer_args}
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Agent Skills consumer configure failed: ${result}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" --build "${consumer_build}" --config "${SKILLS_CONFIG}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Agent Skills consumer build failed: ${result}")
endif()

set(consumer_test_command
    "${CMAKE_CTEST_COMMAND}" --test-dir "${consumer_build}"
    -C "${SKILLS_CONFIG}" --output-on-failure --no-tests=error)
if(WIN32)
    get_filename_component(vcpkg_triplet_dir "${SKILLS_YAML_DIR}/../.." ABSOLUTE)
    if(SKILLS_CONFIG STREQUAL "Debug")
        set(consumer_runtime_dir "${vcpkg_triplet_dir}/debug/bin")
    else()
        set(consumer_runtime_dir "${vcpkg_triplet_dir}/bin")
    endif()
    if(IS_DIRECTORY "${consumer_runtime_dir}")
        set(consumer_test_command
            "${CMAKE_COMMAND}" -E env "PATH=${consumer_runtime_dir}"
            ${consumer_test_command})
    endif()
endif()
execute_process(COMMAND ${consumer_test_command} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Agent Skills consumer execution failed: ${result}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SKILLS_TEST_SOURCE}" -B "${run_dir}/missing"
        ${consumer_args} -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=TRUE
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0 OR NOT "${output}${error}" MATCHES "OpenSSL")
    message(FATAL_ERROR "Missing OpenSSL was not rejected as expected: ${output}${error}")
endif()

file(REMOVE "${relocated}/include/agent_skills/skill_registry.h")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SKILLS_TEST_SOURCE}" -B "${run_dir}/missing-header"
        ${consumer_args}
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Missing-header consumer configure failed unexpectedly: ${result}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${run_dir}/missing-header"
        --config "${SKILLS_CONFIG}" --target agent_skills_consumer
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0 OR NOT "${output}${error}" MATCHES "skill_registry\\.h")
    message(FATAL_ERROR "Missing installed header was not rejected as expected: ${output}${error}")
endif()
