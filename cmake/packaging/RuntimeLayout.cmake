# Central runtime/package layout definition for ThemisDB releases.
# This file is consumed by CMake install rules and ZIP staging.

include_guard(GLOBAL)

set(THEMIS_RUNTIME_LAYOUT_VERSION "1")

# Components expected in full Windows release ZIP builds.
set(THEMIS_RELEASE_COMPONENTS_ZIP
    runtime
    tools
    models
    shaders
    documentation
    benchmarks
    tests
)

# Runtime directories that must exist in release packages.
set(THEMIS_RELEASE_RUNTIME_DIRS
    config
    data
    certs
    plugins
)

# Source-only private plugin trees must not be copied into Community/Minimal
# packages as runtime payload.
set(THEMIS_RELEASE_EXCLUDED_PLUGIN_DIRS)
if(THEMIS_EDITION STREQUAL "COMMUNITY" OR THEMIS_EDITION STREQUAL "MINIMAL")
    list(APPEND THEMIS_RELEASE_EXCLUDED_PLUGIN_DIRS themisdb_llm_wiki)
endif()

function(themis_release_runtime_dir_excludes runtime_dir output_var)
    set(_exclude_args)
    if(runtime_dir STREQUAL "plugins")
        foreach(_plugin_dir IN LISTS THEMIS_RELEASE_EXCLUDED_PLUGIN_DIRS)
            list(APPEND _exclude_args PATTERN "${_plugin_dir}" EXCLUDE)
        endforeach()
    endif()
    set(${output_var} "${_exclude_args}" PARENT_SCOPE)
endfunction()

# Entry documentation to place at package root.
set(THEMIS_RELEASE_ROOT_DOC_FILES
    README.md
    CHANGELOG.md
    RELEASE_STRATEGY.md
    QUICKSTART.md
    SETUP.md
    VERSION
    VERSIONING.md
    LICENSE
)

# Runtime environment bootstrap script for Windows operators.
set(THEMIS_RELEASE_SETUP_SCRIPT "scripts/setup-runtime-env.ps1")

# Human-readable canonical runtime layout definition.
set(THEMIS_RELEASE_LAYOUT_DOC "docs/packaging/runtime-layout.md")
