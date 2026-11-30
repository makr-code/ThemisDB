cmake_minimum_required(VERSION 3.23)

if(NOT DEFINED EXPECT_MCP)
    message(FATAL_ERROR "EXPECT_MCP must be set to ON or OFF")
endif()

get_filename_component(_themis_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${_themis_root}/cmake/features/NetworkFeatures.cmake")

# The subdirectory build declares the option a second time after FeatureDefaults.
option(THEMIS_ENABLE_MCP "Enable Model Context Protocol (MCP) support for LLM integration" OFF)

if(NOT "${THEMIS_ENABLE_MCP}" STREQUAL "${EXPECT_MCP}")
    message(FATAL_ERROR
        "THEMIS_ENABLE_MCP expected ${EXPECT_MCP}, got ${THEMIS_ENABLE_MCP}")
endif()

message(STATUS "THEMIS_ENABLE_MCP=${THEMIS_ENABLE_MCP} (expected ${EXPECT_MCP})")
