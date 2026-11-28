if(NOT DEFINED EXPECT_MCP)
    message(FATAL_ERROR "EXPECT_MCP must be set to ON or OFF")
endif()

get_filename_component(_themis_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${_themis_root}/cmake/features/NetworkFeatures.cmake")

if(NOT "${THEMIS_ENABLE_MCP}" STREQUAL "${EXPECT_MCP}")
    message(FATAL_ERROR
        "THEMIS_ENABLE_MCP expected ${EXPECT_MCP}, got ${THEMIS_ENABLE_MCP}")
endif()

message(STATUS "THEMIS_ENABLE_MCP=${THEMIS_ENABLE_MCP} (expected ${EXPECT_MCP})")
