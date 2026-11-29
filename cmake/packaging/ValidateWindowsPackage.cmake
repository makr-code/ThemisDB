include("${CMAKE_CURRENT_LIST_DIR}/WindowsRuntimePolicy.cmake")

if(NOT DEFINED CPACK_TEMPORARY_DIRECTORY OR CPACK_TEMPORARY_DIRECTORY STREQUAL "")
    message(FATAL_ERROR "CPack did not provide its Windows staging directory")
endif()
themis_validate_windows_runtime_tree("${CPACK_TEMPORARY_DIRECTORY}")
