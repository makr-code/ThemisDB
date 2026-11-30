string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
set(run_dir "${EXCERPT_TEST_DIR}/${run_id}")
set(prefix "${run_dir}/p")
set(relocated "${run_dir}/r")
set(consumer_build "${run_dir}/b")

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${EXCERPT_BUILD_DIR}"
        --prefix "${prefix}" --component development --config "${EXCERPT_CONFIG}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Excerpt development installation failed: ${result}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory "${prefix}" "${relocated}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Excerpt installation relocation failed: ${result}")
endif()

set(generator_args -G "${EXCERPT_GENERATOR}")
if(EXCERPT_GENERATOR_PLATFORM)
    list(APPEND generator_args -A "${EXCERPT_GENERATOR_PLATFORM}")
endif()
if(EXCERPT_GENERATOR_TOOLSET)
    list(APPEND generator_args -T "${EXCERPT_GENERATOR_TOOLSET}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${EXCERPT_TEST_SOURCE}" -B "${consumer_build}"
        ${generator_args}
        "-DCMAKE_CXX_COMPILER=${EXCERPT_COMPILER}"
        "-DCMAKE_BUILD_TYPE=${EXCERPT_CONFIG}"
        "-DCMAKE_PREFIX_PATH=${relocated}"
        "-Dnlohmann_json_DIR=${EXCERPT_JSON_DIR}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Excerpt consumer configure failed: ${result}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" --build "${consumer_build}" --config "${EXCERPT_CONFIG}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Excerpt consumer build failed: ${result}")
endif()

execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${consumer_build}"
    -C "${EXCERPT_CONFIG}" --output-on-failure
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Installed Excerpt consumer execution failed: ${result}")
endif()
