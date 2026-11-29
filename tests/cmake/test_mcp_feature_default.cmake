cmake_minimum_required(VERSION 3.23)

if(NOT DEFINED EXPECT_MCP)
    message(FATAL_ERROR "EXPECT_MCP is required")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/features/NetworkFeatures.cmake")

# The subdirectory build declares the option a second time after FeatureDefaults.
option(THEMIS_ENABLE_MCP "Enable Model Context Protocol (MCP) support for LLM integration" OFF)

if(NOT "${THEMIS_ENABLE_MCP}" STREQUAL "${EXPECT_MCP}")
    message(FATAL_ERROR
        "Expected THEMIS_ENABLE_MCP=${EXPECT_MCP}, got ${THEMIS_ENABLE_MCP}")
endif()
