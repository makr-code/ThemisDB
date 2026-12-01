# Auto-generated module tests for prefix 'scraper'

if(NOT TARGET scraper_plugin)
    add_subdirectory(
        ${THEMIS_ROOT_DIR}/src/scraper
        ${CMAKE_CURRENT_BINARY_DIR}/scraper_plugin
    )
endif()

file(GLOB SCRAPER_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_scraper_*.cpp"
)

foreach(_src IN LISTS SCRAPER_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_scraper_${_stem}_focused")
    set(_ctest "${_stem}_scraper_FocusedTests")
    set(_extra_include_dirs)

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
        ${_extra_include_dirs}
    )
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        themis_core
        scraper_plugin
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)
    if("${_stem}" STREQUAL "test_scraper_plugin")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
        target_compile_features(${_target} PRIVATE cxx_std_17)
    endif()

    themis_register_module_focused_test(
        MODULE scraper
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS scraper
    )
endforeach()