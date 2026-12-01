include_guard(GLOBAL)

# Embed the canonical contract; no source-tree files are opened at runtime.
set(_dream_schema_dir "${CMAKE_CURRENT_LIST_DIR}/../src/tensor")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_dream_schema_dir}/DREAM_MODE_MANIFEST_SCHEMA.json")
file(READ "${_dream_schema_dir}/DREAM_MODE_MANIFEST_SCHEMA.json" DREAM_MANIFEST_SCHEMA)
configure_file("${_dream_schema_dir}/dream_manifest_schema.inc.in"
    "${CMAKE_BINARY_DIR}/generated/tensor/dream_manifest_schema.inc" @ONLY)

function(themis_target_dream_manifest_schema target)
    target_include_directories(${target} PRIVATE "${CMAKE_BINARY_DIR}/generated/tensor")
endfunction()
